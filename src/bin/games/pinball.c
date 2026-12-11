// pinball: a pinball table. Flippers, three pop bumpers, two slingshots, three top lanes,
// four targets on the left, three drop targets on the right, a saucer, and multiball.
//
//   left / Z / A       left flipper          right / L / /     right flipper
//   down               both flippers         Space             launch, or both flippers
//   up                 nudge the table (nudge too much and it TILTs: the flippers go dead)
//   p pause    m or s sound    q quit
//
// Direct input keeps each flipper up until release. Firmware fallback estimates the
// release using a short hold extended by repeated presses.
//
// What to shoot for:
//   top lanes        light all three to raise the bonus multiplier (2X ... 5X); the
//                    flippers move the lit lanes. Right after a launch one lane blinks:
//                    roll through it for the skill shot.
//   left targets     hit all four for a jackpot: 5000 x the multiplier
//   drop targets     knock down all three to light the saucer
//   the saucer       when it's lit, sink the ball in it for MULTIBALL: three balls at once
//   pop bumpers      100 each, and they build up the bonus you get when a ball drains
//
// The table is laid out in its own units, 400 wide and 800 tall (y grows downward), and
// drawn scaled to the screen. The physics takes 12 small steps a frame, so the ball can't
// slip through a wall between two of them.
#include "game.h"

ABOUT("", "pinball: flippers, bumpers, drop targets, multiball (left/right flippers, Space)")

enum { MAXWALL = 90, NS = 12, BALLS = 3, MAXBALL = 3, POPS = 12, TRAIL = 5 };
#define RADIUS 9.0f
#define GRAV   0.26f                        // table units per frame per frame
#define TOP_SPEED 26.0f
#define PI 3.14159265f

enum { PLAIN, SLING, TARGET, DROP, GATE };
typedef struct { float x0, y0, x1, y1, bounce, kick; int kind, n; } Wall;
typedef struct { float x, y, r, kick; int flash; } Round;          // bumpers and posts
typedef struct { float px, py, len, rest, up, a, w; int until; } Flipper;
typedef struct { float x, y, vx, vy; int alive, held, in_lane; float tx[TRAIL], ty[TRAIL]; } Ball;
typedef struct { float x, y; int t; char s[16]; u32 c; } Pop;      // points floating up

static Wall wall[MAXWALL];
static int nwall;
static Round bumper[8];
static int nround, nbumpers;
static Flipper flip[2];
static Ball ball[MAXBALL];
static Pop pop[POPS];
static const float lane_x[3] = { 150, 200, 250 }, lane_y[3] = { 78, 72, 78 };
static const float SAUCER_X = 200, SAUCER_Y = 440;
static int lane_lit[3], lane_was_in[MAXBALL][3], target_lit[4], target_flash[4], drop_down[3], sling_flash[2];
static int saucer_lit, multiball, skill_lane, skill_timer, extra_given, extra_balls;

static int ball_no, tilt, nudges, nudge_timer, save_timer, dead_timer, demo;
static int score, best, mult, frame_no, bonus, shake;
static float power, power_dir = 1;
static char message[40];
static int message_timer;

static int W, H;
static float K, TX, TY;                     // table units to screen pixels: x * K + TX
static u32 *pic, *bg;

static const short S_BUMP[]    = { 1200, 15, 900, 25, 0, 0 };
static const short S_SLING[]   = { 400, 12, 600, 18, 0, 0 };
static const short S_LANE[]    = { 1500, 30, 2000, 40, 0, 0 };
static const short S_TARGET[]  = { 1100, 25, 800, 30, 0, 0 };
static const short S_DROP[]    = { 180, 30, 120, 40, 0, 0 };
static const short S_LAUNCH[]  = { 200, 30, 300, 30, 450, 40, 0, 0 };
static const short S_DRAIN[]   = { 500, 120, 400, 120, 300, 120, 200, 250, 0, 0 };
static const short S_JACKPOT[] = { 784, 80, 988, 80, 1175, 80, 1568, 80, 1175, 80, 1568, 250, 0, 0 };
static const short S_MULTI[]   = { 523, 70, 659, 70, 784, 70, 1047, 70, 784, 70, 1047, 70, 1319, 70, 1568, 300, 0, 0 };
static const short S_LIT[]     = { 880, 60, 0, 30, 880, 60, 0, 30, 1320, 120, 0, 0 };
static const short S_SKILL[]   = { 1568, 60, 2093, 60, 1568, 60, 2093, 160, 0, 0 };
static const short S_TILT[]    = { 120, 400, 0, 0 };

static float fsqrt(float v) { return (float)m_sqrt(v); }
static int sx(float x) { return (int)(x * K + TX); }
static int sy(float y) { return (int)(y * K + TY); }
static int su(float v) { return (int)(v * K); }
static void say(const char *s) { scpy(message, s); message_timer = 100; }

static void add_score(int n) { if (!demo) { score += n; if (score > best) best = score; } }
static void popup(float x, float y, int points, u32 c) {         // points float up from where they were won
    for (int i = 0; i < POPS; i++)
        if (pop[i].t <= 0) { pop[i].x = x; pop[i].y = y; pop[i].t = 45; pop[i].c = c; num(pop[i].s, points); return; }
}
static void award(float x, float y, int points, u32 c) { add_score(points); popup(x, y, points, c); }

// ---------------------------------------------------------------- the table
static void add_wall(float x0, float y0, float x1, float y1, float bounce, float kick, int kind, int n) {
    if (nwall < MAXWALL) wall[nwall++] = (Wall){ x0, y0, x1, y1, bounce, kick, kind, n };
}
static void add_round(float x, float y, float r, float kick) { bumper[nround++] = (Round){ x, y, r, kick, 0 }; }

static void build_table(void) {
    float px = 20, py = 190;                // the top: a half circle made of short walls
    for (int i = 1; i <= 28; i++) {
        float t = PI + PI * i / 28;
        float x = 200 + 180 * (float)m_cos(t), y = 190 + 180 * (float)m_sin(t);
        add_wall(px, py, x, y, 0.45f, 0, PLAIN, 0);
        px = x; py = y;
    }
    add_wall(20, 190, 20, 610, 0.45f, 0, PLAIN, 0);                 // left side
    add_wall(20, 610, 122, 693.5f, 0.3f, 0, PLAIN, 0);              // left guide, onto the top of the flipper's hinge
    add_wall(380, 190, 380, 800, 0.45f, 0, PLAIN, 0);               // right side
    add_wall(340, 270, 340, 800, 0.45f, 0, PLAIN, 0);               // the launch lane's inner wall
    add_wall(340, 792, 380, 792, 0.2f, 0, PLAIN, 0);                // its floor
    add_wall(340, 270, 380, 232, 0.4f, 0, GATE, 0);                 // a gate: out of the lane, never back in
    add_wall(340, 610, 257.5f, 693.5f, 0.3f, 0, PLAIN, 0);          // right guide, the same
    // Slingshots: their long inner edges kick the ball away.
    add_wall(52, 515, 52, 598, 0.45f, 0, PLAIN, 0);
    add_wall(52, 598, 98, 630, 0.45f, 0, PLAIN, 0);
    add_wall(52, 515, 98, 630, 0.6f, 6, SLING, 0);
    add_wall(328, 515, 328, 598, 0.45f, 0, PLAIN, 0);
    add_wall(328, 598, 282, 630, 0.45f, 0, PLAIN, 0);
    add_wall(328, 515, 282, 630, 0.6f, 6, SLING, 1);
    // Four targets on the left wall, three drop targets on the right.
    for (int i = 0; i < 4; i++) add_wall(27, 290 + i * 38, 27, 314 + i * 38, 0.55f, 0, TARGET, i);
    for (int i = 0; i < 3; i++) add_wall(322, 360 + i * 32, 322, 384 + i * 32, 0.5f, 0, DROP, i);
    // Pop bumpers, then the little posts between the top lanes.
    add_round(140, 240, 22, 7); add_round(260, 240, 22, 7); add_round(200, 315, 22, 7);
    nbumpers = 3;
    add_round(125, 80, 5, 0); add_round(175, 74, 5, 0); add_round(225, 74, 5, 0); add_round(275, 80, 5, 0);
    // Flippers: a hinge, a length, and the angle at rest and when up.
    flip[0] = (Flipper){ 118, 698, 64, 0.5f, -0.5f, 0.5f, 0, 0 };
    flip[1] = (Flipper){ 262, 698, 64, PI - 0.5f, PI + 0.5f, PI - 0.5f, 0, 0 };
}

// ---------------------------------------------------------------- physics
// Bounces a ball off a line from (ax,ay) to (ex,ey), thick0 thick at the start and thick1 at
// the end, whose surface at the touching point moves at (svx,svy). Returns 1 if they touched.
static int hit_line(Ball *b, float ax, float ay, float ex, float ey, float thick0, float thick1,
                    float svx, float svy, float bounce, float kick) {
    float dx = ex - ax, dy = ey - ay, len2 = dx * dx + dy * dy;
    float t = len2 > 0 ? ((b->x - ax) * dx + (b->y - ay) * dy) / len2 : 0;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    float cx = ax + t * dx, cy = ay + t * dy, nx = b->x - cx, ny = b->y - cy, d = fsqrt(nx * nx + ny * ny);
    float thick = thick0 + (thick1 - thick0) * t;
    if (d >= RADIUS + thick || d < 0.0001f) return 0;
    nx /= d; ny /= d;
    b->x = cx + nx * (RADIUS + thick);      // push the ball back out
    b->y = cy + ny * (RADIUS + thick);
    float vn = (b->vx - svx) * nx + (b->vy - svy) * ny;         // speed into the surface
    if (vn < 0) { b->vx -= (1 + bounce) * vn * nx; b->vy -= (1 + bounce) * vn * ny; }
    b->vx += nx * kick; b->vy += ny * kick;
    return 1;
}
static int hit_round(Ball *b, Round *r) {
    float nx = b->x - r->x, ny = b->y - r->y, d = fsqrt(nx * nx + ny * ny);
    if (d >= RADIUS + r->r || d < 0.0001f) return 0;
    nx /= d; ny /= d;
    b->x = r->x + nx * (RADIUS + r->r);
    b->y = r->y + ny * (RADIUS + r->r);
    float vn = b->vx * nx + b->vy * ny;
    if (vn < 0) { b->vx -= 1.5f * vn * nx; b->vy -= 1.5f * vn * ny; }
    b->vx += nx * r->kick; b->vy += ny * r->kick;
    return 1;
}

// Flippers swing up fast and fall back slower; w is how fast they turn (radians a frame),
// which is what throws the ball.
static void flipper_step(void) {
    for (int i = 0; i < 2; i++) {
        Flipper *f = &flip[i];
        float want = frame_no < f->until && !tilt ? f->up : f->rest, old = f->a;
        float speed = (want == f->up ? 0.55f : 0.32f) / NS;
        if (f->a < want) { f->a += speed; if (f->a > want) f->a = want; }
        if (f->a > want) { f->a -= speed; if (f->a < want) f->a = want; }
        f->w = (f->a - old) * NS;
    }
}

static void all_targets_check(Ball *b) {
    if (!(target_lit[0] && target_lit[1] && target_lit[2] && target_lit[3])) return;
    for (int k = 0; k < 4; k++) target_lit[k] = 0;
    award(b->x + 30, b->y, 5000 * mult, 0xffe040);
    say("JACKPOT!");
    sound_play(S_JACKPOT);
}

static void ball_step(Ball *b) {
    b->vy += GRAV / NS;
    b->x += b->vx / NS;
    b->y += b->vy / NS;
    for (int i = 0; i < nwall; i++) {
        Wall *w = &wall[i];
        if (w->kind == DROP && drop_down[w->n]) continue;
        if (w->kind == GATE && (b->vy < 0 || b->in_lane)) continue;    // the ball goes out through it, not in
        if (!hit_line(b, w->x0, w->y0, w->x1, w->y1, 3, 3, 0, 0, w->bounce, w->kick)) continue;
        if (w->kind == SLING) { sling_flash[w->n] = 6; add_score(10); sound_play(S_SLING); }
        if (w->kind == TARGET) {
            target_flash[w->n] = 8;
            if (!target_lit[w->n]) { target_lit[w->n] = 1; award(b->x + 20, b->y, 250, 0xff9020); sound_play(S_TARGET); all_targets_check(b); }
        }
        if (w->kind == DROP) {
            drop_down[w->n] = 1;
            award(b->x - 30, b->y, 500, 0x40d0ff);
            sound_play(S_DROP);
            if (drop_down[0] && drop_down[1] && drop_down[2] && !saucer_lit) {
                saucer_lit = 1;
                say("SAUCER IS LIT");
                sound_play(S_LIT);
            }
        }
    }
    for (int i = 0; i < nround; i++)
        if (hit_round(b, &bumper[i]) && i < nbumpers) {
            if (!bumper[i].flash) { award(bumper[i].x, bumper[i].y - 30, 100, 0xffffff); bonus += 100; sound_play(S_BUMP); }
            bumper[i].flash = 6;
        }
    for (int i = 0; i < 2; i++) {
        Flipper *f = &flip[i];
        float c = (float)m_cos(f->a), s = (float)m_sin(f->a);
        float ex = f->px + c * f->len, ey = f->py + s * f->len;
        // How fast the flipper's surface moves where the ball touches it.
        float along = ((b->x - f->px) * c + (b->y - f->py) * s);
        if (along < 0) along = 0;
        if (along > f->len) along = f->len;
        hit_line(b, f->px, f->py, ex, ey, 9, 5, -along * f->w * s, along * f->w * c, 0.25f, 0);
    }
    float v = fsqrt(b->vx * b->vx + b->vy * b->vy);
    if (v > TOP_SPEED) { b->vx *= TOP_SPEED / v; b->vy *= TOP_SPEED / v; }
}

static void balls_bump(void) {              // balls knock each other about
    for (int i = 0; i < MAXBALL; i++)
        for (int j = i + 1; j < MAXBALL; j++) {
            Ball *a = &ball[i], *b = &ball[j];
            if (!a->alive || !b->alive || a->held || b->held || a->in_lane || b->in_lane) continue;
            float nx = b->x - a->x, ny = b->y - a->y, d = fsqrt(nx * nx + ny * ny);
            if (d >= 2 * RADIUS || d < 0.001f) continue;
            nx /= d; ny /= d;
            float push = (2 * RADIUS - d) / 2;
            a->x -= nx * push; a->y -= ny * push; b->x += nx * push; b->y += ny * push;
            float vn = (b->vx - a->vx) * nx + (b->vy - a->vy) * ny;
            if (vn < 0) { a->vx += vn * nx; a->vy += vn * ny; b->vx -= vn * nx; b->vy -= vn * ny; }
        }
}

static int balls_alive(void) { int n = 0; for (int i = 0; i < MAXBALL; i++) n += ball[i].alive; return n; }
static void put_in_lane(Ball *b) {
    *b = (Ball){ 0 };
    b->alive = 1; b->in_lane = 1; b->x = 360; b->y = 792 - 3 - RADIUS;
    for (int k = 0; k < TRAIL; k++) { b->tx[k] = b->x; b->ty[k] = b->y; }
    power = 0;
}
static void launch(Ball *b, float strength) {
    b->in_lane = 0;
    b->vy = -(19 + 8 * strength);
    sound_play(S_LAUNCH);
}
static Ball *lane_ball(void) { for (int i = 0; i < MAXBALL; i++) if (ball[i].alive && ball[i].in_lane) return &ball[i]; return 0; }

static void start_multiball(void) {
    multiball = 1; saucer_lit = 0;
    drop_down[0] = drop_down[1] = drop_down[2] = 0;
    say("MULTIBALL!");
    sound_play(S_MULTI);
    save_timer = 40 * 10;
    for (int i = 0; i < MAXBALL; i++)
        if (!ball[i].alive) { put_in_lane(&ball[i]); launch(&ball[i], 0.6f + i * 0.15f); ball[i].y -= i * 25; }
}

// ---------------------------------------------------------------- one frame
// Returns 0 when the last ball of the game is gone.
static int update(void) {
    frame_no++;
    if (message_timer) message_timer--;
    if (nudge_timer && !--nudge_timer) nudges = 0;
    if (shake) shake--;
    if (skill_timer) skill_timer--;
    for (int i = 0; i < nround; i++) if (bumper[i].flash) bumper[i].flash--;
    for (int i = 0; i < 4; i++) if (target_flash[i]) target_flash[i]--;
    for (int i = 0; i < 2; i++) if (sling_flash[i]) sling_flash[i]--;
    for (int i = 0; i < POPS; i++) if (pop[i].t > 0) { pop[i].t--; pop[i].y -= 0.8f; }
    if (save_timer) save_timer--;

    if (dead_timer) {                       // the last ball drained: a pause before the next
        for (int i = 0; i < NS; i++) flipper_step();
        if (--dead_timer) return 1;
        if (extra_balls) { extra_balls--; say("SHOOT AGAIN"); }
        else if (++ball_no > BALLS) return 0;
        mult = 1; tilt = 0; bonus = 0; multiball = 0;
        put_in_lane(&ball[0]);
        return 1;
    }
    Ball *lb = lane_ball();
    if (lb) {                               // the power bar swings up and down
        power += power_dir * 0.02f;
        if (power > 1) { power = 1; power_dir = -1; }
        if (power < 0) { power = 0; power_dir = 1; }
        if (demo && rnd(40) == 0) { launch(lb, 0.5f + rnd(50) / 100.0f); skill_lane = rnd(3); skill_timer = 160; }
    }
    for (int s = 0; s < NS; s++) {
        flipper_step();
        for (int i = 0; i < MAXBALL; i++)
            if (ball[i].alive && !ball[i].held && !ball[i].in_lane) ball_step(&ball[i]);
        balls_bump();
    }
    for (int i = 0; i < MAXBALL; i++) {
        Ball *b = &ball[i];
        if (!b->alive) continue;
        for (int k = TRAIL - 1; k > 0; k--) { b->tx[k] = b->tx[k - 1]; b->ty[k] = b->ty[k - 1]; }
        b->tx[0] = b->x; b->ty[0] = b->y;
        b->vx *= 0.999f; b->vy *= 0.999f;
        // The saucer: a slow enough ball drops in, waits, and is kicked back out.
        if (b->held) {
            if (--b->held == 0) {
                b->vx = (rnd(2) ? 1 : -1) * (3 + rnd(30) / 10.0f); b->vy = -9;
                b->y -= 14;
                sound_slide(200, 900, 120);
            }
            continue;
        }
        float dx = b->x - SAUCER_X, dy = b->y - SAUCER_Y;
        if (!b->in_lane && dx * dx + dy * dy < 11 * 11 && b->vx * b->vx + b->vy * b->vy < 12 * 12) {
            b->x = SAUCER_X; b->y = SAUCER_Y; b->vx = b->vy = 0; b->held = 50;
            sound_slide(900, 200, 200);
            if (saucer_lit && !multiball) start_multiball();
            else { award(SAUCER_X, SAUCER_Y - 30, 1000 * mult, 0x80ff80); say("SAUCER"); }
        }
        // Top lanes: light them; and the skill shot, if the ball's first lane is the blinking one.
        for (int l = 0; l < 3; l++) {
            float lx = b->x - lane_x[l], ly = b->y - lane_y[l];
            int in = lx * lx + ly * ly < 13 * 13;
            if (in && !lane_was_in[i][l]) {
                if (skill_timer && l == skill_lane) { award(lane_x[l], lane_y[l] + 30, 5000, 0xff60ff); say("SKILL SHOT!"); sound_play(S_SKILL); }
                skill_timer = 0;
                if (!lane_lit[l]) {
                    lane_lit[l] = 1;
                    award(lane_x[l], lane_y[l] + 30, 100, 0xffe040);
                    sound_play(S_LANE);
                    if (lane_lit[0] && lane_lit[1] && lane_lit[2]) {
                        if (mult < 5) mult++;
                        lane_lit[0] = lane_lit[1] = lane_lit[2] = 0;
                        char s[20], n[12];
                        scpy(s, "MULTIPLIER "); scat(s, num(n, mult)); scat(s, "X");
                        say(s);
                    }
                }
            }
            lane_was_in[i][l] = in;
        }
        if (b->y > 250) skill_timer = 0;
        // Rolled back to the bottom of the launch lane? Then it can be launched again.
        if (!b->in_lane && b->x > 340 && b->y > 770 && b->vy > -0.5f && b->vy < 0.8f) { put_in_lane(b); }
        if (b->y > 830) {                   // drained
            b->alive = 0;
            if (save_timer && !tilt) {      // ball save: it comes straight back
                put_in_lane(b);
                launch(b, 0.7f);
                say("BALL SAVED");
                continue;
            }
            if (balls_alive() == 0) {
                int got = bonus * mult;
                add_score(got);
                char s[30], n[12];
                scpy(s, "BONUS "); scat(s, num(n, got));
                say(s);
                sound_play(S_DRAIN);
                dead_timer = 90;
            } else if (balls_alive() == 1) multiball = 0;
        }
    }
    if (!extra_given && score >= 40000 && !demo) { extra_given = 1; extra_balls++; say("EXTRA BALL!"); sound_play(S_SKILL); }
    // The demo plays by itself: flip when a ball comes down near a flipper.
    if (demo)
        for (int i = 0; i < MAXBALL; i++) {
            Ball *b = &ball[i];
            if (!b->alive || b->held || b->in_lane || b->vy < -1 || b->y < 640 || b->y > 735) continue;
            int side = b->x < 190 ? 0 : 1;
            if (b->x > 160 && b->x < 220 && rnd(3)) continue;          // sometimes it waits a moment
            if (frame_no < flip[side].until + 14) continue;             // a tap: let it drop before the next
            flip[side].until = frame_no + 10;
        }
    return 1;
}

// ---------------------------------------------------------------- drawing
static void rail(float x0, float y0, float x1, float y1, float w, u32 dark, u32 light) {   // a metal rail
    gfx_thick_line((float)sx(x0), (float)sy(y0), (float)sx(x1), (float)sy(y1), su(w), dark);
    gfx_thick_line((float)sx(x0) - 1, (float)sy(y0) - 1, (float)sx(x1) - 1, (float)sy(y1) - 1, su(w * 0.45f), light);
}

// The parts that never change, drawn once into bg.
static void paint_table(void) {
    gfx_clear(0x06060e);
    for (int py = 0; py < H; py++) {        // the playfield, deep blue to purple, inside its outline
        float y = (py - TY) / K;
        if (y < 10 || y > 800) continue;
        float l = 20, r = 380;
        if (y < 190) { float hw = fsqrt(180 * 180 - (190 - y) * (190 - y)); l = 200 - hw; r = 200 + hw; }
        int t = (int)(y * 255 / 800);
        u32 c = (u32)(20 + t / 6) << 16 | (u32)(24 + t / 14) << 8 | (u32)(74 - t / 10);
        gfx_rect(sx(l), py, sx(r) - sx(l), 1, c);
    }
    for (int i = 0; i < 120; i++) {         // stars printed on the playfield
        float x = 30 + rnd(300), y = 30 + rnd(560);
        if (y < 190 && (x - 200) * (x - 200) + (y - 190) * (y - 190) > 170 * 170) continue;
        gfx_rect(sx(x), sy(y), i % 5 ? 1 : 2, i % 5 ? 1 : 2, 0x6a78c0);
    }
    // A painted ring round the saucer, and the name.
    gfx_circle(sx(SAUCER_X), sy(SAUCER_Y), su(30), 0x2a2a66);
    gfx_circle(sx(SAUCER_X), sy(SAUCER_Y), su(26), 0x1a1a48);
    int sc = (int)(4 * K);
    if (sc < 2) sc = 2;
    gfx_text(sx(200) - gfx_text_width("TRYONOS", sc) / 2, sy(500), sc, 0x34408a, "TRYONOS");
    for (int i = 0; i < nwall; i++) {
        Wall *w = &wall[i];
        if (w->kind == TARGET || w->kind == DROP) continue;
        if (w->kind == GATE) { rail(w->x0, w->y0, w->x1, w->y1, 3, 0x505060, 0x9090a0); continue; }
        if (w->kind == SLING) rail(w->x0, w->y0, w->x1, w->y1, 7, 0xb02040, 0xff6080);
        else rail(w->x0, w->y0, w->x1, w->y1, 7, 0x707a90, 0xd8e0f0);
    }
    gfx_rect(sx(346), sy(796), sx(374) - sx(346), su(8), 0x9a7040);        // the plunger
    memcpy(bg, pic, (u64)W * H * 4);
}

static u32 blink(u32 on, u32 off, int fast) { return (frame_no / (fast ? 5 : 12)) % 2 ? on : off; }

static void draw_flipper(Flipper *f) {
    float c = (float)m_cos(f->a), s = (float)m_sin(f->a), nx = -s, ny = c;
    float ex = f->px + c * f->len, ey = f->py + s * f->len;
    // A tapered bat: a four-sided shape between a round hinge end and a round tip.
    for (int pass = 0; pass < 2; pass++) {
        float g = pass ? 0.7f : 1;          // the rubber edge, then the white bat inside it
        u32 col = pass ? 0xf4f4f8 : 0xd02838;
        float r0 = 10 * g, r1 = 6 * g;
        float xs[4] = { (float)sx(f->px + nx * r0), (float)sx(ex + nx * r1), (float)sx(ex - nx * r1), (float)sx(f->px - nx * r0) };
        float ys[4] = { (float)sy(f->py + ny * r0), (float)sy(ey + ny * r1), (float)sy(ey - ny * r1), (float)sy(f->py - ny * r0) };
        gfx_poly(xs, ys, 4, col);
        gfx_circle(sx(f->px), sy(f->py), su(r0), col);
        gfx_circle(sx(ex), sy(ey), su(r1), col);
    }
    gfx_circle(sx(f->px), sy(f->py), su(3.5f), 0x7a7a8a);
}

static void draw_ball(Ball *b, int shift) {
    if (!b->alive) return;
    for (int k = TRAIL - 1; k > 0; k--) {   // a faint trail when it's moving fast
        float dx = b->tx[k] - b->x, dy = b->ty[k] - b->y;
        if (dx * dx + dy * dy < 400) continue;
        gfx_circle(sx(b->tx[k]) + shift, sy(b->ty[k]), su(RADIUS * (1 - k * 0.15f)), 0x30344a + (u32)k * 0x060606);
    }
    int x = sx(b->x) + shift, y = sy(b->y);
    gfx_circle(x + su(3), y + su(4), su(RADIUS), 0x0c0c1a);      // its shadow
    gfx_circle(x, y, su(RADIUS), 0x8890a4);
    gfx_circle(x - su(1.5f), y - su(1.5f), su(RADIUS * 0.78f), 0xc8d0dc);
    gfx_circle(x - su(3), y - su(3), su(RADIUS * 0.35f), 0xffffff);
}

static void draw(void) {
    memcpy(pic, bg, (u64)W * H * 4);
    int shift = shake ? (shake % 2 ? su(4) : -su(4)) : 0;
    char s[40], n[12];
    // Lights: top lanes (one blinks for the skill shot), targets, drop targets, multiplier, saucer.
    for (int i = 0; i < 3; i++) {
        u32 c = lane_lit[i] ? 0xffe040 : 0x404878;
        if (skill_timer && i == skill_lane) c = blink(0xff60ff, 0x404878, 1);
        gfx_circle(sx(lane_x[i]), sy(lane_y[i]), su(7), c);
    }
    for (int i = 0; i < 4; i++)
        rail(27, 290 + i * 38, 27, 314 + i * 38, 7, target_flash[i] ? 0xffffff : target_lit[i] ? 0xff9020 : 0x6a4020,
             target_flash[i] ? 0xffffff : target_lit[i] ? 0xffd080 : 0x8a6040);
    for (int i = 0; i < 3; i++) {
        if (drop_down[i]) gfx_rect(sx(319), sy(362 + i * 32), su(6), su(20), 0x202040);   // the slot it fell into
        else rail(322, 360 + i * 32, 322, 384 + i * 32, 8, 0x1890d0, 0x80e0ff);
    }
    for (int i = 2; i <= 5; i++) {
        int x = sx(110 + (i - 2) * 53), y = sy(568);
        gfx_circle(x, y, su(13), mult >= i ? 0x40d0ff : 0x283458);
        scpy(s, num(n, i)); scat(s, "X");
        gfx_text(x - gfx_text_width(s, 2) / 2, y - 7, 2, mult >= i ? 0x002040 : 0x5060a0, s);
    }
    gfx_circle(sx(SAUCER_X), sy(SAUCER_Y), su(16), saucer_lit ? blink(0xffe040, 0x806010, 1) : 0x3a3a70);
    gfx_circle(sx(SAUCER_X), sy(SAUCER_Y), su(11), 0x05050c);
    if (saucer_lit) {
        int t = su(10);
        for (int k = 0; k < 3; k++) {       // arrows pointing up at the lit saucer
            int ay = sy(SAUCER_Y + 34 + k * 16);
            gfx_triangle((float)sx(SAUCER_X), (float)ay, (float)(sx(SAUCER_X) - t), (float)(ay + t), (float)(sx(SAUCER_X) + t), (float)(ay + t),
                         (frame_no / 6 + 3 - k) % 3 == 0 ? 0xffe040 : 0x5a4a10);
        }
    }
    for (int i = 0; i < 2; i++)
        if (sling_flash[i]) rail(i ? 328 : 52, 515, i ? 282 : 98, 630, 8, 0xffffff, 0xffffff);
    // Bumpers: a ring and a cap; they light up when hit.
    for (int i = 0; i < nround; i++) {
        Round *r = &bumper[i];
        int x = sx(r->x), y = sy(r->y);
        if (i < nbumpers) {
            if (r->flash) gfx_circle(x, y, su(r->r + 8), 0xffe080);
            gfx_circle(x, y, su(r->r), r->flash ? 0xffffff : 0xd02848);
            gfx_circle(x, y, su(r->r * 0.72f), r->flash ? 0xfff0a0 : 0xf4f4f4);
            gfx_circle(x, y, su(r->r * 0.45f), r->flash ? 0xffc000 : 0x2850d0);
            gfx_circle(x - su(4), y - su(4), su(3), 0xffffff);
        } else gfx_circle(x, y, su(r->r), 0xc0c0d0);
    }
    draw_flipper(&flip[0]);
    draw_flipper(&flip[1]);
    for (int i = 0; i < MAXBALL; i++) draw_ball(&ball[i], shift);
    for (int i = 0; i < POPS; i++)
        if (pop[i].t > 0) gfx_text_center(sx(pop[i].x), sy(pop[i].y), 2, pop[i].t > 12 ? pop[i].c : 0x606070, pop[i].s);
    // The power bar beside the launch lane.
    if (lane_ball()) {
        int x = sx(388), y0 = sy(790), h = su(170), filled = (int)(h * power);
        gfx_rect(x, y0 - h, su(8), h, 0x202030);
        gfx_rect(x, y0 - filled, su(8), filled, power > 0.8f ? 0xff4040 : power > 0.4f ? 0xffd040 : 0x40e040);
    }

    // The score display on the right: orange on black, like a lamp display.
    int px = sx(415), pw = W - px - su(20), py = sy(30), ph = su(250);
    if (pw > su(420)) pw = su(420);
    gfx_rect(px, py, pw, ph, 0x2a1a08);
    gfx_rect(px + 4, py + 4, pw - 8, ph - 8, 0x000000);
    int big = H >= 700 ? 6 : 4, mid = H >= 700 ? 3 : 2;
    const char *sc_text = num(n, score);
    gfx_text(px + pw / 2 - gfx_text_width(sc_text, big) / 2, py + su(28), big, 0xff9a20, sc_text);
    if (demo) scpy(s, "PRESS SPACE");
    else { scpy(s, "BALL "); scat(s, num(n, ball_no > BALLS ? BALLS : ball_no)); scat(s, "    "); scat(s, num(n, mult)); scat(s, "X"); }
    gfx_text(px + pw / 2 - gfx_text_width(s, mid) / 2, py + su(110), mid, 0xc87010, s);
    const char *msg = tilt ? "TILT" : message_timer ? message : 0;
    if (!msg && demo) msg = "PINBALL";
    if (msg) gfx_text(px + pw / 2 - gfx_text_width(msg, mid) / 2, py + su(165), mid, (frame_no / 6) % 2 || !message_timer ? 0xffb040 : 0xff6000, msg);
    scpy(s, "HIGH SCORE "); scat(s, num(n, best));
    gfx_text(px + pw / 2 - gfx_text_width(s, 2) / 2, py + ph - su(34), 2, 0x8a5010, s);
    if (lane_ball() && !demo) gfx_text_shadow(px, py + ph + su(30), mid, 0x80ff80, "SPACE: LAUNCH");
    int hy = sy(620);
    gfx_text_shadow(px, hy, 2, 0x8080a0, "LEFT  Z  A     LEFT FLIPPER");
    gfx_text_shadow(px, hy + 22, 2, 0x8080a0, "RIGHT L        RIGHT FLIPPER");
    gfx_text_shadow(px, hy + 44, 2, 0x8080a0, "DOWN  SPACE    BOTH FLIPPERS");
    gfx_text_shadow(px, hy + 66, 2, 0x8080a0, "UP             NUDGE");
    gfx_text_shadow(px, hy + 88, 2, 0x8080a0, "P PAUSE  M SOUND  Q QUIT");
}

// ---------------------------------------------------------------- the game
static int ask_table(const char *big, u32 color, const char *small) {     // centred on the table
    int r = gfx_ask(sx(200), H / 2 - 10, 5, big, color, small);
    next_frame_ = 0;
    return r;
}

// A press holds a flipper up for a moment; held keys repeat, and each repeat keeps it up a
// little longer, so it drops soon after the key is let go.
static void press_flipper(int i) {
    Flipper *f = &flip[i];
    if (tilt) return;
    if (frame_no >= f->until) {             // a new press: up it goes
        f->until = frame_no + 16;
        sound_noise(60, 140, 25);
        int first = lane_lit[0];            // and the lit top lanes shift over
        if (i == 0) { lane_lit[0] = lane_lit[1]; lane_lit[1] = lane_lit[2]; lane_lit[2] = first; }
        else { int last = lane_lit[2]; lane_lit[2] = lane_lit[1]; lane_lit[1] = lane_lit[0]; lane_lit[0] = last; }
    } else if (f->until < frame_no + 6) f->until = frame_no + 6;
}

static void new_game(void) {
    score = 0; ball_no = 1; mult = 1; tilt = 0; bonus = 0; dead_timer = 0; save_timer = 0;
    multiball = 0; saucer_lit = 0; extra_given = 0; extra_balls = 0; skill_timer = 0;
    memset(lane_lit, 0, sizeof lane_lit); memset(target_lit, 0, sizeof target_lit); memset(drop_down, 0, sizeof drop_down);
    memset(ball, 0, sizeof ball); memset(pop, 0, sizeof pop);
    put_in_lane(&ball[0]);
}

// The title: the table plays itself until Space. Returns 0 to quit.
static int attract(void) {
    demo = 1;
    new_game();
    while (pollkey() >= 0);
    for (;;) {
        int k;
        while ((k = pollkey()) >= 0) {
            if (is_quit(k)) { demo = 0; return 0; }
            if (k == ' ' || k == '\r') { demo = 0; return 1; }
        }
        if (!update()) new_game();
        draw();
        gfx_show();
        wait_frame(25);
    }
}

static int play(void) {
    new_game();
    next_frame_ = 0;
    for (;;) {
        int k;
        while ((k = pollkey()) >= 0) {
            if (is_quit(k)) return 0;
            if (k == 'p' || k == 'P') { draw(); if (!ask_table("PAUSED", 0xffff60, "SPACE: GO ON    Q: QUIT")) return 0; }
            if (k == 's' || k == 'S') is_mute('m');
            is_mute(k);
            Ball *lb = lane_ball();
            if (k == K_LEFT || k == 'z' || k == 'Z' || k == 'a' || k == 'A') press_flipper(0);
            if (k == K_RIGHT || k == 'l' || k == 'L' || k == '/') press_flipper(1);
            if (k == K_DOWN || (k == ' ' && !lb)) { press_flipper(0); press_flipper(1); }
            if (k == ' ' && lb) {
                launch(lb, power);
                if (!multiball) { save_timer = 40 * 8; skill_lane = rnd(3); skill_timer = 160; }
            }
            if (k == K_UP && !lb && !tilt && !dead_timer) {
                for (int i = 0; i < MAXBALL; i++)
                    if (ball[i].alive && !ball[i].held && !ball[i].in_lane) { ball[i].vy -= 2.5f; ball[i].vx += rnd(2) ? 1.4f : -1.4f; }
                shake = 8;
                nudge_timer = 160;
                if (++nudges >= 4) { tilt = 1; sound_play(S_TILT); }
            }
        }
        if (keys_direct()) {
            int both = key_held(K_DOWN) || (key_held(' ') && !lane_ball());
            int left = both || key_held(K_LEFT) || key_held('a') || key_held('z');
            int right = both || key_held(K_RIGHT) || key_held('l') || key_held('/');
            flip[0].until = left ? frame_no + 2 : frame_no;
            flip[1].until = right ? frame_no + 2 : frame_no;
        }
        if (!update()) break;
        draw();
        gfx_show();
        wait_frame(25);
    }
    save_best("pinball", best);
    draw();
    sound_wait();
    return ask_table("GAME OVER", 0xff4040, "SPACE: PLAY AGAIN    Q: QUIT");
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!(pic = gfx_start(&W, &H))) { print("pinball: this screen has no pixel graphics\n"); return 1; }
    if (!(bg = alloc_big((u64)W * H * 4))) { gfx_end(); print("pinball: not enough memory\n"); return 1; }
    K = H / 820.0f;
    TX = W / 2.0f - 400 * K * 0.85f;
    if (TX < 10) TX = 10;
    TY = 5 * K;
    build_table();
    paint_table();
    best = load_best("pinball");
    if (attract())
        while (play()) if (!attract()) break;
    sound_stop();
    save_best("pinball", best);
    gfx_end();
    print("pinball: best score %d\n", best);
    return 0;
}

// defend: missiles rain down on your six cities. Move the crosshair and fire from your three
// bases: each shot flies to the crosshair and bursts into a fireball, and any missile that
// touches a fireball blows up too (so one good shot can set off a chain). Survive the wave and
// you get points for every city still standing and every shot you didn't need.
//
//   arrows        move the crosshair (a press keeps it gliding; press the other way to stop)
//   A  S  D       fire from the left, middle or right base
//   Space         fire from the nearest base that has shots left
//   m sound   p pause   q quit
//
// Drawn in pixels; all sizes are for a 600-pixel-high screen, times S.
#include "game.h"

ABOUT("", "shoot down the missiles before they hit your cities (arrows, A S D, Space, p, q)")

enum { CITIES = 6, BASES = 3, MAXM = 40, MAXS = 12, MAXB = 48, AMMO = 10 };

typedef struct { float x0, y0, x, y, vx, vy, ty; int alive, target, splits; } Missile;  // theirs
typedef struct { float x0, y0, x, y, vx, vy, tx, ty; int alive; } Shot;              // yours
typedef struct { float x, y, r, max; int growing, alive, deadly; } Boom;

static int W, H, GROUND;
static float S;
static u32 *pic, *sky;
static float city_x[CITIES], base_x[BASES];
static int city_up[CITIES], base_up[BASES], ammo[BASES];
static Missile mis[MAXM];
static Shot shot[MAXS];
static Boom boom[MAXB];
static float cx, cy;                        // the crosshair
static int hold_x, way_x, hold_y, way_y;
static int score, best, wave, to_launch, launch_timer, next_city, frame_no;

static const short S_FIRE[]  = { 900, 20, 700, 20, 500, 20, 0, 0 };
static const short S_BOOM[]  = { 120, 30, 90, 30, 70, 40, 0, 0 };
static const short S_CITY[]  = { 200, 60, 150, 60, 100, 80, 70, 160, 0, 0 };
static const short S_EMPTY[] = { 100, 60, 0, 0 };
static const short S_WAVE[]  = { 392, 90, 523, 90, 659, 90, 784, 200, 0, 0 };
static const short S_TICK[]  = { 1500, 15, 0, 0 };
static const short S_OVER[]  = { 392, 250, 311, 250, 262, 250, 196, 600, 0, 0 };

static float fabs_d(float v) { return v < 0 ? -v : v; }
static float frand(float lo, float hi) { return lo + (hi - lo) * rnd(10000) / 10000.0f; }
static float dist2(float ax, float ay, float bx, float by) { return (ax - bx) * (ax - bx) + (ay - by) * (ay - by); }

static void add_boom(float x, float y, float max, int deadly) {
    for (int i = 0; i < MAXB; i++)
        if (!boom[i].alive) { boom[i] = (Boom){ x, y, 1, max, 1, 1, deadly }; return; }
}

// Where things are, and the night sky with its stars, drawn once.
static void setup(void) {
    S = H / 600.0f;
    GROUND = H - (int)(55 * S);
    for (int i = 0; i < BASES; i++) base_x[i] = W * (i == 0 ? 0.07f : i == 1 ? 0.5f : 0.93f);
    static const float cxs[CITIES] = { 0.19f, 0.28f, 0.37f, 0.63f, 0.72f, 0.81f };
    for (int i = 0; i < CITIES; i++) city_x[i] = W * cxs[i];
    for (int y = 0; y < H; y++) {
        int t = y * 256 / H;                // from deep blue-black at the top to purple at the bottom
        u32 c = (u32)(10 + 50 * t / 256) << 16 | (u32)(8 + 20 * t / 256) << 8 | (u32)(30 + 50 * t / 256);
        for (int x = 0; x < W; x++) sky[(u64)y * W + x] = c;
    }
    for (int i = 0; i < 160; i++) {
        int x = rnd(W), y = rnd(GROUND - 40);
        u32 v = 120 + rnd(136);
        sky[(u64)y * W + x] = v << 16 | v << 8 | v;
    }
}

// A target for a new missile: a city or base still standing (cities more often).
static int pick_target(void) {
    for (int tries = 0; tries < 30; tries++) {
        int t = rnd(CITIES + BASES);
        if (t < CITIES ? city_up[t] : base_up[t - CITIES]) return t;
    }
    for (int t = 0; t < CITIES; t++) if (city_up[t]) return t;
    return CITIES + rnd(BASES);
}
static float target_x(int t) { return t < CITIES ? city_x[t] : base_x[t - CITIES]; }

static void launch(float x0, float y0, int target, int can_split) {
    for (int i = 0; i < MAXM; i++) {
        if (mis[i].alive) continue;
        float tx = target_x(target) + frand(-6, 6) * S, ty = (float)GROUND;
        float speed = (0.9f + wave * 0.22f) * S, len = (float)m_sqrt(dist2(x0, y0, tx, ty));
        mis[i] = (Missile){ x0, y0, x0, y0, (tx - x0) / len * speed, (ty - y0) / len * speed, ty, 1, target, 0 };
        // From wave 3 on, some missiles split in three partway down.
        mis[i].splits = can_split && wave >= 3 && rnd(4) == 0 ? 1 : 0;
        return;
    }
}

static void fire(int b) {
    if (!base_up[b] || !ammo[b]) { sound_play(S_EMPTY); return; }
    for (int i = 0; i < MAXS; i++) {
        if (shot[i].alive) continue;
        float x0 = base_x[b], y0 = GROUND - 16 * S, speed = 11 * S;
        float len = (float)m_sqrt(dist2(x0, y0, cx, cy)) + 0.01f;
        shot[i] = (Shot){ x0, y0, x0, y0, (cx - x0) / len * speed, (cy - y0) / len * speed, cx, cy, 1 };
        ammo[b]--;
        sound_play(S_FIRE);
        return;
    }
}
static void fire_nearest(void) {
    int pick = -1;
    for (int b = 0; b < BASES; b++)
        if (base_up[b] && ammo[b] && (pick < 0 || fabs_d(base_x[b] - cx) < fabs_d(base_x[pick] - cx))) pick = b;
    if (pick < 0) sound_play(S_EMPTY); else fire(pick);
}

// ---------------------------------------------------------------- one frame
static void step(void) {
    // The crosshair glides while its key was pressed recently.
    if (hold_x) { hold_x--; cx += way_x * 9 * S; }
    if (hold_y) { hold_y--; cy += way_y * 9 * S; }
    if (cx < 0) cx = 0;
    if (cx > W - 1) cx = (float)W - 1;
    if (cy < 30 * S) cy = 30 * S;
    if (cy > GROUND - 30 * S) cy = GROUND - 30 * S;

    // New missiles, a few at a time.
    int flying = 0;
    for (int i = 0; i < MAXM; i++) flying += mis[i].alive;
    if (to_launch && --launch_timer <= 0 && flying < 4 + wave) {
        launch(frand(0, (float)W), 0, pick_target(), 1);
        to_launch--;
        launch_timer = 30 + rnd(60) - wave * 3;
        if (launch_timer < 12) launch_timer = 12;
    }

    // Your shots fly to where the crosshair was and burst there.
    for (int i = 0; i < MAXS; i++) {
        Shot *s = &shot[i];
        if (!s->alive) continue;
        s->x += s->vx; s->y += s->vy;
        if (dist2(s->x, s->y, s->x0, s->y0) >= dist2(s->tx, s->ty, s->x0, s->y0)) {
            s->alive = 0;
            add_boom(s->tx, s->ty, 34 * S, 1);
            sound_play(S_BOOM);
        }
    }

    // Fireballs grow, then shrink away.
    for (int i = 0; i < MAXB; i++) {
        Boom *b = &boom[i];
        if (!b->alive) continue;
        if (b->growing) { b->r += 1.3f * S; if (b->r >= b->max) b->growing = 0; }
        else if ((b->r -= 0.9f * S) <= 0) b->alive = 0;
    }

    // Their missiles: blown up by any fireball, or they reach the ground.
    for (int i = 0; i < MAXM; i++) {
        Missile *m = &mis[i];
        if (!m->alive) continue;
        m->x += m->vx; m->y += m->vy;
        for (int j = 0; j < MAXB; j++)
            if (boom[j].alive && boom[j].deadly && dist2(m->x, m->y, boom[j].x, boom[j].y) < boom[j].r * boom[j].r) {
                m->alive = 0;
                score += 25 * (wave < 6 ? wave : 6);
                if (score > best) best = score;
                if (score >= next_city) {           // every 10,000 points a city is rebuilt
                    next_city += 10000;
                    for (int c = 0; c < CITIES; c++) if (!city_up[c]) { city_up[c] = 1; break; }
                }
                add_boom(m->x, m->y, 26 * S, 1);
                break;
            }
        if (!m->alive) continue;
        if (m->splits && m->y > H * 0.35f) {        // split into three
            m->alive = 0;
            for (int k = 0; k < 3; k++) launch(m->x, m->y, pick_target(), 0);
            continue;
        }
        if (m->y >= m->ty) {
            m->alive = 0;
            add_boom(m->x, (float)GROUND, 30 * S, 1);
            int t = m->target;
            if (t < CITIES && city_up[t]) { city_up[t] = 0; sound_play(S_CITY); }
            else if (t >= CITIES && base_up[t - CITIES]) { base_up[t - CITIES] = 0; ammo[t - CITIES] = 0; sound_play(S_CITY); }
            else sound_play(S_BOOM);
        }
    }
}

// ---------------------------------------------------------------- drawing
static void draw_city(float x, int up) {
    int bx = (int)(x - 24 * S), gy = GROUND;
    if (!up) {                              // rubble
        for (int k = 0; k < 6; k++) gfx_rect(bx + (int)(k * 8 * S), gy - (int)((3 + (k * 5) % 4) * S), (int)(7 * S), (int)((3 + (k * 5) % 4) * S), 0x4a3a3a);
        return;
    }
    static const int hts[6] = { 14, 24, 18, 30, 16, 22 };
    for (int k = 0; k < 6; k++) {
        int w = (int)(8 * S), h = (int)(hts[k] * S), x0 = bx + k * w;
        gfx_rect(x0, gy - h, w - 1, h, k % 2 ? 0x3a6aa8 : 0x2a5a98);
        for (int wy = gy - h + (int)(3 * S); wy < gy - 3 * S; wy += (int)(5 * S))     // lit windows
            for (int wx = x0 + (int)(2 * S); wx < x0 + w - 3 * S; wx += (int)(3 * S))
                if ((wx * 7 + wy * 3) % 5) gfx_rect(wx, wy, (int)(1.2f * S) + 1, (int)(1.5f * S) + 1, 0xffe080);
    }
}
static void draw_base(int b) {
    int x = (int)base_x[b], gy = GROUND, r = (int)(20 * S);
    for (int i = 0; i < r; i++) gfx_rect(x - r + i, gy - i * 3 / 4, 2 * (r - i), 1, base_up[b] ? 0x8a7a5a : 0x4a3a3a);  // a mound
    if (!base_up[b]) return;
    for (int a = 0; a < ammo[b]; a++) {     // shots left, as a little pyramid of dots
        int row = a < 4 ? 0 : a < 7 ? 1 : a < 9 ? 2 : 3, col = a < 4 ? a : a < 7 ? a - 4 : a < 9 ? a - 7 : 0;
        int n = 4 - row;
        gfx_rect(x - (int)((n - 1) * 3.5f * S) + (int)(col * 7 * S) - 1, gy + (int)(6 * S) + (int)(row * 6 * S), (int)(4 * S), (int)(3 * S), 0x60c0ff);
    }
}
static void draw(void) {
    memcpy(pic, sky, (u64)W * H * 4);
    gfx_rect(0, GROUND, W, H - GROUND, 0x5a4a32);
    gfx_rect(0, GROUND, W, (int)(3 * S), 0x7a6a4a);
    for (int i = 0; i < CITIES; i++) draw_city(city_x[i], city_up[i]);
    for (int b = 0; b < BASES; b++) draw_base(b);
    for (int i = 0; i < MAXM; i++)
        if (mis[i].alive) {
            gfx_line((int)mis[i].x0, (int)mis[i].y0, (int)mis[i].x, (int)mis[i].y, 0xc03030);
            gfx_rect((int)mis[i].x - 1, (int)mis[i].y - 1, 3, 3, frame_no % 4 < 2 ? 0xffffff : 0xff6060);
        }
    for (int i = 0; i < MAXS; i++)
        if (shot[i].alive) {
            gfx_line((int)shot[i].x0, (int)shot[i].y0, (int)shot[i].x, (int)shot[i].y, 0x4080ff);
            gfx_rect((int)shot[i].x - 1, (int)shot[i].y - 1, 3, 3, 0xffffff);
            int tx = (int)shot[i].tx, ty = (int)shot[i].ty, k = (int)(4 * S);       // an X where it will burst
            gfx_line(tx - k, ty - k, tx + k, ty + k, 0x80a0ff);
            gfx_line(tx - k, ty + k, tx + k, ty - k, 0x80a0ff);
        }
    for (int i = 0; i < MAXB; i++)
        if (boom[i].alive) {                // fireballs flicker through hot colors
            static const u32 hot[4] = { 0xffffff, 0xffe040, 0xff8020, 0xff4040 };
            gfx_circle((int)boom[i].x, (int)boom[i].y, (int)boom[i].r, hot[(frame_no / 2 + i) % 4]);
        }
    int k = (int)(9 * S), x = (int)cx, y = (int)cy;     // the crosshair
    gfx_rect(x - k, y, 2 * k + 1, 2, 0xffffff);
    gfx_rect(x, y - k, 2, 2 * k + 1, 0xffffff);

    char s[40], n[12];
    int sc = H >= 700 ? 3 : 2;
    gfx_text_shadow(20, 14, sc, 0xffffff, num(n, score));
    scpy(s, "WAVE "); scat(s, num(n, wave)); gfx_text_center(W / 2, 14, sc, 0xffe060, s);
    scpy(s, "BEST "); scat(s, num(n, best)); gfx_text_shadow(W - 20 - gfx_text_width(s, sc), 14, sc, 0xa0a0a0, s);
}

// ---------------------------------------------------------------- waves
static int cities_left(void) { int n = 0; for (int i = 0; i < CITIES; i++) n += city_up[i]; return n; }

static void start_wave(void) {
    for (int b = 0; b < BASES; b++) { base_up[b] = 1; ammo[b] = AMMO; }
    memset(mis, 0, sizeof mis); memset(shot, 0, sizeof shot); memset(boom, 0, sizeof boom);
    to_launch = 8 + wave * 2;
    launch_timer = 60;
}
// The wave is over: count up the bonus, a beep for each thing counted.
static void bonus(void) {
    int left = 0;
    for (int b = 0; b < BASES; b++) left += ammo[b];
    int mult = wave < 6 ? wave : 6;
    char s[40], n[12];
    for (int shown = 0; shown <= left + cities_left(); shown++) {
        draw();
        scpy(s, "WAVE "); scat(s, num(n, wave)); scat(s, " SURVIVED"); gfx_text_center(W / 2, H / 3, 4, 0xffe060, s);
        int a = shown < left ? shown : left, c = shown - a;
        scpy(s, "SHOTS LEFT "); scat(s, num(n, a)); scat(s, " X "); scat(s, num(n, 5 * mult)); gfx_text_center(W / 2, H / 3 + 60 * (int)S, 2, 0xffffff, s);
        scpy(s, "CITIES "); scat(s, num(n, c)); scat(s, " X "); scat(s, num(n, 100 * mult)); gfx_text_center(W / 2, H / 3 + 85 * (int)S, 2, 0xffffff, s);
        gfx_show();
        if (shown) { score += shown <= left ? 5 * mult : 100 * mult; sound_play(S_TICK); }
        sleep_ms(90);
        sound_tick();
    }
    if (score > best) best = score;
    sleep_ms(900);
    sound_stop();
}


static int play(void) {
    score = 0; wave = 1; next_city = 10000;
    for (int i = 0; i < CITIES; i++) city_up[i] = 1;
    cx = W / 2.0f; cy = H / 2.0f; hold_x = hold_y = 0;
    start_wave();
    sound_play(S_WAVE);
    int intro = 70;
    for (;;) {
        int k;
        while ((k = pollkey()) >= 0) {
            if (is_quit(k)) return 0;
            if (k == 'p' || k == 'P') { if (!ask("PAUSED", 0xffff60, "SPACE: GO ON    Q: QUIT")) return 0; continue; }
            if (k == 'm' || k == 'M') { sound_muted = !sound_muted; sound_stop(); }
            // A press keeps the crosshair gliding a moment (held keys repeat); the other way stops it.
            if (k == K_LEFT)  { if (way_x > 0 && hold_x) hold_x = 0; else { way_x = -1; hold_x = 7; } }
            if (k == K_RIGHT) { if (way_x < 0 && hold_x) hold_x = 0; else { way_x = 1; hold_x = 7; } }
            if (k == K_UP)    { if (way_y > 0 && hold_y) hold_y = 0; else { way_y = -1; hold_y = 7; } }
            if (k == K_DOWN)  { if (way_y < 0 && hold_y) hold_y = 0; else { way_y = 1; hold_y = 7; } }
            if (k == 'a' || k == 'A' || k == '1') fire(0);
            if (k == 's' || k == 'S' || k == '2') fire(1);
            if (k == 'd' || k == 'D' || k == '3') fire(2);
            if (k == ' ') fire_nearest();
        }
        if (keys_direct()) {
            way_x = game_axis(K_LEFT, K_RIGHT, 0, 0); hold_x = way_x ? 2 : 0;
            way_y = game_axis(K_UP, K_DOWN, 0, 0); hold_y = way_y ? 2 : 0;
        }
        frame_no++;
        step();

        int busy = to_launch;
        for (int i = 0; i < MAXM; i++) busy += mis[i].alive;
        for (int i = 0; i < MAXB; i++) busy += boom[i].alive;
        for (int i = 0; i < MAXS; i++) busy += shot[i].alive;
        if (!cities_left() && !busy) break;
        if (!busy) {                        // wave over
            bonus();
            wave++;
            start_wave();
            sound_play(S_WAVE);
            intro = 70;
            next_frame_ = 0;
            continue;
        }
        draw();
        if (intro) {
            intro--;
            char s[20], n[12];
            scpy(s, "WAVE "); scat(s, num(n, wave));
            gfx_text_center(W / 2, H / 3, 6, 0xffe060, s);
            if (wave == 1) gfx_text_center(W / 2, H / 3 + 70, 2, 0xffffff, "ARROWS AIM    A S D OR SPACE FIRE");
        }
        gfx_show();
        wait_frame(25);
    }
    save_best("defend", best);
    draw();
    sound_play(S_OVER);
    return ask("THE END", 0xff4040, "SPACE: PLAY AGAIN    Q: QUIT");
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!(pic = gfx_start(&W, &H))) { print("defend: this screen has no pixel graphics\n"); return 1; }
    if (!(sky = alloc_big((u64)W * H * 4))) { gfx_end(); print("defend: not enough memory\n"); return 1; }
    setup();
    best = load_best("defend");
    while (play());
    sound_stop();
    save_best("defend", best);
    gfx_end();
    print("defend: best score %d\n", best);
    return 0;
}

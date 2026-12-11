// tanks: two tanks on hilly ground take turns firing shells at each other. Set the barrel's
// angle and the shot's power, mind the wind, and fire. Shells blow craters in the ground, the
// dirt above caves in, and a tank whose ground is shot away falls (which hurts). Play against
// the computer or with a friend on the same keyboard.
//
//   left/right   turn the barrel        up/down   more or less power
//   Space        fire                   m sound   p pause   q quit
//
// The computer aims by trying every angle and power in its head (the same flight code the
// real shells use, wind included), then misses on purpose by a bit less each shot.
// Drawn in pixels; sizes are for a 600-pixel-high screen, times S.
#include "game.h"

ABOUT("", "artillery duel: angle, power, wind, fire (vs computer or 2 players; arrows, Space, q)")

enum { MAXW = 4096, TRAIL = 60 };

typedef struct { float x, y; int angle, power, health, cpu, wins, shots; u32 color; const char *name; } Tank;

static int W, H;
static float S, G;                          // scale, gravity (pixels per frame per frame)
static u32 *pic, *bg;                       // the picture, and the sky and ground behind everything
static float ground[MAXW];                  // the top of the ground in each column
static Tank tank[2];
static int turn, players, level, wind, frame_no;   // level: the computer's skill, 0 easy 1 normal 2 hard   // wind: -10 (blowing left) to 10 (right)

static const short S_FIRE[]  = { 160, 40, 110, 70, 0, 0 };
static const short S_WHISTLE[] = { 1900, 90, 1800, 90, 1700, 90, 1600, 90, 1500, 90, 1400, 90, 1300, 90,
                                   1200, 90, 1100, 90, 1000, 90, 900, 90, 800, 90, 700, 90, 600, 200, 0, 0 };
static const short S_BOOM[]  = { 100, 40, 80, 50, 60, 70, 45, 120, 0, 0 };
static const short S_HIT[]   = { 300, 50, 200, 50, 120, 60, 80, 150, 0, 0 };
static const short S_WIN[]   = { 523, 120, 659, 120, 784, 120, 1047, 300, 0, 0 };

static float fabs_f(float v) { return v < 0 ? -v : v; }
static float ground_at(float x) { int i = (int)x; if (i < 0) i = 0; if (i >= W) i = W - 1; return ground[i]; }

// ---------------------------------------------------------------- the ground
// Redraws the background picture: a dusk sky, then the ground, row by row.
static void paint_background(void) {
    for (int y = 0; y < H; y++) {
        int t = y * 256 / H;
        u32 c = (u32)(30 + 200 * t / 256) << 16 | (u32)(40 + 90 * t / 256) << 8 | (u32)(90 + 20 * t / 256);
        u32 *row = bg + (u64)y * W;
        for (int x = 0; x < W; x++) {
            float depth = y - ground[x];
            if (depth < 0) row[x] = c;
            else if (depth < 4 * S) row[x] = 0x58a03c;                          // grass
            else row[x] = ((int)(y / (10 * S)) % 2) ? 0x8a5a32 : 0x7c5030;       // layers of dirt
        }
    }
}
static void new_ground(void) {
    float p1 = rnd(628) / 100.0f, p2 = rnd(628) / 100.0f, p3 = rnd(628) / 100.0f;
    for (int x = 0; x < W; x++) {
        float t = (float)x / W * 6.2832f;
        float y = H * 0.62f - H * 0.13f * (float)m_sin(t * 1.0f + p1) - H * 0.06f * (float)m_sin(t * 2.3f + p2)
                            - H * 0.025f * (float)m_sin(t * 5.1f + p3);
        if (y < H * 0.3f) y = H * 0.3f;
        if (y > H * 0.9f) y = H * 0.9f;
        ground[x] = y;
    }
    // Each tank gets a flat spot.
    for (int i = 0; i < 2; i++) {
        float x = W * (i == 0 ? 0.08f + rnd(14) / 100.0f : 0.78f + rnd(14) / 100.0f);
        float y = ground_at(x);
        for (int dx = (int)(-18 * S); dx <= 18 * S; dx++) { int c = (int)x + dx; if (c >= 0 && c < W) ground[c] = y; }
        tank[i].x = x; tank[i].y = y;
    }
}
// A blast removes a circle of ground; the dirt above it caves in to fill the hole.
static void crater(float cx, float cy, float r) {
    for (int x = (int)(cx - r); x <= (int)(cx + r); x++) {
        if (x < 0 || x >= W) continue;
        float dx = x - cx, h = (float)m_sqrt(r * r - dx * dx);
        float top = cy - h, bottom = cy + h;
        float removed = (bottom < H ? bottom : H) - (ground[x] > top ? ground[x] : top);
        if (removed > 0) ground[x] += removed;
        if (ground[x] > H - 2) ground[x] = (float)H - 2;
    }
    paint_background();
}

// ---------------------------------------------------------------- drawing
static float rad(int degrees) { return degrees * 3.14159265f / 180; }
static void barrel_tip(const Tank *t, float *x, float *y) {
    *x = t->x + (float)m_cos(rad(t->angle)) * 18 * S;
    *y = t->y - 12 * S - (float)m_sin(rad(t->angle)) * 18 * S;
}
static void draw_tank(const Tank *t, int active) {
    if (t->health <= 0) {                   // a burnt-out wreck
        gfx_rect((int)(t->x - 13 * S), (int)(t->y - 6 * S), (int)(26 * S), (int)(6 * S), 0x303030);
        return;
    }
    int x = (int)t->x, y = (int)t->y;
    float bx, by;
    barrel_tip(t, &bx, &by);
    for (int k = -1; k <= 1; k++) gfx_line(x, y - (int)(12 * S) + k, (int)bx, (int)by + k, 0x404040);   // barrel
    gfx_circle(x, y - (int)(11 * S), (int)(6 * S), t->color);                                           // dome
    gfx_rect(x - (int)(13 * S), y - (int)(11 * S), (int)(26 * S), (int)(5 * S), t->color);            // body
    gfx_rect(x - (int)(15 * S), y - (int)(6 * S), (int)(30 * S), (int)(6 * S), 0x2a2a2a);             // tracks
    for (int k = -2; k <= 2; k++) gfx_circle(x + (int)(k * 5.5f * S), y - (int)(3 * S), (int)(2 * S), 0x6a6a6a);
    int w = (int)(30 * S), hy = y - (int)(26 * S);                                                     // health bar
    gfx_rect(x - w / 2, hy, w, (int)(3 * S) + 1, 0x802020);
    gfx_rect(x - w / 2, hy, w * t->health / 100, (int)(3 * S) + 1, 0x40e040);
    if (active && (frame_no / 10) % 2 == 0) {                                                          // whose turn
        int ay = hy - (int)(12 * S), k = (int)(6 * S);
        for (int i = 0; i < k; i++) gfx_rect(x - (k - i), ay + i, 2 * (k - i), 1, 0xffffff);
    }
}
static void draw_scene(void) {
    memcpy(pic, bg, (u64)W * H * 4);
    for (int i = 0; i < 2; i++) draw_tank(&tank[i], i == turn);

    char s[60], n[12];
    int sc = H >= 700 ? 3 : 2, line = 9 * sc;
    for (int i = 0; i < 2; i++) {
        Tank *t = &tank[i];
        int x = i == 0 ? 20 : W - 20 - gfx_text_width("ANGLE 180  POWER 100", sc);
        gfx_text_shadow(x, 14, sc, t->color, t->name);
        scpy(s, "ANGLE "); scat(s, num(n, t->angle)); scat(s, "  POWER "); scat(s, num(n, t->power));
        gfx_text_shadow(x, 14 + line, sc, i == turn ? 0xffffff : 0xa0a0a0, s);
        scpy(s, "WINS "); scat(s, num(n, t->wins));
        gfx_text_shadow(x, 14 + 2 * line, sc, 0xa0a0a0, s);
    }
    // The wind: an arrow as long as the wind is strong.
    gfx_text_center(W / 2, 14, sc, 0xffffff, "WIND");
    int wy = 14 + line + 4 * sc, len = wind * (int)(6 * S);
    if (wind) {
        gfx_rect(W / 2 - (len < 0 ? -len : 0), wy, len < 0 ? -len : len, (int)(2 * S) + 1, 0xffffff);
        int tip = W / 2 + len, d = wind > 0 ? 1 : -1, k = (int)(5 * S);
        gfx_line(tip, wy + 1, tip - d * k, wy + 1 - k, 0xffffff);
        gfx_line(tip, wy + 1, tip - d * k, wy + 1 + k, 0xffffff);
    } else gfx_text_center(W / 2, wy - 2, sc, 0xa0a0a0, "CALM");
    if (turn >= 0 && !tank[turn].cpu) gfx_text_center(W / 2, H - 12 * sc, sc, 0xe0e0e0, "LEFT RIGHT: ANGLE    UP DOWN: POWER    SPACE: FIRE");
}

// ---------------------------------------------------------------- a shell's flight
// Flies a shell from tank `from` and reports where it landed. With show, it is drawn as it
// flies; without, this is the computer thinking. Returns 0 if it left the screen sideways.
static int fly(int from, int angle, int power, float *hx, float *hy, int show) {
    Tank *t = &tank[from];
    float x, y;
    barrel_tip(t, &x, &y);
    float v = power * 0.11f * S, vx = (float)m_cos(rad(angle)) * v, vy = -(float)m_sin(rad(angle)) * v;
    static float tx[TRAIL], ty[TRAIL];
    for (int step = 0; step < 3000; step++) {
        vx += wind * 0.004f * S;
        vy += G;
        x += vx; y += vy;
        if (x < -40 * S || x > W + 40 * S) return 0;
        int hit = 0;
        if (x >= 0 && x < W && y >= ground[(int)x]) hit = 1;
        for (int i = 0; i < 2; i++)                 // a tank (its own, only once the shell is clear)
            if (tank[i].health > 0 && (i != from || step > 15) && fabs_f(x - tank[i].x) < 15 * S &&
                y > tank[i].y - 17 * S && y < tank[i].y + 2) hit = 1;
        if (show) {
            tx[step % TRAIL] = x; ty[step % TRAIL] = y;
            frame_no++;
            draw_scene();
            for (int k = 0; k < TRAIL && k <= step; k++)
                gfx_rect((int)tx[k], (int)ty[k], 2, 2, 0xd0d0d0);
            gfx_circle((int)x, (int)y, (int)(2.5f * S), 0xffffff);
            if (y < 0) {                            // above the screen: a marker shows where it is
                int k = (int)(5 * S);
                for (int i = 0; i < k; i++) gfx_rect((int)x - i, i + 2, 2 * i + 1, 1, 0xffff60);
            }
            gfx_show();
            wait_frame(20);
            int key;
            while ((key = pollkey()) >= 0)
                if (key == 'm' || key == 'M') { sound_muted = !sound_muted; sound_stop(); }
        }
        if (hit) { *hx = x; *hy = y; return 1; }
    }
    return 0;
}

// A blast at (x, y): a growing fireball, a crater, damage to tanks nearby, and tanks falling.
static void explode(float x, float y) {
    float R = 30 * S;
    sound_play(S_BOOM);
    for (int f = 0; f < 16; f++) {
        frame_no++;
        draw_scene();
        static const u32 hot[4] = { 0xffffff, 0xffe040, 0xff8020, 0xff3020 };
        gfx_circle((int)x, (int)y, (int)(R * (f < 10 ? f / 10.0f : 1)), hot[f % 4]);
        gfx_show();
        wait_frame(25);
    }
    int hurt = 0;
    for (int i = 0; i < 2; i++) {
        Tank *t = &tank[i];
        float dx = t->x - x, dy = t->y - 8 * S - y, d = (float)m_sqrt(dx * dx + dy * dy), reach = R + 12 * S;
        if (t->health > 0 && d < reach) { t->health -= (int)(70 * (1 - d / reach)) + 5; hurt = 1; }
    }
    crater(x, y, R);
    // Tanks fall onto whatever ground is left; a long fall hurts.
    for (int moving = 1; moving; ) {
        moving = 0;
        for (int i = 0; i < 2; i++) {
            Tank *t = &tank[i];
            float floor_y = ground_at(t->x);
            if (t->y < floor_y - 0.5f) {
                float step = 4 * S < floor_y - t->y ? 4 * S : floor_y - t->y;
                t->y += step;
                if (t->health > 0) t->health -= (int)(step / (6 * S) + 0.5f);
                moving = 1;
            } else t->y = floor_y;
        }
        frame_no++;
        draw_scene();
        gfx_show();
        wait_frame(20);
    }
    for (int i = 0; i < 2; i++) if (tank[i].health < 0) tank[i].health = 0;
    if (hurt) sound_play(S_HIT);
}

// ---------------------------------------------------------------- the computer's aim
// Tries every angle (facing the enemy) and power, keeps the one that lands closest, then adds
// a mistake. The mistake shrinks with every shot it takes this round, but on easy and normal
// it never goes away, and it's always at least half its full size (so no lucky perfect shots).
static void computer_aim(int me, int *angle, int *power) {
    Tank *t = &tank[me], *enemy = &tank[1 - me];
    int a0 = enemy->x > t->x ? 15 : 95, a1 = enemy->x > t->x ? 85 : 165;
    float best_d = 1e9f;
    *angle = enemy->x > t->x ? 45 : 135; *power = 60;
    for (int a = a0; a <= a1; a += 2)
        for (int p = 20; p <= 100; p += 2) {
            float hx, hy;
            if (!fly(me, a, p, &hx, &hy, 0)) continue;
            float d = fabs_f(hx - enemy->x) + fabs_f(hy - enemy->y) * 0.5f;
            if (d < best_d) { best_d = d; *angle = a; *power = p; }
        }
    static const int first[3] = { 24, 15, 9 }, better[3] = { 3, 2, 3 }, least[3] = { 7, 4, 1 };
    int miss = first[level] - better[level] * t->shots;
    if (miss < least[level]) miss = least[level];
    if (level < 2) *angle += (rnd(2) ? 1 : -1) * (miss / 2 + rnd(miss / 2 + 1));
    else *angle += rnd(2 * miss + 1) - miss;
    *power += rnd(miss + 1) - miss / 2;
    if (*power < 10) *power = 10;
    if (*power > 100) *power = 100;
    t->shots++;
}

// ---------------------------------------------------------------- turns and rounds

// One turn: the person aims and fires, or the computer does. Returns 0 to quit.
static int take_turn(void) {
    Tank *t = &tank[turn];
    if (t->cpu) {
        int want_a, want_p;
        computer_aim(turn, &want_a, &want_p);
        while (t->angle != want_a || t->power != want_p) {    // turn the barrel where people can see
            if (t->angle != want_a) t->angle += t->angle < want_a ? 1 : -1;
            if (t->power != want_p) t->power += t->power < want_p ? 1 : -1;
            int k;
            while ((k = pollkey()) >= 0) if (is_quit(k)) return 0;
            frame_no++;
            draw_scene();
            gfx_show();
            wait_frame(15);
        }
    } else {
        for (;;) {
            int k, fire = 0;
            while ((k = pollkey()) >= 0) {
                if (is_quit(k)) return 0;
                if (k == 'p' || k == 'P') { draw_scene(); if (!ask("PAUSED", 0xffff60, "SPACE: GO ON    Q: QUIT")) return 0; }
                if (k == 'm' || k == 'M') { sound_muted = !sound_muted; sound_stop(); }
                if ((k == K_LEFT || k == 'a' || k == 'A') && t->angle < 180) t->angle++;
                if ((k == K_RIGHT || k == 'd' || k == 'D') && t->angle > 0) t->angle--;
                if ((k == K_UP || k == 'w' || k == 'W') && t->power < 100) t->power++;
                if ((k == K_DOWN || k == 's' || k == 'S') && t->power > 5) t->power--;
                if (k == K_PGUP && t->power <= 90) t->power += 10;
                if (k == K_PGDN && t->power >= 15) t->power -= 10;
                if (k == ' ' || k == '\r') fire = 1;
            }
            frame_no++;
            draw_scene();
            gfx_show();
            wait_frame(25);
            if (fire) break;
        }
    }
    sound_play(S_FIRE);
    sound_wait();
    sound_play(S_WHISTLE);
    float hx, hy;
    if (fly(turn, t->angle, t->power, &hx, &hy, 1)) explode(hx, hy);
    else sound_stop();                      // flew off the side of the screen
    return 1;
}

// Plays one round on new ground. Returns 0 to quit, 1 to play another.
static int round_(void) {
    new_ground();
    paint_background();
    for (int i = 0; i < 2; i++) {
        tank[i].health = 100; tank[i].shots = 0;
        tank[i].angle = i == 0 ? 45 : 135; tank[i].power = 60;
    }
    wind = rnd(13) - 6;
    turn = rnd(2);
    for (;;) {
        if (!take_turn()) return 0;
        int alive0 = tank[0].health > 0, alive1 = tank[1].health > 0;
        if (!alive0 || !alive1) {
            char s[40];
            if (!alive0 && !alive1) scpy(s, "A DRAW!");
            else {
                Tank *w = &tank[alive0 ? 0 : 1];
                w->wins++;
                scpy(s, w->name); scat(s, w->cpu ? " WINS!" : players == 1 ? " WIN!" : " WINS!");
            }
            turn = -1;                       // nobody's turn: no marker
            draw_scene();
            sound_play(S_WIN);
            return ask(s, 0xffe060, "SPACE: NEXT ROUND    Q: QUIT");
        }
        turn = 1 - turn;
        wind += rnd(5) - 2;                  // the wind shifts a little every turn
        if (wind > 10) wind = 10;
        if (wind < -10) wind = -10;
    }
}

// The opening screen: one player or two.
static int choose_players(void) {
    new_ground();
    paint_background();
    tank[0].health = tank[1].health = 100;
    tank[0].angle = 45; tank[1].angle = 135;
    turn = -1;
    for (;;) {
        frame_no++;
        memcpy(pic, bg, (u64)W * H * 4);
        for (int i = 0; i < 2; i++) draw_tank(&tank[i], 0);
        gfx_text_center(W / 2, H / 5, 10, 0xffe060, "TANKS");
        gfx_text_center(W / 2, H / 5 + 110, 3, 0xffffff, "1: YOU AGAINST THE COMPUTER");
        gfx_text_center(W / 2, H / 5 + 150, 3, 0xffffff, "2: TWO PLAYERS");
        gfx_text_center(W / 2, H / 5 + 200, 2, 0xc0c0c0, "Q: QUIT");
        gfx_show();
        int k = pollkey();
        if (k == '2') return 2;
        if (k == '1') break;
        if (k >= 0 && is_quit(k)) return 0;
        wait_frame(50);
    }
    // One player: how good should the computer be?
    for (;;) {
        memcpy(pic, bg, (u64)W * H * 4);
        for (int i = 0; i < 2; i++) draw_tank(&tank[i], 0);
        gfx_text_center(W / 2, H / 5, 10, 0xffe060, "TANKS");
        gfx_text_center(W / 2, H / 5 + 110, 3, 0xffffff, "E: EASY");
        gfx_text_center(W / 2, H / 5 + 150, 3, 0xffffff, "N: NORMAL");
        gfx_text_center(W / 2, H / 5 + 190, 3, 0xffffff, "H: HARD");
        gfx_show();
        int k = getkey();
        if (k == 'e' || k == 'E') { level = 0; return 1; }
        if (k == 'n' || k == 'N' || k == '\r' || k == ' ') { level = 1; return 1; }
        if (k == 'h' || k == 'H') { level = 2; return 1; }
        if (is_quit(k)) return 0;
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!(pic = gfx_start(&W, &H))) { print("tanks: this screen has no pixel graphics\n"); return 1; }
    if (W > MAXW) { gfx_end(); print("tanks: the screen is too wide\n"); return 1; }
    if (!(bg = alloc_big((u64)W * H * 4))) { gfx_end(); print("tanks: not enough memory\n"); return 1; }
    S = H / 600.0f;
    G = 0.12f * S;
    players = choose_players();
    if (players) {
        tank[0] = (Tank){ 0, 0, 45, 60, 100, 0, 0, 0, 0x50c050, players == 1 ? "YOU" : "GREEN" };
        tank[1] = (Tank){ 0, 0, 135, 60, 100, players == 1, 0, 0, 0xe08030, players == 1 ? "COMPUTER" : "ORANGE" };
        while (round_());
    }
    sound_stop();
    gfx_end();
    if (players) print("tanks: %s %d, %s %d\n", tank[0].name, tank[0].wins, tank[1].name, tank[1].wins);
    return 0;
}

// rocks: fly a little ship through a field of drifting rocks and shoot them to pieces.
// Big rocks break into two middle ones, those into two small ones. Everything that leaves one
// side of the screen comes back on the other. Drawn with lines, in pixels.
//
//   left/right (A/D)  turn          up (W)  thrust        Space  fire
//   down (S)          jump to a random place (risky!)      p pause   m sound   q quit
//
// Direct input turns/thrusts while held; firmware-only input retains fixed steps per press.
#include "game.h"

ABOUT("", "shoot the drifting rocks to pieces, in pixel graphics (arrows, Space, p, q)")

enum { MAXR = 48, MAXB = 6, VERTS = 11 };

typedef struct { float x, y, vx, vy, angle, spin; int size; float shape[VERTS]; } Rock;
typedef struct { float x, y, vx, vy; int life; } Dot;     // bullets

static int W, H;
static float S;                             // scale: everything is sized for a 600-pixel-high screen
static Rock rock[MAXR];
static int nrocks;
static Dot bullet[MAXB];
static float sx, sy, svx, svy, sa;          // the ship: place, speed, which way it points
static int flame, safe, alive_, lives, score, best, wave, next_life;

static float fsin(float a) { return (float)m_sin(a); }
static float fcos(float a) { return (float)m_cos(a); }
static void wrap(float *x, float *y) {
    if (*x < 0) *x += W; else if (*x >= W) *x -= W;
    if (*y < 0) *y += H; else if (*y >= H) *y -= H;
}
static float radius(int size) { return (size == 3 ? 46 : size == 2 ? 25 : 13) * S; }

static void add_rock(float x, float y, int size) {
    if (nrocks == MAXR) return;
    Rock *r = &rock[nrocks++];
    float dir = gfx_frand(0, 6.2832f), speed = gfx_frand(0.6f, 1.6f) * S * (4 - size) * 0.7f;
    r->x = x; r->y = y; r->vx = fcos(dir) * speed; r->vy = fsin(dir) * speed;
    r->angle = 0; r->spin = gfx_frand(-0.03f, 0.03f); r->size = size;
    for (int i = 0; i < VERTS; i++) r->shape[i] = gfx_frand(0.72f, 1.12f);   // a lumpy outline
}
static void new_wave(void) {
    nrocks = 0;
    int n = 3 + wave;
    if (n > 11) n = 11;
    for (int i = 0; i < n; i++) {
        float x, y;
        do { x = gfx_frand(0, W); y = gfx_frand(0, H); }          // not too near the ship
        while ((x - sx) * (x - sx) + (y - sy) * (y - sy) < (H / 3.0f) * (H / 3.0f));
        add_rock(x, y, 3);
    }
}
static void burst(float x, float y, int n) { sparks_add(x, y, n, 3.5f * S, 0xffe080); }   // sparks fly out

static const short S_LIFE[] = { 880, 70, 1175, 70, 1760, 140, 0, 0 };
static const short S_WAVE[] = { 392, 90, 523, 90, 659, 160, 0, 0 };
static void reset_ship(void) { sx = W / 2.0f; sy = H / 2.0f; svx = svy = 0; sa = -1.5708f; safe = 90; alive_ = 1; }

// Shoot rock i: it breaks into two smaller ones, or vanishes if it was small.
static void break_rock(int i) {
    Rock r = rock[i];
    rock[i] = rock[--nrocks];
    score += r.size == 3 ? 20 : r.size == 2 ? 50 : 100;
    if (score > best) best = score;
    if (score >= next_life) { lives++; next_life += 10000; sound_play(S_LIFE); }
    else sound_noise(60, r.size == 3 ? 160 : r.size == 2 ? 260 : 400, 120 + r.size * 60);
    burst(r.x, r.y, 6 + r.size * 4);
    if (r.size > 1) { add_rock(r.x, r.y, r.size - 1); add_rock(r.x, r.y, r.size - 1); }
}

static void draw_ship(float x, float y, float a, u32 c) {
    float nx = x + fcos(a) * 16 * S, ny = y + fsin(a) * 16 * S;                 // the nose
    float lx = x + fcos(a + 2.5f) * 12 * S, ly = y + fsin(a + 2.5f) * 12 * S;   // the back corners
    float rx = x + fcos(a - 2.5f) * 12 * S, ry = y + fsin(a - 2.5f) * 12 * S;
    float bx = x - fcos(a) * 6 * S, by = y - fsin(a) * 6 * S;                   // the notch at the back
    gfx_line((int)nx, (int)ny, (int)lx, (int)ly, c);
    gfx_line((int)nx, (int)ny, (int)rx, (int)ry, c);
    gfx_line((int)lx, (int)ly, (int)bx, (int)by, c);
    gfx_line((int)rx, (int)ry, (int)bx, (int)by, c);
}
static void draw_rock(const Rock *r) {
    float R = radius(r->size);
    int px = 0, py = 0, fx = 0, fy = 0;
    for (int i = 0; i <= VERTS; i++) {
        float a = r->angle + i * 6.2832f / VERTS, d = R * r->shape[i % VERTS];
        int x = (int)(r->x + fcos(a) * d), y = (int)(r->y + fsin(a) * d);
        if (i) gfx_line(px, py, x, y, 0xb0b0b0); else { fx = x; fy = y; }
        px = x; py = y;
    }
    (void)fx; (void)fy;
}
static void draw_hud(void) {
    char t[40], n[12];
    int sc = H >= 700 ? 3 : 2;
    scpy(t, num(n, score));
    gfx_text(20 * S, 16 * S, sc, 0xffffff, t);
    scpy(t, "BEST "); scat(t, num(n, best));
    gfx_text(W / 2 - gfx_text_width(t, sc) / 2, 16 * S, sc, 0x808080, t);
    scpy(t, "WAVE "); scat(t, num(n, wave));
    gfx_text(W - 20 * S - gfx_text_width(t, sc), 16 * S, sc, 0x808080, t);
    for (int i = 0; i < lives; i++) draw_ship(28 * S + i * 26 * S, 70 * S, -1.5708f, 0xffffff);
}

static int play(void) {
    score = 0; lives = 3; wave = 1; next_life = 10000;
    memset(bullet, 0, sizeof bullet); sparks_clear();
    reset_ship();
    new_wave();
    int dead_time = 0;
    for (;;) {
        // ---- keys
        int k;
        while ((k = pollkey()) >= 0) {
            if (is_quit(k)) return 0;
            if (k == 'p' || k == 'P') { if (!ask("PAUSED", 0xffff00, "SPACE: GO ON    Q: QUIT")) return 0; }
            if (k == 'm' || k == 'M') { sound_muted = !sound_muted; sound_stop(); }
            if (!alive_) continue;
            if (!keys_direct() && (k == K_LEFT || k == 'a' || k == 'A')) sa -= 0.26f;
            if (!keys_direct() && (k == K_RIGHT || k == 'd' || k == 'D')) sa += 0.26f;
            if (!keys_direct() && (k == K_UP || k == 'w' || k == 'W')) { svx += fcos(sa) * 0.9f * S; svy += fsin(sa) * 0.9f * S; flame = 4; sound_noise(40, 90, 50); }
            if (k == K_DOWN || k == 's' || k == 'S') { sx = gfx_frand(0, W); sy = gfx_frand(0, H); svx = svy = 0; sound_slide(300, 2000, 120); }
            if (k == ' ')
                for (int i = 0; i < MAXB; i++)
                    if (bullet[i].life <= 0) {
                        bullet[i] = (Dot){ sx + fcos(sa) * 16 * S, sy + fsin(sa) * 16 * S,
                                           svx + fcos(sa) * 9 * S, svy + fsin(sa) * 9 * S, 45 };
                        sound_slide(1800, 500, 70);
                        break;
                    }
        }

        if (keys_direct() && alive_) {
            sa += game_axis(K_LEFT, K_RIGHT, 'a', 'd') * 0.10f;
            if (key_held(K_UP) || key_held('w')) {
                svx += fcos(sa) * 0.20f * S; svy += fsin(sa) * 0.20f * S;
                flame = 4; sound_noise(40, 90, 50);
            }
        }

        // ---- move everything
        float speed2 = svx * svx + svy * svy, top = 8 * S;
        if (speed2 > top * top) { float f = top / (float)m_sqrt(speed2); svx *= f; svy *= f; }
        svx *= 0.992f; svy *= 0.992f;                       // a little drag, so you drift to a stop
        sx += svx; sy += svy; wrap(&sx, &sy);
        for (int i = 0; i < nrocks; i++) {
            rock[i].x += rock[i].vx; rock[i].y += rock[i].vy; rock[i].angle += rock[i].spin;
            wrap(&rock[i].x, &rock[i].y);
        }
        for (int i = 0; i < MAXB; i++) if (bullet[i].life > 0) {
            bullet[i].x += bullet[i].vx; bullet[i].y += bullet[i].vy; bullet[i].life--;
            wrap(&bullet[i].x, &bullet[i].y);
        }
        sparks_step(0);

        // ---- hits: a bullet inside a rock's circle breaks it; so does a rock touching the ship
        for (int b = 0; b < MAXB; b++) {
            if (bullet[b].life <= 0) continue;
            for (int i = 0; i < nrocks; i++) {
                float dx = bullet[b].x - rock[i].x, dy = bullet[b].y - rock[i].y, R = radius(rock[i].size);
                if (dx * dx + dy * dy < R * R) { bullet[b].life = 0; break_rock(i); break; }
            }
        }
        if (alive_ && !safe)
            for (int i = 0; i < nrocks; i++) {
                float dx = sx - rock[i].x, dy = sy - rock[i].y, R = radius(rock[i].size) + 9 * S;
                if (dx * dx + dy * dy < R * R) {
                    break_rock(i);
                    burst(sx, sy, 30);
                    sound_noise(40, 220, 900);
                    alive_ = 0; lives--; dead_time = 90;
                    break;
                }
            }
        if (safe) safe--;
        if (!alive_ && --dead_time <= 0) {
            if (!lives) break;
            reset_ship();
        }
        if (!nrocks) { wave++; new_wave(); sound_play(S_WAVE); }

        // ---- draw a fresh picture
        gfx_clear(0);
        for (int i = 0; i < nrocks; i++) draw_rock(&rock[i]);
        for (int i = 0; i < MAXB; i++) if (bullet[i].life > 0) {
            int x = (int)bullet[i].x, y = (int)bullet[i].y;
            for (int a = -1; a <= 1; a++) for (int b = -1; b <= 1; b++) gfx_pixel(x + a, y + b, 0xffffff);
        }
        sparks_draw(2);
        if (alive_ && (safe / 6) % 2 == 0) {                // blinks while it can't be hit
            draw_ship(sx, sy, sa, 0xffffff);
            if (flame) {
                flame--;
                float bx = sx - fcos(sa) * 8 * S, by = sy - fsin(sa) * 8 * S;
                float tx = sx - fcos(sa) * (16 + rnd(8)) * S, ty = sy - fsin(sa) * (16 + rnd(8)) * S;
                gfx_line((int)(bx + fcos(sa + 1.57f) * 4 * S), (int)(by + fsin(sa + 1.57f) * 4 * S), (int)tx, (int)ty, 0xff8000);
                gfx_line((int)(bx - fcos(sa + 1.57f) * 4 * S), (int)(by - fsin(sa + 1.57f) * 4 * S), (int)tx, (int)ty, 0xff8000);
            }
        }
        draw_hud();
        gfx_show();
        wait_frame(33);
    }

    // Game over: show it over the drifting rocks.
    save_best("rocks", best);
    return ask("GAME OVER", 0xff4040, "SPACE: PLAY AGAIN    Q: QUIT");
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!gfx_start(&W, &H)) { print("rocks: this screen has no pixel graphics\n"); return 1; }
    S = H / 600.0f;
    best = load_best("rocks");
    while (play()) gfx_clear(0);
    sound_stop();
    save_best("rocks", best);
    gfx_end();
    print("rocks: best score %d\n", best);
    return 0;
}

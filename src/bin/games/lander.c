// lander: set a little lander down gently on a pad, on one strange planet after another.
//
//   up / W        more throttle (0 to 4; it stays where you leave it)
//   down / S      less throttle            X   engine off
//   left / A, right / D   tip the lander (a press tips it a little)
//   p pause    m sound on/off    q quit
//
// Land upright, slowly, with both feet on a pad. Narrow pads are worth more (2X, 3X, 5X);
// the fuel you have left is a bonus too. Each planet pulls harder and is rougher than the
// last. You have 3 landers.
#include "game.h"

ABOUT("", "land gently on a pad (up/down throttle, left/right tip, q quit)")

enum { SEGS = 64, PADS = 3, DEBRIS = 24, FUEL = 3000 };
#define PI 3.14159265f

typedef struct { int first, len, mult; } Pad;   // a pad covers ground segments first .. first+len
typedef struct { float x, y, vx, vy, a, va; int life; } Piece;

static float ground[SEGS + 1];              // the ground's height at each segment's left edge
static Pad pad[PADS];
static Piece piece[DEBRIS];
static float lx, ly, lvx, lvy, la;          // the lander: place, speed, tilt (0 = upright)
static int throttle, fuel, landers, score, best, planet, frame_no, state;   // state: 0 flying, 1 landed, 2 crashed
static float gravity;
static int W, H;
static float S;
static u32 *pic, *bg;
static u32 sky_top, sky_low, rock[3];

static const short S_LANDED[] = { 523, 100, 659, 100, 784, 100, 1047, 300, 0, 0 };
static const short S_LOWFUEL[] = { 880, 60, 0, 60, 880, 60, 0, 0 };

static int sc(float v) { return (int)(v * S); }
static float seg_w(void) { return (float)W / SEGS; }
static float ground_at(float x) {
    float f = x / seg_w();
    int i = (int)f;
    if (i < 0) return ground[0];
    if (i >= SEGS) return ground[SEGS];
    float t = f - i;
    return ground[i] + (ground[i + 1] - ground[i]) * t;
}
static int pad_under(float x) {             // which pad x is over, or -1
    int i = (int)(x / seg_w());
    for (int p = 0; p < PADS; p++) if (i >= pad[p].first && i < pad[p].first + pad[p].len) return p;
    return -1;
}

// ---------------------------------------------------------------- a planet
static u32 mix(u32 a, u32 b, int t) {       // t of 255 of the way from a to b
    int r = (int)((a >> 16) & 255) + ((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * t / 255;
    int g = (int)((a >> 8) & 255) + ((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * t / 255;
    int bl = (int)(a & 255) + ((int)(b & 255) - (int)(a & 255)) * t / 255;
    return (u32)r << 16 | (u32)g << 8 | (u32)bl;
}

static void make_planet(void) {
    static const u32 tops[4] = { 0x0a0820, 0x081a20, 0x200818, 0x101008 };
    static const u32 lows[4] = { 0x40205a, 0x1a5a5a, 0x6a2040, 0x5a4a20 };
    static const u32 rocks[4][3] = { { 0x7a4a9a, 0x5a3478, 0x3a2050 }, { 0x3a9a8a, 0x2a7068, 0x1a4844 },
                                     { 0xb05a4a, 0x8a3a34, 0x5a2424 }, { 0xa08a4a, 0x786434, 0x4a3e20 } };
    int k = (planet - 1) % 4;
    sky_top = tops[k]; sky_low = lows[k];
    for (int i = 0; i < 3; i++) rock[i] = rocks[k][i];
    gravity = (0.010f + planet * 0.002f) * S;
    if (gravity > 0.022f * S) gravity = 0.022f * S;
    // The ground: a random walk, rougher on later planets, kept on screen.
    float rough = (20 + planet * 6) * S, h = H * 0.75f;
    for (int i = 0; i <= SEGS; i++) {
        h += gfx_frand(-rough, rough);
        if (h < H * 0.45f) h = H * 0.45f + rough;
        if (h > H * 0.93f) h = H * 0.93f - rough;
        ground[i] = h;
    }
    // Three pads: wide 2X, middling 3X, narrow 5X, apart from each other, flattened.
    static const int lens[PADS] = { 5, 3, 2 }, mults[PADS] = { 2, 3, 5 };
    for (int p = 0; p < PADS; p++) {
        int first, ok;
        do {
            first = 2 + rnd(SEGS - 4 - lens[p]);
            ok = 1;
            for (int q = 0; q < p; q++)
                if (first < pad[q].first + pad[q].len + 3 && first + lens[p] + 3 > pad[q].first) ok = 0;
        } while (!ok);
        pad[p] = (Pad){ first, lens[p], mults[p] };
        float level = ground[first];
        for (int i = first; i <= first + lens[p]; i++) ground[i] = level;
    }
}

static void paint_planet(void) {
    float horizon = H * 0.45f;
    for (int y = 0; y < H; y++) gfx_rect(0, y, W, 1, mix(sky_top, sky_low, y * 255 / H));
    for (int i = 0; i < 160; i++) {                     // stars, fewer near the horizon
        int x = rnd(W), y = rnd((int)horizon);
        gfx_rect(x, y, 1 + (i % 7 == 0), 1 + (i % 7 == 0), mix(0xffffff, sky_low, y * 255 / (int)horizon));
    }
    // A big ringed world in the sky, and a small moon.
    int px = W / 5 + rnd(W / 2), py = sc(140);
    gfx_oval(px, py, sc(150), sc(28), mix(rock[0], 0xffffff, 60));
    gfx_circle(px, py, sc(80), mix(rock[0], sky_low, 120));
    for (int b = 0; b < 5; b++) gfx_rect(px - sc(80), py - sc(50) + b * sc(22), sc(160), sc(6), mix(rock[1], sky_low, 140));
    for (int y = -sc(80); y <= sc(80); y++) {          // cut the bands back to the circle
        int hw = (int)m_sqrt((double)(sc(80) * sc(80) - y * y));
        gfx_rect(px - sc(160), py + y, sc(160) - hw, 1, 0);
        gfx_rect(px + hw + 1, py + y, sc(160) - hw, 1, 0);
    }
    for (int y = 0; y < H; y++) {                       // the cut-off parts were sky: paint them back
        u32 c = mix(sky_top, sky_low, y * 255 / H);
        for (int x = px - sc(160); x < px + sc(161); x++) if (x >= 0 && x < W && pic[(u64)y * W + x] == 0) pic[(u64)y * W + x] = c;
    }
    gfx_oval(px, py + sc(6), sc(150), sc(10), mix(rock[0], 0xffffff, 90));   // the front of the ring
    gfx_circle(W - sc(140), sc(230), sc(22), 0xd8d8e8);
    gfx_circle(W - sc(146), sc(224), sc(20), mix(sky_top, sky_low, 60));
    // Far hills, then the ground in layers: lighter on top, darker deeper.
    for (int x = 0; x < W; x++) {
        float far = horizon + sc(60) + (float)m_sin(x * 0.006f + planet) * sc(30) + (float)m_sin(x * 0.017f) * sc(14);
        gfx_rect(x, (int)far, 1, H - (int)far, mix(rock[2], sky_low, 150));
    }
    for (int x = 0; x < W; x++) {
        int g = (int)ground_at((float)x);
        gfx_rect(x, g, 1, sc(6), mix(rock[0], 0xffffff, 70));
        gfx_rect(x, g + sc(6), 1, sc(30), rock[0]);
        gfx_rect(x, g + sc(36), 1, sc(50), rock[1]);
        gfx_rect(x, g + sc(86), 1, H - g, rock[2]);
    }
    for (int i = 0; i < 70; i++) {                      // pebbles
        int x = rnd(W), g = (int)ground_at((float)x) + sc(10) + rnd(sc(120));
        gfx_oval(x, g, sc(3) + rnd(sc(4)), sc(2) + rnd(sc(2)), rock[2]);
    }
    // Pads: a metal deck on legs, with its worth painted below.
    for (int p = 0; p < PADS; p++) {
        int x0 = (int)(pad[p].first * seg_w()), x1 = (int)((pad[p].first + pad[p].len) * seg_w());
        int y = (int)ground[pad[p].first];
        gfx_rect(x0, y - sc(5), x1 - x0, sc(5), 0xc8ccd8);
        gfx_rect(x0, y - sc(5), x1 - x0, sc(2), 0xf0f4ff);
        gfx_rect(x0 + sc(3), y, sc(4), sc(12), 0x808898);
        gfx_rect(x1 - sc(7), y, sc(4), sc(12), 0x808898);
        char s[4] = { (char)('0' + pad[p].mult), 'X', 0 };
        gfx_text_center((x0 + x1) / 2, y + sc(16), 2, pad[p].mult == 5 ? 0xff6060 : pad[p].mult == 3 ? 0xffd040 : 0x60ff80, s);
    }
    memcpy(bg, pic, (u64)W * H * 4);
}

// ---------------------------------------------------------------- the lander
// Points on the lander, turned by its tilt: (dx, dy) from its middle, in unscaled units.
static void point(float dx, float dy, float *x, float *y) {
    float c = (float)m_cos(la), s = (float)m_sin(la);
    *x = lx + (dx * c - dy * s) * S;
    *y = ly + (dx * s + dy * c) * S;
}
static void draw_lander(void) {
    float x0, y0, x1, y1, x2, y2, x3, y3;
    // Legs, splayed, with round feet.
    point(-8, 6, &x0, &y0); point(-15, 17, &x1, &y1);
    gfx_thick_line(x0, y0, x1, y1, sc(3), 0xb0b4c0);
    point(8, 6, &x0, &y0); point(15, 17, &x1, &y1);
    gfx_thick_line(x0, y0, x1, y1, sc(3), 0xb0b4c0);
    point(-15, 17, &x0, &y0); gfx_rect((int)x0 - sc(4), (int)y0 - sc(1), sc(8), sc(3), 0xe0e4f0);
    point(15, 17, &x0, &y0); gfx_rect((int)x0 - sc(4), (int)y0 - sc(1), sc(8), sc(3), 0xe0e4f0);
    // The flame, flickering, longer with more throttle.
    if (throttle && fuel > 0 && state == 0) {
        float len = 8 + throttle * 7 + rnd(6);
        point(-5, 9, &x0, &y0); point(5, 9, &x1, &y1); point(0, 9 + len, &x2, &y2);
        gfx_triangle(x0, y0, x1, y1, x2, y2, 0xff8020);
        point(-2.5f, 9, &x0, &y0); point(2.5f, 9, &x1, &y1); point(0, 9 + len * 0.6f, &x2, &y2);
        gfx_triangle(x0, y0, x1, y1, x2, y2, 0xffe080);
    }
    // The body: a gold box below, a round white cabin above, a dark window.
    point(-11, -1, &x0, &y0); point(11, -1, &x1, &y1); point(9, 9, &x2, &y2); point(-9, 9, &x3, &y3);
    float bx[4] = { x0, x1, x2, x3 }, by[4] = { y0, y1, y2, y3 };
    gfx_poly(bx, by, 4, 0xd0a030);
    point(0, -8, &x0, &y0);
    gfx_circle((int)x0, (int)y0, sc(10), 0xe8ecf4);
    point(2, -9, &x0, &y0);
    gfx_circle((int)x0, (int)y0, sc(5), 0x203060);
    point(3, -11, &x0, &y0);
    gfx_circle((int)x0, (int)y0, sc(2), 0x80a0ff);
    point(0, -18, &x0, &y0); point(0, -24, &x1, &y1);     // the aerial
    gfx_line((int)x0, (int)y0, (int)x1, (int)y1, 0xc0c4d0);
    gfx_rect((int)x1 - 1, (int)y1 - 1, 3, 3, (frame_no / 10) % 2 ? 0xff4040 : 0x601010);
}

// ---------------------------------------------------------------- each frame
static void crash(void) {
    state = 2;
    for (int i = 0; i < DEBRIS; i++)
        piece[i] = (Piece){ lx, ly, gfx_frand(-3, 3) * S, gfx_frand(-4, -0.5f) * S, gfx_frand(0, 6.3f), gfx_frand(-0.3f, 0.3f), 90 + rnd(60) };
    sparks_add(lx, ly, 60, 5 * S, 0xffa040);
    sound_noise(40, 300, 1200);
}

// Is it down safely? Upright, slow, and both feet on the same pad.
static int safe_landing(float *why_vx, float *why_vy) {
    *why_vx = lvx / S; *why_vy = lvy / S;
    float fx0, fy0, fx1, fy1;
    point(-15, 17, &fx0, &fy0); point(15, 17, &fx1, &fy1);
    int p0 = pad_under(fx0), p1 = pad_under(fx1);
    return p0 >= 0 && p0 == p1 && la > -0.2f && la < 0.2f && lvy < 1.3f * S && lvx > -0.8f * S && lvx < 0.8f * S;
}

static int touched;                         // which pad it landed on
static void step(void) {
    frame_no++;
    sparks_step(0.08f * S);
    for (int i = 0; i < DEBRIS; i++) {
        Piece *p = &piece[i];
        if (p->life <= 0) continue;
        p->life--; p->x += p->vx; p->y += p->vy; p->vy += gravity * 1.5f; p->a += p->va;
        if (p->y > ground_at(p->x)) { p->y = ground_at(p->x); p->vy *= -0.3f; p->vx *= 0.6f; p->va *= 0.5f; }
    }
    if (state) return;
    float push = throttle && fuel > 0 ? throttle * 0.0055f * S : 0;
    if (push) {
        fuel -= throttle;
        if (fuel < 0) fuel = 0;
        if (frame_no % 6 == 0) sound_noise(40, 60 + throttle * 25, 90);
        if (fuel > 0 && fuel < 300 && frame_no % 80 == 0) sound_play(S_LOWFUEL);
    }
    lvx += (float)m_sin(la) * push;
    lvy += gravity - (float)m_cos(la) * push;
    lx += lvx; ly += lvy;
    if (lx < sc(20)) { lx = (float)sc(20); lvx = 0; }
    if (lx > W - sc(20)) { lx = (float)(W - sc(20)); lvx = 0; }
    if (ly < sc(30)) { ly = (float)sc(30); if (lvy < 0) lvy = 0; }
    // Touching down: the feet and the body against the ground.
    float pts[5][2] = { { -15, 18 }, { 15, 18 }, { 0, 10 }, { -11, 0 }, { 11, 0 } };
    for (int i = 0; i < 5; i++) {
        float x, y;
        point(pts[i][0], pts[i][1], &x, &y);
        if (y < ground_at(x)) continue;
        float vx, vy;
        if (i < 2 && safe_landing(&vx, &vy)) {
            float fx, fy;
            point(-15, 17, &fx, &fy);
            touched = pad_under(fx);
            state = 1;
            ly -= y - ground_at(x);
            lvx = lvy = 0; la = 0;
            sound_play(S_LANDED);
        } else crash();
        return;
    }
}

static void draw_hud(void) {
    char s[48], n[12];
    int ts = H >= 700 ? 3 : 2, x = sc(24), y = sc(20), line = 12 * ts;
    // Speeds: green when slow enough to land, red when too fast.
    float vy = lvy / S, vx = lvx / S, alt = (ground_at(lx) - ly) / S - 18;
    if (alt < 0) alt = 0;
    scpy(s, "ALTITUDE "); scat(s, num(n, (int)alt));
    gfx_text_shadow(x, y, ts, 0xffffff, s);
    scpy(s, "DOWN SPEED "); scat(s, num(n, (int)(vy * 10)));
    gfx_text_shadow(x, y + line, ts, vy < 1.3f ? 0x60ff80 : 0xff5050, s);
    scpy(s, "SIDE SPEED "); scat(s, num(n, (int)((vx < 0 ? -vx : vx) * 10)));
    gfx_text_shadow(x, y + 2 * line, ts, vx > -0.8f && vx < 0.8f ? 0x60ff80 : 0xff5050, s);
    gfx_text_shadow(x, y + 3 * line, ts, la > -0.2f && la < 0.2f ? 0x60ff80 : 0xff5050, la > -0.2f && la < 0.2f ? "UPRIGHT" : "TIPPED");
    // Fuel and throttle on the right.
    int rx = W - sc(260);
    gfx_text_shadow(rx, y, ts, 0xffffff, "FUEL");
    gfx_rect(rx, y + line, sc(220), sc(14), 0x202030);
    gfx_rect(rx, y + line, sc(220) * fuel / FUEL, sc(14), fuel < 300 ? ((frame_no / 10) % 2 ? 0xff4040 : 0x802020) : 0xffc040);
    gfx_text_shadow(rx, y + 2 * line + sc(4), ts, 0xffffff, "THROTTLE");
    for (int i = 0; i < 4; i++) gfx_rect(rx + i * sc(40), y + 3 * line + sc(4), sc(32), sc(12), i < throttle ? 0xff8020 : 0x302018);
    scpy(s, "SCORE "); scat(s, num(n, score)); scat(s, "   PLANET "); scat(s, num(n, planet));
    gfx_text_center(W / 2, y, ts, 0xffe040, s);
    scpy(s, "LANDERS "); scat(s, num(n, landers)); scat(s, "   BEST "); scat(s, num(n, best));
    gfx_text_center(W / 2, y + line, 2, 0xc0c0d0, s);
}

static void draw(void) {
    memcpy(pic, bg, (u64)W * H * 4);
    for (int p = 0; p < PADS; p++) {                    // pad lights, blinking
        int x0 = (int)(pad[p].first * seg_w()), x1 = (int)((pad[p].first + pad[p].len) * seg_w());
        int y = (int)ground[pad[p].first] - sc(7);
        u32 c = (frame_no / 15 + p) % 2 ? 0xff4040 : 0x501010;
        gfx_rect(x0, y - sc(3), sc(4), sc(4), c); gfx_rect(x1 - sc(4), y - sc(3), sc(4), sc(4), c);
    }
    if (state != 2) draw_lander();
    for (int i = 0; i < DEBRIS; i++) {
        Piece *p = &piece[i];
        if (p->life <= 0) continue;
        float c = (float)m_cos(p->a) * sc(6), s = (float)m_sin(p->a) * sc(6);
        gfx_thick_line(p->x - c, p->y - s, p->x + c, p->y + s, sc(3), i % 3 ? 0xd0a030 : 0xe0e4f0);
    }
    sparks_draw(sc(4));
    draw_hud();
}

// ---------------------------------------------------------------- the game
static void new_lander(void) {
    lx = W * gfx_frand(0.15f, 0.85f); ly = (float)sc(60);
    lvx = gfx_frand(-1.5f, 1.5f) * S; lvy = 0; la = 0;
    throttle = 0; state = 0;
#ifdef LANDER_TEST                          // start just over the first pad, for trying a landing
    lx = (pad[0].first + pad[0].len / 2.0f) * seg_w(); lvx = 0; ly = ground[pad[0].first] - sc(120);
#endif
    for (int i = 0; i < DEBRIS; i++) piece[i].life = 0;
    sparks_clear();
}

static int play(void) {
    score = 0; landers = 3; planet = 1; fuel = FUEL;
    make_planet(); paint_planet(); new_lander();
    for (;;) {
        int k;
        while ((k = pollkey()) >= 0) {
            if (is_quit(k)) return 0;
            if (k == 'p' || k == 'P') { draw(); if (!ask("PAUSED", 0xffff60, "SPACE: GO ON    Q: QUIT")) return 0; }
            is_mute(k);
            if (state) continue;
            if ((k == K_UP || k == 'w' || k == 'W') && throttle < 4) throttle++;
            if ((k == K_DOWN || k == 's' || k == 'S') && throttle > 0) throttle--;
            if (k == 'x' || k == 'X') throttle = 0;
            if (!keys_direct() && (k == K_LEFT || k == 'a' || k == 'A')) la -= 0.13f;
            if (!keys_direct() && (k == K_RIGHT || k == 'd' || k == 'D')) la += 0.13f;
            if (la < -1.4f) la = -1.4f;
            if (la > 1.4f) la = 1.4f;
        }
        if (keys_direct() && !state) {
            la += game_axis(K_LEFT, K_RIGHT, 'a', 'd') * 0.05f;
            if (la < -1.4f) la = -1.4f;
            if (la > 1.4f) la = 1.4f;
        }
        step();
        draw();
        gfx_show();
        wait_frame(25);
        if (state == 1) {                   // landed: points, some fuel back, the next planet
            int got = 50 * pad[touched].mult * planet, bonus = fuel / 10;
            score += got + bonus;
            if (score > best) best = score;
            fuel += 900;
            if (fuel > FUEL) fuel = FUEL;
            char s[60], n[12];
            scpy(s, num(n, got)); scat(s, " POINTS   FUEL BONUS "); scat(s, num(n, bonus));
            gfx_text_center(W / 2, H / 2 + sc(110), 3, 0xffffff, s);
            if (!ask("LANDED!", 0x60ff80, "SPACE: NEXT PLANET    Q: QUIT")) return 0;
            planet++;
            make_planet(); paint_planet(); new_lander();
        } else if (state == 2) {
            for (int i = 0; i < 70; i++) { step(); draw(); gfx_show(); wait_frame(25); }
            landers--;
            if (fuel < 400) fuel = 400;
            if (landers == 0) {
                save_best("lander", best);
                char s[40], n[12];
                scpy(s, "SCORE "); scat(s, num(n, score)); scat(s, "    SPACE: AGAIN    Q: QUIT");
                return ask("GAME OVER", 0xff5050, s);
            }
            if (!ask("CRASHED!", 0xff5050, "SPACE: NEXT LANDER    Q: QUIT")) return 0;
            new_lander();
        }
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!(pic = gfx_start(&W, &H))) { print("lander: this screen has no pixel graphics\n"); return 1; }
    if (!(bg = alloc_big((u64)W * H * 4))) { gfx_end(); print("lander: not enough memory\n"); return 1; }
    S = H / 800.0f;
    best = load_best("lander");
    planet = 1; landers = 3; fuel = FUEL;
    make_planet(); paint_planet();
    lx = W / 2.0f; ly = H / 3.0f; la = 0; state = 0;
    draw();
    gfx_text_center(W / 2, H / 3 - sc(150), 10 * H / 800, 0xffe040, "LANDER");
    gfx_text_center(W / 2, H / 3 + sc(70), 2, 0xffffff, "UP DOWN: THROTTLE    LEFT RIGHT: TIP    LAND SLOWLY AND UPRIGHT ON A PAD");
    if (ask("", 0, "SPACE: START    Q: QUIT"))
        while (play());
    sound_stop();
    save_best("lander", best);
    gfx_end();
    print("lander: best score %d\n", best);
    return 0;
}

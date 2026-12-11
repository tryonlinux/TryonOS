// marbles: a chain of glowing marbles rolls along a spiral groove toward the hole in the
// middle. Shoot marbles into the chain: three or more of a colour together vanish. When the
// marbles on both sides of a gap are the same colour, the front part rolls back to meet the
// rest, and if that makes three again, they vanish too: a chain reaction, worth more each time.
// Clear every marble before any reaches the hole.
//
//   left / right (A / D)   turn the launcher         Space / up (W)   shoot
//   down (S) / X           swap with the next marble  p pause    m sound on/off    q quit
//
// An original game in the "marble chain shooter" style; every level is a new spiral.
#include "game.h"

ABOUT("", "shoot marbles into the rolling chain, three of a colour vanish (left/right aim, space shoot)")

#define PI 3.14159265f
enum { NP = 3000, MAXM = 400, LIVES = 3 };

typedef struct { float s; int c; } Marble;     // how far along the groove; its colour (0..)

static int W, H;
static float S, D;                            // scale (screen height / 800); a marble's width
static u32 *pic, *bg;
static float px[NP], py[NP], plen[NP], L;     // the groove: points, distance to each, length
static Marble m[MAXM];                        // the chain, from the tail (0) to the head
static int n, colours, total, spawned, combo, score, best, level, lives, rush;
static float aim, speed;
static int cur, next_c;                       // the launcher's marble and the one after
static struct { float x, y, vx, vy; int c, on; } shot;
static int danger_t;

static const u32 col[6] = { 0xff4a4a, 0xffd23c, 0x46d26a, 0x3c9cff, 0xc85aff, 0xff8c2a };
static const short S_WIN[] = { 523, 90, 659, 90, 784, 90, 1047, 120, 784, 90, 1047, 320, 0, 0 };
static const short S_LOSE[] = { 392, 200, 330, 200, 262, 200, 196, 500, 0, 0 };

static int sc(float v) { return (int)(v * S); }
static u32 shade(u32 c, int t) {              // t > 0 lighter, t < 0 darker, of 255
    int r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;
    if (t > 0) { r += (255 - r) * t / 255; g += (255 - g) * t / 255; b += (255 - b) * t / 255; }
    else { r = r * (255 + t) / 255; g = g * (255 + t) / 255; b = b * (255 + t) / 255; }
    return (u32)r << 16 | (u32)g << 8 | (u32)b;
}

// ---------------------------------------------------------------- the groove
static void make_path(void) {
    float turns = 1.45f + (level % 3) * 0.3f;
    float wave = level % 4 == 1 ? 0.06f : level % 4 == 3 ? 0.035f : 0.0f;
    int waves = 3 + level % 4;
    float dir = level & 1 ? -1.0f : 1.0f, a0 = gfx_frand(0, 2 * PI);
    float cx = W / 2.0f, cy = H / 2.0f + sc(12), rx = W * 0.45f, ry = H * 0.42f;
    if (rx > ry * 1.6f) rx = ry * 1.6f;
    for (int i = 0; i < NP; i++) {
        float t = (float)i / (NP - 1), th = a0 + dir * t * turns * 2 * PI;
        float r = (1.0f - 0.56f * t) * (1 + wave * (float)m_sin(waves * th));
        px[i] = cx + rx * r * (float)m_cos(th);
        py[i] = cy + ry * r * (float)m_sin(th);
        plen[i] = i ? plen[i - 1] + (float)m_sqrt((px[i] - px[i - 1]) * (px[i] - px[i - 1]) + (py[i] - py[i - 1]) * (py[i] - py[i - 1])) : 0;
    }
    L = plen[NP - 1];
}
static void at(float s, float *x, float *y) {    // the point s along the groove
    if (s <= 0) { *x = px[0]; *y = py[0]; return; }
    if (s >= L) { *x = px[NP - 1]; *y = py[NP - 1]; return; }
    int lo = 0, hi = NP - 1;
    while (hi - lo > 1) { int mid = (lo + hi) / 2; if (plen[mid] <= s) lo = mid; else hi = mid; }
    float t = (s - plen[lo]) / (plen[hi] - plen[lo] + 1e-6f);
    *x = px[lo] + (px[hi] - px[lo]) * t;
    *y = py[lo] + (py[hi] - py[lo]) * t;
}
static void paint_bg(void) {                  // sky, groove and hole, once per level
    static const u32 tops[4] = { 0x06141c, 0x140a1e, 0x081a10, 0x1c1206 };
    u32 top = tops[level % 4], low = shade(top, 60);
    for (int y = 0; y < H; y++) {
        int t = y * 255 / H;
        int r = (int)((top >> 16 & 255) + ((int)(low >> 16 & 255) - (int)(top >> 16 & 255)) * t / 255);
        int g = (int)((top >> 8 & 255) + ((int)(low >> 8 & 255) - (int)(top >> 8 & 255)) * t / 255);
        int b = (int)((top & 255) + ((int)(low & 255) - (int)(top & 255)) * t / 255);
        u32 c = (u32)r << 16 | (u32)g << 8 | (u32)b;
        for (int x = 0; x < W; x++) pic[(u64)y * W + x] = c;
    }
    for (int i = 0; i < 160; i++) gfx_rect(gfx_rand(W), gfx_rand(H), 1 + gfx_rand(2), 1, shade(top, 140));   // stars
    u32 edge = shade(top, 70), groove = shade(top, -60);
    for (float s = 0; s < L; s += 3 * S) { float x, y; at(s, &x, &y); gfx_circle((int)x, (int)y, (int)(D * 0.64f), edge); }
    for (float s = 0; s < L; s += 3 * S) { float x, y; at(s, &x, &y); gfx_circle((int)x, (int)y, (int)(D * 0.54f), groove); }
    float hx, hy;
    at(L, &hx, &hy);
    for (int r = sc(34); r > 0; r -= sc(4) > 0 ? sc(4) : 1) gfx_circle((int)hx, (int)hy, r, shade(0x301020, -255 + r * 255 / sc(34)));
    memcpy(bg, pic, (u64)W * H * 4);
}

// ---------------------------------------------------------------- drawing
static void marble(float x, float y, float r, int c) {
    gfx_circle((int)x, (int)y, (int)(r + S), 0x101010);
    gfx_circle((int)x, (int)y, (int)r, col[c]);
    gfx_circle((int)(x + r * 0.12f), (int)(y + r * 0.15f), (int)(r * 0.72f), shade(col[c], -40));
    gfx_circle((int)(x - r * 0.3f), (int)(y - r * 0.32f), (int)(r * 0.3f), shade(col[c], 170));
}
static void draw(void) {
    memcpy(pic, bg, (u64)W * H * 4);
    float hx, hy;
    at(L, &hx, &hy);
    if (n && m[n - 1].s > L * 0.8f && (danger_t / 8) & 1)        // the hole glows when it's close
        for (int r = sc(40); r > sc(34); r--) gfx_circle((int)hx, (int)hy, r, 0xff3030);
    for (int i = 0; i < n; i++) {
        if (m[i].s < 0) continue;
        float x, y;
        at(m[i].s, &x, &y);
        marble(x, y, D / 2, m[i].c);
    }
    // the launcher: a turning star, its marble at the front, the next one in the middle
    float cx = W / 2.0f, cy = H / 2.0f + sc(12), ax = (float)m_cos(aim), ay = (float)m_sin(aim);
    for (int k = 2; k < 16; k++) gfx_circle((int)(cx + ax * k * sc(24)), (int)(cy + ay * k * sc(24)), (int)(2 * S), 0x9098a8);
    gfx_circle((int)cx, (int)cy, sc(40), 0x202838);
    gfx_star((int)cx, (int)cy, sc(38), aim + PI / 2, 0x6878a0);
    gfx_circle((int)cx, (int)cy, sc(20), 0x283040);
    marble(cx, cy, D * 0.3f, next_c);
    marble(cx + ax * sc(36), cy + ay * sc(36), D / 2, cur);
    if (shot.on) marble(shot.x, shot.y, D / 2, shot.c);
    sparks_draw(sc(4) > 1 ? sc(4) : 2);
    char s[60], t[12];
    scpy(s, "SCORE "); scat(s, num(t, score));
    gfx_text_shadow(sc(14), sc(12), 2, 0xffffff, s);
    scpy(s, "LEVEL "); scat(s, num(t, level));
    gfx_text_shadow(sc(14), sc(12) + 22, 2, 0xffe080, s);
    for (int i = 0; i < lives; i++) marble(W - sc(24) - i * sc(30), sc(24), sc(11), 3);
    scpy(s, "BEST "); scat(s, num(t, best));
    gfx_text_shadow(W - gfx_text_width(s, 2) - sc(14), sc(44), 2, 0xc0c0c0, s);
}

// ---------------------------------------------------------------- the chain
static int present(int c) { for (int i = 0; i < n; i++) if (m[i].c == c) return 1; return 0; }
static int pick_shot(void) {                  // a colour still in the chain (so it can be used)
    if (!n) return gfx_rand(colours);
    for (int tries = 0; tries < 20; tries++) { int c = gfx_rand(colours); if (present(c)) return c; }
    return m[gfx_rand(n)].c;
}
static int touching(int i) { return i > 0 && i < n && m[i].s - m[i - 1].s <= D + 0.5f; }   // i and i-1
static void insert_at(int i, float s, int c) {
    if (n >= MAXM) return;
    for (int k = n; k > i; k--) m[k] = m[k - 1];
    m[i].s = s; m[i].c = c;
    n++;
    for (int k = i + 1; k < n && m[k].s < m[k - 1].s + D; k++) m[k].s = m[k - 1].s + D;   // make room
}
// Three or more of a colour, touching, around marble i: they go. 1 if they did.
static int pop(int i) {
    if (i < 0 || i >= n) return 0;
    int a = i, b = i, c = m[i].c;
    while (a > 0 && m[a - 1].c == c && touching(a)) a--;
    while (b < n - 1 && m[b + 1].c == c && touching(b + 1)) b++;
    if (b - a + 1 < 3) return 0;
    int got = (b - a + 1) * 10 * combo;
    score += got;
    if (score > best) best = score;
    for (int k = a; k <= b; k++) { float x, y; at(m[k].s, &x, &y); sparks_add(x, y, 10, 4 * S, col[c]); }
    for (int k = b + 1; k < n; k++) m[k - (b - a + 1)] = m[k];
    n -= b - a + 1;
    short *t = tune_new();                    // a rising run, higher with every reaction
    int base = 6 + combo * 2;
    for (int k = 0; k < 4; k++) { t[k * 2] = (short)scale_hz(base + k); t[k * 2 + 1] = 45; }
    t[8] = t[9] = 0;
    sound_play(t);
    combo++;
    return 1;
}
static void step(void) {
    danger_t++;
    // marbles come in at the start of the groove until the level's are all out
    while (spawned < total && (!n || m[0].s >= 0) && n < MAXM) {
        int c = n && gfx_rand(100) < 35 ? m[0].c : gfx_rand(colours);
        insert_at(0, n ? m[0].s - D : -D, c);
        spawned++;
    }
    int was[MAXM];
    for (int i = 1; i < n; i++) was[i] = touching(i);
    // a gap with the same colour on both sides: the front part rolls back to meet the rest
    for (int i = 1; i < n; i++) {
        if (touching(i) || m[i].c != m[i - 1].c) continue;
        float gap = m[i].s - m[i - 1].s - D, back = 9 * S < gap ? 9 * S : gap;
        for (int k = i; k < n; k++) { if (k > i && !touching(k)) break; m[k].s -= back; }
    }
    // the tail is pushed along, and pushes whatever it touches
    float v = rush ? 7 * S : speed;
    if (rush && n && m[n - 1].s > L * 0.28f) rush = 0;
    if (n) m[0].s += v;
    for (int i = 1; i < n; i++) if (m[i].s < m[i - 1].s + D) m[i].s = m[i - 1].s + D;
    // where two parts just met: maybe three in a row
    for (int i = 1; i < n; i++)
        if (!was[i] && touching(i) && m[i].c == m[i - 1].c) { if (pop(i)) break; }
    // the shot: flies straight; joins the chain where it hits
    if (shot.on) {
        for (int k = 0; k < 4 && shot.on; k++) {
            shot.x += shot.vx / 4; shot.y += shot.vy / 4;
            if (shot.x < -D || shot.y < -D || shot.x > W + D || shot.y > H + D) { shot.on = 0; break; }
            for (int i = 0; i < n; i++) {
                if (m[i].s < 0) continue;
                float x, y;
                at(m[i].s, &x, &y);
                float dx = shot.x - x, dy = shot.y - y;
                if (dx * dx + dy * dy > D * D * 0.85f) continue;
                float x2, y2;                 // ahead of it or behind, along the groove?
                at(m[i].s + 2, &x2, &y2);
                int after = dx * (x2 - x) + dy * (y2 - y) > 0;
                insert_at(after ? i + 1 : i, after ? m[i].s + D : m[i].s, shot.c);
                shot.on = 0;
                combo = 1;
                sound_noise(180, 420, 40);     // clack
                pop(after ? i + 1 : i);
                break;
            }
        }
    }
    sparks_step(0.15f * S);
    if (n && m[n - 1].s > L * 0.8f && danger_t % 30 == 0) beep(160 + (int)(400 * (m[n - 1].s / L - 0.8f) * 5), 60);
}

static void shoot(void) {
    if (shot.on) return;
    float ax = (float)m_cos(aim), ay = (float)m_sin(aim);
    shot.x = W / 2.0f + ax * sc(36); shot.y = H / 2.0f + sc(12) + ay * sc(36);
    shot.vx = ax * 22 * S; shot.vy = ay * 22 * S;
    shot.c = cur; shot.on = 1;
    cur = present(next_c) || !n ? next_c : pick_shot();
    next_c = pick_shot();
    beep(scale_hz(9), 25);
}

// ---------------------------------------------------------------- a level, and the game
static void start_level(void) {
    colours = level < 3 ? 4 : level < 6 ? 5 : 6;
    total = 36 + level * 10;
    speed = (0.55f + level * 0.07f) * S;
    if (speed > 1.4f * S) speed = 1.4f * S;
    n = spawned = 0; rush = 1; shot.on = 0; combo = 1; danger_t = 0;
    sparks_clear();
    make_path(); paint_bg();
    cur = gfx_rand(colours); next_c = gfx_rand(colours);
}
static int play(void) {
    score = 0; level = 1; lives = LIVES;
    start_level();
    for (;;) {
        int k;
        while ((k = pollkey()) >= 0) {
            if (is_quit(k)) return 0;
            if (k == 'p' || k == 'P') { draw(); if (!ask("PAUSED", 0xffff60, "SPACE: GO ON    Q: QUIT")) return 0; }
            is_mute(k);
            if (k == ' ' || k == K_UP || k == 'w' || k == 'W' || k == '\r') shoot();
            if (k == K_DOWN || k == 's' || k == 'S' || k == 'x' || k == 'X') { int t = cur; cur = next_c; next_c = t; beep(scale_hz(4), 20); }
            if (!keys_direct() && (k == K_LEFT || k == 'a' || k == 'A')) aim -= 0.12f;
            if (!keys_direct() && (k == K_RIGHT || k == 'd' || k == 'D')) aim += 0.12f;
        }
        if (keys_direct()) aim += game_axis(K_LEFT, K_RIGHT, 'a', 'd') * 0.055f;
        step();
        draw();
        gfx_show();
        wait_frame(16);
        if (spawned >= total && !n) {                               // cleared
            sound_play(S_WIN);
            int bonus = 500 * level;
            score += bonus;
            if (score > best) best = score;
            char s[60], t[12];
            draw();
            scpy(s, "BONUS "); scat(s, num(t, bonus)); scat(s, "    SPACE: NEXT LEVEL    Q: QUIT");
            if (!ask("LEVEL CLEAR!", 0x60ff80, s)) return 0;
            level++;
            start_level();
        } else if (n && m[n - 1].s >= L) {                         // one reached the hole
            sound_play(S_LOSE);
            while (n) {                                             // the chain pours in
                for (int i = 0; i < n; i++) m[i].s += 14 * S;
                while (n && m[n - 1].s >= L) n--;
                draw(); gfx_show(); wait_frame(16);
            }
            lives--;
            save_best("marbles", best);
            if (!lives) {
                char s[60], t[12];
                scpy(s, "SCORE "); scat(s, num(t, score)); scat(s, "    SPACE: AGAIN    Q: QUIT");
                return ask("GAME OVER", 0xff5050, s);
            }
            if (!ask("INTO THE HOLE!", 0xff8040, "SPACE: TRY THIS LEVEL AGAIN    Q: QUIT")) return 0;
            start_level();
        }
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!(pic = gfx_start(&W, &H))) { print("marbles: this screen has no pixel graphics\n"); return 1; }
    if (!(bg = alloc_big((u64)W * H * 4))) { gfx_end(); print("marbles: not enough memory\n"); return 1; }
    S = H / 800.0f;
    D = 30 * S;
    best = load_best("marbles");
    level = 1; aim = -PI / 2;
    start_level();
    draw();
    gfx_text_center(W / 2, H / 3 - sc(60), 10 * H / 800, 0x7cc8ff, "MARBLES");
    gfx_text_center(W / 2, H / 3 + sc(70), 2, 0xffffff, "LEFT RIGHT: AIM    SPACE: SHOOT    DOWN: SWAP");
    gfx_text_center(W / 2, H / 3 + sc(100), 2, 0xffffff, "THREE OF A COLOUR VANISH. KEEP THEM FROM THE HOLE!");
    if (ask("", 0, "SPACE: START    Q: QUIT"))
        while (play());
    sound_stop();
    save_best("marbles", best);
    gfx_end();
    print("marbles: best score %d\n", best);
    return 0;
}

// gems: swap two neighbouring gems to line up three or more of a kind. They burst, the gems
// above fall into the gap, new ones drop in from the top, and any new lines burst too (a
// cascade, worth more each time).
//
//   arrows       move the cursor           Space or Enter   pick up a gem, then an arrow swaps it
//   h            a hint (only when asked)  p  pause    m  sound on/off    q  quit
//
// Four in a line leave a bomb gem: when it bursts, so do the eight around it. Five in a line
// leave a rainbow: swap it with any gem and every gem of that colour bursts. Relax mode goes on
// for ever (no moves left: the board is shuffled), with a new level every so often; timed mode
// (gems timed) gives two minutes. An original game in the swap-and-match style.
#include "game.h"

ABOUT("[timed]", "swap neighbouring gems to line up three of a kind (arrows move, Space picks, an arrow swaps)")

#define PI 3.14159265f
enum { N = 8, TYPES = 7 };
enum { IDLE, SWAP, UNSWAP, CLEAR, FALL };

static u32 *pic;
static int W, H;
static float S, T;                              // scale (screen height / 800); time, for wobbles
static int cs, bx, by;                          // a square's size; the board's top left
static int sc(float v) { return (int)(v * S + 0.5f); }

typedef struct { int t, sp; float y, vy, clear; } Cell;   // t: kind (-1 empty); sp: 1 bomb, 2 rainbow
static Cell b[N][N];                            // b[row][column]; y: how far above its square it still is
static int cr = 3, cc = 3, selr = -1, selc;     // the cursor; the gem picked up
static int state, timed, score, best, level, level_base, combo, kinds;
static float st_t, time_left, banner_t;
static int r1, c1, r2, c2;                      // the two gems being swapped
static int hint_on, hr1, hc1, hr2, hc2;
static int mark[N][N];
static char banner[40];
static u32 bg;
typedef struct { int r, c, sp, t; } Make;       // a special gem to leave where a long line was
static Make mk[16]; static int nmk;
typedef struct { float x, y, t; char s[16]; u32 c; } Float;
static Float fl[24];

static const u32 col[TYPES] = { 0xe8324a, 0xff8a1c, 0xffd83a, 0x2ecc71, 0x2f80ff, 0xb04cff, 0xeef0ff };
static const u32 level_bg[6] = { 0x15203a, 0x1d1534, 0x10292a, 0x2a1a1a, 0x1a2a17, 0x262014 };
static const short S_LEVEL[] = { 523, 90, 659, 90, 784, 90, 1047, 220, 0, 0 };
static const short S_OVER[] = { 784, 150, 659, 150, 523, 150, 392, 400, 0, 0 };

static u32 shade(u32 c, int t) {                // t > 0 lighter, t < 0 darker, of 255
    int r = c >> 16 & 255, g = c >> 8 & 255, bl = c & 255;
    if (t > 0) { r += (255 - r) * t / 255; g += (255 - g) * t / 255; bl += (255 - bl) * t / 255; }
    else { r = r * (255 + t) / 255; g = g * (255 + t) / 255; bl = bl * (255 + t) / 255; }
    return (u32)r << 16 | (u32)g << 8 | (u32)bl;
}
// Text in the 5x7 font, lower case too
static int tw(const char *s, int z) { int n = slen(s); return n ? (n * 6 - 1) * z : 0; }
static void text(int x, int y, int z, u32 c, const char *s) {
    for (; *s; s++, x += 6 * z) {
        const u8 *g = gfx_glyph((u8)*s);
        if (!g) continue;
        for (int r = 0; r < 7; r++) for (int k = 0; k < 5; k++) if (g[r] & (16 >> k)) gfx_rect(x + k * z, y + r * z, z, z, c);
    }
}
static void text_c(int cx, int y, int z, u32 c, const char *s) {
    text(cx - tw(s, z) / 2 + z, y + z, z, 0x000000, s);
    text(cx - tw(s, z) / 2, y, z, c, s);
}

// ---------------------------------------------------------------- drawing gems
static void shape(int t, float x, float y, float r, u32 c) {
    float xs[8], ys[8];
    int n = 0;
    switch (t) {
    case 0:                                     // an octagon
        n = 8;
        for (int i = 0; i < 8; i++) { float a = (i + 0.5f) * PI / 4; xs[i] = x + r * (float)m_cos(a); ys[i] = y + r * (float)m_sin(a); }
        break;
    case 1:                                     // a hexagon
        n = 6;
        for (int i = 0; i < 6; i++) { float a = i * PI / 3; xs[i] = x + r * (float)m_cos(a); ys[i] = y + r * (float)m_sin(a); }
        break;
    case 2:                                     // a diamond
        n = 4;
        xs[0] = x; ys[0] = y - r; xs[1] = x + 0.78f * r; ys[1] = y; xs[2] = x; ys[2] = y + r; xs[3] = x - 0.78f * r; ys[3] = y;
        break;
    case 3: {                                   // a tall cut stone
        float w = 0.72f * r, h = 0.95f * r, k = 0.3f * r;
        float px[8] = { x - w + k, x + w - k, x + w, x + w, x + w - k, x - w + k, x - w, x - w };
        float py[8] = { y - h, y - h, y - h + k, y + h - k, y + h, y + h, y + h - k, y - h + k };
        n = 8;
        for (int i = 0; i < 8; i++) { xs[i] = px[i]; ys[i] = py[i]; }
        break;
    }
    case 4: gfx_circle((int)x, (int)y, (int)r, c); return;
    case 5:                                     // a triangle
        n = 3;
        xs[0] = x; ys[0] = y - r; xs[1] = x + 0.98f * r; ys[1] = y + 0.72f * r; xs[2] = x - 0.98f * r; ys[2] = y + 0.72f * r;
        break;
    default: gfx_star((int)x, (int)y, (int)(r * 1.12f), 0, c); return;
    }
    gfx_poly(xs, ys, n, c);
}
static void gem(int t, int sp, float x, float y, float r) {
    if (sp == 2) {                                         // the rainbow: all the colours, going round
        gfx_circle((int)x, (int)y, (int)(r * 1.02f), 0x1c1c2c);
        for (int k = 0; k < TYPES; k++) {
            float a = k * 2 * PI / TYPES + T * 2.5f;
            gfx_circle((int)(x + 0.6f * r * (float)m_cos(a)), (int)(y + 0.6f * r * (float)m_sin(a)), (int)(r * 0.3f), col[k]);
        }
        gfx_circle((int)x, (int)y, (int)(r * 0.3f), 0xffffff);
        return;
    }
    u32 c = col[t];
    if (sp == 1) {                                         // a bomb: a glow that throbs
        float g = 1.22f + 0.1f * (float)m_sin(T * 7);
        gfx_circle((int)x, (int)y, (int)(r * (g + 0.06f)), 0xfff2b0);
        gfx_circle((int)x, (int)y, (int)(r * g), shade(c, -40));
        gfx_circle((int)x, (int)y, (int)(r * (g - 0.1f)), shade(c, 150));
        for (int k = 0; k < 4; k++) {                      // little flames going round
            float a = k * PI / 2 + T * 3;
            gfx_circle((int)(x + r * 1.15f * (float)m_cos(a)), (int)(y + r * 1.15f * (float)m_sin(a)), (int)(r * 0.14f) + 1, 0xffe060);
        }
    }
    shape(t, x + r * 0.06f, y + r * 0.09f, r, shade(c, -120));
    shape(t, x, y, r * 0.9f, c);
    shape(t, x - r * 0.12f, y - r * 0.14f, r * 0.48f, shade(c, 100));
    gfx_circle((int)(x - r * 0.3f), (int)(y - r * 0.36f), (int)(r * 0.1f) + 1, 0xffffff);
    if (sp == 1) gfx_circle((int)x, (int)y, (int)(r * 0.16f), 0xffffff);
}
static float cell_x(int c) { return bx + c * cs + cs / 2.0f; }
static float cell_y(int r) { return by + r * cs + cs / 2.0f; }
static void add_float(float x, float y, const char *s, u32 c) {
    for (int i = 0; i < 24; i++) if (fl[i].t <= 0) { fl[i].x = x; fl[i].y = y; fl[i].t = 1.0f; scpy(fl[i].s, s); fl[i].c = c; return; }
}
static void frame_box(int x, int y, int w, int h, int t, u32 c) {
    gfx_rect(x, y, w, t, c); gfx_rect(x, y + h - t, w, t, c); gfx_rect(x, y, t, h, c); gfx_rect(x + w - t, y, t, h, c);
}
static void draw(void) {
    gfx_clear(bg);
    // the board
    gfx_rect(bx - sc(8), by - sc(8), N * cs + sc(16), N * cs + sc(16), shade(bg, -60));
    for (int r = 0; r < N; r++)
        for (int c = 0; c < N; c++)
            gfx_rect(bx + c * cs, by + r * cs, cs, cs, (r + c) & 1 ? shade(bg, 30) : shade(bg, 50));
    if (hint_on && state == IDLE) {
        int a = (int)(cs * (0.5f + 0.06f * (float)m_sin(T * 8)));
        gfx_circle((int)cell_x(hc1), (int)cell_y(hr1), a, 0xfff6a0);
        gfx_circle((int)cell_x(hc2), (int)cell_y(hr2), a, 0xfff6a0);
    }
    if (selr >= 0) {
        float p = 0.5f + 0.5f * (float)m_sin(T * 9);
        gfx_rect(bx + selc * cs + 2, by + selr * cs + 2, cs - 4, cs - 4, shade(bg, 80 + (int)(40 * p)));
    }
    float rad = cs * 0.38f;
    for (int r = 0; r < N; r++)
        for (int c = 0; c < N; c++) {
            Cell *e = &b[r][c];
            if (e->t < 0 && e->sp != 2) continue;
            float x = cell_x(c), y = cell_y(r) + e->y * cs, rr = rad;
            if ((state == SWAP || state == UNSWAP) && ((r == r1 && c == c1) || (r == r2 && c == c2))) {
                float t = st_t / 0.16f;
                if (t > 1) t = 1;
                int orr = r == r1 && c == c1 ? r2 : r1, occ = r == r1 && c == c1 ? c2 : c1;
                if (state == UNSWAP) t = 1 - t;            // coming back
                x += (cell_x(occ) - x) * t;
                y += (cell_y(orr) - cell_y(r)) * t;
            }
            if (e->clear > 0) {                             // bursting: it grows a little, then shrinks away
                float k = e->clear / 0.25f;
                rr = rad * (k > 0.7f ? 1 + (1 - k) * 0.8f : k / 0.7f * 1.24f);
                if (rr < 1) continue;
            }
            if (y < by - cs * 0.5f) continue;
            gem(e->t, e->sp, x, y, rr);
        }
    // cover what is still above the board (new gems on their way in)
    gfx_rect(bx - sc(8), 0, N * cs + sc(16), by - sc(8), bg);
    gfx_rect(bx - sc(8), by - sc(8), N * cs + sc(16), sc(8), shade(bg, -60));
    // the cursor
    {
        int t = sc(3) > 2 ? sc(3) : 2;
        u32 c = selr >= 0 ? 0xffe060 : 0xffffff;
        frame_box(bx + cc * cs + 1, by + cr * cs + 1, cs - 2, cs - 2, t, c);
    }
    sparks_draw(sc(5) > 2 ? sc(5) : 2);
    for (int i = 0; i < 24; i++)
        if (fl[i].t > 0) text_c((int)fl[i].x, (int)(fl[i].y - (1 - fl[i].t) * cs), sc(3), fl[i].c, fl[i].s);
    // the side panel
    int px = sc(30), pw = bx - sc(70), y = sc(40);
    char s[64], t[16];
    int big = sc(7);
    while (big > 2 && tw("GEMS", big) > pw) big--;
    for (int i = 0; i < 4; i++) {
        char l[2] = { "GEMS"[i], 0 };
        text(px + i * 6 * big + sc(3), y + sc(3), big, 0x000000, l);
        text(px + i * 6 * big, y, big, col[(i * 2 + (int)(T * 2)) % TYPES], l);
    }
    y += 7 * big + sc(30);
    text(px, y, sc(2), 0xb0b8d0, "score"); y += sc(22);
    num(t, score); text(px, y, sc(5), 0xffffff, t); y += sc(50);
    if (timed) {
        text(px, y, sc(2), 0xb0b8d0, "time"); y += sc(22);
        int secs = (int)(time_left + 0.99f);
        if (secs < 0) secs = 0;
        num(t, secs);
        text(px, y, sc(4), secs <= 10 ? 0xff7070 : 0xffffff, t); y += sc(40);
        gfx_rect(px, y, pw, sc(12), shade(bg, -50));
        gfx_rect(px, y, (int)(pw * (time_left > 0 ? time_left / 120 : 0)), sc(12), secs <= 10 ? 0xff5050 : 0x60d0ff);
        y += sc(34);
    } else {
        scpy(s, "level "); scat(s, num(t, level));
        text(px, y, sc(3), 0xffffff, s); y += sc(32);
        int goal = 500 + level * 250;
        float p = (float)(score - level_base) / goal;
        if (p > 1) p = 1;
        gfx_rect(px, y, pw, sc(12), shade(bg, -50));
        gfx_rect(px, y, (int)(pw * p), sc(12), 0x7cf08a);
        y += sc(34);
    }
    scpy(s, "best "); scat(s, num(t, best));
    text(px, y, sc(2), 0xb0b8d0, s); y += sc(44);
    static const char *const keys_[] = { "arrows  move", "Space   pick up a gem,", "        then an arrow", "        swaps it",
        "h  hint     p  pause", "m  sound    q  quit" };
    int kz = pw > sc(260) ? sc(2) : 1;
    for (int i = 0; i < 6; i++) { text(px, y, kz, 0x8890a8, keys_[i]); y += 10 * kz + sc(2); }
    if (banner_t > 0) {
        int z = sc(8);
        while (z > 2 && tw(banner, z) > N * cs) z--;
        text_c(bx + N * cs / 2, by + N * cs / 2 - 4 * z, z, 0xfff080, banner);
    }
}

// ---------------------------------------------------------------- the rules
static int same(int r, int c, int t) {
    return r >= 0 && r < N && c >= 0 && c < N && b[r][c].t == t && b[r][c].sp != 2 && b[r][c].clear <= 0;
}
static int line_at(int r, int c) {               // is (r, c) in a line of three or more?
    int t = b[r][c].t;
    if (t < 0 || b[r][c].sp == 2) return 0;
    int h = 1, v = 1;
    for (int k = c - 1; same(r, k, t); k--) h++;
    for (int k = c + 1; same(r, k, t); k++) h++;
    for (int k = r - 1; same(k, c, t); k--) v++;
    for (int k = r + 1; same(k, c, t); k++) v++;
    return h >= 3 || v >= 3;
}
static void swap_cells(int ra, int ca, int rb, int cb) { Cell t = b[ra][ca]; b[ra][ca] = b[rb][cb]; b[rb][cb] = t; }
static int move_works(int ra, int ca, int rb, int cb) {
    if (b[ra][ca].sp == 2 || b[rb][cb].sp == 2) return 1;
    swap_cells(ra, ca, rb, cb);
    int ok = line_at(ra, ca) || line_at(rb, cb);
    swap_cells(ra, ca, rb, cb);
    return ok;
}
static int find_move(int *ra, int *ca, int *rb, int *cb) {
    int start = gfx_rand(N * N);
    for (int i = 0; i < N * N; i++) {
        int r = (start + i) % (N * N) / N, c = (start + i) % N;
        if (c + 1 < N && move_works(r, c, r, c + 1)) { *ra = r; *ca = c; *rb = r; *cb = c + 1; return 1; }
        if (r + 1 < N && move_works(r, c, r + 1, c)) { *ra = r; *ca = c; *rb = r + 1; *cb = c; return 1; }
    }
    return 0;
}
static void new_board(void) {                    // no lines to start with, and at least one move
    int a, bb, cc_, d;
    do {
        for (int r = 0; r < N; r++)
            for (int c = 0; c < N; c++) {
                int t;
                do t = gfx_rand(kinds);
                while ((c >= 2 && b[r][c - 1].t == t && b[r][c - 2].t == t) || (r >= 2 && b[r - 1][c].t == t && b[r - 2][c].t == t));
                b[r][c].t = t; b[r][c].sp = 0; b[r][c].clear = 0;
                b[r][c].y = -(float)N - 1 - (N - r) * 0.3f; b[r][c].vy = 0;   // they all drop in
            }
    } while (!find_move(&a, &bb, &cc_, &d));
#ifdef GEMS_TEST
    // a ready four-in-a-row at the bottom (swap (6,2) down), and a rainbow in the corner
    for (int c = 0; c < N; c++) b[7][c].t = c < 4 ? (c == 2 ? 1 : 0) : 2 + c % 3, b[6][c].t = 3 + c % 2;
    b[6][2].t = 0;
    b[7][7].sp = 2;
#endif
    state = FALL;
}
static void add_make(int r, int c, int sp, int t) {
    for (int i = 0; i < nmk; i++) if (mk[i].r == r && mk[i].c == c) { if (sp > mk[i].sp) mk[i].sp = sp; return; }
    if (nmk < 16) { mk[nmk].r = r; mk[nmk].c = c; mk[nmk].sp = sp; mk[nmk].t = t; nmk++; }
}
// Marks every line of three or more; long lines (and corners where two lines meet) leave a
// special gem: at the gem that was moved if it's in the line, else in the line's middle.
static int find_lines(void) {
    int hin[N][N], vin[N][N], any = 0;
    memset(mark, 0, sizeof mark); memset(hin, 0, sizeof hin); memset(vin, 0, sizeof vin);
    nmk = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < N; i++)
            for (int j = 0; j < N;) {
                int r = pass ? j : i, c = pass ? i : j, t = b[r][c].t, e = j;
                if (t >= 0 && b[r][c].sp != 2)
                    while (e + 1 < N && same(pass ? e + 1 : i, pass ? i : e + 1, t)) e++;
                int len = e - j + 1;
                if (t >= 0 && b[r][c].sp != 2 && len >= 3) {
                    any = 1;
                    int at_r = -1, at_c = -1;
                    for (int k = j; k <= e; k++) {
                        int rr = pass ? k : i, ccc = pass ? i : k;
                        mark[rr][ccc] = 1;
                        if (pass) vin[rr][ccc] = len; else hin[rr][ccc] = len;
                        if ((rr == r1 && ccc == c1) || (rr == r2 && ccc == c2)) { at_r = rr; at_c = ccc; }
                    }
                    if (len >= 4) {
                        if (at_r < 0) { int m = j + len / 2; at_r = pass ? m : i; at_c = pass ? i : m; }
                        add_make(at_r, at_c, len >= 5 ? 2 : 1, t);
                    }
                }
                j = e + 1;
            }
    for (int r = 0; r < N; r++)
        for (int c = 0; c < N; c++)
            if (hin[r][c] >= 3 && vin[r][c] >= 3) add_make(r, c, 1, b[r][c].t);
    return any;
}
static void explode_bombs(void) {               // a bursting bomb takes its eight neighbours with it
    int done[N][N], again = 1;
    memset(done, 0, sizeof done);
    while (again) {
        again = 0;
        for (int r = 0; r < N; r++)
            for (int c = 0; c < N; c++)
                if (mark[r][c] && b[r][c].sp == 1 && !done[r][c]) {
                    done[r][c] = 1; again = 1;
                    for (int dr = -1; dr <= 1; dr++)
                        for (int dc = -1; dc <= 1; dc++)
                            if (r + dr >= 0 && r + dr < N && c + dc >= 0 && c + dc < N) mark[r + dr][c + dc] = 1;
                    sparks_add(cell_x(c), cell_y(r), 30, 6 * S, 0xffe080);
                    sound_noise(80, 300, 200);
                }
    }
}
static void burst(void) {                       // the marked gems start bursting
    explode_bombs();
    int n = 0; float sx = 0, sy = 0;
    for (int r = 0; r < N; r++)
        for (int c = 0; c < N; c++)
            if (mark[r][c]) {
                n++; sx += cell_x(c); sy += cell_y(r);
                b[r][c].clear = 0.25f;
                sparks_add(cell_x(c), cell_y(r), 6, 4 * S, b[r][c].sp == 2 ? 0 : col[b[r][c].t]);
            }
    for (int i = 0; i < nmk; i++) b[mk[i].r][mk[i].c].clear = 0.25f;
    int pts = n * 10 * combo;
    for (int i = 0; i < nmk; i++) pts += mk[i].sp == 2 ? 200 : 60;
    score += pts;
    if (score > best) best = score;
    char s[16], t[12];
    scpy(s, "+"); scat(s, num(t, pts));
    if (n) add_float(sx / n, sy / n, s, combo > 1 ? 0xfff080 : 0xffffff);
    if (combo > 1) { scpy(s, "cascade x"); scat(s, num(t, combo)); add_float(bx + N * cs / 2.0f, by + N * cs * 0.35f, s, 0x80f0ff); }
    beep(scale_hz(3 + combo * 2), 90);
    if (nmk) sound_slide(600, 1400, 200);
    state = CLEAR; st_t = 0;
}
static void fall(void) {                        // gems drop into the gaps; new ones come from the top
    for (int i = 0; i < nmk; i++) {             // the special gems the long lines leave
        Cell *e = &b[mk[i].r][mk[i].c];
        e->t = mk[i].sp == 2 ? 0 : mk[i].t; e->sp = mk[i].sp; e->clear = 0; mark[mk[i].r][mk[i].c] = 0;
    }
    for (int r = 0; r < N; r++) for (int c = 0; c < N; c++) if (mark[r][c]) { b[r][c].t = -1; b[r][c].sp = 0; b[r][c].clear = 0; }
    nmk = 0;
    for (int c = 0; c < N; c++) {
        int w = N - 1;
        for (int r = N - 1; r >= 0; r--)
            if (b[r][c].t >= 0) {
                if (w != r) { b[w][c] = b[r][c]; b[w][c].y = (float)(r - w); b[w][c].vy = 0; b[r][c].t = -1; b[r][c].sp = 0; }
                w--;
            }
        for (int r = w; r >= 0; r--) {
            b[r][c].t = gfx_rand(kinds); b[r][c].sp = 0; b[r][c].clear = 0;
            b[r][c].y = -(float)(w + 1); b[r][c].vy = 0;
        }
    }
    state = FALL;
}
static void rainbow(int ra, int ca, int rb, int cb) {   // (ra, ca) is a rainbow, swapped with (rb, cb)
    memset(mark, 0, sizeof mark); nmk = 0;
    int all = b[rb][cb].sp == 2, t = b[rb][cb].t;
    for (int r = 0; r < N; r++)
        for (int c = 0; c < N; c++)
            if (all || (b[r][c].t == t && b[r][c].sp != 2)) mark[r][c] = 1;
    mark[ra][ca] = 1;
    sound_slide(300, 1800, 400);
    sparks_add(cell_x(ca), cell_y(ra), 60, 8 * S, 0);
}
static void try_swap(int ra, int ca, int rb, int cb) {
    if (state != IDLE || rb < 0 || rb >= N || cb < 0 || cb >= N) return;
    r1 = ra; c1 = ca; r2 = rb; c2 = cb;
    state = SWAP; st_t = 0; hint_on = 0; selr = -1;
    beep(scale_hz(2), 30);
}
static void level_up(void) {
    level++;
    level_base = score;
    kinds = level >= 3 ? 7 : 6;
    bg = level_bg[(level - 1) % 6];
    scpy(banner, "level "); { char t[12]; scat(banner, num(t, level)); }
    banner_t = 1.6f;
    sound_play(S_LEVEL);
    for (int i = 0; i < 5; i++) sparks_add(bx + gfx_rand(N * cs), by + gfx_rand(N * cs), 20, 6 * S, 0);
}
// One step of the game: the animations, and what follows each.
static void step(float dt) {
    T += dt;
    for (int i = 0; i < 24; i++) if (fl[i].t > 0) fl[i].t -= dt;
    if (banner_t > 0) banner_t -= dt;
    sparks_step(0.15f * S);
    if (timed && time_left > 0) time_left -= dt;
    st_t += dt;
    switch (state) {
    case IDLE:
        break;
    case SWAP:
        if (st_t < 0.16f) break;
        swap_cells(r1, c1, r2, c2);
        combo = 1;
        if (b[r1][c1].sp == 2) { rainbow(r1, c1, r2, c2); burst(); }
        else if (b[r2][c2].sp == 2) { rainbow(r2, c2, r1, c1); burst(); }
        else if (find_lines()) burst();
        else { swap_cells(r1, c1, r2, c2); state = UNSWAP; st_t = 0; beep(140, 120); }
        break;
    case UNSWAP:
        if (st_t >= 0.16f) state = IDLE;
        break;
    case CLEAR:
        for (int r = 0; r < N; r++) for (int c = 0; c < N; c++) if (b[r][c].clear > 0) b[r][c].clear -= dt;
        if (st_t >= 0.25f) fall();
        break;
    case FALL: {
        int moving = 0;
        for (int r = 0; r < N; r++)
            for (int c = 0; c < N; c++) {
                Cell *e = &b[r][c];
                if (e->y >= 0) continue;
                e->vy += 40 * dt;
                e->y += e->vy * dt;
                if (e->y >= 0) { e->y = 0; e->vy = 0; } else moving = 1;
            }
        if (moving) break;
        r1 = c1 = r2 = c2 = -1;
        if (find_lines()) { combo++; burst(); break; }
        state = IDLE;
        if (!timed && score - level_base >= 500 + level * 250) level_up();
        int a, bb, cc_, d;
        if (!find_move(&a, &bb, &cc_, &d)) {     // nothing left to do: a fresh board
            scpy(banner, "no moves: shuffling");
            banner_t = 1.4f;
            sound_slide(900, 200, 300);
            new_board();
        }
        break;
    }
    }
}

static int play(void) {
    score = 0; level = 1; level_base = 0; kinds = 6; combo = 1;
    bg = level_bg[0];
    time_left = 120;
    cr = cc = 3; selr = -1; hint_on = 0; banner_t = 0;
    for (int i = 0; i < 24; i++) fl[i].t = 0;
    sparks_clear();
    new_board();
    for (;;) {
        int k;
        while ((k = pollkey()) >= 0) {
            if (is_quit(k)) {
                draw();
                if (!ask("QUIT?", 0xffffff, "SPACE: KEEP PLAYING    Q: QUIT")) return 0;
                continue;
            }
            if (k == 'p' || k == 'P') { draw(); if (!ask("PAUSED", 0xffff60, "SPACE: GO ON    Q: QUIT")) return 0; continue; }
            if (is_mute(k)) continue;
            if (k == 'h' || k == 'H') { if (state == IDLE) hint_on = find_move(&hr1, &hc1, &hr2, &hc2); continue; }
            int dr = k == K_UP ? -1 : k == K_DOWN ? 1 : 0, dc = k == K_LEFT ? -1 : k == K_RIGHT ? 1 : 0;
            if (dr || dc) {
                int nr = cr + dr, nc = cc + dc;
                if (nr < 0 || nr >= N || nc < 0 || nc >= N) continue;
                if (selr >= 0 && selr == cr && selc == cc && state == IDLE) try_swap(cr, cc, nr, nc);
                cr = nr; cc = nc;
                if (selr >= 0 && (selr != cr - dr || selc != cc - dc)) selr = -1;
                continue;
            }
            if (k == ' ' || k == '\r' || k == '\n') {
                if (selr == cr && selc == cc) selr = -1;
                else if (selr >= 0 && ((selr == cr && (selc - cc == 1 || cc - selc == 1)) || (selc == cc && (selr - cr == 1 || cr - selr == 1))))
                    try_swap(selr, selc, cr, cc);
                else { selr = cr; selc = cc; beep(scale_hz(5), 25); }
            }
        }
        step(1 / 60.0f);
        draw();
        gfx_show();
        wait_frame(16);
        if (timed && time_left <= 0 && state == IDLE) {
            sound_play(S_OVER);
            save_best(timed ? "gems-timed" : "gems", best);
            char s[60], t[12];
            scpy(s, "SCORE "); scat(s, num(t, score)); scat(s, "    SPACE: AGAIN    Q: QUIT");
            draw();
            return ask("TIME'S UP!", 0xff8060, s);
        }
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    timed = seq(args, "timed") || seq(args, "-timed");
    if (!(pic = gfx_start(&W, &H))) { print("gems: this screen has no pixel graphics\n"); return 1; }
    S = H / 800.0f;
    cs = (H - sc(80)) / N;
    bx = W - N * cs - sc(50);
    if (bx < sc(300)) { cs = (W - sc(350)) / N; bx = W - N * cs - sc(30); }
    by = (H - N * cs) / 2;
    for (;;) {
        best = load_best(timed ? "gems-timed" : "gems");
        bg = level_bg[0]; kinds = 6;
        new_board();
        for (int r = 0; r < N; r++) for (int c = 0; c < N; c++) b[r][c].y = 0;
        state = IDLE; score = 0; level = 1; time_left = 120;
        draw();
        gfx_rect(bx, by + N * cs / 2 - sc(110), N * cs, sc(210), 0x000000);
        text_c(bx + N * cs / 2, by + N * cs / 2 - sc(90), sc(8), 0xffe060, "GEMS");
        text_c(bx + N * cs / 2, by + N * cs / 2 - sc(10), sc(2), 0xffffff, "line up three of a kind");
        text_c(bx + N * cs / 2, by + N * cs / 2 + sc(30), sc(2), 0xc0c8ff, timed ? "timed: two minutes" : "relax: no clock");
        text_c(bx + N * cs / 2, by + N * cs / 2 + sc(60), sc(2), 0x9098b0, "Space: start    t: other mode    q: quit");
        gfx_show();
        int k;
        while ((k = pollkey()) < 0) { sleep_ms(10); keys_poll(); }
        if (is_quit(k)) break;
        if (k == 't' || k == 'T') { timed = !timed; continue; }
        if (k != ' ' && k != '\r' && k != '\n') continue;
        int again = play();
        save_best(timed ? "gems-timed" : "gems", best);
        if (!again) break;
    }
    sound_stop();
    gfx_end();
    print("gems: best score %d\n", best);
    return 0;
}

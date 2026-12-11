// gfx.c: the shared graphics and sound kit for the games (see gfx.h).
#include "gfx.h"

// ---------------------------------------------------------------- shapes
void gfx_oval(int cx, int cy, int rx, int ry, u32 c) {
    if (rx < 1 || ry < 1) return;
    for (int dy = -ry; dy <= ry; dy++) {
        float f = 1 - (float)dy * dy / ((float)ry * ry);
        int hw = (int)(rx * (float)m_sqrt(f));
        gfx_rect(cx - hw, cy + dy, hw * 2 + 1, 1, c);
    }
}

// One row at a time: find where the row crosses the edges, sort those, and fill between
// each pair (in, out, in, out ...).
void gfx_poly(const float *xs, const float *ys, int n, u32 c) {
    float top = ys[0], bot = ys[0];
    for (int i = 1; i < n; i++) { if (ys[i] < top) top = ys[i]; if (ys[i] > bot) bot = ys[i]; }
    int w, h;
    gfx_size(&w, &h);
    if (top < 0) top = 0;
    if (bot > h) bot = (float)h;
    for (int y = (int)top; y <= (int)bot; y++) {
        float cross[32], fy = y + 0.5f;
        int nc = 0;
        for (int i = 0, j = n - 1; i < n; j = i++)
            if ((ys[i] <= fy) != (ys[j] <= fy) && nc < 32)
                cross[nc++] = xs[j] + (fy - ys[j]) * (xs[i] - xs[j]) / (ys[i] - ys[j]);
        for (int a = 1; a < nc; a++)
            for (int b = a; b > 0 && cross[b] < cross[b - 1]; b--) { float t = cross[b]; cross[b] = cross[b - 1]; cross[b - 1] = t; }
        for (int a = 0; a + 1 < nc; a += 2) gfx_rect((int)cross[a], y, (int)cross[a + 1] - (int)cross[a] + 1, 1, c);
    }
}
void gfx_triangle(float x0, float y0, float x1, float y1, float x2, float y2, u32 c) {
    float xs[3] = { x0, x1, x2 }, ys[3] = { y0, y1, y2 };
    gfx_poly(xs, ys, 3, c);
}
void gfx_star(int cx, int cy, int r, float turn, u32 c) {
    float xs[10], ys[10];
    for (int i = 0; i < 10; i++) {
        float a = -1.5708f + turn + i * 0.6283185f, rr = i % 2 ? r * 0.45f : r;
        xs[i] = cx + rr * (float)m_cos(a); ys[i] = cy + rr * (float)m_sin(a);
    }
    gfx_poly(xs, ys, 10, c);
}
void gfx_heart(int cx, int cy, int r, u32 c) {
    gfx_oval(cx - r / 2, cy - r / 4, r / 2 + 1, r / 2 + 1, c);
    gfx_oval(cx + r / 2, cy - r / 4, r / 2 + 1, r / 2 + 1, c);
    gfx_triangle(cx - r * 0.98f, cy - r * 0.05f, cx + r * 0.98f, cy - r * 0.05f, (float)cx, (float)cy + r, c);
}
// A line drawn as a row of round dots, so its ends and bends look smooth.
void gfx_thick_line(float x0, float y0, float x1, float y1, int width, u32 c) {
    float dx = x1 - x0, dy = y1 - y0;
    int steps = (int)m_sqrt(dx * dx + dy * dy) + 1, r = width / 2;
    for (int i = 0; i <= steps; i++) {
        float t = (float)i / steps;
        int x = (int)(x0 + dx * t), y = (int)(y0 + dy * t);
        if (r < 1) gfx_rect(x, y, width > 0 ? width : 1, width > 0 ? width : 1, c);
        else gfx_oval(x, y, r, r, c);
    }
}

// ---------------------------------------------------------------- text
void gfx_text_shadow(int x, int y, int scale, u32 c, const char *s) {
    gfx_text(x + scale, y + scale, scale, 0, s);
    gfx_text(x, y, scale, c, s);
}
void gfx_text_center(int cx, int y, int scale, u32 c, const char *s) {
    gfx_text_shadow(cx - gfx_text_width(s, scale) / 2, y, scale, c, s);
}
int gfx_ask(int cx, int cy, int scale, const char *big, u32 color, const char *small) {
    int w, h;
    gfx_size(&w, &h);
    if (cx < 0) cx = w / 2;
    if (cy < 0) cy = h / 2;
    sound_wait();
    gfx_text_center(cx, cy - 50, scale, color, big);
    gfx_text_center(cx, cy + 30, 2, 0xffffff, small);
    gfx_show();
    sleep_ms(500);                          // so a key still held from the game doesn't count
    while (pollkey() >= 0);
    for (;;) {
        int k = getkey();
        if (k == ' ' || k == '\r') return 1;
        if (k == 'q' || k == 'Q' || k == K_ESC || k == CTRL('c')) return 0;
    }
}

// ---------------------------------------------------------------- colours and chance
const u32 gfx_bright[8] = { 0xff3b3b, 0xff9f1a, 0xffd700, 0x3ccf4e, 0x1e9bff, 0x8a5cff, 0xff5cc8, 0x00c8c8 };
static u64 seed;
int gfx_rand(int n) {
    if (!seed) seed = time_us() | 1;
    seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
    return n > 0 ? (int)(seed % (u64)n) : 0;
}
float gfx_frand(float lo, float hi) { return lo + (hi - lo) * gfx_rand(10000) / 10000.0f; }
u32 gfx_any_bright(void) { return gfx_bright[gfx_rand(8)]; }

// ---------------------------------------------------------------- sparks
enum { MAXSPARK = 800 };
static struct { float x, y, vx, vy; int life; u32 c; } spark[MAXSPARK];

void sparks_add(float x, float y, int n, float speed, u32 c) {
    for (int i = 0; i < MAXSPARK && n > 0; i++) {
        if (spark[i].life > 0) continue;
        float a = gfx_frand(0, 6.2831853f), v = gfx_frand(0.25f, 1) * speed;
        spark[i].x = x; spark[i].y = y;
        spark[i].vx = v * (float)m_cos(a); spark[i].vy = v * (float)m_sin(a);
        spark[i].life = 40 + gfx_rand(40);
        spark[i].c = c ? c : gfx_any_bright();
        n--;
    }
}
void sparks_step(float gravity) {
    for (int i = 0; i < MAXSPARK; i++) {
        if (spark[i].life <= 0) continue;
        spark[i].life--;
        spark[i].x += spark[i].vx; spark[i].y += spark[i].vy;
        spark[i].vy += gravity; spark[i].vx *= 0.98f;
    }
}
void sparks_draw(int size) {
    for (int i = 0; i < MAXSPARK; i++) {
        if (spark[i].life <= 0) continue;
        int r = spark[i].life > 20 ? size : size * 2 / 3 + 1;    // smaller as they fade
        gfx_rect((int)spark[i].x - r / 2, (int)spark[i].y - r / 2, r, r, spark[i].c);
    }
}
void sparks_clear(void) { for (int i = 0; i < MAXSPARK; i++) spark[i].life = 0; }

// ---------------------------------------------------------------- snow
enum { MAXFLAKE = 400 };
static struct { float x, y, v; } flake[MAXFLAKE];
static int nflakes, snow_w, snow_bottom, snow_t;

void snow_start(int n, int w, int bottom, float speed) {
    nflakes = n < MAXFLAKE ? n : MAXFLAKE;
    snow_w = w; snow_bottom = bottom;
    for (int i = 0; i < nflakes; i++) {
        flake[i].x = (float)gfx_rand(w); flake[i].y = (float)gfx_rand(bottom);
        flake[i].v = speed * gfx_frand(0.6f, 1.6f);
    }
}
void snow_step(float wind) {
    snow_t++;
    for (int i = 0; i < nflakes; i++) {
        flake[i].y += flake[i].v;
        flake[i].x += wind + (float)m_sin((snow_t + i * 7) * 0.03f) * flake[i].v * 0.4f;
        if (flake[i].x < 0) flake[i].x += snow_w;
        if (flake[i].x >= snow_w) flake[i].x -= snow_w;
        if (flake[i].y > snow_bottom) { flake[i].y = -5; flake[i].x = (float)gfx_rand(snow_w); }
    }
}
void snow_draw(int size, u32 c) {
    for (int i = 0; i < nflakes; i++) {
        int r = size * (i % 3 + 1) / 2;
        if (r < 1) r = 1;
        gfx_rect((int)flake[i].x, (int)flake[i].y, r, r, c);
    }
}

// ---------------------------------------------------------------- sound
enum { TUNES = 8, TUNE_LEN = 96 };
static short tune_buf[TUNES][TUNE_LEN];
static int tune_next;
// A tune that is playing must not be written over, so buffers are handed out in turn.
short *tune_new(void) {
    short *t = tune_buf[tune_next];
    tune_next = (tune_next + 1) % TUNES;
    t[0] = t[1] = 0;
    return t;
}
int scale_hz(int i) {                       // C major pentatonic, from middle C up
    static const short hz[] = { 262, 294, 330, 392, 440, 523, 587, 659, 784, 880, 1047, 1175, 1319, 1568, 1760 };
    if (i < 0) i = 0;
    return hz[i % 15];
}
void beep(int hz, int ms) {
    short *t = tune_new();
    t[0] = (short)hz; t[1] = (short)ms; t[2] = t[3] = 0;
    sound_play(t);
}
void sound_slide(int from_hz, int to_hz, int ms) {
    short *t = tune_new();
    int steps = ms / 10;
    if (steps > TUNE_LEN / 2 - 1) steps = TUNE_LEN / 2 - 1;
    if (steps < 1) steps = 1;
    for (int i = 0; i < steps; i++) {
        t[i * 2] = (short)(from_hz + (to_hz - from_hz) * i / steps);
        t[i * 2 + 1] = (short)(ms / steps);
    }
    t[steps * 2] = t[steps * 2 + 1] = 0;
    sound_play(t);
}
// The speaker only plays square waves; hopping between random low notes every few
// milliseconds sounds like a rumble.
void sound_noise(int lo_hz, int hi_hz, int ms) {
    short *t = tune_new();
    int steps = ms / 6;
    if (steps > TUNE_LEN / 2 - 1) steps = TUNE_LEN / 2 - 1;
    if (steps < 1) steps = 1;
    for (int i = 0; i < steps; i++) {
        int top = hi_hz - (hi_hz - lo_hz) * i / steps;          // it falls as it dies away
        t[i * 2] = (short)(lo_hz + gfx_rand(top - lo_hz + 1));
        t[i * 2 + 1] = (short)(ms / steps);
    }
    t[steps * 2] = t[steps * 2 + 1] = 0;
    sound_play(t);
}

// ---------------------------------------------------------------- 3D wireframe
void cam_set(Camera *cam, float x, float y, float z, float yaw, float focal, int cx, int cy) {
    cam->x = x; cam->y = y; cam->z = z; cam->yaw = yaw; cam->focal = focal; cam->cx = cx; cam->cy = cy;
    cam->s = (float)m_sin(yaw); cam->c = (float)m_cos(yaw);
}
Vec3 cam_view(const Camera *cam, Vec3 p) {
    float dx = p.x - cam->x, dz = p.z - cam->z;
    Vec3 v = { dx * cam->c - dz * cam->s, p.y - cam->y, dx * cam->s + dz * cam->c };
    return v;
}
enum { NEAR_Z = 1 };
static void put(const Camera *cam, Vec3 v, int *sx, int *sy) {
    *sx = cam->cx + (int)(v.x * cam->focal / v.z);
    *sy = cam->cy - (int)(v.y * cam->focal / v.z);
}
int cam_project(const Camera *cam, Vec3 p, int *sx, int *sy) {
    Vec3 v = cam_view(cam, p);
    if (v.z < NEAR_Z) return 0;
    put(cam, v, sx, sy);
    return 1;
}
void line3d(const Camera *cam, Vec3 a, Vec3 b, u32 c) {
    Vec3 p = cam_view(cam, a), q = cam_view(cam, b);
    if (p.z < NEAR_Z && q.z < NEAR_Z) return;
    if (p.z < NEAR_Z || q.z < NEAR_Z) {     // cut it where it crosses the near plane
        float t = (NEAR_Z - p.z) / (q.z - p.z);
        Vec3 m = { p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t, (float)NEAR_Z };
        if (p.z < NEAR_Z) p = m; else q = m;
    }
    int x0, y0, x1, y1;
    put(cam, p, &x0, &y0);
    put(cam, q, &x1, &y1);
    // Far off the picture: skip (gfx_line clips each dot, but huge lines would take long).
    if ((x0 < -4000 && x1 < -4000) || (x0 > 8000 && x1 > 8000) || (y0 < -4000 && y1 < -4000) || (y0 > 8000 && y1 > 8000)) return;
    if (x0 < -20000 || x0 > 20000 || x1 < -20000 || x1 > 20000 || y0 < -20000 || y0 > 20000 || y1 < -20000 || y1 > 20000) return;
    gfx_line(x0, y0, x1, y1, c);
}
void model_draw(const Camera *cam, const Model *m, float x, float y, float z, float yaw, float scale, u32 c) {
    float s = (float)m_sin(yaw), co = (float)m_cos(yaw);
    for (int i = 0; i < m->ne; i++) {
        const float *a = &m->v[m->e[i * 2] * 3], *b = &m->v[m->e[i * 2 + 1] * 3];
        Vec3 p = { x + (a[0] * co + a[2] * s) * scale, y + a[1] * scale, z + (-a[0] * s + a[2] * co) * scale };
        Vec3 q = { x + (b[0] * co + b[2] * s) * scale, y + b[1] * scale, z + (-b[0] * s + b[2] * co) * scale };
        line3d(cam, p, q, c);
    }
}

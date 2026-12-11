// play: a game for very small children. Every key does something happy, and nothing can
// go wrong: no score, no timer, no losing.
//
//   a letter     the letter, big and bright, with a word for it and its own note
//   a number     that many balloons float up, counted with beeps
//   Space        fireworks
//   arrows       Pip the penguin waddles (up hops) to catch the twinkling stars;
//                ten stars and the sky fills with fireworks
//   anything     else: a bright shape pops up
//
// Little hands hit q and Esc all the time, so those don't quit. A grown-up quits by typing
// the word bye.
#include "game.h"
#include "pip.h"

ABOUT("", "a game for little kids: press any key (type bye to quit)")

enum { MAXL = 6, MAXB = 40, MAXSH = 12, STARS = 3 };

typedef struct { char s[3]; const char *word; int x, y, age, scale; u32 c; } Letter;
typedef struct { float x, y, vy, phase; int n, alive; u32 c; } Balloon;
typedef struct { int kind, x, y, age, size; u32 c; } Shape;
typedef struct { float x, y; int alive, wait; } Star;

static Letter letter[MAXL];
static int nletters;
static Balloon balloon[MAXB];
static Shape shape[MAXSH];
static Star star[STARS];

static int W, H, ground, frame_no, caught;
static float S;                             // the picture's size: 1 when it's 800 pixels high
static u32 *pic, *bg;
static float pip_x, pip_y, pip_vx, pip_vy;  // pip_y: how high Pip's feet are off the ground
static int pip_face = 1, pip_glide, pip_blink, pip_hop;
static char typed[3];                       // the last three letters, to spot "bye"

static const char *words[26] = {
    "APPLE", "BALL", "CAT", "DOG", "EGG", "FISH", "GOAT", "HAT", "ICE", "JAM", "KITE", "LION",
    "MOON", "NEST", "OWL", "PIG", "QUEEN", "RAIN", "SUN", "TREE", "UP", "VAN", "WHALE", "FOX",
    "YAK", "ZOO" };

// ---------------------------------------------------------------- sounds
static void note(int i) {               // a note from the happy scale, with a little ping on top
    short *t = tune_new();
    t[0] = (short)scale_hz(i); t[1] = 140; t[2] = (short)(scale_hz(i) * 2); t[3] = 40; t[4] = t[5] = 0;
    sound_play(t);
}
static void count_beeps(int n) {            // one beep per balloon, going up the scale
    short *t = tune_new();
    int k = 0;
    for (int i = 0; i < n; i++) { t[k++] = (short)scale_hz(i + 2); t[k++] = 170; t[k++] = 0; t[k++] = 90; }
    t[k++] = 0; t[k] = 0;
    sound_play(t);
}
static const short S_BOOM[]  = { 180, 30, 140, 30, 220, 20, 120, 40, 90, 60, 0, 0 };
static const short S_HOP[]   = { 400, 30, 600, 30, 800, 30, 0, 0 };
static const short S_BOOP[]  = { 300, 60, 200, 60, 0, 0 };
static const short S_STAR[]  = { 1047, 60, 1319, 60, 1568, 60, 2093, 120, 0, 0 };
static const short S_YAY[]   = { 523, 120, 659, 120, 784, 120, 1047, 240, 784, 120, 1047, 400, 0, 0 };
static const short S_BYE[]   = { 784, 150, 659, 150, 523, 300, 0, 0 };
static const short S_HELLO[] = { 523, 150, 659, 150, 784, 300, 0, 0 };

// ---------------------------------------------------------------- shapes
static int scaled(float v) { return (int)(v * S); }

static void triangle(int cx, int cy, int r, u32 c) {   // pointing up
    gfx_triangle((float)cx, (float)cy - r, (float)cx + r, cy + r * 0.8f, (float)cx - r, cy + r * 0.8f, c);
}
static void text(int x, int y, int sc, u32 c, const char *s) {   // with a soft shadow
    int d = sc / 3 + 1;
    gfx_text(x + d, y + d, sc, 0x305070, s);
    gfx_text(x, y, sc, c, s);
}

// ---------------------------------------------------------------- things happening
static void firework(void) {
    float x = W * 0.15f + rnd(W * 7 / 10), y = H * 0.12f + rnd(H * 35 / 100);
    sparks_add(x, y, 70, 5 * S, rnd(3) ? gfx_any_bright() : 0);
    sound_play(S_BOOM);
}

static void show_letter(int ch) {
    if (nletters == MAXL) { for (int i = 1; i < MAXL; i++) letter[i - 1] = letter[i]; nletters--; }
    Letter *l = &letter[nletters++];
    l->s[0] = (char)ch; l->s[1] = 0;
    l->word = ch >= 'A' && ch <= 'Z' ? words[ch - 'A'] : 0;
    l->scale = scaled(ch >= '0' && ch <= '9' ? 26 : 24);
    l->x = W / 2 + (rnd(2) ? 1 : -1) * rnd(W / 4);
    l->y = H * 30 / 100 + rnd(H / 10);
    l->age = 0;
    l->c = gfx_any_bright();
    for (int i = 0; i < nletters - 1; i++) if (letter[i].age < 120) letter[i].age = 120;   // older ones go away
}

static void balloons(int n) {
    for (int k = 0; k < n; k++)
        for (int i = 0; i < MAXB; i++)
            if (!balloon[i].alive) {
                float gap = (float)W / (n + 1);
                balloon[i] = (Balloon){ gap * (k + 1), (float)H + scaled(60) + rnd(scaled(40)) + k * scaled(14),
                                        -(1.3f + rnd(50) / 100.0f) * S, rnd(628) / 100.0f, k + 1, 1, gfx_bright[k % 8] };
                break;
            }
    count_beeps(n);
}

static void pop_shape(void) {
    for (int i = 0; i < MAXSH; i++)
        if (shape[i].age <= 0 || shape[i].age > 100) {
            shape[i] = (Shape){ rnd(4), scaled(80) + rnd(W - scaled(160)), scaled(100) + rnd(ground - scaled(260)), 1,
                                scaled(50 + rnd(40)), gfx_any_bright() };
            break;
        }
    note(rnd(13));
}

static void place_star(Star *s) {
    float pip_h = 16 * S * 0.16f * 800 / 16;    // Pip's height in pixels
    int third = (int)(s - star), w = (W - scaled(160)) / STARS;     // each star keeps to its own part
    s->x = scaled(80) + third * w + rnd(w);
    s->y = ground - pip_h * 0.5f - rnd((int)(H * 0.2f));
    s->alive = 1;
}

// ---------------------------------------------------------------- the background
static void paint_background(void) {
    for (int y = 0; y < H; y++) {                       // the sky: blue at the top, pale below
        int t = y * 255 / H;
        u32 c = (u32)(90 + t / 3) << 16 | (u32)(170 + t / 5) << 8 | (u32)(245 - t / 20);
        gfx_rect(0, y, W, 1, c);
    }
    gfx_oval(W - scaled(130), scaled(120), scaled(60), scaled(60), 0xfff4a0);   // the sun
    gfx_oval(W - scaled(130), scaled(120), scaled(48), scaled(48), 0xffe45a);
    for (int i = 0; i < 4; i++) {                       // fluffy clouds
        int cx = W * (i * 2 + 1) / 9 + rnd(scaled(40)), cy = scaled(70 + rnd(90));
        gfx_oval(cx, cy, scaled(60), scaled(26), 0xffffff);
        gfx_oval(cx - scaled(40), cy + scaled(8), scaled(40), scaled(20), 0xffffff);
        gfx_oval(cx + scaled(45), cy + scaled(6), scaled(42), scaled(20), 0xffffff);
    }
    for (int i = 0; i < 5; i++)                         // snowy hills
        gfx_oval(W * i / 4 + rnd(scaled(80)), ground + scaled(20), W / 5 + rnd(W / 10), scaled(90 + rnd(60)), i % 2 ? 0xe4f0fa : 0xd4e6f6);
    gfx_rect(0, ground, W, H - ground, 0xf4f9ff);       // the snow Pip walks on
    gfx_rect(0, ground, W, scaled(4), 0xffffff);
    for (int i = 0; i < 40; i++) gfx_rect(rnd(W), ground + scaled(10) + rnd(H - ground - scaled(14)), scaled(6), scaled(2), 0xdce8f4);
    gfx_text(scaled(12), H - scaled(18), 2, 0xb8c8d8, "GROWN-UPS: TYPE BYE TO QUIT");
    memcpy(bg, pic, (u64)W * H * 4);
}

// ---------------------------------------------------------------- each frame
static void update(void) {
    frame_no++;
    // Pip glides a little while after each arrow press, and hops back down to the snow.
    if (pip_glide) { pip_glide--; pip_x += pip_vx; }
    float half = 8 * 0.16f * 800 / 16 * S;
    if (pip_x < half) pip_x = half;
    if (pip_x > W - half) pip_x = W - half;
    if (pip_hop) {
        pip_y += pip_vy; pip_vy -= 0.9f * S;
        if (pip_y <= 0) { pip_y = 0; pip_hop = 0; }
    }
    if (pip_blink) pip_blink--;
    // Stars: catch them by touching them.
    float pip_h = 16 * 0.16f * 800 / 16 * S, pcx = pip_x, pcy = ground - pip_y - pip_h / 2;
    for (int i = 0; i < STARS; i++) {
        Star *s = &star[i];
        if (!s->alive) { if (--s->wait <= 0) place_star(s); continue; }
        float dx = s->x - pcx, dy = s->y - pcy;
        if (dx * dx + dy * dy < (pip_h * 0.6f) * (pip_h * 0.6f)) {
            s->alive = 0; s->wait = 60 + rnd(80);
            sparks_add(s->x, s->y, 30, 3 * S, 0xffe040);
            caught++;
            if (caught >= 10) {             // ten stars: a big celebration
                caught = 0;
                for (int k = 0; k < 6; k++) firework();
                sound_play(S_YAY);
            } else sound_play(S_STAR);
        }
    }
    for (int i = 0; i < nletters; i++) letter[i].age++;
    while (nletters && letter[0].age > 140) { for (int i = 1; i < nletters; i++) letter[i - 1] = letter[i]; nletters--; }
    for (int i = 0; i < MAXB; i++) {
        Balloon *b = &balloon[i];
        if (!b->alive) continue;
        b->y += b->vy; b->phase += 0.05f;
        if (b->y < -scaled(160)) b->alive = 0;
    }
    sparks_step(0.06f * S);
    for (int i = 0; i < MAXSH; i++) if (shape[i].age > 0 && ++shape[i].age > 100) shape[i].age = 0;
    snow_step(0);
}

static void draw(void) {
    memcpy(pic, bg, (u64)W * H * 4);
    snow_draw(scaled(4), 0xffffff);
    // Shapes grow in, wobble, and shrink away.
    for (int i = 0; i < MAXSH; i++) {
        Shape *s = &shape[i];
        if (s->age <= 0) continue;
        int r = s->age < 8 ? s->size * s->age / 8 : s->age > 85 ? s->size * (100 - s->age) / 15 : s->size;
        r += (int)(m_sin(s->age * 0.3f) * s->size * 0.05f);
        if (s->kind == 0) gfx_oval(s->x, s->y, r, r, s->c);
        if (s->kind == 1) gfx_rect(s->x - r * 8 / 10, s->y - r * 8 / 10, r * 16 / 10, r * 16 / 10, s->c);
        if (s->kind == 2) triangle(s->x, s->y, r, s->c);
        if (s->kind == 3) gfx_heart(s->x, s->y, r, s->c);
    }
    // Balloons, with a shine, a knot and a wavy string, numbered so you can count them.
    for (int i = 0; i < MAXB; i++) {
        Balloon *b = &balloon[i];
        if (!b->alive) continue;
        int x = (int)(b->x + m_sin(b->phase) * scaled(10)), y = (int)b->y, rx = scaled(38), ry = scaled(48);
        for (int k = 0; k < scaled(90); k += 2)
            gfx_rect(x + (int)(m_sin(b->phase * 2 + k * 0.08f) * scaled(5)), y + ry + k, scaled(2) + 1, 2, 0x606878);
        triangle(x, y + ry + scaled(2), scaled(7), b->c);
        gfx_oval(x, y, rx, ry, b->c);
        gfx_oval(x - rx / 3, y - ry / 3, rx / 5, ry / 4, 0xffffff);
        char n[4];
        num(n, b->n);
        int sc = scaled(5);
        gfx_text(x - gfx_text_width(n, sc) / 2, y - 7 * sc / 2, sc, 0xffffff, n);
    }
    // Stars twinkle and turn.
    for (int i = 0; i < STARS; i++) {
        Star *s = &star[i];
        if (!s->alive) continue;
        int r = scaled(30) + (int)(m_sin(frame_no * 0.15f + i) * scaled(4));
        gfx_star((int)s->x, (int)s->y, r + scaled(5), frame_no * 0.02f + i, 0xfff8c0);
        gfx_star((int)s->x, (int)s->y, r, frame_no * 0.02f + i, 0xffd000);
    }
    // Pip.
    Penguin p;
    p.unit = 0.16f * 800 / 16 * S;
    p.x = (int)(pip_x - 8 * p.unit);
    p.y = (int)(ground - pip_y - 16 * p.unit);
    p.face = pip_face; p.flip = 0;
    p.flipper_up = pip_hop;
    p.waddle = pip_glide && (frame_no / 5) % 2;
    p.eyes_shut = pip_blink > 0 || frame_no % 160 < 5;
    p.flap = (pip_glide || pip_hop) ? (frame_no / 4) % 2 * 0.8f : 0;
    p.scarf = 0xe02c3c; p.scarf_dark = 0xa01c2c;
    gfx_oval((int)pip_x, ground + scaled(4), (int)(7 * p.unit), (int)(1.5f * p.unit), 0xc8d8e8);   // shadow
    draw_penguin(&p);
    // Letters and numbers: pop in big, then shrink away. The word goes under the letter.
    for (int i = 0; i < nletters; i++) {
        Letter *l = &letter[i];
        int sc = l->age < 6 ? l->scale * (l->age + 4) / 10 : l->age > 120 ? l->scale * (140 - l->age) / 20 : l->scale;
        if (sc < 1) continue;
        int w = gfx_text_width(l->s, sc);
        text(l->x - w / 2, l->y - 7 * sc / 2, sc, l->c, l->s);
        if (l->word && l->age > 4 && l->age <= 120) {
            int ws = scaled(7);
            text(l->x - gfx_text_width(l->word, ws) / 2, l->y + 4 * sc + scaled(10), ws, 0x283c60, l->word);
        }
    }
    sparks_draw(scaled(5));
    // The stars caught so far, along the top.
    for (int i = 0; i < 10; i++)
        gfx_star(scaled(30) + i * scaled(40), scaled(30), scaled(15), 0, i < caught ? 0xffd000 : 0xc8d8f0);
}

static void key(int k) {
    if (k >= 'a' && k <= 'z') k -= 32;
    if (k >= 'A' && k <= 'Z') {
        typed[0] = typed[1]; typed[1] = typed[2]; typed[2] = (char)k;
        show_letter(k);
        note(k - 'A');
        return;
    }
    typed[2] = 0;
    if (k >= '0' && k <= '9') {
        int n = k == '0' ? 10 : k - '0';
        char s[4];
        num(s, n);
        show_letter(s[0]);
        if (n == 10) { letter[nletters - 1].s[0] = '1'; letter[nletters - 1].s[1] = '0'; letter[nletters - 1].s[2] = 0; }
        balloons(n);
        return;
    }
    if (k == ' ') { firework(); return; }
    if (k == K_LEFT || k == K_RIGHT) {
        pip_face = k == K_RIGHT ? 1 : -1;
        pip_vx = pip_face * 7 * S;
        pip_glide = 18;
        return;
    }
    if (k == K_UP) { if (!pip_hop) { pip_hop = 1; pip_vy = 19 * S; sound_play(S_HOP); } return; }
    if (k == K_DOWN) { pip_blink = 20; sound_play(S_BOOP); return; }
    pop_shape();
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!(pic = gfx_start(&W, &H))) { print("play: this screen has no pixel graphics\n"); return 1; }
    if (!(bg = alloc_big((u64)W * H * 4))) { gfx_end(); print("play: not enough memory\n"); return 1; }
    S = H / 800.0f;
    ground = H * 84 / 100;
    paint_background();
    pip_x = W / 2.0f;
    snow_start(120, W, ground, 1.3f * S);
    for (int i = 0; i < STARS; i++) place_star(&star[i]);
    sound_play(S_HELLO);
    for (;;) {
        int k;
        while ((k = pollkey()) >= 0) key(k);
        if (typed[0] == 'B' && typed[1] == 'Y' && typed[2] == 'E') break;
        update();
        draw();
        gfx_show();
        wait_frame(25);
    }
    draw();
    text(W / 2 - gfx_text_width("BYE BYE!", scaled(14)) / 2, H / 3, scaled(14), 0xff5cc8, "BYE BYE!");
    gfx_show();
    sound_play(S_BYE);
    sound_wait();
    sleep_ms(600);
    gfx_end();
    return 0;
}

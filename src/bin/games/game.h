// game.h: what the games share. A board of squares on the text screen (each square is two
// characters wide, since characters are tall and thin), drawing, colors, random numbers,
// steady timing, and best scores kept in /home/.<game>.
//
// Colors are 16 text colors: foreground | background << 4.
//   0 black 1 blue 2 green 3 cyan 4 red 5 magenta 6 brown 7 grey
//   8 dark grey 9 light blue 10 light green 11 light cyan 12 light red 13 pink 14 yellow 15 white
#pragma once
#include "../../lib.h"
#include "../../gfx.h"
#pragma clang diagnostic ignored "-Wunused-function"   // not every game uses every helper

// One exit path even for early failures: firmware must own the keyboard again before
// UEFI unloads this image. Graphics cleanup also calls keys_end (which is idempotent).
EFI_STATUS game_main(EFI_HANDLE image, SYSTEM_TABLE *st);
EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    EFI_STATUS result = game_main(image, st);
    keys_end();
    return result;
}
static int game_init(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 0;
    keys_begin("auto");
    return 1;
}
#define efi_main game_main
#define prog_init game_init

static int game_axis(int negative, int positive, int letter_negative, int letter_positive) {
    return (key_held(positive) || (letter_positive && key_held(letter_positive))) -
           (key_held(negative) || (letter_negative && key_held(letter_negative)));
}

// Firmware fonts are small. Characters that are safe to use: the full block, the light shade,
// the triangles, the arrows and the box-drawing lines. (Half blocks like ▐ are often missing.)
#define FULL  0x2588                        // █
#define SHADE 0x2591                        // ░
#define BALL_L 0x25c4                       // ◄  together these two make a small diamond: a ball
#define BALL_R 0x25ba                       // ►

static int GW, GH;                          // the board, in squares
static int OX, OY;                          // where its top-left square is on the screen

// Random numbers (xorshift): rnd(6) is 0..5.
static u64 seed_;
static int rnd(int n) {
    if (!seed_) seed_ = time_us() * 2654435761u + ticks_ms() + 1;
    seed_ ^= seed_ << 13; seed_ ^= seed_ >> 7; seed_ ^= seed_ << 17;
    return (int)(seed_ % (u64)n);
}

// Draws one square: two characters in one color.
static void cell(int x, int y, int color, CHAR16 a, CHAR16 b) {
    con_goto(OX + x * 2, OY + y);
    con_attr(color);
    putw(a); putw(b);
}
static void block(int x, int y, int color) { cell(x, y, color, FULL, FULL); }
static void blank(int x, int y) { cell(x, y, 0x07, ' ', ' '); }

// Text at a square's position (x may be fractional squares: it is in characters here).
static void text_at(int col, int row, int color, const char *s) {
    con_goto(OX + col, OY + row);
    con_attr(color);
    puts_(s);
    con_attr(0x07);
}

// The line under the board, for the score.
static void status_line(const char *s) {
    con_goto(OX - 1, OY + GH + 1);
    con_attr(0x0f);
    puts_(s);
    con_attr(0x07);
    for (int i = slen(s); i < GW * 2 + 2; i++) putch(' ');
}

// Numbers to text, for status lines: num(buf, 120) -> "120".
static char *num(char *buf, int v) {
    char r[12]; int k = 0, n = 0;
    if (v < 0) { buf[n++] = '-'; v = -v; }
    do { r[k++] = '0' + v % 10; v /= 10; } while (v);
    while (k) buf[n++] = r[--k];
    buf[n] = 0;
    return buf;
}

// Clears the screen and draws a border around a board of up to w x h squares, with a title.
// Returns 0 if the screen is too small.
static int game_start(int w, int h, const char *title) {
    int cols, rows;
    con_size(&cols, &rows);
    GW = w < (cols - 2) / 2 ? w : (cols - 2) / 2;
    GH = h < rows - 3 ? h : rows - 3;
    if (GW < 10 || GH < 10) return 0;
    OX = (cols - GW * 2) / 2;
    OY = 1;
    con_cursor(0);
    con_attr(0x07);
    con_clear();
    con_attr(0x08);
    con_goto(OX - 1, OY - 1);
    putw(0x250c); for (int i = 0; i < GW * 2; i++) putw(0x2500); putw(0x2510);
    for (int y = 0; y < GH; y++) { con_goto(OX - 1, OY + y); putw(0x2502); con_goto(OX + GW * 2, OY + y); putw(0x2502); }
    con_goto(OX - 1, OY + GH);
    putw(0x2514); for (int i = 0; i < GW * 2; i++) putw(0x2500); putw(0x2518);
    text_at(GW - slen(title) / 2 - 1, -1, 0x0e, title);
    return 1;
}
static void game_end(void) {
    keys_end();
    con_attr(0x07);
    con_clear();
    con_cursor(1);
}

// Steady speed: wait_frame(30) returns 30 ms after it last returned, however long the
// drawing took in between, so the game runs at the same speed on any computer. While it
// waits it keeps the sound going, a few milliseconds at a time, so notes keep their length.
static u64 next_frame_;
static void wait_frame(int ms) {
    keys_poll();
    flush();
    sound_tick();
    u64 now = time_us();
    if (!next_frame_ || next_frame_ + 200000 < now) next_frame_ = now;   // first frame, or after a pause
    next_frame_ += (u64)ms * 1000;
    while ((now = time_us()) < next_frame_) {
        u64 left = (next_frame_ - now) / 1000;
        sleep_ms(left < 5 ? (left ? left : 1) : 5);
        sound_tick();
        keys_poll();
    }
}

// Keys that quit any game.
static int is_quit(int k) { return k == 'q' || k == 'Q' || k == K_ESC || k == CTRL('c'); }
// m turns the sound off and on, in every game. Returns 1 if k was m.
static int is_mute(int k) {
    if (k != 'm' && k != 'M') return 0;
    sound_muted = !sound_muted;
    sound_stop();
    return 1;
}

// Pixel games: a big message and a small one in the middle of the picture, until Space or
// Enter (1) or q / Esc (0). The frame clock starts over, so the game doesn't rush to catch up.
static int ask(const char *big, u32 color, const char *small) {
    int r = gfx_ask(-1, -1, 6, big, color, small);
    next_frame_ = 0;
    return r;
}

// Pauses until a key; returns 0 if that key was a quit key.
static int pause_game(void) {
    sound_stop();                           // a note left on would hum until a key comes
    status_line(" paused: any key goes on, q quits");
    flush();
    int k = getkey();
    next_frame_ = 0;
    return !is_quit(k);
}

// Best scores live in /home/.<name> (ls hides names that start with a dot).
static int load_best(const char *name) {
    char path[40] = "/home/.";
    scat(path, name);
    UINTN n;
    char *t = read_file(path, &n);
    int v = 0;
    if (t) { for (char *p = t; *p >= '0' && *p <= '9'; p++) v = v * 10 + *p - '0'; free(t); }
    return v;
}
static void save_best(const char *name, int v) {
    char path[40] = "/home/.", t[12];
    scat(path, name);
    num(t, v);
    write_file(path, t, slen(t));
}

// "GAME OVER" (or any message) in the middle of the board. Returns 1 to play again.
static int game_over(const char *message, int score) {
    char line[60], n[12];
    scpy(line, " "); scat(line, message); scat(line, "  score "); scat(line, num(n, score)); scat(line, " ");
    text_at(GW - slen(line) / 2, GH / 2 - 1, 0x4f, line);
    text_at(GW - 12, GH / 2, 0x70, " Space: again   q: quit ");
    flush();
    sound_wait();                           // let the last sound finish
    sleep_ms(500);                          // so keys pressed in the last moment don't count
    while (pollkey() >= 0);
    for (;;) {
        int k = getkey();
        if (k == ' ' || k == '\r' || k == '\n') return 1;
        if (is_quit(k)) return 0;
    }
}

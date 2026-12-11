// snake: the classic game. Steer with the arrow keys (or W A S D), eat the food, don't hit
// the walls or yourself. Every bite makes you longer and a little faster.
// Each square of the board is two characters wide, because characters are tall and thin.
#include "game.h"

ABOUT("", "the snake game (arrow keys or WASD, p = pause, m = sound, q = quit)")

enum { MAXW = 120, MAXH = 60 };
static int W, H;                            // board size in squares
static u8 board[MAXH][MAXW];                // 1 where the snake is
static int sx[MAXW * MAXH], sy[MAXW * MAXH];// the snake's squares, kept in a ring
static int head, len;                       // where the head is in the ring, and how long it is
static int fx, fy;                          // the food
static int score, best;

// Squares on the screen: the board starts at column 1, row 1, inside a border.
static void square(int x, int y, int color, CHAR16 a, CHAR16 b) {
    con_goto(1 + x * 2, 1 + y);
    con_attr(color);
    putw(a); putw(b);
}
static void status(void) {
    con_goto(0, H + 2);
    con_attr(0x0f);
    print(" score %d   best %d   ", score, best);
    con_attr(0x08);
    print("arrows/WASD move  p pause  m sound  q quit ");
    con_attr(0x07);
    flush();
}

static void border(void) {
    con_attr(0x08);
    con_goto(0, 0);
    putw(0x250c); for (int i = 0; i < W * 2; i++) putw(0x2500); putw(0x2510);
    for (int y = 0; y < H; y++) { con_goto(0, y + 1); putw(0x2502); con_goto(W * 2 + 1, y + 1); putw(0x2502); }
    con_goto(0, H + 1);
    putw(0x2514); for (int i = 0; i < W * 2; i++) putw(0x2500); putw(0x2518);
}

static void place_food(void) {
    do { fx = rnd(W); fy = rnd(H); } while (board[fy][fx]);
    square(fx, fy, 0x0c, 0x2588, 0x2588);
}

// One game. Returns 0 if the player quit, 1 to play again.
static int play(void) {
    memset(board, 0, sizeof board);
    con_clear();
    border();
    len = 3; head = 0; score = 0;
    int dx = 1, dy = 0;
    for (int i = 0; i < len; i++) {                         // start in the middle, heading right
        sx[i] = W / 2 - i; sy[i] = H / 2;
        board[sy[i]][sx[i]] = 1;
        square(sx[i], sy[i], 0x0a, 0x2588, 0x2588);
    }
    place_food();
    status();
    int delay = 150;
    for (;;) {
        // Keys pressed since last step: the last useful one wins. No turning straight back.
        int k;
        int ndx = dx, ndy = dy;
        while ((k = pollkey()) >= 0) {
            if (is_quit(k)) return 0;
            if (k == 'm' || k == 'M') { sound_muted = !sound_muted; sound_stop(); continue; }
            if (k == 'p' || k == 'P') {                         // pause: the message goes on the
                con_goto(0, H + 2);                             // score line, so the board is untouched
                con_attr(0x70); print(" paused: press any key "); con_attr(0x07); flush();
                getkey();
                next_frame_ = 0;
                con_goto(0, H + 2); print("                       ");
                status();
                continue;
            }
            int ux = 0, uy = 0;
            if (k == K_UP || k == 'w' || k == 'W') uy = -1;
            else if (k == K_DOWN || k == 's' || k == 'S') uy = 1;
            else if (k == K_LEFT || k == 'a' || k == 'A') ux = -1;
            else if (k == K_RIGHT || k == 'd' || k == 'D') ux = 1;
            else continue;
            if (ux == -dx && uy == -dy) continue;           // straight back into yourself
            ndx = ux; ndy = uy;
        }
        dx = ndx; dy = ndy;

        int nx = sx[head] + dx, ny = sy[head] + dy;
        int eating = nx == fx && ny == fy;
        // The tail moves out of the way this step unless we are growing.
        int tail = (head + len - 1) % (MAXW * MAXH);
        if (!eating) board[sy[tail]][sx[tail]] = 0;
        if (nx < 0 || ny < 0 || nx >= W || ny >= H || board[ny][nx]) {
            if (!eating) board[sy[tail]][sx[tail]] = 1;
            sound_slide(500, 80, 600);
            break;                                          // crashed
        }
        if (!eating) square(sx[tail], sy[tail], 0x07, ' ', ' ');
        square(sx[head], sy[head], 0x02, 0x2588, 0x2588);   // the old head becomes body
        head = (head + MAXW * MAXH - 1) % (MAXW * MAXH);
        sx[head] = nx; sy[head] = ny;
        board[ny][nx] = 1;
        square(nx, ny, 0x0a, 0x2588, 0x2588);
        if (eating) {
            len++;
            score += 10;
            beep(scale_hz(len % 15), 50);                   // each bite a note higher
            if (score > best) best = score;
            if (delay > 60) delay -= 4;
            if (len == W * H) break;                        // the board is full: you win
            place_food();
            status();
        }
        con_goto(0, H + 3);
        flush();
        // Up and down look faster than left and right on a screen of tall characters.
        wait_frame(dy ? delay * 3 / 2 : delay);
    }

    save_best("snake", best);
    sound_wait();
    con_goto(W - 8, H / 2);
    con_attr(0x4f);
    print(" GAME OVER  score %d ", score);
    con_goto(W - 8, H / 2 + 1);
    con_attr(0x70);
    print(" Space: again   q: quit ");
    con_attr(0x07);
    flush();
    sleep_ms(400);                                          // so a key held when you crash isn't taken
    while (pollkey() >= 0);
    for (;;) {
        int k = getkey();
        if (k == ' ' || k == '\r' || k == '\n') return 1;
        if (is_quit(k)) return 0;
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    int cols, rows;
    con_size(&cols, &rows);
    W = (cols - 2) / 2; H = rows - 4;                       // room for the border and the score line
    if (W > MAXW) W = MAXW;
    if (H > MAXH) H = MAXH;
    if (W < 10 || H < 8) { print("snake: the screen is too small\n"); return 1; }
    best = load_best("snake");
    con_cursor(0);
    while (play());
    sound_stop();
    con_clear();
    con_cursor(1);
    print("snake: best score %d\n", best);
    return 0;
}

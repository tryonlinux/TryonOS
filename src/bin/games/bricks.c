// bricks: bounce the ball off your paddle and smash every brick.
// Left/right (or A/D) move the paddle, Space launches the ball, p pauses, q quits.
#include "game.h"

ABOUT("", "smash the bricks with a ball and paddle (left/right, Space, p, q)")

enum { ROWS = 6, TOP = 2, PW = 6 };         // rows of bricks, the first brick row, paddle width
static u8 brick[64][64];                    // the color of the brick on each square, 0 = none
static int px, prow;                        // paddle: left square and row
static int bx, by, dx, dy;                  // ball and its direction (each -1 or 1)
static int score, best, lives, level, left_;

static const int colors[ROWS] = { 0x0c, 0x06, 0x0e, 0x0a, 0x0b, 0x09 };

// Bricks are two squares (four characters) wide; the last character is left empty as a gap.
static void draw_brick(int x, int y) {
    int c = brick[y][x];
    if (!c) { blank(x, y); return; }
    if (x % 2 == 0) cell(x, y, c, FULL, FULL);
    else cell(x, y, c, FULL, ' ');
}
static void draw_paddle(void) {
    for (int x = 0; x < GW; x++)
        if (x >= px && x < px + PW) block(x, prow, 0x0f); else blank(x, prow);
}
static void draw_ball(void) { cell(bx, by, 0x0f, BALL_L, BALL_R); }
static void show_score(void) {
    char s[80], n[12];
    scpy(s, " score "); scat(s, num(n, score));
    scat(s, "   lives "); scat(s, num(n, lives));
    scat(s, "   level "); scat(s, num(n, level));
    scat(s, "   best "); scat(s, num(n, best));
    status_line(s);
}

static void new_wall(void) {
    left_ = 0;
    for (int r = 0; r < ROWS; r++)
        for (int x = 0; x + 1 < GW; x += 2) {
            brick[TOP + r][x] = brick[TOP + r][x + 1] = (u8)colors[r];
            draw_brick(x, TOP + r); draw_brick(x + 1, TOP + r);
            left_++;
        }
}

static int brick_at(int x, int y) { return x >= 0 && x < GW && y >= 0 && y < GH && brick[y][x]; }
static void smash(int x, int y) {
    int x0 = x - x % 2;                     // the brick's left square
    score += (ROWS - (y - TOP)) * 10;       // higher rows are worth more
    if (score > best) best = score;
    beep(scale_hz(ROWS - (y - TOP) + 4), 45);   // higher rows ring higher
    brick[y][x0] = brick[y][x0 + 1] = 0;
    draw_brick(x0, y); draw_brick(x0 + 1, y);
    left_--;
    show_score();
}

static int play(void) {
    if (!game_start(30, 24, " BRICKS ")) return 0;
    memset(brick, 0, sizeof brick);
    score = 0; lives = 3; level = 1;
    prow = GH - 2;
    new_wall();
    for (;;) {                              // one ball
        px = (GW - PW) / 2;
        int stuck = 1, held = 0, way = 0, tick = 0;
        int speed = level > 4 ? 1 : 5 - level;      // frames per ball step (fewer = faster)
        if (speed < 2) speed = 2;
        bx = px + PW / 2; by = prow - 1; dx = 1; dy = -1;
        draw_paddle(); draw_ball(); show_score();
        for (;;) {
            // Keys. A key held down repeats only every so often, so a press keeps the paddle
            // moving for a few frames: holding the key moves it smoothly.
            int k;
            while ((k = pollkey()) >= 0) {
                if (is_quit(k)) return 0;
                if (k == 'p' || k == 'P') { if (!pause_game()) return 0; show_score(); }
                is_mute(k);
                if (k == K_LEFT || k == 'a' || k == 'A') { way = -1; held = 6; }
                if (k == K_RIGHT || k == 'd' || k == 'D') { way = 1; held = 6; }
                if (k == ' ' && stuck) { stuck = 0; sound_slide(300, 700, 80); }
            }
            if (keys_direct()) { way = game_axis(K_LEFT, K_RIGHT, 'a', 'd'); held = way != 0; }
            if (held) {
                held--;
                int nx = px + way;
                if (nx >= 0 && nx + PW <= GW) {
                    px = nx;
                    draw_paddle();
                    if (stuck) { blank(bx, by); bx += way; draw_ball(); }
                }
            }
            if (!stuck && ++tick % speed == 0) {
                // Move the ball one square, bouncing off walls, bricks and the paddle.
                blank(bx, by);
                if (bx + dx < 0 || bx + dx >= GW) { dx = -dx; beep(220, 15); }
                if (by + dy < 0) { dy = -dy; beep(220, 15); }
                int hit = 0;
                if (brick_at(bx + dx, by)) { smash(bx + dx, by); dx = -dx; hit = 1; }
                if (brick_at(bx, by + dy)) { smash(bx, by + dy); dy = -dy; hit = 1; }
                if (!hit && brick_at(bx + dx, by + dy)) { smash(bx + dx, by + dy); dx = -dx; dy = -dy; }
                if (by + dy == prow && dy > 0 && bx + dx >= px - 1 && bx + dx <= px + PW) {
                    // Where it lands on the paddle sets where it goes: the ends send it sideways.
                    int part = bx + dx - px;
                    dy = -1;
                    beep(440, 25);
                    if (part < 2) dx = -1; else if (part >= PW - 2) dx = 1;
                }
                int nx = bx + dx, ny = by + dy;
                if (nx >= 0 && nx < GW && ny >= 0 && !brick_at(nx, ny)) { bx = nx; by = ny; }
                if (by >= prow) break;      // missed
                draw_ball();
                if (!left_) {               // the wall is gone: a new one, faster
                    level++;
                    sound_slide(400, 1600, 400);
                    blank(bx, by);
                    new_wall();
                    break;
                }
            }
            wait_frame(25);
        }
        if (left_ && by >= prow) {
            blank(bx, by);
            sound_slide(600, 100, 500);
            if (--lives == 0) break;
        }
    }
    show_score();
    save_best("bricks", best);
    return game_over("GAME OVER", score);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    best = load_best("bricks");
    while (play());
    save_best("bricks", best);
    game_end();
    print("bricks: best score %d\n", best);
    return 0;
}

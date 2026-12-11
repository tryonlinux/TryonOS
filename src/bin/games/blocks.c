// blocks: shapes fall into a well. Fill a whole line and it disappears; the game ends when
// the well is full. Left/right move, up (or X) turns, down drops faster, Space drops at once.
#include "game.h"

ABOUT("", "fit the falling shapes into lines (left/right, up turns, down, Space, p, q)")

enum { WW = 10, WH = 20 };                  // the well
static u8 well[WH][WW];                     // the color in each square, 0 = empty

// The seven shapes, each in its four turns. A shape is 4x4 squares packed into 16 bits,
// read row by row from the top bit: 0x0F00 is a row of four in the second row.
static const u16 shapes[7][4] = {
    { 0x0F00, 0x2222, 0x00F0, 0x4444 },     // the long one
    { 0x8E00, 0x6440, 0x0E20, 0x44C0 },
    { 0x2E00, 0x4460, 0x0E80, 0xC440 },
    { 0x6600, 0x6600, 0x6600, 0x6600 },     // the square
    { 0x6C00, 0x4620, 0x06C0, 0x8C40 },
    { 0x4E00, 0x4640, 0x0E40, 0x4C40 },
    { 0xC600, 0x2640, 0x0C60, 0x4C80 },
};
static const u8 colors[7] = { 0x0b, 0x09, 0x06, 0x0e, 0x0a, 0x0d, 0x0c };
static int kind_, turn, x, y, next_kind;
static int score, best, lines, level;

static int filled(int k, int t, int r, int c) { return shapes[k][t] >> (15 - (r * 4 + c)) & 1; }

static int fits(int k, int t, int px, int py) {
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) {
            if (!filled(k, t, r, c)) continue;
            int wx = px + c, wy = py + r;
            if (wx < 0 || wx >= WW || wy >= WH) return 0;
            if (wy >= 0 && well[wy][wx]) return 0;
        }
    return 1;
}
static void draw_shape(int show) {
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            if (filled(kind_, turn, r, c) && y + r >= 0) {
                if (show) cell(x + c, y + r, colors[kind_], FULL, FULL);
                else blank(x + c, y + r);
            }
}
static void draw_well(void) {
    for (int r = 0; r < WH; r++)
        for (int c = 0; c < WW; c++)
            if (well[r][c]) cell(c, r, well[r][c], FULL, FULL); else blank(c, r);
}
// The side panel: what comes next, and the score.
static void panel(void) {
    char n[12];
    int col = GW * 2 + 4;
    text_at(col, 1, 0x08, "next");
    for (int r = 0; r < 4; r++) {
        con_goto(OX + col, OY + 2 + r);
        for (int c = 0; c < 4; c++) {
            con_attr(colors[next_kind]);
            if (filled(next_kind, 0, r, c)) { putw(FULL); putw(FULL); } else puts_("  ");
        }
    }
    text_at(col, 8, 0x08, "score");  text_at(col, 9, 0x0f, num(n, score)); puts_("     ");
    text_at(col, 11, 0x08, "lines"); text_at(col, 12, 0x0f, num(n, lines)); puts_("     ");
    text_at(col, 14, 0x08, "level"); text_at(col, 15, 0x0f, num(n, level)); puts_("     ");
    text_at(col, 17, 0x08, "best");  text_at(col, 18, 0x0f, num(n, best)); puts_("     ");
    static const char *keys[] = { "left/right  move", "up          turn", "down        faster",
                                  "Space       drop", "p           pause", "q           quit" };
    for (int i = 0; i < 6; i++) text_at(col + 12, 2 + i, 0x08, keys[i]);
}

// Puts the falling shape into the well for good, then clears full lines.
static void land(void) {
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++)
            if (filled(kind_, turn, r, c) && y + r >= 0) well[y + r][x + c] = colors[kind_];
    int cleared = 0;
    for (int r = WH - 1; r >= 0; r--) {
        int full = 1;
        for (int c = 0; c < WW; c++) if (!well[r][c]) full = 0;
        if (!full) continue;
        for (int rr = r; rr > 0; rr--) memcpy(well[rr], well[rr - 1], WW);    // everything above drops
        memset(well[0], 0, WW);
        cleared++;
        r++;                                // look at this row again: it has new contents
    }
    static const int points[5] = { 0, 100, 300, 500, 800 };
    score += points[cleared] * level;
    lines += cleared;
    int was = level;
    level = lines / 10 + 1;
    if (level > was) sound_slide(300, 1500, 500);
    else if (cleared) {                     // more lines at once, a longer run up the scale
        short *t = tune_new();
        int n = 0;
        for (int i = 0; i < cleared * 2 + 1; i++) { t[n++] = (short)scale_hz(5 + i); t[n++] = 60; }
        t[n++] = 0; t[n] = 0;
        sound_play(t);
    } else beep(120, 30);                   // the shape settles with a thunk
    if (score > best) best = score;
    draw_well();
}
static int spawn(void) {
    kind_ = next_kind;
    next_kind = rnd(7);
    turn = 0; x = WW / 2 - 2; y = -1;
    panel();
    return fits(kind_, turn, x, y);
}

static int play(void) {
    if (!game_start(WW, WH, " BLOCKS ")) return 0;
    memset(well, 0, sizeof well);
    score = 0; lines = 0; level = 1;
    next_kind = rnd(7);
    spawn();
    int tick = 0;
    for (;;) {
        draw_shape(1);
        int k, moved = 0, dropped = 0;
        while ((k = pollkey()) >= 0) {
            if (is_quit(k)) return 0;
            if (is_mute(k)) continue;
            draw_shape(0);
            if (k == 'p' || k == 'P') {
                if (!pause_game()) return 0;
                status_line("");
            } else if ((k == K_LEFT || k == 'a' || k == 'A') && fits(kind_, turn, x - 1, y)) x--;
            else if ((k == K_RIGHT || k == 'd' || k == 'D') && fits(kind_, turn, x + 1, y)) x++;
            else if (k == K_UP || k == 'x' || k == 'X' || k == 'w' || k == 'W') {
                // Turning near a wall: if it doesn't fit, try nudging it sideways.
                int t = (turn + 1) % 4;
                static const int nudge[] = { 0, -1, 1, -2, 2 };
                for (int i = 0; i < 5; i++) if (fits(kind_, t, x + nudge[i], y)) { turn = t; x += nudge[i]; beep(660, 15); break; }
            } else if ((k == K_DOWN || k == 's' || k == 'S') && fits(kind_, turn, x, y + 1)) { y++; score += 1; }
            else if (k == ' ') {
                while (fits(kind_, turn, x, y + 1)) { y++; score += 2; }
                dropped = 1;
                sound_slide(500, 150, 60);
            }
            moved = 1;
            draw_shape(1);
            if (dropped) break;
        }
        (void)moved;
        // Gravity: the shape falls one square every so many frames, faster each level.
        int every = 22 - level * 2;
        if (every < 2) every = 2;
        if (dropped || ++tick >= every) {
            tick = 0;
            if (fits(kind_, turn, x, y + 1)) { draw_shape(0); y++; }
            else {
                land();
                if (!spawn()) { sound_slide(400, 60, 900); break; }    // no room for the next shape: game over
            }
            panel();
        }
        wait_frame(25);
    }
    draw_shape(1);
    save_best("blocks", best);
    return game_over("GAME OVER", score);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    best = load_best("blocks");
    while (play());
    save_best("blocks", best);
    game_end();
    print("blocks: best score %d\n", best);
    return 0;
}

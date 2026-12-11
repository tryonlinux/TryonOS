// aliens: rows of aliens march side to side and down, dropping bombs. Shoot them all before
// they land. Left/right move, Space fires, p pauses, q quits. The bunkers stop bombs (and you).
// This game works in characters, not squares: aliens are 2 characters wide, the gun 1.
#include "game.h"

ABOUT("", "shoot the marching aliens before they land (left/right, Space, p, q)")

enum { AR = 5, AC = 8, NB = 4 };            // rows and columns of aliens, bombs at once
static int W, H;                            // the board in characters
static u8 alive[AR][AC];
static int fx, fy, fdir;                    // where the fleet's top-left alien is, which way it goes
static int frame_;                          // the aliens' two-step walk
static int gun, shot_x, shot_y;             // the gun's column, and its shot (shot_y < 0: none)
static int bomb_x[NB], bomb_y[NB];          // bombs (bomb_y < 0: none)
static u8 bunker[64][160];
static int score, best, lives, wave, count;

static void put(int col, int row, int color, CHAR16 ch) { con_goto(OX + col, OY + row); con_attr(color); putw(ch); }

// Each row of aliens has its own colors and two-step walk.
static const u8 colors[AR] = { 0x0d, 0x0b, 0x0b, 0x0a, 0x0a };
static const CHAR16 looks[AR][2][2] = {
    { { 0x25c4, 0x25ba }, { 0x25ba, 0x25c4 } },     // ◄► then ►◄
    { { 0x25b2, 0x25b2 }, { 0x25bc, 0x25bc } },     // ▲▲ then ▼▼
    { { 0x25b2, 0x25b2 }, { 0x25bc, 0x25bc } },
    { { 0x2560, 0x2563 }, { 0x256c, 0x256c } },     // ╠╣ then ╬╬
    { { 0x2560, 0x2563 }, { 0x256c, 0x256c } },
};
static int ax(int c) { return fx + c * 4; }
static int ay(int r) { return fy + r * 2; }

static void draw_fleet(int show) {
    for (int r = 0; r < AR; r++)
        for (int c = 0; c < AC; c++) {
            if (!alive[r][c]) continue;
            put(ax(c), ay(r), colors[r], show ? looks[r][frame_][0] : ' ');
            putw(show ? looks[r][frame_][1] : ' ');
        }
}
static void draw_gun(void) {
    con_goto(OX, OY + H - 1);
    con_attr(0x0a);
    for (int c = 0; c < W; c++) putw(c == gun ? 0x25b2 : (c == gun - 1 || c == gun + 1) ? 0x2550 : ' ');   // ═▲═
}
static void show_score(void) {
    char s[80], n[12];
    scpy(s, " score "); scat(s, num(n, score));
    scat(s, "   lives "); scat(s, num(n, lives));
    scat(s, "   wave "); scat(s, num(n, wave));
    scat(s, "   best "); scat(s, num(n, best));
    status_line(s);
}

static void new_wave(void) {
    memset(alive, 1, sizeof alive);
    count = AR * AC;
    fx = 2; fy = 1 + (wave - 1 < 4 ? wave - 1 : 4); fdir = 1;
    shot_y = -1;
    for (int i = 0; i < NB; i++) bomb_y[i] = -1;
    // Four bunkers, each 6 characters wide and 2 high.
    memset(bunker, 0, sizeof bunker);
    for (int b = 0; b < 4; b++)
        for (int r = 0; r < 2; r++)
            for (int c = 0; c < 6; c++) {
                int col = W * (2 * b + 1) / 8 - 3 + c, row = H - 5 + r;
                bunker[row][col] = 1;
                put(col, row, 0x02, SHADE);
            }
}

// Which alien, if any, is at this character? Returns its row*AC+col, or -1.
static int alien_at(int col, int row) {
    for (int r = 0; r < AR; r++)
        for (int c = 0; c < AC; c++)
            if (alive[r][c] && row == ay(r) && (col == ax(c) || col == ax(c) + 1)) return r * AC + c;
    return -1;
}

static int play(void) {
    if (!game_start(36, 24, " ALIENS ")) return 0;
    W = GW * 2; H = GH;
    score = 0; lives = 3; wave = 1;
    gun = W / 2;
    new_wave();
    draw_gun();
    show_score();
    int held = 0, way = 0, tick = 0;
    for (;;) {
        int k;
        while ((k = pollkey()) >= 0) {
            if (is_quit(k)) return 0;
            if (k == 'p' || k == 'P') { if (!pause_game()) return 0; show_score(); }
            is_mute(k);
            if (k == K_LEFT || k == 'a' || k == 'A') { way = -1; held = 4; }
            if (k == K_RIGHT || k == 'd' || k == 'D') { way = 1; held = 4; }
            if (k == ' ' && shot_y < 0) { shot_x = gun; shot_y = H - 2; sound_slide(1500, 700, 60); }
        }
        if (held) { held--; if (gun + way > 0 && gun + way < W - 1) { gun += way; draw_gun(); } }
        tick++;

        // The shot flies up a row each frame.
        if (shot_y >= 0) {
            put(shot_x, shot_y, 0x07, ' ');
            shot_y--;
            int a = shot_y >= 0 ? alien_at(shot_x, shot_y) : -1;
            if (a >= 0) {
                draw_fleet(0);
                alive[a / AC][a % AC] = 0;
                count--;
                sound_noise(150, 600, 140);
                score += (AR - a / AC) * 10;
                if (score > best) best = score;
                draw_fleet(1);
                show_score();
                shot_y = -1;
            } else if (shot_y >= 0 && bunker[shot_y][shot_x]) {
                bunker[shot_y][shot_x] = 0; put(shot_x, shot_y, 0x07, ' '); shot_y = -1;
            } else if (shot_y >= 0) put(shot_x, shot_y, 0x0f, 0x2502);
        }

        // The fleet steps sideways, and down at the edges: faster as there are fewer of them.
        int every = 2 + count / 3;
        if (tick % every == 0 && count) {
            draw_fleet(0);
            int lo = AC, hi = -1, bottom = 0;
            for (int r = 0; r < AR; r++)
                for (int c = 0; c < AC; c++)
                    if (alive[r][c]) { if (c < lo) lo = c; if (c > hi) hi = c; if (ay(r) > bottom) bottom = ay(r); }
            if ((fdir > 0 && ax(hi) + 2 >= W) || (fdir < 0 && ax(lo) <= 0)) { fy++; fdir = -fdir; }
            else fx += fdir;
            frame_ ^= 1;
            if (shot_y < 0) beep(frame_ ? 95 : 80, 35);        // the fleet's footsteps (not over the shot)
            draw_fleet(1);
            for (int r = 0; r < AR; r++)            // aliens crush any bunker they walk through
                for (int c = 0; c < AC; c++)
                    if (alive[r][c] && ay(r) < H) { bunker[ay(r)][ax(c)] = bunker[ay(r)][ax(c) + 1] = 0; }
            if (bottom + 2 >= H - 1) { lives = 0; sound_slide(300, 50, 1000); break; }    // they landed
            // Sometimes the lowest alien of a column drops a bomb.
            for (int i = 0; i < NB; i++)
                if (bomb_y[i] < 0 && rnd(4) == 0) {
                    int c = rnd(AC);
                    for (int r = AR - 1; r >= 0; r--)
                        if (alive[r][c]) { bomb_x[i] = ax(c) + rnd(2); bomb_y[i] = ay(r) + 1; break; }
                    break;
                }
        }

        // Bombs fall a row every other frame.
        if (tick % 2 == 0)
            for (int i = 0; i < NB; i++) {
                if (bomb_y[i] < 0) continue;
                put(bomb_x[i], bomb_y[i], 0x07, ' ');     // (an alien under it is redrawn below)
                bomb_y[i]++;
                if (bomb_y[i] >= H) { bomb_y[i] = -1; draw_gun(); continue; }
                if (bunker[bomb_y[i]][bomb_x[i]]) {
                    bunker[bomb_y[i]][bomb_x[i]] = 0; put(bomb_x[i], bomb_y[i], 0x07, ' ');
                    bomb_y[i] = -1; continue;
                }
                if (bomb_y[i] == H - 1 && bomb_x[i] >= gun - 1 && bomb_x[i] <= gun + 1) {
                    bomb_y[i] = -1;
                    lives--;
                    show_score();
                    sound_noise(40, 260, 700);
                    for (int f = 0; f < 6; f++) {           // the gun flashes (the sound goes on meanwhile)
                        put(gun, H - 1, f % 2 ? 0x0c : 0x0e, FULL); wait_frame(120);
                    }
                    next_frame_ = 0;
                    draw_gun();
                    if (!lives) break;
                    continue;
                }
                if (alien_at(bomb_x[i], bomb_y[i]) < 0) put(bomb_x[i], bomb_y[i], 0x0e, 0x2193);
            }
        if (!lives) break;
        if (!count) {                       // wave cleared: the next one starts lower
            wave++;
            sound_slide(400, 1600, 500);
            game_start(36, 24, " ALIENS ");
            new_wave();
            draw_gun();
            show_score();
        }
        draw_fleet(1);
        wait_frame(25);
    }
    save_best("aliens", best);
    return game_over("THE ALIENS WIN", score);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    best = load_best("aliens");
    while (play());
    save_best("aliens", best);
    game_end();
    print("aliens: best score %d\n", best);
    return 0;
}

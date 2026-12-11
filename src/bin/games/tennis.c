// tennis: you (left) against the computer (right). First to 7 wins.
// Up/down (or W/S) move your paddle, p pauses, q quits.
#include "game.h"

ABOUT("", "bat a ball against the computer, first to 7 (up/down, p, q)")

enum { PH = 4, WIN = 7 };                   // paddle height, points to win
static int you, cpu;                        // paddle tops
static int bx, by, dx, dy;                  // the ball; dy can be -1, 0 or 1
static int score_you, score_cpu, wins, aim;

static void draw_paddle(int x, int top, int color) {
    for (int y = 0; y < GH; y++) if (y >= top && y < top + PH) block(x, y, color); else blank(x, y);
}
static void draw_net(int y) { cell(GW / 2, y, 0x08, y % 2 ? ' ' : 0x2502, ' '); }
static void show_score(void) {
    char s[80], n[12];
    scpy(s, " you "); scat(s, num(n, score_you));
    scat(s, "   computer "); scat(s, num(n, score_cpu));
    scat(s, "   games won "); scat(s, num(n, wins));
    status_line(s);
}
static void serve(int toward) {
    bx = GW / 2; by = GH / 2;
    dx = toward; dy = rnd(3) - 1;
    aim = rnd(3) - 1;                       // where on its paddle the computer aims, so it isn't perfect
}

static int play(void) {
    if (!game_start(36, 22, " TENNIS ")) return 0;
    score_you = score_cpu = 0;
    you = cpu = (GH - PH) / 2;
    for (int y = 0; y < GH; y++) draw_net(y);
    draw_paddle(0, you, 0x0a);
    draw_paddle(GW - 1, cpu, 0x0c);
    serve(rnd(2) ? 1 : -1);
    show_score();
    int held = 0, way = 0, tick = 0, speed = 3;
    while (score_you < WIN && score_cpu < WIN) {
        int k;
        while ((k = pollkey()) >= 0) {
            if (is_quit(k)) return 0;
            if (k == 'p' || k == 'P') { if (!pause_game()) return 0; show_score(); }
            is_mute(k);
            if (k == K_UP || k == 'w' || k == 'W') { way = -1; held = 5; }
            if (k == K_DOWN || k == 's' || k == 'S') { way = 1; held = 5; }
        }
        if (keys_direct()) { way = game_axis(K_UP, K_DOWN, 'w', 's'); held = way != 0; }
        if (held) {                         // a press keeps the paddle going for a few frames
            held--;
            if (you + way >= 0 && you + way + PH <= GH) { you += way; draw_paddle(0, you, 0x0a); }
        }
        tick++;
        // The computer moves toward the ball, but only every other frame, and only when the
        // ball is coming its way: that is what makes it beatable.
        if (tick % 2 == 0 && dx > 0) {
            int want = by - PH / 2 + aim;
            if (want < cpu && cpu > 0) cpu--;
            else if (want > cpu && cpu + PH < GH) cpu++;
            draw_paddle(GW - 1, cpu, 0x0c);
        }
        if (tick % speed == 0) {
            blank(bx, by);
            if (bx == GW / 2) draw_net(by);
            if (by + dy < 0 || by + dy >= GH) { dy = -dy; beep(300, 15); }
            int nx = bx + dx, ny = by + dy;
            int top = nx == 0 ? you : nx == GW - 1 ? cpu : -100;
            if (top != -100 && ny >= top - 1 && ny <= top + PH) {
                // Hit a paddle: the ends angle the ball, the middle sends it straight.
                int part = ny - top;
                dx = -dx;
                beep(dx > 0 ? 520 : 440, 30);       // yours and the computer's sound different
                dy = part <= 0 ? -1 : part >= PH - 1 ? 1 : (rnd(3) - 1);
                if (speed > 2 && rnd(3) == 0) speed--;
                nx = bx + dx;
                ny = by + dy;
                if (ny < 0 || ny >= GH) { dy = -dy; ny = by + dy; }
            }
            bx = nx; by = ny;
            if (bx < 0) { score_cpu++; show_score(); serve(1); speed = 3; sound_slide(500, 150, 300); }
            else if (bx >= GW) { score_you++; show_score(); serve(-1); speed = 3; sound_slide(500, 1200, 300); }
            cell(bx, by, 0x0f, BALL_L, BALL_R);
        }
        wait_frame(25);
    }
    if (score_you == WIN) wins++;
    save_best("tennis", wins);
    return game_over(score_you == WIN ? "YOU WIN!" : "THE COMPUTER WINS", score_you);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    wins = load_best("tennis");
    while (play());
    save_best("tennis", wins);
    game_end();
    print("tennis: games won %d\n", wins);
    return 0;
}

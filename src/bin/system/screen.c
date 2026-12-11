// screen: the screen's modes, and how the games use them.
//
//   screen              this screen's size, the mode games switch to, and every mode
//   screen test         how many frames a second games get, in their mode and at full size
//   screen game auto    games use a smaller mode of the same shape when the screen is big
//   screen game native  games use the screen as it is
//   screen game 1280x800    games use that mode
//   screen fast off     don't make the screen's memory write-combining (on undoes it)
//   screen size 1920x1080   the shell's own resolution, now and at every start (auto: the
//                       firmware's choice again, from the next start)
//
// The settings are kept in /home/.screen.
#include "../../lib.h"

ABOUT("[size WxH|auto | game auto|native|WxH | test]", "the screen's resolution, and the one games use")

static char *utoa_(char *buf, int v) {     // a number as text
    char t[12];
    int n = 0;
    do { t[n++] = (char)('0' + v % 10); v /= 10; } while (v);
    for (int i = 0; i < n; i++) buf[i] = t[n - 1 - i];
    buf[n] = 0;
    return buf;
}
static int mem_same(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) if (a[i] != b[i]) return 0; return 1; }

static void size_text(char *s, int mode) {
    int w, h;
    char n[12];
    if (mode < 0 || !gfx_mode_info(mode, &w, &h)) { scpy(s, "?"); return; }
    scpy(s, utoa_(n, w)); scat(s, "x"); scat(s, utoa_(n, h));
}

// Sets key=value in /home/.screen, keeping the other lines.
static int set(const char *key, const char *value) {
    char out[300] = "", line[100];
    UINTN n = 0;
    char *t = read_file("/home/.screen", &n);
    int kl = slen(key);
    for (UINTN i = 0; t && i < n; ) {
        int k = 0;
        while (i < n && t[i] != '\n' && k < 99) line[k++] = t[i++];
        line[k] = 0;
        if (i < n) i++;
        if (!line[0] || (!mem_same(line, key, kl) || line[kl] != '=')) { if (line[0] && slen(out) + k < 280) { scat(out, line); scat(out, "\n"); } }
    }
    if (t) free(t);
    scat(out, key); scat(out, "="); scat(out, value); scat(out, "\n");
    if (!write_file("/home/.screen", out, (UINTN)slen(out))) { print("screen: cannot write /home/.screen\n"); return 1; }
    if (seq(key, "game")) print("screen: saved; games use it from now on\n");
    return 0;
}

// Draws for two seconds, changing every pixel every frame (the hardest case), and says how
// many frames a second that was.
static void speed(const char *setting) {
    gfx_setting = setting;
    int w, h;
    u32 *pic = gfx_start(&w, &h);
    if (!pic) { print("screen: no pixel graphics\n"); return; }
    u64 start = time_us();
    int frames = 0;
    while (time_us() - start < 2000000) {
        u32 c = (u32)(frames * 3 % 256) << 16 | 0x2040;
        gfx_clear(c);
        gfx_rect(frames * 7 % w, 0, w / 10, h, 0xffffff);
        gfx_text(20, 20, 4, 0, "SPEED TEST");
        gfx_show();
        frames++;
    }
    u64 us = time_us() - start;
    gfx_end();
    char s[24];
    int mode = gfx_game_mode();
    size_text(s, mode >= 0 ? mode : gfx_mode_now());
    print("  %-10s %4d frames a second (games want 40)\n", s, (int)((u64)frames * 1000000 / us));
    gfx_setting = 0;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char *w[4];
    int nw = split(args, w, 4);
    if (nw >= 1 && !scmp(w[0], "test")) {
        print("Drawing for 2 seconds each way...\n");
        int game = gfx_game_mode();
        if (game >= 0) speed(0);            // the games' smaller mode
        speed("native");                    // the screen as it is
        if (game < 0) print("(games use the screen as it is: no smaller mode of the same shape)\n");
        return 0;
    }
    if (nw == 2 && !scmp(w[0], "game")) return set("game", w[1]);
    if (nw == 2 && !scmp(w[0], "fast")) return set("fast", w[1]);
    if (nw == 2 && !scmp(w[0], "size")) {
        if (!scmp(w[1], "auto")) {
            if (set("shell", "auto")) return 1;
            print("screen: the firmware's own size from the next start\n");
            return 0;
        }
        int m = gfx_find_mode(w[1]);
        if (m < 0) { print("screen: no %s mode on this screen (screen lists them)\n", w[1]); return 1; }
        if (!gfx_set_shell_mode(m)) { print("screen: couldn't switch to %s\n", w[1]); return 1; }
        if (set("shell", w[1])) return 1;
        print("screen: %s, kept for every start (screen size auto undoes it)\n", w[1]);
        return 0;
    }
    if (nw) { print("usage: screen [size WxH|auto | game auto|native|WxH | test | fast on|off]\n"); return 1; }

    int now = gfx_mode_now(), game = gfx_game_mode(), max = 0, x, y;
    char s[24];
    if (now < 0) { print("screen: no pixel graphics\n"); return 1; }
    size_text(s, now);
    print("This screen:  %s\n", s);
    if (game >= 0) { size_text(s, game); print("Games use:    %s (and switch back when they end)\n", s); }
    else print("Games use:    the screen as it is\n");
    print("Modes:\n");
    while (gfx_mode_info(max, &x, &y)) max++;
    for (int m = 0; m < max; m++) {
        size_text(s, m);
        print("  %2d  %-10s%s%s\n", m, s, m == now ? "  <- now" : "", m == game ? "  <- games" : "");
    }
    print("screen size WxH sets this screen's; screen test measures the speed; help screen tells more.\n");
    return 0;
}

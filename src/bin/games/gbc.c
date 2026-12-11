// gbc: a Game Boy and Game Boy Color for TryonOS. The machine itself is in src/gbc (plain C,
// tested on the Mac with test ROMs: make gbc-test); this is the screen, keys, sound and saves.
//
//   gbc                 pick a game from /home/roms
//   gbc games/tetro.gb  play that one
//
// The games are yours: put .gb and .gbc files in /home/roms. Battery saves go beside the game
// as a .sav (written a moment after the game saves, and when you leave); a save state as .st.
//
//   arrows       the + pad              X or Space   A          Z   B
//   Enter        Start                  Backspace or Shift      Select
//   Tab (held)   fast forward           p pause    m sound on/off
//   Esc          the menu: speed, colours, save state, load state, reset, quit
//
// It runs at the real Game Boy's speed (59.73 pictures a second), timed by the sound when
// there's sound hardware and by the clock when there isn't; the menu sets 0.5x up to MAX.
// The sound follows the speed, higher and quicker or lower and slower, like a tape.
#include "game.h"
#include "../../gbc/gb.h"

ABOUT("[game.gb]", "a Game Boy and Game Boy Color: plays your games from /home/roms (Esc: menu)")

static Gb gb;
static u32 *pic;
static int W, H, scale, ox, oy;
static char rom_name[300], sav_name[310], st_name[310];
static int speed = 1;                       // index into speeds
static const char *const speed_names[] = { "0.5X", "1X", "2X", "4X", "MAX" };
static const int speed_x2[] = { 1, 2, 4, 8, 0 };      // twice the speed; 0: as fast as it goes
static int grey;                            // Game Boy (not Color) games in grey instead of green
static int sound_ok;                        // there is a sound service to stream to

// ---------------------------------------------------------------- the clock (for MBC3 games)
// Seconds since 1970 by the PC's clock (its local time: only the difference between two
// readings matters, for how long the game's clock ran while it was off).
static u32 unix_now(void) {
    EFI_TIME t;
    if (ERR(ST->RuntimeServices->GetTime(&t, 0))) return 0;
    int y = t.Year, m = t.Month, d = t.Day;
    y -= m <= 2;
    int era = y / 400, yoe = y - era * 400, doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    i64 days = (i64)era * 146097 + doe - 719468;
    i64 s = days * 86400 + t.Hour * 3600 + t.Minute * 60 + t.Second;
    return s > 0 ? (u32)s : 0;
}

// ---------------------------------------------------------------- picking a game
static int is_rom(const char *n) {
    int l = slen(n);
    char e[5] = { 0 };
    for (int i = 0; i < 4 && l - 4 + i >= 0; i++) { char c = n[l - 4 + i]; e[i] = c >= 'A' && c <= 'Z' ? c + 32 : c; }
    return seq(e + 1, ".gb") || seq(e, ".gbc");
}
static int pick(void) {
    static char names[200][64];
    int n = list_dir_abs("/home/roms", names, 200), k = 0;
    for (int i = 0; i < n; i++) if (is_rom(names[i])) scpy(names[k++], names[i]);
    if (!k) {
        print("gbc: no games in /home/roms yet.\n"
              "Put your .gb and .gbc files there (on the Mac: in the stick's home/roms folder),\n"
              "or name one: gbc mygame.gb\n");
        return 0;
    }
    for (int i = 1; i < k; i++)              // in name order
        for (int j = i; j > 0; j--) {
            const char *a = names[j - 1], *b = names[j];
            int s = 0;
            while (*a && *a == *b) { a++; b++; }
            s = (unsigned char)*a > (unsigned char)*b;
            if (!s) break;
            char t[64]; scpy(t, names[j]); scpy(names[j], names[j - 1]); scpy(names[j - 1], t);
        }
    int cols, rows, at = 0, top = 0;
    con_size(&cols, &rows);
    int shown = rows - 5 < k ? rows - 5 : k;
    con_cursor(0);
    for (;;) {
        con_attr(0x07); con_clear();
        con_attr(0x0e); con_goto(2, 0); puts_("gbc: pick a game   (up/down, Enter to play, Esc to leave)");
        if (at < top) top = at;
        if (at >= top + shown) top = at - shown + 1;
        for (int i = 0; i < shown; i++) {
            int j = top + i;
            con_goto(4, 2 + i);
            con_attr(j == at ? 0x70 : 0x07);
            puts_(" "); puts_(names[j]); puts_(" ");
        }
        con_attr(0x08); con_goto(2, rows - 2); puts_("Your games live in /home/roms.");
        con_attr(0x07);
        int c = getkey();
        if (c == K_UP && at > 0) at--;
        else if (c == K_DOWN && at < k - 1) at++;
        else if (c == K_PGUP) at = at > shown ? at - shown : 0;
        else if (c == K_PGDN) at = at + shown < k ? at + shown : k - 1;
        else if (c == K_HOME) at = 0;
        else if (c == K_END) at = k - 1;
        else if (c == '\r') { scpy(rom_name, "/home/roms/"); scat(rom_name, names[at]); con_clear(); return 1; }
        else if (c == K_ESC || c == 'q' || c == CTRL('c')) { con_clear(); con_cursor(1); return 0; }
    }
}

// ---------------------------------------------------------------- saves
static void with_ext(char *out, const char *name, const char *ext) {
    scpy(out, name);
    int l = slen(out), dot = -1;
    for (int i = l - 1; i >= 0 && out[i] != '/'; i--) if (out[i] == '.') { dot = i; break; }
    if (dot >= 0) out[dot] = 0;
    scat(out, ext);
}
static void save_battery(void) {
    if (!gb.has_battery) return;
    u32 n = gb_save_size(&gb);
    u8 *b = malloc(n);
    if (!b) return;
    gb_save_write(&gb, b, unix_now());
    write_file(sav_name, b, n);
    free(b);
}
static void load_battery(void) {
    if (!gb.has_battery) return;
    UINTN n;
    u8 *b = (u8 *)read_file(sav_name, &n);
    if (!b) return;
    u32 then = gb_save_read(&gb, b, (u32)n), now = unix_now();
    if (then && now > then) gb_rtc_add(&gb, now - then);
    free(b);
}

// ---------------------------------------------------------------- the screen
static void place(void) {
    scale = W / GB_W < H / GB_H ? W / GB_W : H / GB_H;
    if (scale < 1) scale = 1;
    ox = (W - GB_W * scale) / 2;
    oy = (H - GB_H * scale) / 2;
}
static void draw(void) {
    for (int y = 0; y < GB_H; y++) {
        u32 *row = pic + (oy + y * scale) * W + ox;
        const u32 *src = gb.screen + y * GB_W;
        if (scale == 1) memcpy(row, src, GB_W * 4);
        else
            for (int x = 0; x < GB_W; x++) {
                u32 c = src[x], *p = row + x * scale;
                for (int i = 0; i < scale; i++) p[i] = c;
            }
        for (int i = 1; i < scale; i++) memcpy(row + i * W, row, (UINTN)GB_W * scale * 4);
    }
}
static void set_colours(void) {
    static const u32 green[4] = { 0xe8f0d8, 0xa0b890, 0x587060, 0x182828 };
    static const u32 greys[4] = { 0xffffff, 0xaaaaaa, 0x555555, 0x000000 };
    for (int i = 0; i < 4; i++) gb.dmg_colors[i] = grey ? greys[i] : green[i];
}
static void message(const char *s) {        // a word in the middle of the picture, for a moment
    int sc = scale > 1 ? scale / 2 + 1 : 1;
    int w = gfx_text_width(s, sc);
    gfx_rect((W - w) / 2 - 8 * sc, H / 2 - 10 * sc, w + 16 * sc, 20 * sc, 0x202020);
    gfx_text_center(W / 2, H / 2 - 4 * sc, sc, 0xffffff, s);
    gfx_show();
}

// ---------------------------------------------------------------- the menu
enum { M_RESUME, M_SPEED, M_COLOURS, M_SAVE, M_LOAD, M_RESET, M_QUIT, M_N };
static int menu(void) {                     // 1: keep playing, 0: quit
    int at = 0;
    sound_stream_clear();
    for (;;) {
        draw();
        // dim the game under the menu
        for (int y = oy; y < oy + GB_H * scale; y++)
            for (int x = ox; x < ox + GB_W * scale; x++) { u32 c = pic[y * W + x]; pic[y * W + x] = (c >> 2) & 0x3f3f3f; }
        int sc = scale >= 4 ? 3 : scale >= 2 ? 2 : 1, line = 14 * sc, y0 = H / 2 - M_N * line / 2;
        for (int i = 0; i < M_N; i++) {
            char t[40];
            switch (i) {
            case M_RESUME: scpy(t, "RESUME"); break;
            case M_SPEED: scpy(t, "SPEED: "); scat(t, speed_names[speed]); break;
            case M_COLOURS: scpy(t, gb.cgb ? "COLOURS: COLOR GAME" : grey ? "COLOURS: GREY" : "COLOURS: GREEN"); break;
            case M_SAVE: scpy(t, "SAVE STATE"); break;
            case M_LOAD: scpy(t, "LOAD STATE"); break;
            case M_RESET: scpy(t, "RESET"); break;
            default: scpy(t, "QUIT"); break;
            }
            gfx_text_center(W / 2, y0 + i * line, sc, i == at ? 0xffe060 : 0xc0c0c0, t);
        }
        gfx_text_center(W / 2, y0 + M_N * line + line / 2, sc > 1 ? sc - 1 : 1, 0x808080, "ARROWS  ENTER  ESC: BACK");
        gfx_show();
        int k = getkey();
        if (k == K_UP) at = (at + M_N - 1) % M_N;
        else if (k == K_DOWN) at = (at + 1) % M_N;
        else if (k == K_ESC || k == 'p') return 1;
        else if (at == M_SPEED && (k == K_LEFT || k == K_RIGHT || k == '\r')) {
            speed = k == K_LEFT ? (speed + 4) % 5 : (speed + 1) % 5;
        } else if (at == M_COLOURS && !gb.cgb && (k == K_LEFT || k == K_RIGHT || k == '\r')) {
            grey = !grey; set_colours();
            // the picture keeps its old shades until the game draws again; good enough
        } else if (k == '\r') {
            if (at == M_RESUME) return 1;
            if (at == M_QUIT) return 0;
            if (at == M_RESET) { save_battery(); gb_reset(&gb); set_colours(); return 1; }
            if (at == M_SAVE) {
                u32 n = gb_state_size(&gb);
                u8 *b = alloc_big(n);
                int ok = b && (gb_state_write(&gb, b), write_file(st_name, b, n));
                if (b) free_big(b);
                draw(); message(ok ? "STATE SAVED" : "COULD NOT SAVE"); sleep_ms(700);
                return 1;
            }
            if (at == M_LOAD) {
                UINTN n;
                u8 *b = (u8 *)read_file(st_name, &n);
                static Gb keep;             // (too big for the stack)
                keep = gb;
                int ok = b && gb_state_read(&gb, b, (u32)n);
                if (b) free(b);
                if (!ok) gb = keep;
                set_colours();
                draw(); message(ok ? "STATE LOADED" : b ? "THAT STATE IS FROM ANOTHER VERSION" : "NO SAVED STATE YET");
                sleep_ms(700);
                return 1;
            }
        }
    }
}

// ---------------------------------------------------------------- sound at other speeds
// Like a tape played faster or slower: every `ratio` samples of the game's sound become one
// (averaged, so 4x doesn't crackle), or at 0.5x each sample lasts twice as long. The game's
// sound is 48 kHz already; what comes out is 48 kHz too, just more or less of it.
static short rs_out[GB_AUDIO_MAX * 2 * 2 + 16];
static float rs_l, rs_r, rs_n, rs_left = 0; // sums so far, how much input they hold, how much more the next needs
static int resample(const short *in, int n, double ratio) {
    int o = 0;
    if (rs_left <= 0) rs_left = (float)ratio;
    for (int i = 0; i < n; i++) {
        float d = 1, l = in[i * 2], r = in[i * 2 + 1];
        while (d > 0) {
            float take = d < rs_left ? d : rs_left;
            rs_l += l * take; rs_r += r * take; rs_n += take;
            d -= take; rs_left -= take;
            if (rs_left <= 0.0001f) {
                if (o < GB_AUDIO_MAX * 2) {
                    rs_out[o * 2] = (short)(rs_l / rs_n);
                    rs_out[o * 2 + 1] = (short)(rs_r / rs_n);
                    o++;
                }
                rs_l = rs_r = rs_n = 0;
                rs_left = (float)ratio;
            }
        }
    }
    return o;
}

// ---------------------------------------------------------------- running
static u8 buttons(void) {
    u8 k = 0;
    if (key_held(K_RIGHT)) k |= GB_RIGHT;
    if (key_held(K_LEFT)) k |= GB_LEFT;
    if (key_held(K_UP)) k |= GB_UP;
    if (key_held(K_DOWN)) k |= GB_DOWN;
    if (key_held('x') || key_held(' ') || key_held('k')) k |= GB_A;
    if (key_held('z') || key_held('j')) k |= GB_B;
    if (key_held('\r')) k |= GB_START;
    if (key_held('\b') || key_held(K_LSHIFT) || key_held(K_RSHIFT)) k |= GB_SELECT;
    // the pad can't press opposite directions at once; some games crash if it does
    if ((k & (GB_LEFT | GB_RIGHT)) == (GB_LEFT | GB_RIGHT)) k &= (u8)~(GB_LEFT | GB_RIGHT);
    if ((k & (GB_UP | GB_DOWN)) == (GB_UP | GB_DOWN)) k &= (u8)~(GB_UP | GB_DOWN);
    return k;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char a[400], *w[3];
    scpy(a, args);
    int n = split(a, w, 3);
    if (n >= 1) scpy(rom_name, w[0]);
    else if (!pick()) return 0;

    UINTN size;
    u8 *rom = (u8 *)read_file(rom_name, &size);
    if (!rom) { print("gbc: can't read %s\n", rom_name); return 1; }
    if (size < 0x8000 || !gb_load(&gb, rom, (u32)size)) {
        print("gbc: %s isn't a game gbc can play (a .gb or .gbc file with an MBC1, 2, 3 or 5 cartridge)\n", rom_name);
        return 1;
    }
    u32 rs = gb_ram_size(rom, (u32)size);
    gb.ram = malloc(rs);
    if (!gb.ram) { print("gbc: not enough memory\n"); return 1; }
    memset(gb.ram, 0xff, rs);
    with_ext(sav_name, rom_name, ".sav");
    with_ext(st_name, rom_name, ".st");
    gb_reset(&gb);
    set_colours();
    load_battery();

    pic = gfx_start(&W, &H);
    if (!pic) { print("gbc: no graphics on this screen\n"); return 1; }
    place();
    gfx_clear(0);
    sound_ok = sound_stream_waiting() >= 0;

    const u64 frame_us = 16743;             // 70224 clocks at 4,194,304 a second
    u64 next = time_us(), last_draw = 0, dirty_at = 0, max_since = time_us(), max_frames = 0;
    double max_ratio = 4;
    int dirty = 0, paused = 0, frames = 0;
    for (;;) {
        // keys that aren't the Game Boy's buttons
        int k, quit = 0;
        while ((k = pollkey()) >= 0) {
            if (k == K_ESC || k == CTRL('c')) { if (!menu()) { quit = 1; break; } next = time_us(); gfx_clear(0); }
            else if (k == 'p') { paused = !paused; if (paused) { sound_stream_clear(); message("PAUSED"); } next = time_us(); }
            else if (k == 'm') { gb.muted = !gb.muted; if (gb.muted) sound_stream_clear(); }
        }
        if (quit) break;
        if (paused) { sleep_ms(20); continue; }

        gb.keys = buttons();
        int fast = key_held('\t');
        int x2 = fast ? 0 : speed_x2[speed];

        gb_frame(&gb);
        frames++;
        if (gb.ram_dirty) { gb.ram_dirty = 0; dirty = 1; dirty_at = time_us(); }
        if (dirty && time_us() - dirty_at > 1500000) { save_battery(); dirty = 0; }

        // The sound keeps time at every speed but MAX: faster or slower, like a tape. Without
        // sound hardware (or muted), the clock keeps time.
        int timed_by_sound = sound_ok && x2 && !gb.muted;
        if (timed_by_sound) {
            int n = resample(gb.audio, gb.audio_len, x2 / 2.0);
            sound_stream(rs_out, n);
        }
        if (x2 == 0) {                      // as fast as it goes: show 60 pictures a second
            max_frames++;
            u64 now = time_us();
            if (now - max_since >= 250000) {        // how fast is that? the sound follows it
                max_ratio = (double)max_frames * frame_us / (double)(now - max_since);
                if (max_ratio < 1) max_ratio = 1;
                max_frames = 0; max_since = now;
            }
            if (sound_ok && !gb.muted) {
                int n = resample(gb.audio, gb.audio_len, max_ratio);
                if (sound_stream_waiting() < 4800) sound_stream(rs_out, n);   // never more than 0.1 s behind
            }
            if (now - last_draw >= 16000) { draw(); gfx_show(); last_draw = time_us(); }
            next = time_us();
            continue;
        }
        max_frames = 0; max_since = time_us();
        if (x2 > 2 && frames % (x2 / 2)) continue;   // 2x, 4x: show one in 2 or 4
        draw();
        gfx_show();
        if (timed_by_sound) {
            // keep about 3 frames of sound waiting: enough to never run dry, little lag
            while (sound_stream_waiting() > 2400) keys_poll();
            next = time_us();
        } else {
            next += frame_us * (x2 > 2 ? x2 / 2 : 1) * 2 / (u64)x2;
            u64 now = time_us();
            if (now > next + 100000) next = now;          // too far behind (a slow moment): catch up, don't race
            while (time_us() < next) { if (next - time_us() > 2000) sleep_ms(1); }
        }
    }
    sound_stream_clear();
    save_battery();
    gfx_end();
    print("gbc: %s%s\n", gb.title[0] ? gb.title : "the game", gb.has_battery ? " (saved)" : "");
    return 0;
}

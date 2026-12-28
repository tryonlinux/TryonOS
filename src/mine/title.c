// title.c: the title screen, and the lists of worlds. Part of src/bin/games/mine.c.

// Every world is a file named after its mode and seed, so those need no opening to list.
enum { WORLDS = 1000, LISTED = 6, SEED_DIGITS = 10 };
static struct { u32 seed, survival, saved; } worlds[WORLDS];
static int world_count;
static void world_path(u32 survival, u32 seed) {
    char n[12];
    scpy(save_path, survival ? "/home/mine/survival-" : "/home/mine/garden-"); scat(save_path, num(n, (int)seed));
}
// Past the word if s starts with it, or 0.
static const char *after(const char *s, const char *word) {
    while (*word) if (*s++ != *word++) return 0;
    return s;
}
static int read_seed(const char *s, u32 *seed) {
    if (!*s) return 0;
    for (*seed = 0; *s; s++) {
        if (*s < '0' || *s > '9' || *seed > (MOST_SEED - (u32)(*s - '0')) / 10) return 0;
        *seed = *seed * 10 + (u32)(*s - '0');
    }
    return 1;
}
// Fills worlds, the last played first.
static void find_worlds(void) {
    static char found[WORLDS][64];
    world_count = 0;
    for (int i = list_dir_abs("/home/mine", found, WORLDS); i--;) {
        const char *number = after(found[i], "survival-");
        u32 seed, survival = number != 0, head[9] = {0};    // as far as g.saved
        if (!number) number = after(found[i], "garden-");
        if (!number || !read_seed(number, &seed)) continue;
        world_path(survival, seed);
        FILE *f = fopen_(save_path, MODE_READ, 0);
        if (!f) continue;
        UINTN n = sizeof head;
        u32 saved = !ERR(f->Read(f, &n, head)) && n == sizeof head && head[0] == MAGIC ? head[8] : 0;
        f->Close(f);
        int at = world_count++;
        for (; at && worlds[at - 1].saved < saved; at--) worlds[at] = worlds[at - 1];
        worlds[at].seed = seed; worlds[at].survival = survival; worlds[at].saved = saved;
    }
}
static void delete_world(void) {
    FILE *f = fopen_(save_path, MODE_READ | MODE_WRITE, 0);
    message(f && !f->Delete(f) ? "WORLD DELETED" : "COULD NOT DELETE THAT WORLD");
}
static char *date_text(char *out, u32 t) {
    static const char *months[] = { "JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC" };
    char n[12];
    int hour = t >> 6 & 31, minute = t & 63;
    if (!t) return scpy(out, "NO DATE"), out;
    scpy(out, num(n, t >> 11 & 31)); scat(out, " "); scat(out, months[((t >> 16 & 15) + 11) % 12]);
    scat(out, " "); scat(out, num(n, t >> 20));
    scat(out, hour < 10 ? " 0" : " "); scat(out, num(n, hour)); scat(out, minute < 10 ? ":0" : ":"); scat(out, num(n, minute));
    return out;
}
enum { TITLE, NEW_WORLD, LOAD_WORLD };
enum { GARDEN, SURVIVAL, QUIET, MODES };        // the rows of New World
static int screen, pick, confirm;               // the title's page, the row chosen on it, a delete to confirm
static char typed[SEED_DIGITS + 1];
static void title_row(int y, int h, int on) {
    gfx_rect(W / 2 - 153 * ui, y, 306 * ui, h, on ? 0x425b59 : 0x30494f);
    frame(W / 2 - 153 * ui, y, 306 * ui, h, on ? 0xffdb92 : 0x617a7b);
}
// Making a world takes a moment on a slow machine.
static void wait_text(const char *s) {
    int w = gfx_text_width(s, 2 * ui) + 40 * ui;
    gfx_rect(W / 2 - w / 2, H / 2 - 20 * ui, w, 40 * ui, 0x243c43); frame(W / 2 - w / 2, H / 2 - 20 * ui, w, 40 * ui, 0xd6b980);
    gfx_text_center(W / 2, H / 2 - 8 * ui, 2 * ui, 0xffdfa1, s);
    gfx_show();
}
static void draw_title(void) {
    int cx = W / 2, bw = 330 * ui, bh = 296 * ui, x = cx - bw / 2, y = H / 2 - bh / 2, left = cx - 143 * ui;
    draw_view((Hit){0});
    gfx_rect(x + 3 * ui, y + 4 * ui, bw, bh, 0x172b34);
    gfx_rect(x, y, bw, bh, 0x243c43); frame(x, y, bw, bh, 0xd6b980);
    gfx_text_center(cx, y + 13 * ui, 5 * ui, 0xffdfa1, "MINE");
    static const char *under[] = { "YOUR OWN LITTLE WORLD", "NEW WORLD", "LOAD WORLD" };
    gfx_text_center(cx, y + 56 * ui, ui, 0xb5d9c9, under[screen]);
    const char *hint;
    if (screen == TITLE) {
        static const char *rows[] = { "NEW WORLD", "LOAD WORLD", "QUIT TO THE SHELL" };
        for (int i = 0; i < 3; i++) {
            title_row(y + (86 + i * 50) * ui, 40 * ui, i == pick);
            gfx_text_center(cx, y + (99 + i * 50) * ui, 2 * ui, i == 1 && !world_count ? 0x90aaa8 : 0xfff1d6, rows[i]);
        }
        hint = "UP/DOWN CHOOSE    ENTER OPENS    M SOUND";
    } else if (screen == NEW_WORLD) {
        static const char *modes[MODES][2] = {
            { "GARDEN", "EVERY BLOCK, UNLIMITED. NOTHING CAN HURT YOU." },
            { "SURVIVAL", "MINE, CRAFT AND EAT. SILLY VISITORS AT NIGHT." },
            { "QUIET SURVIVAL", "MINE, CRAFT AND EAT. NOBODY COMES AT NIGHT." } };
        for (int i = 0; i < MODES; i++) {
            int top = y + (74 + i * 42) * ui;
            title_row(top, 38 * ui, i == pick);
            gfx_text(left, top + 6 * ui, 2 * ui, 0xfff1d6, modes[i][0]);
            gfx_text(left, top + 25 * ui, ui, 0xb5d9c9, modes[i][1]);
        }
        int top = y + 204 * ui, at = left + 40 * ui;
        title_row(top, 38 * ui, 0);
        gfx_text(left, top + 9 * ui, ui, 0xffdf9e, "SEED");
        if (typed[0]) { gfx_text(at, top + 9 * ui, ui, 0xfff1d6, typed); at += gfx_text_width(typed, ui); }
        else gfx_text(at + 8 * ui, top + 9 * ui, ui, 0x90aaa8, "RANDOM");
        gfx_rect(at + 2 * ui, top + 7 * ui, ui, 11 * ui, 0xffdf9e);
        gfx_text(left, top + 23 * ui, ui, 0xb5d9c9, "TYPE A NUMBER. THE SAME SEED IS THE SAME WORLD.");
        gfx_text_center(cx, y + 256 * ui, ui, 0xffdf9e, "ENTER MAKES THIS WORLD");
        hint = "UP/DOWN MODE    0-9 SEED    ESC BACK";
    } else {
        int first = pick / LISTED * LISTED;
        for (int i = first; i < first + LISTED && i < world_count; i++) {
            int top = y + (76 + (i - first) * 28) * ui;
            char line[24], n[12];
            title_row(top, 24 * ui, i == pick);
            gfx_text(left, top + 9 * ui, ui, 0xffdf9e, worlds[i].survival ? "SURVIVAL" : "GARDEN");
            scpy(line, "SEED "); scat(line, num(n, (int)worlds[i].seed));
            gfx_text(left + 62 * ui, top + 9 * ui, ui, 0xfff1d6, line);
            date_text(line, worlds[i].saved);
            gfx_text(cx + 143 * ui - gfx_text_width(line, ui), top + 9 * ui, ui, 0xb5d9c9, line);
        }
        if (!world_count) gfx_text_center(cx, y + 140 * ui, ui, 0xfff1d6, "NO WORLDS YET. ESC, THEN NEW WORLD, MAKES ONE.");
        else {
            char line[32] = "WORLD ", n[12];
            scat(line, num(n, pick + 1)); scat(line, " OF "); scat(line, num(n, world_count));
            gfx_text_center(cx, y + 256 * ui, ui, confirm ? 0xffb080 : 0xffdf9e, confirm ? "DELETE THIS WORLD FOR GOOD? Y DELETES, N KEEPS IT" : line);
        }
        hint = "UP/DOWN CHOOSE   ENTER PLAYS   X DELETES   ESC BACK";
    }
    gfx_text_center(cx, y + 275 * ui, ui, 0xffdf9e, hint);
    if (notice[0]) {
        int w = gfx_text_width(notice, ui) + 16 * ui;
        gfx_rect(cx - w / 2, 16 * ui, w, 17 * ui, 0x243c43);
        gfx_text_center(cx, 21 * ui, ui, 0xffdf9e, notice);
    }
    gfx_show();
}
static void open_screen(int to) {
    screen = to; confirm = 0; typed[0] = 0;
    find_worlds();
    pick = to == TITLE && world_count ? 1 : 0;  // with worlds to go back to, Enter leads there
}
// A world nobody is in, seen from above, for the title to turn over.
static void backdrop(void) {
    wait_text("GETTING READY...");
    make_world(0, (u32)rnd(MOST_SEED));
    g.y += 9; g.pitch = -0.25f; day = 0.15f; light_stale = ALL;
}
// 1 once there is a world to play in g, 0 to leave.
static int title(void) {
    open_screen(TITLE);
    u64 last = time_us();
    for (;;) {
        u64 now = time_us();
        float dt = (now - last) / 1000000.0f;
        last = now;
        g.yaw += (dt > 0.15f ? 0.15f : dt) * 0.06f;
        if (g.yaw > PI) g.yaw -= 2 * PI;
        int k;
        mouse_read(&mouse);
        while ((k = pollkey()) >= 0 || (k = mouse_key()) >= 0) {
            if (k >= 'A' && k <= 'Z') k += 'a' - 'A';
            int enter = k == '\r' || k == '\n' || k == ' ', rows = screen == TITLE ? 3 : screen == NEW_WORLD ? MODES : world_count;
            if (confirm) {
                confirm = 0;
                if (k == 'y') { delete_world(); open_screen(world_count > 1 ? LOAD_WORLD : TITLE); }
            }
            else if (is_mute(k)) message(sound_muted ? "SOUND OFF" : "SOUND ON");
            else if (k == K_UP && rows) pick = (pick + rows - 1) % rows;
            else if (k == K_DOWN && rows) pick = (pick + 1) % rows;
            else if (is_quit(k)) { if (screen == TITLE) return 0; open_screen(TITLE); }
            else if (screen == TITLE) {
                if (k == 'n' || (enter && pick == 0)) open_screen(NEW_WORLD);
                else if (k == 'l' || (enter && pick == 1)) open_screen(LOAD_WORLD);
                else if (enter) return 0;
            } else if (screen == NEW_WORLD) {
                int n = slen(typed);
                u32 seed;
                if (k >= '0' && k <= '9' && n < SEED_DIGITS) {
                    typed[n] = (char)k; typed[n + 1] = 0;
                    if (!read_seed(typed, &seed)) { typed[n] = 0; message("SEEDS GO UP TO 2147483647"); }
                } else if (k == '\b' && n) typed[n - 1] = 0;
                else if (enter) {
                    int chosen = read_seed(typed, &seed);
                    do {
                        if (!chosen) seed = (u32)rnd(MOST_SEED);
                        world_path(pick != GARDEN, seed);
                    } while (!chosen && kind(save_path));
                    if (!kind(save_path)) { wait_text("MAKING YOUR WORLD..."); make_world(pick != GARDEN, seed); g.creatures = pick == SURVIVAL; return 1; }
                    message("YOU HAVE THAT WORLD ALREADY - LOAD WORLD OPENS IT");
                }
            } else if (world_count) {
                world_path(worlds[pick].survival, worlds[pick].seed);
                if (k == 'x' || k == K_DEL) confirm = 1;
                else if (enter) {
                    wait_text("OPENING YOUR WORLD...");
                    if (load_world()) {
                        if (changed) message("YOUR ISLANDS NOW FLOAT OVER A WHOLE NEW LAND");
                        return 1;
                    }
                    message("CANNOT READ THAT WORLD - IT WAS LEFT UNTOUCHED");
                    backdrop();
                }
            }
        }
        if (notice[0] && now >= notice_until) notice[0] = 0;
        draw_title();
        wait_frame(30);
    }
}

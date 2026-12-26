// Mine: a little world to reshape, one block at a time.
// Explore, combine materials, and build something of your own. No borrowed assets.
#include "game.h"

ABOUT("", "a first-person block world: explore, build, farm or survive (F1 controls, saves on quit)")

// One program in parts, in order: each uses the ones above it.
#include "../../mine/blocks.c"
#include "../../mine/terrain.c"
#include "../../mine/saves.c"
#include "../../mine/ray.c"
#include "../../mine/actions.c"
#include "../../mine/creatures.c"
#include "../../mine/survival.c"
#include "../../mine/view.c"
#include "../../mine/screens.c"
#include "../../mine/player.c"
#include "../../mine/title.c"

static void strike(void) {
    int i = aimed_animal();
    if (i >= ANIMALS) bop(i);
    else edit(0);
}
// The right button on an animal, a visitor or a block with a use, or with something in hand
// that is only for eating. 0 if there is nothing to use.
static int use_aimed(void) {
    int bite = g.survival && g.bag[g.selected] && (g.selected == BREAD || g.selected == PIE);
    if (aimed_animal() < 0 && !has_use(aim().type) && !bite) return 0;
    use();
    return 1;
}
// The wheel goes through the blocks one at a time; in survival, only those you have.
static void choose(int type) {
    int step = type > (int)g.selected ? 1 : -1;
    for (int i = 1; i < MATERIALS; i++, type += step) {
        type = (type + MATERIALS - 2) % (MATERIALS - 1) + 1;
        if (!g.survival || g.bag[type]) { g.selected = (u32)type; changed = redraw = 1; return; }
    }
}
// Moves over the grid of blocks, whose last row is a short one.
static void move_cursor(int across, int down) {
    enum { ALL_BLOCKS = MATERIALS - 1, ROWS = (ALL_BLOCKS - 1) / PICK_ROW + 1 };
    int column = cursor % PICK_ROW, row = cursor / PICK_ROW;
    do {
        column = (column + across + PICK_ROW) % PICK_ROW; row = (row + down + ROWS) % ROWS;
        cursor = row * PICK_ROW + column;
    } while (cursor >= ALL_BLOCKS);
}
// Into the open storage box if you have any of the chosen block, or else, or if asked, out of it.
static void swap_stored(int out) {
    int type = cursor + 1;
    u16 *stored = g.crate[box].bag;
    if (!g.bag[type] || out) {
        if (!stored[type]) return;
        move_all(stored, g.bag, type);
        if (!g.bag[g.selected]) g.selected = (u32)type;
    } else move_all(g.bag, stored, type);
    changed = 1; sound_play(place_sound);
}
// Plays the world in g until it is left.
static void play(void) {
    help = 1; menu = zoom = 0; day = 0.15f; velocity_y = walk_phase = 0; swing_time = -1;
    strikes = struck.type = 0; hunger = healing = hurt_time = sprouting = arriving = bumped = sparkling = 0;
    night_told = 0; sparks_clear();
    memset(mood, 0, sizeof mood);
    redraw = 1; light_stale = ALL;
    disturb(0, 0); disturb(NX - 1, NZ - 1);     // it may have been left with water still running
    u64 last = time_us();
    int done = 0;
    while (!done) {
        u64 now = time_us();
        float dt = (now - last) / 1000000.0f;
        last = now;
        if (dt > 0.15f) dt = 0.15f;
        // Read actual press transitions, not keyboard repeat or the held state: even a
        // tap released during a slow render jumps once, while holding Space never flies.
        KEY_EVENT event;
        int jump = 0;
        while (key_event(&event)) if (!help && !menu && event.key == ' ' && event.down) jump = 1;
        mouse_read(&mouse);
        // The buttons mine and place, and holding one goes on doing it. The right one uses a thing that has a use.
        static float again;
        if (help && mouse.pressed) { help = mouse.pressed = 0; mouse.buttons = 0; redraw = 1; }
        if (!help && !menu) {
            again = mouse.pressed ? 0.45f : again - dt;
            int act = mouse.pressed ? mouse.pressed : again <= 0 ? mouse.buttons : 0;
            if (act && !mouse.pressed) again = 0.25f;
            if (act & 1) strike();
            else if (act & 2 && !(mouse.pressed & 2 ? use_aimed() : 0)) edit(1);
            if (mouse.wheel) { choose((int)g.selected + (mouse.wheel > 0 ? 1 : -1)); }
            mouse.pressed = 0;
        }
        int k;
        while ((k = pollkey()) >= 0 || (menu && (k = mouse_key()) >= 0)) {
            if (k >= 'A' && k <= 'Z') k += 'a' - 'A';
            if (is_mute(k)) { message(sound_muted ? "SOUND OFF" : "SOUND ON"); continue; }
            if (menu == 3) {
                if (k == 'v' || k == K_ESC || k == '\r' || k == '\n') menu = 0;
                redraw = 1; jump = 0; continue;
            }
            if (menu) {
                if (k == K_ESC || k == (menu == 1 ? 'i' : menu == 2 ? 'c' : 'f')) menu = 0;
                else if (menu != 2 && (k == K_UP || k == K_DOWN || k == K_LEFT || k == K_RIGHT)) move_cursor((k == K_RIGHT) - (k == K_LEFT), (k == K_DOWN) - (k == K_UP));
                else if (menu == 4) { if (k == '\r' || k == '\n' || k == ' ' || k == 'x') swap_stored(k == 'x'); }
                else if (k == K_UP) cursor = (cursor + recipe_count() - 1) % recipe_count();
                else if (k == K_DOWN) cursor = (cursor + 1) % recipe_count();
                else if (menu == 2 && k == 'b') cursor = (cursor + 5) % recipe_count();
                else if (k == '\r' || k == '\n' || k == ' ' || (menu == 2 && k >= '1' && k <= '5')) {
                    if (menu == 1) { g.selected = cursor + 1; changed = 1; menu = 0; }
                    else craft(k >= '1' && k <= '5' ? cursor / 5 * 5 + k - '1' : cursor);
                }
                redraw = 1; jump = 0;
                continue;
            }
            if (is_quit(k)) {
                if (save_world() || !ask("SAVE FAILED", 0xffb080, "SPACE: KEEP PLAYING    Q: LEAVE WITHOUT SAVING")) done = 1;
                redraw = 1; break;
            }
            if (k == K_F1) { help = !help; redraw = 1; }
            else if (help) { if (k == '\r' || k == '\n' || k == ' ') { help = 0; redraw = 1; } }
            else if (k == 'z') { zoom = !zoom; redraw = 1; }
            else if (k == 'v') { menu = 3; redraw = 1; jump = 0; }
            else if (k == 't') { travel(); jump = 0; }
            else if (k == 'n') {
                int night = daylight() > 0.5f;
                day = night ? 0.8f : 0.06f;
                message(night ? "NIGHT FALLS - LANTERNS LIGHT THE WAY" : "GOOD MORNING");
            }
            else if (k == 'i' || k == 'c') { menu = k == 'i' ? 1 : 2; cursor = menu == 1 ? (int)g.selected - 1 : g.survival ? GARDEN_RECIPES : 0; redraw = 1; jump = 0; }
            else if (k == 'p') {
                Hit h = aim();
                if (h.type == BEDROCK) message("BEDROCK IS THE PERMANENT WORLD BOUNDARY");
                else if (h.type) { g.selected = item(h.type); changed = redraw = 1; message("MATCHED THE BLOCK AT YOUR CROSSHAIR"); }
                else message("AIM AT A BLOCK WITHIN SEVEN PACES");
            }
            else if (k == 'b') {
                // In survival, on to the next row that holds anything.
                for (int row = 0, any = !g.survival; row < (MATERIALS - 1) / 5; row++) {
                    g.selected = 1 + (g.selected - 1 + 5) % (MATERIALS - 1);
                    for (int i = 0; i < 5; i++) any |= g.bag[(g.selected - 1) / 5 * 5 + 1 + i];
                    if (any) break;
                }
                changed = redraw = 1;
            }
            else if (k == 'f') use();
            else if (k >= '1' && k <= '5') { g.selected = (g.selected - 1) / 5 * 5 + k - '0'; changed = redraw = 1; }
            else if (k == 'x') strike();
            else if (k == 'e') edit(1);
            else if (k == K_F5) save_world();
        }
        if (done) break;
        if (!help && !menu) {
            move_player(dt, jump);
            if (g.survival) live(dt);
            tend(dt);
            move_animals(dt);
            for (float left = dt; sparkling > 0 && left > 0; left -= 0.017f) { sparks_step(0.08f * ui); sparkling -= 0.017f; redraw = 1; }
            static float flowing;
            if ((flowing += dt) > 0.2f) { flowing = 0; if (water_stale && flow()) changed = redraw = 1; }
            // The sky moves on even while you stand still; fireflies, animals and ripples, faster.
            int rate = fireflies() || sees_animals ? DAY_SECONDS * 10 : sees_water ? DAY_SECONDS * 4 : 300, step = (int)(day * rate);
            day += dt / DAY_SECONDS;
            if (day >= 1) day -= 1;
            if (step != (int)(day * rate)) redraw = 1;
        }
        if (notice[0] && now >= notice_until) { notice[0] = 0; redraw = 1; }
        // Advance with the capped frame step so software-emulated slow frames still
        // show the swing instead of finishing it before the world has rendered.
        if (swing_time >= 0) { redraw = 1; swing_time += dt; if (swing_time >= 0.55f) swing_time = -1; }
        if (redraw) { draw(); redraw = 0; }
        wait_frame(30);
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!(pic = gfx_start(&W, &H))) { print("mine: this screen has no pixel graphics\n"); return 1; }
    ui = H >= 700 && W >= 1100 ? 2 : 1;
    mouse_begin();
    backdrop();
    while (title()) {
        cores_start();              // they draw together, and rest while you choose a world
        play();
        cores_stop();
    }
    sound_stop(); gfx_end();
    return 0;
}

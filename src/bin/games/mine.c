// Mine: a little floating garden to reshape, one block at a time.
// Explore, combine materials, and build something of your own. No borrowed assets.
#include "game.h"

ABOUT("", "a first-person sky garden: walk, jump, build or survive (F1 controls, saves on quit)")

// One program in parts, in order: each uses the ones above it.
#include "../../mine/blocks.c"
#include "../../mine/terrain.c"
#include "../../mine/ray.c"
#include "../../mine/actions.c"
#include "../../mine/creatures.c"
#include "../../mine/survival.c"
#include "../../mine/view.c"
#include "../../mine/screens.c"
#include "../../mine/player.c"
#include "../../mine/title.c"

// Plays the world in g until it is left.
static void play(void) {
    help = 1; menu = zoom = 0; day = 0.15f; velocity_y = walk_phase = 0; swing_time = -1; notice[0] = 0;
    strikes = struck.type = 0; hunger = healing = hurt_time = sprouting = arriving = bumped = sparkling = 0;
    night_told = 0; sparks_clear();
    memset(mood, 0, sizeof mood);
    light_stale = water_stale = redraw = 1;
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
        int k;
        while ((k = pollkey()) >= 0) {
            if (k >= 'A' && k <= 'Z') k += 'a' - 'A';
            if (is_mute(k)) { message(sound_muted ? "SOUND OFF" : "SOUND ON"); continue; }
            if (menu == 3) {
                if (k == 'v' || k == K_ESC || k == '\r' || k == '\n') menu = 0;
                redraw = 1; jump = 0; continue;
            }
            if (menu) {
                if (k == K_ESC || k == (menu == 1 ? 'i' : 'c')) menu = 0;
                else if (k == K_UP) cursor = (cursor + (menu == 1 ? MATERIALS - 6 : recipe_count() - 1)) % (menu == 1 ? MATERIALS - 1 : recipe_count());
                else if (k == K_DOWN) cursor = (cursor + (menu == 1 ? 5 : 1)) % (menu == 1 ? MATERIALS - 1 : recipe_count());
                else if (menu == 2 && k == 'b') cursor = (cursor + 5) % recipe_count();
                else if (menu == 1 && k == K_LEFT) cursor = cursor / 5 * 5 + (cursor % 5 + 4) % 5;
                else if (menu == 1 && k == K_RIGHT) cursor = cursor / 5 * 5 + (cursor % 5 + 1) % 5;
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
            else if (k == 'x' && aimed_animal() >= ANIMALS) bop(aimed_animal());
            else if (k == 'x' || k == 'e') edit(k == 'e');
            else if (k == K_F5) save_world();
        }
        if (done) break;
        if (!help && !menu) {
            move_player(dt, jump);
            if (g.survival) live(dt);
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
    backdrop();
    while (title()) play();
    sound_stop(); gfx_end();
    return 0;
}

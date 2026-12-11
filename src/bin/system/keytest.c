// Held-key diagnostic. `log` avoids cursor drawing for serial/QEMU tests.
#include "../../lib.h"
ABOUT("[auto|ps2|usb|firmware] [log]", "show held keys and press/release events (Esc exits)")

static const struct { int code; const char *name; } keys[] = {
    {K_UP,"UP"},{K_DOWN,"DOWN"},{K_LEFT,"LEFT"},{K_RIGHT,"RIGHT"},
    {'w',"W"},{'a',"A"},{'s',"S"},{'d',"D"},{' ',"SPACE"},
    {'z',"Z"},{'x',"X"},{'l',"L"},{'/',"/"},{'q',"Q"},
    {K_LSHIFT,"LSHIFT"},{K_RSHIFT,"RSHIFT"},{K_LCTRL,"LCTRL"},{K_RCTRL,"RCTRL"},
    {K_LALT,"LALT"},{K_RALT,"RALT"},{K_ESC,"ESC"}
};
static const char *label(int k) {
    for (UINTN i = 0; i < sizeof keys / sizeof keys[0]; i++) if (keys[i].code == k) return keys[i].name;
    return "key";
}
EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char *a[3]; int n = split(args, a, 3), log = 0;
    const char *mode = "auto";
    for (int i = 0; i < n; i++) {
        if (seq(a[i], "log")) log = 1;
        else if (seq(a[i], "auto") || seq(a[i], "ps2") || seq(a[i], "usb") || seq(a[i], "firmware")) mode = a[i];
        else { print("usage: keytest [auto|ps2|usb|firmware] [log]\n"); return 1; }
    }
    keys_begin(mode);
    if (!log) { con_clear(); con_cursor(0); }
    print("keytest: %s\n", keys_backend());
    print("Hold arrows + WASD + Space together, then release each. Esc exits.\n");
    print("Automatic exit after 60 seconds; firmware input returns on exit.\n");
    if (log) print("READY\n");
    u64 end = time_us() + 60000000, last = 0;
    int quit = 0, count = 0;
    KEY_EVENT e;
    while (!quit && time_us() < end) {
        while (key_event(&e)) {
            count++;
            if (!log) { con_goto(0, 10); con_attr(0x07); }
            print("%s %s (%d) event %d      %s", e.down ? "PRESS" : "RELEASE", label(e.key), e.key, count, log ? "\n" : "");
            if (e.key == K_ESC && e.down) quit = 1;
        }
        if (!log && time_us() - last > 30000) {
            last = time_us();
            con_goto(0, 0); con_attr(0x07); print("keytest: %-45s", keys_backend());
            for (UINTN i = 0; i < sizeof keys / sizeof keys[0]; i++) {
                con_goto((i % 7) * 10, 4 + i / 7);
                con_attr(key_held(keys[i].code) ? 0x2f : 0x07);
                print(" %-8s", keys[i].name);
            }
        }
        // Drain the separate compatibility queue; transitions remain in key_event's queue.
        while (pollkey() >= 0);
        flush(); BS->Stall(2000);
    }
    keys_end();
    con_attr(0x07); con_cursor(1);
    if (!log) con_goto(0, 12);
    print("\nkeytest: firmware keyboard restored\n");
    return 0;
}

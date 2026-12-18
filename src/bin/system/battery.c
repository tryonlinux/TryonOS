// battery: how charged the battery is, whether it's charging, how long it will last, and how
// worn it is (lib.c's battery(): a ThinkPad's embedded controller). The shell shows the
// percentage in front of its prompt too.
//   battery           once
//   battery -watch    keeps it up to date (every 2 s) until a key
#include "../../lib.h"

ABOUT("[-watch]", "the battery: charge, charging or not, time left, wear")

static void wh(int mwh) { print("%d.%d Wh", mwh / 1000, mwh % 1000 / 100); }
static void minutes(int m) {
    if (m >= 60) print("%d h %d min", m / 60, m % 60);
    else print("%d min", m < 1 ? 1 : m);
}
static int colour(const BATTERY *b) {
    return b->charging || b->ac ? 0x0a : b->percent < 10 || b->critical ? 0x0c : b->percent < 30 ? 0x0e : 0x0f;
}

static void show(const BATTERY *b) {
    con_attr(0x07); print("Battery: ");
    con_attr(colour(b)); print("%d%%", b->percent);
    con_attr(0x07);
    if (b->charging) print(", charging");
    else if (b->discharging) print(b->critical ? ", running low" : ", on battery");
    else if (b->ac) print(", full, plugged in");
    if (b->charging || (b->ac && b->discharging)) print(" (plugged in)");
    print("\n  [");
    int filled = (b->percent + 2) / 4;                  // 25 cells
    for (int i = 0; i < 25; i++) { con_attr(i < filled ? colour(b) : 0x08); putw(0x2588); }   // (dark grey: empty)
    con_attr(0x07);
    print("]\n");
    if (b->now_mwh >= 0 && b->full_mwh > 0) { print("  energy   "); wh(b->now_mwh); print(" of "); wh(b->full_mwh); print("\n"); }
    if (b->mw > 0) {
        print("  power    %s %d.%d W", b->charging ? "charging at" : "using", b->mw / 1000, b->mw % 1000 / 100);
        if (b->discharging) { print(": about "); minutes(b->now_mwh * 60 / b->mw); print(" left"); }
        else if (b->charging && b->full_mwh > b->now_mwh) { print(": full in about "); minutes((b->full_mwh - b->now_mwh) * 60 / b->mw); }
        print("\n");
    }
    if (b->design_mwh > 0 && b->full_mwh > 0) {
        print("  wear     holds "); wh(b->full_mwh); print(" of "); wh(b->design_mwh);
        print(" when new (%d%%)", (int)((long long)b->full_mwh * 100 / b->design_mwh));
        if (b->cycles >= 0) print(", %d charge cycles", b->cycles);
        print("\n");
    }
    if (b->mv) print("  voltage  %d.%02d V, %d mA\n", b->mv / 1000, b->mv % 1000 / 10, b->ma);
    if (b->maker[0] || b->model[0]) print("  battery  %s %s%s%s\n", b->maker, b->model, b->chemistry[0] ? ", " : "", b->chemistry);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    BATTERY b;
    if (!battery(&b, 1)) {
        print("battery: no battery here that TryonOS can read (it knows ThinkPads so far)\n");
        return 1;
    }
    if (!seq(args, "-watch") && !seq(args, "-w")) { show(&b); return 0; }
    con_cursor(0);
    for (;;) {
        con_clear();
        show(&b);
        con_attr(0x08); print("\n  (updates every 2 seconds; any key stops)\n"); con_attr(0x07);
        flush();
        u64 until = time_us() + 2000000;
        int k = -1;
        while (time_us() < until && (k = pollkey()) < 0) sleep_ms(20);
        if (k >= 0) break;
        if (!battery(&b, 1)) break;
    }
    con_cursor(1);
    return 0;
}

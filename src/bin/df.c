// df: how full the USB stick is.
#include "../lib.h"

ABOUT("", "show how much space is used and free on the USB stick")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    u64 size, avail;
    char label[64];
    if (!disk_info(&size, &avail, label) || !size) { print("df: the firmware won't say\n"); return 1; }
    u64 used = size - avail;
    int pct = (int)(used * 100 / size);
    print("USB stick %s\n", label[0] ? label : "(no name)");
    print("  size  "); print_size(size); print("\n");
    print("  used  "); print_size(used); print("  (%d%%)\n", pct);
    print("  free  "); print_size(avail); print("\n  ");
    con_attr(pct > 90 ? 0x4f : 0x2f);                       // a bar: green, or red when nearly full
    for (int i = 0; i < pct * 40 / 100; i++) putch(' ');
    con_attr(0x8f);
    for (int i = pct * 40 / 100; i < 40; i++) putch(' ');
    con_attr(0x07);
    print("\n");
    return 0;
}

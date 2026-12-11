// sysinfo: what this computer is: its CPU, memory, firmware, screen and USB stick.
#include "../../lib.h"

ABOUT("", "show what this computer is: CPU, memory, firmware, screen, USB stick")

static void label(const char *s) { con_attr(0x0b); print("%-12s", s); con_attr(0x07); }

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    u32 r[4];

    // The CPU's name: 48 characters, asked for 16 at a time (CPUID 0x80000002..4).
    char name[49] = "";
    cpuid(0x80000000, r);
    if (r[0] >= 0x80000004) {
        for (u32 i = 0; i < 3; i++) { cpuid(0x80000002 + i, r); memcpy(name + i * 16, r, 16); }
        name[48] = 0;
    }
    char *n = name;
    while (*n == ' ') n++;
    label("TryonOS"); print("%s\n", TRYONOS_VERSION);
    label("CPU"); print("%s\n", n[0] ? n : "(unknown)");
    label("cores"); print("%d\n", cpu_count());

    // What it can do: features the CPU reports in CPUID leaves 1 and 7.
    cpuid(0, r);
    u32 max = r[0];
    cpuid(1, r);
    u32 c1 = r[2], d1 = r[3], b7 = 0;
    if (max >= 7) { cpuid(7, r); b7 = r[1]; }
    label("features");
    if (d1 >> 26 & 1) print("SSE2 ");
    if (c1 >> 20 & 1) print("SSE4.2 ");
    if (c1 >> 28 & 1) print("AVX ");
    if (b7 >> 5 & 1) print("AVX2 ");
    if (c1 >> 12 & 1) print("FMA ");
    if (b7 >> 16 & 1) print("AVX-512 ");
    if (c1 >> 5 & 1) print("VT-x ");
    print("\n");

    u64 total, avail, largest;
    memory_info(&total, &avail, &largest);
    label("memory"); print_size(total); print(" ("); print_size(avail); print(" free)\n");

    // The firmware: its maker, and which version of the UEFI standard it follows.
    u32 rev = ST->Hdr.Revision;
    label("firmware"); print("%S, UEFI %d.%d\n", ST->FirmwareVendor, rev >> 16, (rev & 0xffff) / 10);

    int cols, rows;
    con_size(&cols, &rows);
    label("screen"); print("%d x %d characters\n", cols, rows);

    u64 size, free_;
    char vol_name[64];
    if (disk_info(&size, &free_, vol_name)) {
        label("USB stick"); print_size(size); print(" ("); print_size(free_); print(" free)\n");
    }
    EFI_TIME t;
    if (!ERR(ST->RuntimeServices->GetTime(&t, 0))) {
        label("clock");
        print("%d-%c%d-%c%d %d:%c%d\n", t.Year, '0' + t.Month / 10, t.Month % 10, '0' + t.Day / 10, t.Day % 10,
              t.Hour, '0' + t.Minute / 10, t.Minute % 10);
    }
    return 0;
}

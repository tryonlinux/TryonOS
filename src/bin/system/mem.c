// mem: how much memory (RAM) the computer has, and how much is free.
#include "../../lib.h"

ABOUT("[-v]", "show how much memory there is and how much is free (-v: the whole memory map)")

// What each kind of memory in the firmware's map is (the UEFI standard numbers them).
static const char *kinds[] = { "reserved", "program code", "program data", "firmware code",
    "firmware data", "runtime code", "runtime data", "free", "broken", "ACPI tables", "ACPI saved",
    "device", "device ports", "PAL code", "persistent", "not accepted yet" };

static void show_map(void) {
    UINTN size = 0, key, dsize;
    u32 version;
    BS->GetMemoryMap(&size, 0, &key, &dsize, &version);
    size += 4096;
    u8 *map = malloc(size);
    if (!map || ERR(BS->GetMemoryMap(&size, map, &key, &dsize, &version))) { print("mem: no memory map\n"); return; }
    static char text[200000];
    UINTN len = 0;
    for (UINTN o = 0; o < size && len < sizeof text - 100; o += dsize) {
        MEMORY_DESCRIPTOR *d = (MEMORY_DESCRIPTOR *)(map + o);
        u64 a = d->PhysicalStart, kb = d->NumberOfPages * 4;
        text[len++] = ' ';
        for (int i = 11; i >= 0; i--) text[len++] = "0123456789abcdef"[(a >> (i * 4)) & 15];
        const char *k = d->Type < 16 ? kinds[d->Type] : "other";
        char num[24]; int n = 0;
        do { num[n++] = '0' + kb % 10; kb /= 10; } while (kb);
        text[len++] = ' '; text[len++] = ' ';
        for (int i = n; i < 10; i++) text[len++] = ' ';
        while (n) text[len++] = num[--n];
        const char *u = " KB  ";
        while (*u) text[len++] = *u++;
        while (*k) text[len++] = *k++;
        text[len++] = '\n';
    }
    print("     address        size  kind\n");
    page(text, len);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (seq(args, "-v")) { show_map(); return 0; }
    u64 total, avail, largest;
    memory_info(&total, &avail, &largest);
    if (!total) { print("mem: the firmware won't say\n"); return 1; }
    int pct = (int)((total - avail) * 100 / total);
    print("memory   "); print_size(total); print("\n");
    print("in use   "); print_size(total - avail); print("  (%d%%: the firmware, TryonOS and this program)\n", pct);
    print("free     "); print_size(avail); print("\n");
    print("biggest free block  "); print_size(largest);
    print("  (the most one program can have in one piece)\n");
    return 0;
}

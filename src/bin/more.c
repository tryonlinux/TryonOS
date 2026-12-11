// more: show a file a screenful at a time.  Usage: more <file>, or: help | more
#include "../lib.h"

ABOUT("<file>", "show a file (or what's piped in: help | more) a screenful at a time")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    UINTN n;
    char *data = read_input(args, "more", &n);
    if (!data) return 1;
    page(data, n);
    free(data);
    return 0;
}

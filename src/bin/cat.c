// cat: print a file.  Usage: cat <file>   (cat notes.txt | grep milk)
#include "../lib.h"

ABOUT("<file>", "print a file")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    UINTN n;
    char *data = read_input(args, "cat", &n);
    if (!data) return 1;
    for (UINTN i = 0; i < n; i++) if (data[i] != '\r') putch(data[i]);
    if (n && data[n - 1] != '\n') putch('\n');
    free(data);
    return 0;
}

// head: print the first lines of a file.  Usage: head [-n] <file>   (head -20 notes.txt)
#include "../lib.h"

ABOUT("[-n] <file>", "print the first 10 (or n) lines of a file")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    const char *a = args;
    int lines = 10;
    if (a[0] == '-') {                                  // -20 or -n 20
        a++;
        if (*a == 'n') { a++; while (*a == ' ') a++; }
        lines = 0;
        while (*a >= '0' && *a <= '9') lines = lines * 10 + *a++ - '0';
        while (*a == ' ') a++;
    }
    UINTN n;
    char *data = read_input(a, "head", &n);         // the file, or what's piped in
    if (!data) return 1;
    UINTN i = 0;
    for (int line = 0; line < lines && i < n; i++) {
        if (data[i] != '\r') putch(data[i]);
        if (data[i] == '\n') line++;
    }
    if (i && data[i - 1] != '\n') putch('\n');
    free(data);
    return 0;
}

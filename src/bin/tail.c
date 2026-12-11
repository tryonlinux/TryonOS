// tail: print the last lines of a file.  Usage: tail [-n] <file>   (tail -20 notes.txt)
#include "../lib.h"

ABOUT("[-n] <file>", "print the last 10 (or n) lines of a file")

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
    char *data = read_input(a, "tail", &n);         // the file, or what's piped in
    if (!data) return 1;
    // Walk back from the end, counting line breaks (a final one ends the last line, so skip it).
    UINTN start = n;
    if (start && data[start - 1] == '\n') start--;
    int seen = 0;
    while (start > 0 && lines > 0) {
        if (data[start - 1] == '\n' && ++seen == lines) break;
        start--;
    }
    if (lines == 0) start = n;
    for (UINTN i = start; i < n; i++) if (data[i] != '\r') putch(data[i]);
    if (n > start && data[n - 1] != '\n') putch('\n');
    free(data);
    return 0;
}

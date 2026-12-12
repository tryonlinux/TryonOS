// echo: print its words.  Usage: echo [-n] words...   (echo hello > note.txt)
#include "../lib.h"

ABOUT("[-n] <words>", "print the words (-n: without a new line after them)")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char *w[100];
    int n = split(args, w, 100), first = 0, newline = 1;
    if (n && w[0][0] == '-' && w[0][1] == 'n' && !w[0][2]) { newline = 0; first = 1; }
    for (int i = first; i < n; i++) {
        if (i > first) putch(' ');
        puts_(w[i]);
    }
    if (newline) putch('\n');
    return 0;
}

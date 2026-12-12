// uniq: print a file's lines (or piped lines) once where the same line comes several times in a
// row. Usage: uniq [-c] [-d] [-i] [file]   (sort words.txt | uniq -c)
#include "../lib.h"

ABOUT("[-c] [-d] [-i] [file]", "drop repeated lines (count them, only repeats, ignoring case)")

static int same(const char *a, const char *b, int fold) {
    while (*a && *b && (fold ? upper(*a) == upper(*b) : *a == *b)) { a++; b++; }
    return !*a && !*b;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char *w[8];
    int nw = split(args, w, 8), counts = 0, only_repeats = 0, fold = 0;
    const char *name = "";
    for (int i = 0; i < nw; i++) {
        if (w[i][0] == '-' && w[i][1]) {
            for (const char *f = w[i] + 1; *f; f++)
                if (*f == 'c') counts = 1; else if (*f == 'd') only_repeats = 1; else if (*f == 'i') fold = 1;
                else { print("uniq: I don't know -%c\n", *f); return 1; }
        } else name = w[i];
    }
    UINTN len;
    char *d = read_input(name, "uniq", &len);
    if (!d) return 1;
    const char *prev = 0;
    u64 times = 0;
    for (char *p = d, *end = d + len; ; ) {
        const char *line = 0;
        if (p < end) {
            char *e = p;
            while (e < end && *e != '\n') e++;
            char *q = e;
            if (q > p && q[-1] == '\r') q--;
            *q = 0;
            line = p;
            p = e + 1;
        }
        if (prev && line && same(prev, line, fold)) { times++; continue; }
        if (prev && (!only_repeats || times > 1)) {
            if (counts) print("%7u ", times);
            puts_(prev);
            putch('\n');
        }
        if (!line) break;
        prev = line;
        times = 1;
    }
    free(d);
    return 0;
}

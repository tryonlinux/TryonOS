// wc: count the lines, words and bytes of a file or of what's piped in.
// Usage: wc [-l] [-w] [-c] [file]   (ls | wc -l)
#include "../lib.h"

ABOUT("[-l] [-w] [-c] [file]", "count lines, words and bytes")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char *w[8];
    int n = split(args, w, 8), want_l = 0, want_w = 0, want_c = 0;
    const char *name = "";
    for (int i = 0; i < n; i++) {
        if (w[i][0] == '-' && w[i][1]) {
            for (const char *f = w[i] + 1; *f; f++)
                if (*f == 'l') want_l = 1; else if (*f == 'w') want_w = 1; else if (*f == 'c') want_c = 1;
                else { print("wc: I don't know -%c\n", *f); return 1; }
        } else name = w[i];
    }
    if (!want_l && !want_w && !want_c) want_l = want_w = want_c = 1;
    UINTN len;
    char *d = read_input(name, "wc", &len);
    if (!d) return 1;
    u64 lines = 0, words = 0, bytes = 0;
    int in_word = 0;
    for (UINTN i = 0; i < len; i++) {
        char c = d[i];
        if (c == '\r') continue;                // the screen's line ends: not part of the text
        bytes++;
        if (c == '\n') lines++;
        int space = c == ' ' || c == '\n' || c == '\t';
        if (!space && !in_word) words++;
        in_word = !space;
    }
    free(d);
    if (want_l) print("%7u", lines);
    if (want_w) print("%8u", words);
    if (want_c) print("%8u", bytes);
    if (name[0]) print(" %s", name);
    print("\n");
    return 0;
}

// tr: change or delete characters in piped text (or a file).
// Usage: tr <from> <to> [file] | tr -d <chars> [file]   (cat a.txt | tr a-z A-Z)
#include "../lib.h"

ABOUT("<from> <to> [file] | -d <chars> [file]", "change characters (tr a-z A-Z), or delete them (-d)")

// a set like a-z0-9 or \n, spelled out into its characters
static int expand(const char *s, u8 *out) {
    int n = 0;
    while (*s && n < 256) {
        int c = (u8)*s++;
        if (c == '\\' && *s) {
            c = (u8)*s++;
            c = c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
        }
        if (*s == '-' && s[1]) {                // a range
            int to = (u8)s[1];
            s += 2;
            for (int k = c; k <= to && n < 256; k++) out[n++] = (u8)k;
        } else out[n++] = (u8)c;
    }
    return n;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char *w[4];
    int nw = split(args, w, 4), del = nw && !scmp(w[0], "-d");
    if (nw < 2) { print("usage: tr <from> <to> [file]  or  tr -d <chars> [file]\n"); return 1; }
    u8 from[256], to[256], map[256], drop[256];
    int nf = expand(w[del ? 1 : 0], from), nt = del ? 0 : expand(w[1], to);
    const char *name = nw > 2 ? w[2] : "";
    for (int i = 0; i < 256; i++) { map[i] = (u8)i; drop[i] = 0; }
    for (int i = 0; i < nf; i++) {
        if (del) drop[from[i]] = 1;
        else if (nt) map[from[i]] = to[i < nt ? i : nt - 1];   // a short <to> repeats its last
    }
    UINTN len;
    char *d = read_input(name, "tr", &len);
    if (!d) return 1;
    for (UINTN i = 0; i < len; i++) {
        u8 c = (u8)d[i];
        if (c == '\r') continue;
        if (!drop[c]) putch(map[c]);
    }
    free(d);
    return 0;
}

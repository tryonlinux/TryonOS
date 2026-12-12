// sort: print the lines of a file (or of what's piped in) in order.
// Usage: sort [-r] [-n] [-f] [-u] [file]   (ls | sort -r)
#include "../lib.h"

ABOUT("[-r] [-n] [-f] [-u] [file]", "put lines in order (reverse, by number, ignoring case, unique)")

static int rev, numeric, fold;

static int number_of(const char *s, i64 *v, int *frac) {   // the number a line starts with
    while (*s == ' ' || *s == '\t') s++;
    int neg = *s == '-';
    if (*s == '-' || *s == '+') s++;
    if (*s < '0' || *s > '9') { *v = 0; *frac = 0; return 0; }
    i64 n = 0;
    while (*s >= '0' && *s <= '9') n = n * 10 + (*s++ - '0');
    int f = 0, digits = 0;                      // up to 6 decimal places
    if (*s == '.') for (s++; *s >= '0' && *s <= '9'; s++) if (digits < 6) { f = f * 10 + (*s - '0'); digits++; }
    while (digits++ < 6) f *= 10;
    *v = neg ? -n : n;
    *frac = neg ? -f : f;
    return 1;
}
static int compare(const char *a, const char *b) {
    int r = 0;
    if (numeric) {
        i64 x, y; int fx, fy;
        number_of(a, &x, &fx); number_of(b, &y, &fy);
        r = x < y ? -1 : x > y ? 1 : fx < fy ? -1 : fx > fy ? 1 : 0;
    }
    if (!r) {
        while (*a && (fold ? upper(*a) == upper(*b) : *a == *b)) { a++; b++; }
        int ca = (u8)(fold ? upper(*a) : *a), cb = (u8)(fold ? upper(*b) : *b);
        r = ca < cb ? -1 : ca > cb ? 1 : 0;
    }
    return rev ? -r : r;
}
// merge sort: steady, and fast enough for a whole file
static void merge_sort(char **v, char **tmp, int n) {
    if (n < 2) return;
    int h = n / 2;
    merge_sort(v, tmp, h);
    merge_sort(v + h, tmp, n - h);
    int i = 0, j = h, k = 0;
    while (i < h && j < n) tmp[k++] = compare(v[j], v[i]) < 0 ? v[j++] : v[i++];
    while (i < h) tmp[k++] = v[i++];
    while (j < n) tmp[k++] = v[j++];
    memcpy(v, tmp, (UINTN)n * sizeof *v);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char *w[8];
    int nw = split(args, w, 8), unique = 0;
    const char *name = "";
    for (int i = 0; i < nw; i++) {
        if (w[i][0] == '-' && w[i][1]) {
            for (const char *f = w[i] + 1; *f; f++)
                if (*f == 'r') rev = 1; else if (*f == 'n') numeric = 1; else if (*f == 'f') fold = 1;
                else if (*f == 'u') unique = 1;
                else { print("sort: I don't know -%c\n", *f); return 1; }
        } else name = w[i];
    }
    UINTN len;
    char *d = read_input(name, "sort", &len);
    if (!d) return 1;
    int n = 0;
    for (UINTN i = 0; i < len; i++) if (d[i] == '\n') n++;
    n++;
    char **v = malloc((UINTN)n * sizeof *v * 2);
    if (!v) { print("sort: not enough memory\n"); return 1; }
    int count = 0;
    for (char *p = d, *end = d + len; p < end; ) {     // the lines, without \r or \n
        char *e = p;
        while (e < end && *e != '\n') e++;
        char *q = e;
        if (q > p && q[-1] == '\r') q--;
        *q = 0;
        v[count++] = p;
        p = e + 1;
    }
    merge_sort(v, v + n, count);
    for (int i = 0; i < count; i++) {
        if (unique && i && !compare(v[i], v[i - 1])) continue;
        puts_(v[i]);
        putch('\n');
    }
    free(v);
    free(d);
    return 0;
}

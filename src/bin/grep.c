// grep: print the lines of files that match a pattern.
//   grep [-i] [-n] [-v] [-c] <pattern> <file or folder> ...
// Patterns: plain text matches anywhere in a line, plus
//   .  any character      *  any number of the one before (also none)
//   ^  start of the line  $  end of the line
// e.g. grep -n "^10 PRINT" game.bas, grep -i todo /home. Quotes keep spaces in a pattern.
#include "../lib.h"

ABOUT("[-invc] <pattern> <files>", "print lines that match a pattern (-i any case, -n numbers, -v not, -c count)")

static int nocase, numbers, invert, count_only;

// The matcher is Rob Pike's, from "The Practice of Programming": match_here checks whether
// the pattern matches at this spot in the text; match tries every spot.
static int same(int p, int c) { return p == '.' || (nocase ? upper(p) == upper(c) : p == c); }
static int match_here(const char *re, const char *t, const char *end);
static int match_star(int c, const char *re, const char *t, const char *end) {
    do { if (match_here(re, t, end)) return 1; } while (t < end && same(c, *t++));
    return 0;
}
static int match_here(const char *re, const char *t, const char *end) {
    if (!re[0]) return 1;
    if (re[1] == '*') return match_star(re[0], re + 2, t, end);
    if (re[0] == '$' && !re[1]) return t == end;
    if (t < end && same(re[0], *t)) return match_here(re + 1, t + 1, end);
    return 0;
}
static int match(const char *re, const char *t, const char *end) {
    if (re[0] == '^') return match_here(re + 1, t, end);
    do { if (match_here(re, t, end)) return 1; } while (t++ < end);
    return 0;
}

static char pattern[200];

// Searches text; label goes before each line when there are several files.
static int search_text(const char *data, UINTN n, const char *label) {
    int found = 0, line = 0;
    for (UINTN i = 0; i < n; ) {
        UINTN e = i;
        while (e < n && data[e] != '\n') e++;
        UINTN end = e;
        if (end > i && data[end - 1] == '\r') end--;
        line++;
        if (match(pattern, data + i, data + end) != invert) {
            found++;
            if (!count_only) {
                if (label) { con_attr(0x05); print("%s:", label); }
                if (numbers) { con_attr(0x02); print("%d:", line); }
                con_attr(0x07);
                for (UINTN j = i; j < end; j++) putch(data[j]);
                putch('\n');
            }
        }
        i = e + 1;
    }
    if (count_only) { if (label) print("%s: ", label); print("%d\n", found); }
    return found;
}
static int search(const char *path, const char *label) {     // one file, by its full path
    UINTN n;
    char *data = read_file(path, &n);
    if (!data) { print("grep: cannot read %s\n", label ? label : path); return 0; }
    int found = search_text(data, n, label);
    free(data);
    return found;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    const char *a = args;
    while (*a == ' ') a++;
    while (a[0] == '-' && a[1] && a[1] != ' ') {                    // -i -n -v -c, or together: -in
        for (a++; *a && *a != ' '; a++) {
            if (*a == 'i') nocase = 1;
            else if (*a == 'n') numbers = 1;
            else if (*a == 'v') invert = 1;
            else if (*a == 'c') count_only = 1;
            else { print("grep: unknown option -%c\n", *a); return 1; }
        }
        while (*a == ' ') a++;
    }
    int p = 0;                                                      // the pattern, maybe in quotes
    if (*a == '"' || *a == '\'') {
        char q = *a++;
        while (*a && *a != q && p < 199) pattern[p++] = *a++;
        if (*a == q) a++;
    } else while (*a && *a != ' ' && p < 199) pattern[p++] = *a++;
    pattern[p] = 0;
    while (*a == ' ') a++;
    if (pattern[0] && !*a && piped) return search_text(piped, piped_len, 0) ? 0 : 1;   // help | grep game
    if (!pattern[0] || !*a) { print("usage: grep [-invc] <pattern> <file or folder> ...   (or: ... | grep <pattern>)\n"); return 1; }

    static char names[32][128];                                     // the files and folders
    int count = 0;
    while (*a && count < 32) {
        int k = 0;
        while (*a && *a != ' ' && k < 127) names[count][k++] = *a++;
        names[count++][k] = 0;
        while (*a == ' ') a++;
    }
    int found = 0;
    for (int f = 0; f < count; f++) {
        char path[400], slashes[400];
        full_path(names[f], path);
        for (int i = 0; (slashes[i] = path[i] == '\\' ? '/' : path[i]); i++);
        if (file_size_abs(slashes) >= 0) {                          // a file
            found += search(path, count > 1 ? names[f] : 0);
            continue;
        }
        static char entries[256][64];                               // a folder: every file in it
        int n = list_dir_abs(slashes[0] ? slashes : "/", entries, 256);
        if (n == 0 && kind(names[f]) == 0) { print("grep: no such file: %s\n", names[f]); continue; }
        for (int e = 0; e < n; e++) {
            char file[500], label[300];
            scpy(file, slashes); scat(file, "/"); scat(file, entries[e]);
            if (file_size_abs(file) < 0) continue;                  // skip folders inside it
            scpy(file, path); scat(file, "\\"); scat(file, entries[e]);
            scpy(label, names[f]);
            if (label[slen(label) - 1] != '/') scat(label, "/");
            scat(label, entries[e]);
            found += search(file, label);
        }
    }
    return found ? 0 : 1;
}

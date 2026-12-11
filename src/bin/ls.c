// ls: list the files in a directory.  Usage: ls [-l] [dir]
// Names are sorted and printed in columns that fit the screen, going down each column
// first; folders are cyan and end in /. -l gives one per line with sizes instead.
#include "../lib.h"

ABOUT("[-l] [dir]", "list files (-l: one per line, with sizes)")

enum { MAX = 1024 };
static struct { char name[64]; u64 size; int dir; } ent[MAX];

// Name order, ignoring case.
static int before(int a, int b) {
    const char *x = ent[a].name, *y = ent[b].name;
    while (*x && upper(*x) == upper(*y)) { x++; y++; }
    return upper(*x) < upper(*y);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char *w[4];
    int nw = split(args, w, 4), longform = 0;
    const char *dir = "";
    for (int i = 0; i < nw; i++) {
        if (w[i][0] == '-' && w[i][1] == 'l') longform = 1;
        else dir = w[i];
    }
    if (dir[0] && !valid_path(dir)) { print("ls: bad name: %s\n", dir); return 1; }
    FILE *d = fopen_(dir, MODE_READ, 0);
    FILE_INFO *i = d ? finfo(d) : 0;
    if (!i || !(i->Attribute & ATTR_DIR)) {
        print(dir[0] ? "ls: no such directory: %s\n" : "ls: cannot read this directory\n", dir);
        if (d) d->Close(d);
        return 1;
    }

    // Read every entry.
    static union { FILE_INFO fi; u8 raw[1024]; } e;
    int n = 0;
    while (n < MAX) {
        UINTN size = sizeof e;
        if (ERR(d->Read(d, &size, &e)) || size == 0) break;
        CHAR16 *nm = e.fi.Name;
        if (nm[0] == '.') continue;                   // ., .., hidden files and macOS ._ files
        int k = 0;
        for (; nm[k] && k < 63; k++) ent[n].name[k] = (char)nm[k];
        ent[n].name[k] = 0;
        ent[n].size = e.fi.FileSize;
        ent[n].dir = (e.fi.Attribute & ATTR_DIR) != 0;
        n++;
    }
    d->Close(d);
    if (!n) { print("(empty)\n"); return 0; }

    // Sort by name (insertion sort: directories are small).
    static int order[MAX];
    for (int a = 0; a < n; a++) {
        int b = a;
        while (b > 0 && before(a, order[b - 1])) { order[b] = order[b - 1]; b--; }
        order[b] = a;
    }

    if (longform) {
        for (int a = 0; a < n; a++) {
            int x = order[a];
            if (ent[x].dir) print(is_protected(ent[x].name) ? "     <DIR>  %s/   (protected)\n" : "     <DIR>  %s/\n", ent[x].name);
            else print("%10u  %s\n", ent[x].size, ent[x].name);
        }
        return 0;
    }

    // Columns: as many as fit across the screen, each as wide as the longest name plus 2.
    int cols, rows_unused, widest = 0;
    con_size(&cols, &rows_unused);
    for (int a = 0; a < n; a++) {
        int len = slen(ent[a].name) + ent[a].dir;
        if (len > widest) widest = len;
    }
    int width = widest + 2, per_line = (cols - 1) / width;
    if (per_line < 1) per_line = 1;
    int lines = (n + per_line - 1) / per_line;
    for (int r = 0; r < lines; r++) {
        for (int c = 0; c < per_line; c++) {
            int a = c * lines + r;                    // down each column first
            if (a >= n) break;
            int x = order[a];
            con_attr(ent[x].dir ? 0x0b : 0x07);
            print("%s%s", ent[x].name, ent[x].dir ? "/" : "");
            con_attr(0x07);
            if (c + 1 < per_line && a + lines < n)
                for (int s = slen(ent[x].name) + ent[x].dir; s < width; s++) print(" ");
        }
        print("\n");
    }
    return 0;
}

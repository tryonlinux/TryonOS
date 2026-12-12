// cp: copy a file.  Usage: cp <file> <new name or folder>
#include "../lib.h"

ABOUT("<file> <to>", "copy a file, to a new name or into a folder")

// The last part of a path: games/snake.txt -> snake.txt
static const char *base(const char *p) {
    const char *b = p;
    for (; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
    return b;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char *w[3];
    if (split(args, w, 3) != 2 || !valid_path(w[0]) || !valid_path(w[1])) { print("usage: cp <file> <new name or folder>\n"); return 1; }
    int k = kind(w[0]);
    if (k != 1) { print(k ? "cp: %s is a folder (cp copies files)\n" : "cp: no such file: %s\n", w[0]); return 1; }
    char to[400];
    scpy(to, w[1]);
    if (kind(to) == 2) { scat(to, "/"); scat(to, base(w[0])); }    // into a folder, same name
    char a[400], b[400];
    full_path(w[0], a); full_path(to, b);
    if (seq(a, b)) { print("cp: that is the same file\n"); return 1; }
    if (is_protected(to)) { print("cp: /EFI and /boot are protected: they make the USB stick boot\n"); return 1; }
    UINTN n;
    char *data = read_file(w[0], &n);
    if (!data) { print("cp: cannot read %s\n", w[0]); return 1; }
    int ok = write_file(to, data, n);
    free(data);
    if (!ok) { print("cp: cannot write %s (does its folder exist?)\n", to); return 1; }
    return 0;
}

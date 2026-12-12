// mv: move or rename a file or folder.  Usage: mv <name> <new name or folder>
// (rename and ren are other names for it)
#include "../lib.h"

ABOUT("<name> <to>", "move or rename a file or folder")

static const char *base(const char *p) {
    const char *b = p;
    for (; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
    return b;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char *w[3];
    if (split(args, w, 3) != 2 || !valid_path(w[0]) || !valid_path(w[1])) { print("usage: mv <name> <new name or folder>\n"); return 1; }
    if (!kind(w[0])) { print("mv: no such file or folder: %s\n", w[0]); return 1; }
    char to[400];
    scpy(to, w[1]);
    if (kind(to) == 2) { scat(to, "/"); scat(to, base(w[0])); }    // into a folder, same name
    char from_full[400], to_full[400];
    full_path(w[0], from_full); full_path(to, to_full);
    if (sieq(from_full, to_full)) return 0;                     // nothing to do
    if (is_protected(w[0]) || is_protected(to)) { print("mv: /EFI and /boot are protected: they make the USB stick boot\n"); return 1; }
    if (kind(to)) { print("mv: %s already exists (del it first)\n", to); return 1; }

    // Moving is renaming: we give the file a new full name in its file information.
    FILE *f = fopen_(w[0], MODE_READ | MODE_WRITE, 0);
    FILE_INFO *i = f ? finfo(f) : 0;
    if (!i) { print("mv: cannot open %s\n", w[0]); if (f) f->Close(f); return 1; }
    int n = 0;
    for (; to_full[n] && n < 255; n++) i->Name[n] = (u8)to_full[n];
    i->Name[n] = 0;
    i->Size = 80 + (n + 1) * 2;                                 // the information's size, with the name
    EFI_STATUS s = f->SetInfo(f, &(EFI_GUID){ 0x09576e92, 0x6d3f, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } }, i->Size, i);
    f->Close(f);
    if (ERR(s)) { print("mv: cannot move %s to %s (does the folder exist?)\n", w[0], to); return 1; }
    return 0;
}

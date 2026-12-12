// mkdir: make a directory.  Usage: mkdir <dir>
#include "../lib.h"

ABOUT("<dir>", "make a directory")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!valid_path(args)) { print(args[0] ? "mkdir: bad name: %s\n" : "usage: mkdir <dir>\n", args); return 1; }
    if (is_protected(args)) { print("mkdir: /EFI and /boot are protected: they make the USB stick boot\n"); return 1; }
    if (kind(args)) { print("mkdir: %s already exists\n", args); return 1; }
    FILE *f = fopen_(args, MODE_READ | MODE_WRITE | MODE_CREATE, ATTR_DIR);
    if (!f) { print("mkdir: could not create %s\n", args); return 1; }
    f->Close(f);
    return 0;
}

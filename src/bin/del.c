// del: delete a file or an empty directory.  Usage: del <name>   (rm also works)
#include "../lib.h"

ABOUT("<name>", "delete a file or an empty directory")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!valid_path(args)) { print(args[0] ? "del: bad name: %s\n" : "usage: del <name>\n", args); return 1; }
    if (is_protected(args)) { print("del: /EFI and /boot are protected: they make the USB stick boot\n"); return 1; }
    int k = kind(args);
    if (!k) { print("del: no such file: %s\n", args); return 1; }
    FILE *f = fopen_(args, MODE_READ | MODE_WRITE, 0);
    if (!f) { print("del: could not open %s\n", args); return 1; }
    if (f->Delete(f) != 0) {        // Delete also closes the file
        print(k == 2 ? "del: could not delete %s (is the directory empty?)\n" : "del: could not delete %s\n", args);
        return 1;
    }
    return 0;
}

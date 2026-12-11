// clear: clear the screen.  (cls also works)
#include "../lib.h"

ABOUT("", "clear the screen")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    con_attr(0x07);
    con_clear();
    return 0;
}

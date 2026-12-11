// off: power off the computer.
#include "../../lib.h"

ABOUT("", "power off the computer")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    st->RuntimeServices->ResetSystem(2, 0, 0, 0);     // 2 = shutdown
    return 0;
}

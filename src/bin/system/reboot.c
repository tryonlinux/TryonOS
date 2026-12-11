// reboot: restart the computer.
#include "../../lib.h"

ABOUT("", "restart the computer")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    st->RuntimeServices->ResetSystem(0, 0, 0, 0);     // 0 = cold reset
    return 0;
}

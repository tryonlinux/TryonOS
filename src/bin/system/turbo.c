// turbo: run the CPU at full speed. An OS normally asks the CPU for more speed when there's
// work; TryonOS never did, so the CPU may stay at the speed the firmware left it (lib.c,
// cpu_turbo). It lasts until the computer is turned off or restarts.
#include "../../lib.h"

ABOUT("", "run the CPU at full speed (it can stay slow with no OS asking for more)")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    static char report[400];
    cpu_turbo(report);
    print("%s\n", report);
    return 0;
}

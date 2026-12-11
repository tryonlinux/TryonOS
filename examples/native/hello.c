// Example program: the smallest useful TryonOS program. Run it with: hello <your name>
#include "../../src/lib.h"

ABOUT("[name]", "example program to copy when writing your own")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    print("Hello, %s!\n", args[0] ? args : "world");
    print("You are in /");
    for (int i = 1; cwd[0] && cwd[i]; i++) putch(cwd[i] == '\\' ? '/' : cwd[i]);
    print("\n");
    return 0;
}

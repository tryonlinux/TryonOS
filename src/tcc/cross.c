// cross: TinyCC on the Mac (or Linux), making the same x86-64 PE code as tcc on TryonOS. The
// Makefile uses it to compile the library that tcc -o links into .efi programs
// (/bin/tcc/lib/tryonos.a), because that library has to be in TinyCC's own object format.
//   cross [-D NAME[=v]] [-I dir] [-include file.h] -c file.c -o file.o      compile
//   cross [-I dir] file.c ... tryonos.a -o program.efi     make a TryonOS program (for tests)
#include <stdio.h>
#include <string.h>
#include "../../third_party/tinycc/libtcc.h"

int main(int argc, char **argv) {
    TCCState *s = tcc_new();
    const char *out = 0;
    int compile = 0, n = 0;
    for (int i = 1; i < argc; i++) if (!strcmp(argv[i], "-c")) compile = 1;
    tcc_set_options(s, compile ? "-nostdinc -nostdlib" : "-nostdinc -nostdlib -Wl,-subsystem=efiapp");
    tcc_set_output_type(s, compile ? TCC_OUTPUT_OBJ : TCC_OUTPUT_DLL);
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-o") && i + 1 < argc) out = argv[++i];
        else if (!strcmp(a, "-c")) continue;
        else if (a[0] == '-' && a[1] == 'I') tcc_add_include_path(s, a + 2);
        else if (!strcmp(a, "-include") && i + 1 < argc) {           // a header before each file
            char opt[600];
            snprintf(opt, sizeof opt, "-include %s", argv[++i]);
            tcc_set_options(s, opt);
        }
        else if (a[0] == '-' && (a[1] == 'D' || a[1] == 'U' || a[1] == 'W' || a[1] == 'O' || a[1] == 'w')) tcc_set_options(s, a);
        else if (a[0] == '-') { fprintf(stderr, "cross: unknown option %s\n", a); return 1; }
        else if (tcc_set_options(s, "-xn"), tcc_add_file(s, a) < 0) return 1;   // -xn: type by extension, each file
        else n++;
    }
    if (!n || !out) { fprintf(stderr, "usage: cross [-D..] [-I..] -c file.c -o file.o\n"); return 1; }
    if (tcc_output_file(s, out) < 0) return 1;
    tcc_delete(s);
    return 0;
}

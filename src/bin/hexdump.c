// hexdump: show the bytes of a file, 16 to a line: where they are, as hex, and as text.
//   00000000  48 65 6c 6c 6f 20 74 68  65 72 65 0a              |Hello there.|
#include "../lib.h"

ABOUT("<file>", "show the bytes of a file in hex")

enum { MAX = 1 << 20 };                                     // show at most the first 1 MB

static char *out;
static UINTN len;
static void add(char c) { out[len++] = c; }
static void hex(u64 v, int digits) { for (int d = digits - 1; d >= 0; d--) add("0123456789abcdef"[(v >> (d * 4)) & 15]); }

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    u64 size;
    UINTN n;
    u8 *data;
    if (!args[0] && piped) {                                // piped in: echo hi | hexdump
        size = piped_len;
        n = size > MAX ? MAX : size;
        data = (u8 *)piped;
    } else {
        if (!valid_path(args)) { print(args[0] ? "hexdump: bad name: %s\n" : "usage: hexdump <file>   (or: ... | hexdump)\n", args); return 1; }
        int k = kind(args);
        if (k != 1) { print(k ? "hexdump: %s is a folder\n" : "hexdump: no such file: %s\n", args); return 1; }
        FILE *f = fopen_(args, MODE_READ, 0);
        FILE_INFO *i = f ? finfo(f) : 0;
        if (!i) { print("hexdump: cannot read %s\n", args); return 1; }
        size = i->FileSize;
        n = size > MAX ? MAX : size;
        data = malloc(n + 1);
        if (!data || ERR(f->Read(f, &n, data))) { print("hexdump: cannot read %s\n", args); f->Close(f); return 1; }
        f->Close(f);
    }

    out = malloc((n / 16 + 2) * 80 + 100);
    for (UINTN at = 0; at < n; at += 16) {
        hex(at, 8);
        add(' '); add(' ');
        for (int j = 0; j < 16; j++) {
            if (at + j < n) { hex(data[at + j], 2); add(' '); } else { add(' '); add(' '); add(' '); }
            if (j == 7) add(' ');
        }
        add(' '); add('|');
        for (int j = 0; j < 16 && at + j < n; j++) { u8 c = data[at + j]; add(c >= 32 && c < 127 ? c : '.'); }
        add('|'); add('\n');
    }
    hex(n, 8); add('\n');
    if (size > n) { const char *m = "(only the first 1 MB is shown)\n"; while (*m) add(*m++); }
    page(out, len);
    return 0;
}

// gbc_test: runs gbc's emulator core (src/gbc) on the Mac, without a screen, for test ROMs.
//   gbc_test rom.gb [frames] [picture.ppm]
// Prints what the ROM sends to the link port (Blargg's tests print their results there) and
// stops at "Passed" or "Failed"; saves the last picture as a .ppm if asked (acid2 tests).
// Built and run by make gbc-test.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/gbc/gb.h"

static char said[4096];
static int nsaid;
static void serial(gb_u8 c) {
    putchar(c); fflush(stdout);
    if (nsaid < (int)sizeof said - 1) said[nsaid++] = (char)c;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: gbc_test rom.gb [frames] [out.ppm]\n"); return 2; }
    FILE *f = fopen(argv[1], "rb");
    if (!f) { perror(argv[1]); return 2; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    gb_u8 *rom = malloc(n);
    if (fread(rom, 1, n, f) != (size_t)n) return 2;
    fclose(f);
    static Gb gb;
    if (!gb_load(&gb, rom, (gb_u32)n)) { fprintf(stderr, "not a cartridge gbc can run\n"); return 2; }
    gb.ram = calloc(1, gb_ram_size(rom, (gb_u32)n));
    gb.serial_out = serial;
    gb_reset(&gb);
    int frames = argc > 2 ? atoi(argv[2]) : 3600;
    for (int i = 0; i < frames; i++) {
        gb_frame(&gb);
        if (strstr(said, "Passed") || strstr(said, "Failed")) break;
    }
    if (argc > 3) {
        FILE *o = fopen(argv[3], "wb");
        fprintf(o, "P6 160 144 255\n");
        for (int i = 0; i < GB_W * GB_H; i++) {
            unsigned char p[3] = { gb.screen[i] >> 16, gb.screen[i] >> 8, gb.screen[i] };
            fwrite(p, 1, 3, o);
        }
        fclose(o);
    }
    putchar('\n');
    if (strstr(said, "Failed")) return 1;
    return 0;
}

// Driver: the screen through the VESA BIOS Extensions (VBE), which every PC video card since
// the mid 90s has in its ROM. Gives: DISPLAY, with every mode that has 32-bit pixels and a
// linear framebuffer (the whole screen as one block of memory).
// Starts in the monitor's own size (from its EDID) if the card has that mode, else 1024x768.
#include "../driver.h"

enum { MAX_MODES = 64 };
static SCREEN_MODE modes[MAX_MODES];
static DISPLAY d;

static int vbe_set(DISPLAY *dp, int m) {
    if (m < 0 || m >= dp->modes) return 0;
    REGS r = { 0 };
    r.eax = 0x4f02;
    r.ebx = modes[m].number | 0x4000;           // 0x4000: the linear framebuffer
    bios_int(0x10, &r);
    if ((r.eax & 0xffff) != 0x004f) return 0;
    dp->now = m;
    return 1;
}

DISPLAY *vbe_display(void) {
    d = (DISPLAY){ "VESA BIOS (VBE)", 0, -1, modes, vbe_set };
    u8 *info = LOW_BUF;                         // controller info, with the list of modes
    memset(info, 0, 512);
    memcpy(info, "VBE2", 4);
    REGS r = { 0 };
    r.eax = 0x4f00; r.es = LOW_SEG; r.edi = 0;
    bios_int(0x10, &r);
    if ((r.eax & 0xffff) != 0x004f) return 0;
    u16 off = *(u16 *)(info + 14), seg = *(u16 *)(info + 16);
    u16 list[256];
    int n = 0;
    for (u16 *l = (u16 *)(u64)(seg * 16u + off); *l != 0xffff && n < 255; l++) list[n++] = *l;

    for (int i = 0; i < n && d.modes < MAX_MODES; i++) {
        u8 *mi = LOW_BUF + 0x1000;
        memset(mi, 0, 256);
        REGS q = { 0 };
        q.eax = 0x4f01; q.ecx = list[i]; q.es = LOW_SEG; q.edi = 0x1000;
        bios_int(0x10, &q);
        if ((q.eax & 0xffff) != 0x004f) continue;
        u16 attr = *(u16 *)mi;
        if ((attr & 0x99) != 0x99) continue;    // supported, color, graphics, linear framebuffer
        if (mi[25] != 32 || mi[27] != 6) continue;              // 32 bits a pixel, direct color
        if (mi[32] != 16 || mi[34] != 8 || mi[36] != 0) continue;   // red, green, blue where UEFI has them
        u32 w = *(u16 *)(mi + 18), h = *(u16 *)(mi + 20);
        if (w < 640 || h < 480) continue;
        u16 pitch = *(u16 *)(mi + 50) ? *(u16 *)(mi + 50) : *(u16 *)(mi + 16);   // VBE 3's, else VBE 2's
        modes[d.modes++] = (SCREEN_MODE){ w, h, pitch / 4u, *(u32 *)(mi + 40), list[i] };
    }
    if (!d.modes) return 0;
    for (int i = 1; i < d.modes; i++)           // smallest first, like UEFI's lists
        for (int j = i; j > 0 && (u64)modes[j].width * modes[j].height < (u64)modes[j - 1].width * modes[j - 1].height; j--) {
            SCREEN_MODE t = modes[j]; modes[j] = modes[j - 1]; modes[j - 1] = t;
        }

    // The monitor's preferred size, from its EDID (the first detailed timing).
    u32 pw = 0, ph = 0;
    u8 *e = LOW_BUF + 0x2000;
    REGS q = { 0 };
    q.eax = 0x4f15; q.ebx = 1; q.es = LOW_SEG; q.edi = 0x2000;
    bios_int(0x10, &q);
    if ((q.eax & 0xffff) == 0x004f && e[0] == 0 && e[1] == 0xff) {
        pw = e[56] | (e[58] >> 4) << 8;
        ph = e[59] | (e[61] >> 4) << 8;
    }
    int pick = -1;
    for (int i = 0; i < d.modes; i++) if (modes[i].width == pw && modes[i].height == ph) pick = i;
    if (pick < 0) for (int i = 0; i < d.modes; i++) if (modes[i].width == 1024 && modes[i].height == 768) pick = i;
    if (pick < 0) pick = 0;
    if (!vbe_set(&d, pick)) return 0;
    return &d;
}

// Driver: the keyboard through the BIOS (int 16h). Gives: KEYBOARD. On PCs with USB keyboards
// the BIOS makes them look like an old PS/2 one, so this works for both. Like UEFI it only
// tells us about presses, never releases (a PS/2 driver of our own could; see TODO.md).
#include "../driver.h"

static INPUT_KEY waiting;
static int have;

// The BIOS gives a scan code (which key) and a character; UEFI wants a character, or for keys
// without one a ScanCode: 1-4 arrows, 5 Home, 6 End, 7 Insert, 8 Delete, 9/10 Page Up/Down,
// 11-22 F1-F12, 23 Esc.
static INPUT_KEY convert(u32 ax) {
    u8 ch = ax & 0xff, sc = (ax >> 8) & 0xff;
    INPUT_KEY k = { 0, 0 };
    if (ch == 0x1b) { k.ScanCode = 23; return k; }
    if (ch && ch != 0xe0) { k.UnicodeChar = ch < 128 ? ch : '?'; return k; }
    static const struct { u8 bios, uefi; } map[] = {
        { 0x48, 1 }, { 0x50, 2 }, { 0x4d, 3 }, { 0x4b, 4 }, { 0x47, 5 }, { 0x4f, 6 }, { 0x52, 7 },
        { 0x53, 8 }, { 0x49, 9 }, { 0x51, 10 }, { 0x85, 21 }, { 0x86, 22 },
        { 0x8d, 1 }, { 0x91, 2 }, { 0x74, 3 }, { 0x73, 4 }, { 0x77, 5 }, { 0x75, 6 },   // with Ctrl
        { 0x84, 9 }, { 0x76, 10 },
    };
    if (sc >= 0x3b && sc <= 0x44) { k.ScanCode = (u16)(sc - 0x3b + 11); return k; }  // F1-F10
    for (u32 i = 0; i < sizeof map / sizeof map[0]; i++) if (map[i].bios == sc) k.ScanCode = map[i].uefi;
    return k;
}

static int kb_read(KEYBOARD *kb, INPUT_KEY *k) {
    (void)kb;
    for (;;) {
        if (have) { have = 0; *k = waiting; }
        else {
            REGS r = { 0 };
            r.eax = 0x1100;                     // is a key waiting? (ZF clear if so)
            bios_int(0x16, &r);
            if (r.flags & 0x40) return 0;
            r = (REGS){ 0 };
            r.eax = 0x1000;                     // take it
            bios_int(0x16, &r);
            *k = convert(r.eax);
        }
        if (k->ScanCode || k->UnicodeChar) return 1;
    }
}
static void kb_wait(KEYBOARD *kb) {
    (void)kb;
    while (!have) {                             // the BIOS waits (halting the CPU) for a key
        REGS r = { 0 };
        r.eax = 0x1000;
        bios_int(0x16, &r);
        waiting = convert(r.eax);
        have = waiting.ScanCode || waiting.UnicodeChar;
    }
}

KEYBOARD *bios_keyboard(void) {
    static KEYBOARD kb = { "BIOS keyboard (int 16h)", kb_read, kb_wait };
    return &kb;
}

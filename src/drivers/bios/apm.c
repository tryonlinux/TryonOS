// Driver: turning off and restarting. Gives: POWER.
// Off: APM, the BIOS's power management from the 90s (the Armada has it; many later BIOSes
// still do, and so does QEMU's). Machines with only ACPI would need its tables read (TODO).
// Restart: the PC's reset port (0xcf9), then the keyboard controller's reset line, the old way.
#include "../driver.h"

static int apm(u32 ax, u32 bx, u32 cx) {
    REGS r = { 0 };
    r.eax = ax; r.ebx = bx; r.ecx = cx;
    bios_int(0x15, &r);
    return !CARRY(r);
}

static void apm_off(void) {
    if (!apm(0x5300, 0, 0)) return;             // is APM there?
    apm(0x5301, 0, 0);                          // connect (real-mode interface)
    apm(0x530e, 0, 0x0102);                     // we speak version 1.2
    apm(0x5308, 1, 1);                          // power management on
    apm(0x5307, 1, 3);                          // all devices: off
}

static void restart(void) {
    outb(0xcf9, 0x02);
    outb(0xcf9, 0x06);
    stall_us(100000);
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) ;
    outb(0x64, 0xfe);
    stall_us(100000);
    struct __attribute__((packed)) { u16 limit; u64 base; } none = { 0, 0 };
    __asm__ volatile("lidt %0; int3" :: "m"(none));     // last resort: a triple fault resets
}

POWER *apm_power(void) {
    static POWER p = { "APM (BIOS)", restart, apm_off };
    return &p;
}

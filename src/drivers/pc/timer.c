// Driver: timing. The CPU counts cycles (rdtsc); we find out how fast by timing 10 ms with
// the PC's interval timer (the PIT, channel 2: the one behind the speaker, which we can watch
// without interrupts). Every PC since the Pentium has both.
#include "../driver.h"

static u64 hz = 1000000000, zero;

void timer_init(void) {
    u8 old = inb(0x61);
    outb(0x61, old & ~3);                       // channel 2's gate low, speaker off
    outb(0x43, 0xb0);                           // channel 2, both bytes, count down once
    u16 count = 11932;                          // 10 ms at 1.193182 MHz
    outb(0x42, count & 0xff);
    outb(0x42, count >> 8);
    outb(0x61, (old & ~2) | 1);                 // gate high: it starts
    u64 a = rdtsc();
    for (u64 spins = 0; !(inb(0x61) & 0x20) && spins < 100000000; spins++) ;
    u64 b = rdtsc();
    outb(0x61, old);
    if (b - a > 10000) hz = (b - a) * 100;      // else no PIT? keep a guess of 1 GHz
    zero = rdtsc();
}

u64 timer_us(void) {
    u64 d = rdtsc() - zero;
    return d / hz * 1000000 + (d % hz) * 1000000 / hz;
}

void stall_us(u64 us) {
    u64 end = rdtsc() + us * (hz / 1000000);
    while (rdtsc() < end) __asm__ volatile("pause");
}

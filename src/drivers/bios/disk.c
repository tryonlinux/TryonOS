// Driver: a disk through the BIOS (int 13h, the "extended" calls that take sector numbers).
// Gives: BLOCK. Works for whatever the BIOS can boot from: a hard drive, a USB stick (the BIOS
// pretends it's a hard drive), a CD, or a USB stick through Plop on machines too old to boot one.
#include "../driver.h"

typedef struct { BLOCK b; int drive; } BIOS_DISK;
typedef struct __attribute__((packed)) { u8 size, zero; u16 count, offset, segment; u64 lba; } DAP;

enum { CHUNK = 64 };                    // sectors a call: 32 KB (some BIOSes take at most 127)

static int transfer(BLOCK *b, u64 lba, u32 count, u8 *buf, int write) {
    int drive = ((BIOS_DISK *)b)->drive;
    while (count) {
        u32 n = count > CHUNK ? CHUNK : count;
        if (write) memcpy(LOW_BUF, buf, n * 512);
        int ok = 0;
        for (int tries = 0; tries < 3 && !ok; tries++) {
            DAP *d = (DAP *)(LOW_BUF + 0xf000);
            *d = (DAP){ 16, 0, (u16)n, 0, LOW_SEG, lba };
            REGS r = { 0 };
            r.eax = write ? 0x4300 : 0x4200;
            r.edx = (u32)drive;
            r.esi = 0xf000;
            r.ds = LOW_SEG;
            bios_int(0x13, &r);
            ok = !CARRY(r);
            if (!ok) { REGS z = { 0 }; z.edx = (u32)drive; bios_int(0x13, &z); }   // reset, try again
        }
        if (!ok) return 0;
        if (!write) memcpy(buf, LOW_BUF, n * 512);
        lba += n; buf += n * 512; count -= n;
    }
    return 1;
}
static int disk_read(BLOCK *b, u64 lba, u32 count, void *buf) { return transfer(b, lba, count, buf, 0); }
static int disk_write(BLOCK *b, u64 lba, u32 count, const void *buf) { return transfer(b, lba, count, (u8 *)buf, 1); }

BLOCK *bios_disk(int drive) {
    static BIOS_DISK d;
    d.b = (BLOCK){ "BIOS disk (int 13h)", 0, disk_read, disk_write, 0 };
    d.drive = drive;
    u8 *p = LOW_BUF + 0xf000;           // its size: "get drive parameters"
    memset(p, 0, 0x42);
    *(u16 *)p = 0x1e;
    REGS r = { 0 };
    r.eax = 0x4800; r.edx = (u32)drive; r.esi = 0xf000; r.ds = LOW_SEG;
    bios_int(0x13, &r);
    if (!CARRY(r)) d.b.sectors = *(u64 *)(p + 0x10);
    return &d.b;
}

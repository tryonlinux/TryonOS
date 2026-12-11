// Drivers: code that talks to one kind of hardware (or to the BIOS) and offers it in one of a
// few standard shapes below. Whatever uses a driver only knows the shape: the FAT file system
// reads "a BLOCK device", not "a disk through the BIOS". So a new driver (an AHCI or USB disk,
// a sound card, a GPU) plugs in beside the old ones without changing what's above it.
// See src/drivers/README.md.
#pragma once
#include "../efi.h"

// ---- the shapes

// A disk: numbered 512-byte sectors. read/write return 1 if it worked.
typedef struct BLOCK {
    const char *name;
    u64 sectors;
    int (*read)(struct BLOCK *, u64 lba, u32 count, void *buf);
    int (*write)(struct BLOCK *, u64 lba, u32 count, const void *buf);
    void *priv;
} BLOCK;

// A screen of pixels, 4 bytes each (blue, green, red, unused), in one or more modes.
typedef struct { u32 width, height, pitch; u64 fb; u16 number; } SCREEN_MODE;   // pitch: pixels a row
typedef struct DISPLAY {
    const char *name;
    int modes, now;
    SCREEN_MODE *mode;
    int (*set_mode)(struct DISPLAY *, int m);          // 1 if it worked
} DISPLAY;

// A keyboard: keys the UEFI way (a character, or a ScanCode for arrows, F1...).
typedef struct KEYBOARD {
    const char *name;
    int (*read)(struct KEYBOARD *, INPUT_KEY *);       // 1 if a key was waiting
    void (*wait)(struct KEYBOARD *);                   // until a key is waiting
} KEYBOARD;

// The date and time.
typedef struct CLOCK {
    const char *name;
    int (*get)(EFI_TIME *);
} CLOCK;

// Turning the computer off or restarting it.
typedef struct POWER {
    const char *name;
    void (*restart)(void);
    void (*off)(void);                                 // returns if it couldn't
} POWER;

// ---- the drivers there are (each says which shape it gives)
// on BIOS PCs (bios/):
BLOCK    *bios_disk(int drive);                        // disk.c: int 13h
DISPLAY  *vbe_display(void);                           // vbe.c: VESA BIOS screen modes
KEYBOARD *bios_keyboard(void);                         // keyboard.c: int 16h
POWER    *apm_power(void);                             // apm.c: APM, else the reset ports
// on any PC (pc/):
CLOCK    *cmos_clock(void);                            // cmos.c: the battery-backed clock
void      timer_init(void);                            // timer.c: the CPU's cycle counter, timed
void      stall_us(u64 us);                            //   against the PIT
u64       timer_us(void);

// ---- things the bridge gives drivers
// bios_call: run a BIOS interrupt from 64-bit mode (boot.S). Data for the BIOS has to be
// below 1 MB: use LOW_BUF (64 KB, at 0x70000).
typedef struct { u32 eax, ebx, ecx, edx, esi, edi, ebp; u16 ds, es, flags; u8 intnum, pad; } REGS;
int bios_int(int n, REGS *r);
#define LOW_BUF ((u8 *)0x70000)
#define LOW_SEG 0x7000
#define CARRY(r) ((r).flags & 1)                       // set by the BIOS when a call fails

void *mem_alloc(u64 n, u64 align);
void mem_free(void *p);
void *memset(void *d, int c, UINTN n);
void *memcpy(void *d, const void *s, UINTN n);
void *memmove(void *d, const void *s, UINTN n);
void say(const char *fmt, ...);                        // print on the screen (%s %d %x)

// Talking to devices through I/O ports.
static inline u8 inb(u16 p) { u8 v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static inline u16 inw(u16 p) { u16 v; __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static inline u32 inl(u16 p) { u32 v; __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outb(u16 p, u8 v) { __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(p)); }
static inline void outw(u16 p, u16 v) { __asm__ volatile("outw %0, %1" :: "a"(v), "Nd"(p)); }
static inline void outl(u16 p, u32 v) { __asm__ volatile("outl %0, %1" :: "a"(v), "Nd"(p)); }
static inline u64 rdtsc(void) { u32 lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return (u64)hi << 32 | lo; }

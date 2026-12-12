// Intel's audio DSP (cAVS 2.5: Tiger Lake / Alder Lake), running Sound Open Firmware (SOF), for
// the digital microphones wired to it. See sof.c.
#pragma once
#include "../../../lib.h"

typedef struct {
    int dev, fn;                     // PCI 00:dev.fn
    u16 vendor, device;
    u64 hda, dsp;                    // BAR0 (HD Audio registers), BAR4 (the DSP's)
    void *pio;                       // UEFI's PCI I/O for it
    int iss, oss;                    // input and output streams
    u32 pp, spb;                     // capability offsets in BAR0: processing pipe, buffer position
    u32 pgctl, cgctl;                // PCI 0x44 and 0x48 before we changed them
    u32 ppctl;                       // PPCTL before we changed it
    int saved;                       // (those three are saved)
    // after sof_boot: what the firmware said in FW_READY
    u16 major, minor, micro, build;
    u32 abi;
    char tag[8], date[16], time[12];
    u32 dspbox, hostbox, dspbox_size, hostbox_size;
    // recording (sof_rec_*): the ring the DSP fills, 48 kHz, 2 channels of 32-bit samples
    volatile u8 *ring;
    u32 ring_bytes;
    u64 sd;                          // its stream descriptor (input stream 0)
    int recording;
} SOF;

// Every step is told to this (printf-like: %d %u %x (32-bit) %X (64-bit) %s)
extern void (*sof_log)(const char *fmt, ...);

int sof_find(SOF *s);                                   // find the controller: 1 if it has a DSP
void sof_status(SOF *s);                                // log its registers (reads only)
int sof_boot(SOF *s, const u8 *fw, UINTN len);          // load the firmware: 1 when it says ready
void sof_off(SOF *s);                                   // stop and power down the DSP

// Recording from the digital mics (after sof_boot): the DSP writes 48 kHz stereo S32_LE into
// s->ring, round and round; sof_rec_pos says how far (bytes into the ring).
int sof_rec_start(SOF *s);
u32 sof_rec_pos(SOF *s);
void sof_rec_stop(SOF *s);

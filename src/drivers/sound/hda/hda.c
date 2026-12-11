// Sound through Intel High Definition Audio: the sound chip in nearly every PC since 2004 (the
// ThinkPad X1 Extreme Gen 5's is a Realtek ALC287 codec on Intel's controller). Written from
// Intel's published HD Audio specification. lib.c includes this file when TryonOS is built
// with HDA=1 (on in PROFILE=thinkpad); without it, sound is the PC speaker only.
//
// It plays one tone at a time, just like the PC speaker, so every game's beeps, tunes, swoops
// and rumbles come out of the speakers and headphones without changing the games.
//   How: one output stream plays a 0.1 s buffer of 48 kHz 16-bit stereo over and over (the
//   controller reads it by DMA). A tone fills the buffer with a whole number of square-wave
//   periods, so the loop is seamless (pitches land on multiples of 10 Hz); silence is zeros.
//   The codec: every output pin meant for a speaker, headphones or line out is switched on and
//   connected to a DAC, and every DAC is given our stream.
// The setup is done once, by the first program that makes a sound, and kept for every later
// one (a UEFI configuration table says where): the buffer is never freed, because the
// controller keeps reading it. When a program ends, lib's run() calls hda_quiet, so a note
// can't keep playing.

#define HDA_FRAMES 4800                         // 0.1 s at 48 kHz
#define HDA_BYTES  (HDA_FRAMES * 4)             // 16-bit stereo
#define HDA_LOUD   2500                         // the square wave's height, of 32767
#define HDA_TAG    1                            // our stream's number, as the codec knows it

typedef struct HDA_PCI HDA_PCI;                 // UEFI's PCI I/O protocol (the parts we use)
struct HDA_PCI {
    void *PollMem, *PollIo, *MemRead, *MemWrite, *IoRead, *IoWrite, *PciRead, *PciWrite, *CopyMem;
    EFI_STATUS (*Map)(HDA_PCI *, u32 op, void *host, UINTN *bytes, u64 *device, void **mapping);
    void *Unmap;
    EFI_STATUS (*AllocateBuffer)(HDA_PCI *, u32 type, u32 memtype, UINTN pages, void **host, u64 attrs);
    void *FreeBuffer, *Flush;
    EFI_STATUS (*GetLocation)(HDA_PCI *, UINTN *seg, UINTN *bus, UINTN *dev, UINTN *fn);
    EFI_STATUS (*Attributes)(HDA_PCI *, u32 op, u64 attrs, u64 *result);
};
static EFI_GUID HDA_PCI_ID = { 0x4cf5b200, 0x68b8, 0x4ca5, { 0x9e, 0xec, 0xb2, 0x3e, 0x3f, 0x50, 0x02, 0x9a } };

typedef struct {
    u64 magic;
    int ok;                                     // 1: sound goes through HD Audio; 0: use the speaker
    int hz;                                     // what the buffer holds now
    u64 base;                                   // the controller's registers
    u64 sd;                                     // our output stream's registers
    u8 *buf;                                    // the sound, where the CPU sees it
} HDA_STATE;
static HDA_STATE *hda;
static EFI_GUID HDA_STATE_ID = { 0x6b1d3f52, 0x0c7e, 0x4e2a, { 0x9d, 0x41, 0x58, 0xa3, 0x7c, 0x02, 0xe6, 0x19 } };
#define HDA_MAGIC 0x6f69647561616468ull

#define HR8(o)  (*(volatile u8 *)(hda->base + (o)))
#define HR16(o) (*(volatile u16 *)(hda->base + (o)))
#define HR32(o) (*(volatile u32 *)(hda->base + (o)))

static u32 hda_pci(int dev, int fn, int off) {   // bus 0's configuration, through ports 0xcf8/0xcfc
    u32 a = 0x80000000u | (u32)dev << 11 | (u32)fn << 8 | (u32)(off & 0xfc), v;
    __asm__ volatile("outl %0, %1" :: "a"(a), "Nd"((u16)0xcf8));
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"((u16)0xcfc));
    return v;
}
static void hda_pci_write(int dev, int fn, int off, u32 v) {
    u32 a = 0x80000000u | (u32)dev << 11 | (u32)fn << 8 | (u32)(off & 0xfc);
    __asm__ volatile("outl %0, %1" :: "a"(a), "Nd"((u16)0xcf8));
    __asm__ volatile("outl %0, %1" :: "a"(v), "Nd"((u16)0xcfc));
}

// One codec command, through the controller's immediate command registers: (codec, node, verb),
// 12-bit verbs as v << 8 | payload, 4-bit ones as v << 16 | payload. ~0 if no answer.
static u32 hda_cmd(int cad, int nid, u32 verb) {
    for (int i = 0; i < 1000 && (HR16(0x68) & 1); i++) BS->Stall(1);
    HR16(0x68) = 2;                             // clear "answer ready"
    HR32(0x60) = (u32)cad << 28 | (u32)nid << 20 | (verb & 0xfffff);
    HR16(0x68) = 1;                             // send
    for (int i = 0; i < 2000; i++) {
        if ((HR16(0x68) & 3) == 2) return HR32(0x64);
        BS->Stall(1);
    }
    return ~0u;
}
static u32 hda_param(int cad, int nid, int p) { return hda_cmd(cad, nid, 0xf0000 | p); }
static int hda_type(int cad, int nid) { return hda_param(cad, nid, 9) >> 20 & 15; }   // 0 DAC, 2 mixer, 3 selector, 4 pin

// Connection i of a node (the short list form: 4 to an answer)
static int hda_conn(int cad, int nid, int i) { return hda_cmd(cad, nid, 0xf0200 | (i & ~3)) >> (8 * (i & 3)) & 0x7f; }

// Switch a node on, and unmute its output amplifier at 0 dB (its "offset" step)
static void hda_wake(int cad, int nid, u32 fg_amp) {
    u32 caps = hda_param(cad, nid, 9);
    if (caps >> 10 & 1) hda_cmd(cad, nid, 0x70500);                  // power state D0
    if (caps >> 2 & 1) {
        u32 amp = caps >> 3 & 1 ? hda_param(cad, nid, 0x12) : fg_amp;
        hda_cmd(cad, nid, 0x3b000 | (amp & 127));                     // output, left+right, unmuted
    }
}
static void hda_dac(int cad, int dac, u32 fg_amp) {
    hda_wake(cad, dac, fg_amp);
    hda_cmd(cad, dac, 0x70600 | HDA_TAG << 4);                       // our stream, channels 0 and 1
    hda_cmd(cad, dac, 0x20011);                                      // 48 kHz, 16-bit, stereo
}
// The DAC feeding this pin: directly, or through one mixer or selector. Selects the way there.
static int hda_route(int cad, int pin, u32 fg_amp) {
    u32 cl = hda_param(cad, pin, 0x0e);
    int n = cl & 127;
    if (cl >> 7 & 1) return 0;                                       // the long list form: not here
    for (int i = 0; i < n; i++) {
        int c = hda_conn(cad, pin, i), t = hda_type(cad, c);
        if (t == 0) { if (n > 1) hda_cmd(cad, pin, 0x70100 | i); return c; }
        if (t != 2 && t != 3) continue;
        u32 cl2 = hda_param(cad, c, 0x0e);
        for (int j = 0; j < (int)(cl2 & 127) && !(cl2 >> 7 & 1); j++) {
            int d = hda_conn(cad, c, j);
            if (hda_type(cad, d) != 0) continue;
            if (n > 1) hda_cmd(cad, pin, 0x70100 | i);
            if (t == 3) hda_cmd(cad, c, 0x70100 | j);                 // selector: choose the DAC
            else hda_cmd(cad, c, 0x37000 | j << 8);                  // mixer: unmute that input
            hda_wake(cad, c, fg_amp);
            return d;
        }
    }
    return 0;
}
// Every output pin of this codec meant for speakers, headphones or line out: on, and fed.
static int hda_codec(int cad) {
    u32 vendor = hda_param(cad, 0, 0), sub = hda_param(cad, 0, 4), pins = 0;
    if (vendor == ~0u) return 0;
    for (u32 fg = sub >> 16 & 255; fg < (sub >> 16 & 255) + (sub & 255); fg++) {
        if ((hda_param(cad, fg, 5) & 255) != 1) continue;            // audio function groups only
        hda_cmd(cad, fg, 0x70500);                                   // the whole group on (D0)
        for (int i = 0; i < 100 && (hda_cmd(cad, fg, 0xf0500) >> 4 & 15); i++) BS->Stall(1000);
        u32 fg_amp = hda_param(cad, fg, 0x12), w = hda_param(cad, fg, 4);
        for (u32 nid = w >> 16 & 255; nid < (w >> 16 & 255) + (w & 255); nid++) {
            if (hda_type(cad, (int)nid) != 4) continue;
            u32 pc = hda_param(cad, nid, 0x0c);
            if (!(pc >> 4 & 1)) continue;                            // can't output
            u32 cfg = hda_cmd(cad, nid, 0xf1c00), dev = cfg >> 20 & 15;
            int want = (cfg >> 30) != 1 && dev <= 2;                 // Line Out, Speaker, HP Out
            // The X1's ALC287: pin 0x14 says "not connected", but has an amplifier switch
            // (EAPD) and comes from the speakers' DAC: likely the second (bass) speaker pair.
            if (vendor == 0x10ec0287 && nid == 0x14) want = 1, dev = 1;
            if (!want) continue;
            int dac = hda_route(cad, (int)nid, fg_amp);
            if (!dac) continue;
            hda_dac(cad, dac, fg_amp);
            hda_wake(cad, (int)nid, fg_amp);
            hda_cmd(cad, nid, 0x70700 | 0x40 | (dev == 2 ? 0x80 : 0)); // output on (+ headphone drive)
            if (pc >> 16 & 1) hda_cmd(cad, nid, 0x70c02);            // its external amplifier on
            pins++;
        }
    }
    return (int)pins;
}

static void hda_fill(int hz) {
    if (hda->hz == hz) return;
    hda->hz = hz;
    i16 *s = (i16 *)(hda->buf + 4096);
    if (hz <= 0) memset(s, 0, HDA_BYTES);
    else {
        u64 periods = ((u64)hz + 5) / 10;                            // whole periods in 0.1 s
        if (!periods) periods = 1;
        for (u64 i = 0; i < HDA_FRAMES; i++) {
            i16 v = (i * periods * 2 / HDA_FRAMES) & 1 ? -HDA_LOUD : HDA_LOUD;
            s[i * 2] = s[i * 2 + 1] = v;
        }
    }
    // the controller may read memory without looking in the CPU's caches: push it out
    for (u8 *p = (u8 *)s; p < (u8 *)s + HDA_BYTES; p += 64) __asm__ volatile("clflush (%0)" :: "r"(p) : "memory");
    __asm__ volatile("mfence" ::: "memory");
}

// Find the controller, set it and the codecs up, start the stream. 1 if sound is ready.
static int hda_start(void) {
    int dev = -1, fn = 0;
    for (int d = 0; d < 32 && dev < 0; d++)                         // on bus 0, where the chipset's is
        for (int f = 0; f < 8; f++) {
            u32 id = hda_pci(d, f, 0);
            if ((id & 0xffff) == 0xffff) { if (!f) break; continue; }
            u32 cls = hda_pci(d, f, 8) >> 16;
            if (cls == 0x0403 || cls == 0x0401) { dev = d; fn = f; break; }
            if (!f && !(hda_pci(d, 0, 0x0c) >> 23 & 1)) break;     // not multi-function
        }
    if (dev < 0) return 0;
    u32 bar = hda_pci(dev, fn, 0x10);
    hda->base = bar & ~15u;
    if ((bar >> 1 & 3) == 2) hda->base |= (u64)hda_pci(dev, fn, 0x14) << 32;
    if (!hda->base) return 0;
    if ((hda_pci(dev, fn, 0) & 0xffff) == 0x8086)                   // Intel: traffic class 0 (TCSEL),
        hda_pci_write(dev, fn, 0x44, hda_pci(dev, fn, 0x44) & ~7u); //   or some codecs crackle

    // UEFI's PCI I/O for it: memory and DMA on, and memory the controller may read (the IOMMU
    // blocks anything else on the ThinkPad)
    EFI_HANDLE *h = 0;
    UINTN n = 0;
    HDA_PCI *pio = 0;
    if (ERR(BS->LocateHandleBuffer(2, &HDA_PCI_ID, 0, &n, &h))) return 0;
    for (UINTN i = 0; i < n; i++) {
        HDA_PCI *p; UINTN s, b, d, f;
        if (ERR(BS->HandleProtocol(h[i], &HDA_PCI_ID, (void **)&p)) || ERR(p->GetLocation(p, &s, &b, &d, &f))) continue;
        if (!s && !b && (int)d == dev && (int)f == fn) pio = p;
    }
    BS->FreePool(h);
    if (!pio) return 0;
    pio->Attributes(pio, 2, 0x200 | 0x400, 0);                       // memory and bus master on
    UINTN pages = (4096 + HDA_BYTES + 4095) / 4096, bytes = pages * 4096;
    void *host = 0, *mapping;
    u64 devaddr;
    if (ERR(pio->AllocateBuffer(pio, 0, 4, pages, &host, 0))) return 0;
    if (ERR(pio->Map(pio, 2, host, &bytes, &devaddr, &mapping)) || bytes != pages * 4096) return 0;
    hda->buf = host;
    memset(host, 0, pages * 4096);

    if (!(HR32(8) & 1)) {                                            // in reset: bring it out
        HR32(8) |= 1;
        for (int i = 0; i < 100 && !(HR32(8) & 1); i++) BS->Stall(100);
        BS->Stall(2000);                                             // codecs announce themselves
    }
    u16 codecs = HR16(0x0e) & 0x7fff, gcap = HR16(0);
    if (!codecs || !(gcap >> 12)) return 0;
    int pins = 0;
    for (int c = 0; c < 15; c++) if (codecs >> c & 1) pins += hda_codec(c);
    if (!pins) return 0;

    // Our stream: the first output stream (they come after the input ones)
    hda->sd = hda->base + 0x80 + (u64)(gcap >> 8 & 15) * 0x20;
    volatile u8 *ctl = (volatile u8 *)hda->sd;
    ctl[0] = 0;                                                      // stopped
    for (int i = 0; i < 1000 && (ctl[0] & 2); i++) BS->Stall(10);
    ctl[0] = 1;                                                      // reset it
    for (int i = 0; i < 1000 && !(ctl[0] & 1); i++) BS->Stall(10);
    ctl[0] = 0;
    for (int i = 0; i < 1000 && (ctl[0] & 1); i++) BS->Stall(10);
    u64 *bdl = (u64 *)host;                                          // two halves of the buffer
    for (int k = 0; k < 2; k++) {
        bdl[k * 2] = devaddr + 4096 + (u64)k * (HDA_BYTES / 2);
        bdl[k * 2 + 1] = HDA_BYTES / 2;                              // length; no interrupt
    }
    hda->hz = -1;
    hda_fill(0);
    for (u8 *p = host; p < (u8 *)host + 64; p += 64) __asm__ volatile("clflush (%0)" :: "r"(p) : "memory");
    *(volatile u32 *)(hda->sd + 0x18) = (u32)devaddr;                // the buffer list
    *(volatile u32 *)(hda->sd + 0x1c) = (u32)(devaddr >> 32);
    *(volatile u32 *)(hda->sd + 0x08) = HDA_BYTES;                   // its length, all of it
    *(volatile u16 *)(hda->sd + 0x0c) = 1;                           // last entry
    *(volatile u16 *)(hda->sd + 0x12) = 0x0011;                      // 48 kHz, 16-bit, stereo
    ctl[3] = 0x1c;                                                   // clear its status
    ctl[2] = HDA_TAG << 4;                                           // its number
    ctl[0] = 2;                                                      // run
    return 1;
}

// Play hz (0: silence) through HD Audio; 0 if there's none here (then lib uses the speaker).
static int hda_tone(int hz) {
    if (!hda) {
        hda = config_table(&HDA_STATE_ID);                           // set up by an earlier program?
        if (!hda || hda->magic != HDA_MAGIC) {
            hda = 0;
            if (hz <= 0) return 0;                                   // nothing to play yet
            if (ERR(BS->AllocatePool(4, sizeof *hda, (void **)&hda))) { hda = 0; return 0; }
            memset(hda, 0, sizeof *hda);
            hda->magic = HDA_MAGIC;
            hda->ok = hda_start();
            BS->InstallConfigurationTable(&HDA_STATE_ID, hda);       // remembered, even if it failed
        }
    }
    if (!hda->ok) return 0;
    hda_fill(hz);
    return 1;
}
// After a program: silence, if a program has started HD Audio sound
void hda_quiet(void) {
    if (!hda) {
        hda = config_table(&HDA_STATE_ID);
        if (!hda || hda->magic != HDA_MAGIC) { hda = 0; return; }
    }
    if (hda->ok) hda_fill(0);
}

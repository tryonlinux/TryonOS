// Sound through Intel High Definition Audio: the sound chip in nearly every PC since 2004 (the
// ThinkPad X1 Extreme Gen 5's is a Realtek ALC287 codec on Intel's controller). Written from
// Intel's published HD Audio specification. os.c includes this file when TryonOS is built with
// HDA=1 (on in PROFILE=thinkpad); without it, sound is the PC speaker only.
//
// It lives in the OS, not in programs, and programs use it through the sound service (lib.h:
// SOUND_SERVICE, found as a UEFI configuration table): the OS stays loaded the whole time, so
// its timer can keep the sound going while programs come and go. lib's sound_play etc. use the
// service when it's there, so every game, and every program tcc makes, plays through it.
//   The mixer: up to 4 tunes at once (voices), each a square wave with its own phase, summed.
//   The stream: one output stream loops a ring of 48 kHz 16-bit stereo that the controller
//   reads by DMA; every 10 ms a timer writes the next ~30 ms ahead of where it's reading.
//   The codec: every output pin meant for a speaker, headphones or line out is switched on and
//   connected to a DAC, and every DAC is given our stream.
//   Volume: 0 to 10, 3 dB a step, kept in /home/.volume (the volume command sets it).
// The hardware is set up when the first sound plays, not at boot.

#define RING_FRAMES 8192                        // the ring: 0.17 s
#define RING_BYTES  (RING_FRAMES * 4)
#define AHEAD       1440                        // frames written ahead of the controller: 30 ms
#define VOICES      4
#define TUNE_MAX    256                         // notes in a tune (longer ones are cut)
#define HDA_TAG     1                           // our stream's number, as the codec knows it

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
    short tune[TUNE_MAX * 2 + 2];               // a copy: the program's own may be gone
    int at, on;
    u32 left, phase, step, serial;              // frames left of this note; the wave's phase
} VOICE;
static struct {
    int ok;                                     // 1 ready, 0 no HD Audio here, -1 not tried yet
    int volume;                                 // 0 to 10
    u64 base, sd;                               // the controller's registers; our stream's
    i16 *ring;                                  // the sound, where the CPU sees it
    u32 wpos, serial;                           // the next frame to write
    VOICE v[VOICES];
    volatile u32 srd, swr;                      // the stream: next frame to play, next to fill
} H = { .ok = -1, .volume = 5 };
// The stream: recorded sound a program hands over (48 kHz 16-bit stereo), 2 s of it waiting
// at most, mixed in with the tunes
#define STREAM_FRAMES 96000
static i16 stream_buf[STREAM_FRAMES * 2];
static const short loud[11] = { 0, 710, 1000, 1420, 2000, 2830, 4000, 5660, 8000, 11300, 16000 };

#define HR16(o) (*(volatile u16 *)(H.base + (o)))
#define HR32(o) (*(volatile u32 *)(H.base + (o)))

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

// ---------------------------------------------------------------- the codec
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

// ---------------------------------------------------------------- the mixer
static void note_start(VOICE *v) {             // the note at v->at (skipping empty ones), or the end
    for (;;) {
        short hz = v->tune[v->at], ms = v->tune[v->at + 1];
        if (!hz && !ms) { v->on = 0; return; }
        if (ms > 0) {
            v->left = (u32)ms * 48;
            v->step = hz > 0 ? (u32)((u64)hz * 4294967296ull / 48000) : 0;
            return;
        }
        v->at += 2;
    }
}
// count frames of the mix into the ring, from H.wpos
static void render(u32 count) {
    int a = loud[H.volume];
    while (count--) {
        int sum = 0;
        for (int k = 0; k < VOICES; k++) {
            VOICE *v = &H.v[k];
            if (!v->on) continue;
            if (!v->left) { v->at += 2; note_start(v); if (!v->on) continue; }
            if (v->step) { sum += v->phase >> 31 ? -a : a; v->phase += v->step; }
            v->left--;
        }
        int l = sum, r = sum;
        if (H.srd != H.swr) {                                        // the stream, at the volume
            u32 f = H.srd;
            l += stream_buf[f * 2] * a / 16000;
            r += stream_buf[f * 2 + 1] * a / 16000;
            H.srd = (f + 1) % STREAM_FRAMES;
        }
        l = l > 32000 ? 32000 : l < -32000 ? -32000 : l;
        r = r > 32000 ? 32000 : r < -32000 ? -32000 : r;
        H.ring[H.wpos * 2] = (i16)l;
        H.ring[H.wpos * 2 + 1] = (i16)r;
        if ((H.wpos & 15) == 15 || !count)                           // the controller may read memory
            __asm__ volatile("clflush (%0)" :: "r"(&H.ring[(H.wpos & ~15u) * 2]) : "memory");   // without the caches
        H.wpos = (H.wpos + 1) % RING_FRAMES;
    }
    __asm__ volatile("mfence" ::: "memory");
}
// Every 10 ms: keep the ring written AHEAD frames past where the controller is reading
static void tick(void *event, void *context) {
    (void)event; (void)context;
    u32 pos = *(volatile u32 *)(H.sd + 4) / 4 % RING_FRAMES;          // its position (LPIB)
    u32 ahead = (H.wpos + RING_FRAMES - pos) % RING_FRAMES;
    if (ahead > RING_FRAMES / 2) { H.wpos = (pos + 240) % RING_FRAMES; ahead = 240; }   // fell behind
    if (ahead < AHEAD) render(AHEAD - ahead);
}

// ---------------------------------------------------------------- starting it
// Find the controller, set it and the codecs up, start the stream and the timer. 1 if ready.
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
    H.base = bar & ~15u;
    if ((bar >> 1 & 3) == 2) H.base |= (u64)hda_pci(dev, fn, 0x14) << 32;
    if (!H.base) return 0;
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
    UINTN pages = (4096 + RING_BYTES + 4095) / 4096, bytes = pages * 4096;
    void *host = 0, *mapping;
    u64 devaddr;
    if (ERR(pio->AllocateBuffer(pio, 0, 4, pages, &host, 0))) return 0;
    if (ERR(pio->Map(pio, 2, host, &bytes, &devaddr, &mapping)) || bytes != pages * 4096) return 0;
    memset(host, 0, pages * 4096);
    H.ring = (i16 *)((u8 *)host + 4096);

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
    H.sd = H.base + 0x80 + (u64)(gcap >> 8 & 15) * 0x20;
    volatile u8 *ctl = (volatile u8 *)H.sd;
    ctl[0] = 0;                                                      // stopped
    for (int i = 0; i < 1000 && (ctl[0] & 2); i++) BS->Stall(10);
    ctl[0] = 1;                                                      // reset it
    for (int i = 0; i < 1000 && !(ctl[0] & 1); i++) BS->Stall(10);
    ctl[0] = 0;
    for (int i = 0; i < 1000 && (ctl[0] & 1); i++) BS->Stall(10);
    u64 *bdl = (u64 *)host;                                          // two halves of the ring
    for (int k = 0; k < 2; k++) {
        bdl[k * 2] = devaddr + 4096 + (u64)k * (RING_BYTES / 2);
        bdl[k * 2 + 1] = RING_BYTES / 2;                             // length; no interrupt
    }
    for (u8 *p = host; p < (u8 *)host + pages * 4096; p += 64) __asm__ volatile("clflush (%0)" :: "r"(p) : "memory");
    __asm__ volatile("mfence" ::: "memory");
    *(volatile u32 *)(H.sd + 0x18) = (u32)devaddr;                   // the buffer list
    *(volatile u32 *)(H.sd + 0x1c) = (u32)(devaddr >> 32);
    *(volatile u32 *)(H.sd + 0x08) = RING_BYTES;                     // its length, all of it
    *(volatile u16 *)(H.sd + 0x0c) = 1;                              // last entry
    *(volatile u16 *)(H.sd + 0x12) = 0x0011;                         // 48 kHz, 16-bit, stereo
    ctl[3] = 0x1c;                                                   // clear its status
    ctl[2] = HDA_TAG << 4;                                           // its number
    ctl[0] = 2;                                                      // run
    H.wpos = AHEAD;                                                  // (all zeros up to there)

    EFI_EVENT ev;                                                    // the timer: every 10 ms
    if (ERR(BS->CreateEvent(0x80000200, 8, (void *)tick, 0, &ev))) return 0;
    ((EFI_STATUS (*)(EFI_EVENT, u32, u64))BS->SetTimer)(ev, 1, 100000);
    return 1;
}

// ---------------------------------------------------------------- the service
static int svc_play(const short *tune) {
    if (H.ok < 0) H.ok = hda_start();
    if (!H.ok) return 0;
    UINTN old = BS->RaiseTPL(8);                                     // the timer waits meanwhile
    VOICE *v = &H.v[0];
    for (int k = 0; k < VOICES; k++) {                               // a free voice, or the oldest
        if (!H.v[k].on) { v = &H.v[k]; break; }
        if (H.v[k].serial < v->serial) v = &H.v[k];
    }
    int n = 0;
    while (n < TUNE_MAX && (tune[n * 2] || tune[n * 2 + 1])) { v->tune[n * 2] = tune[n * 2]; v->tune[n * 2 + 1] = tune[n * 2 + 1]; n++; }
    v->tune[n * 2] = v->tune[n * 2 + 1] = 0;
    v->at = 0; v->on = 1; v->phase = 0; v->serial = ++H.serial;
    note_start(v);
    BS->RestoreTPL(old);
    return 1;
}
static void svc_stop(void) {
    UINTN old = BS->RaiseTPL(8);
    for (int k = 0; k < VOICES; k++) H.v[k].on = 0;
    H.swr = H.srd;                                                   // and the stream
    BS->RestoreTPL(old);
}
static int svc_busy(void) {
    for (int k = 0; k < VOICES; k++) if (H.v[k].on) return 1;
    return 0;
}
static void svc_set_volume(int level) { H.volume = level < 0 ? 0 : level > 10 ? 10 : level; }
static int svc_get_volume(void) { return H.volume; }
// The stream: takes what fits of frames (48 kHz stereo pairs); returns how many it took
static int svc_stream(const short *lr, int frames) {
    if (H.ok < 0) H.ok = hda_start();
    if (!H.ok) return -1;
    u32 w = H.swr, room = (H.srd + STREAM_FRAMES - w - 1) % STREAM_FRAMES;
    int n = frames < (int)room ? frames : (int)room;
    for (int i = 0; i < n; i++) {
        stream_buf[w * 2] = lr[i * 2];
        stream_buf[w * 2 + 1] = lr[i * 2 + 1];
        w = (w + 1) % STREAM_FRAMES;
    }
    __asm__ volatile("" ::: "memory");
    H.swr = w;                                                       // (the timer sees them now)
    return n;
}
static int svc_stream_waiting(void) { return (int)((H.swr + STREAM_FRAMES - H.srd) % STREAM_FRAMES); }
static void svc_stream_clear(void) {
    UINTN old = BS->RaiseTPL(8);
    H.swr = H.srd;
    BS->RestoreTPL(old);
}

// At boot: offer the service (the hardware itself starts with the first sound)
static void sound_service_install(void) {
    static SOUND_SERVICE s = { SOUND_SERVICE_MAGIC, svc_play, svc_stop, svc_busy, svc_set_volume, svc_get_volume,
                               svc_stream, svc_stream_waiting, svc_stream_clear };
    UINTN len;
    char *v = read_file("/home/.volume", &len);
    if (v) {
        int l = 0;
        for (UINTN i = 0; i < len && v[i] >= '0' && v[i] <= '9'; i++) l = l * 10 + v[i] - '0';
        if (len && v[0] >= '0' && v[0] <= '9') svc_set_volume(l);
        free(v);
    }
    BS->InstallConfigurationTable(&SOUND_SERVICE_ID, &s);
}

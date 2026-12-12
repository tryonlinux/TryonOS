// Intel's audio DSP, running Sound Open Firmware: the way to the ThinkPad's built-in digital
// microphones, which are wired to the DSP rather than to the HD Audio codec.
//
// The DSP only runs firmware signed by Intel, so we load Intel's own build of SOF (make fetch
// puts sof-adl.ri in sof/, make usb copies it to /sof on the stick). Loading it, cAVS 2.5
// (Tiger Lake / Alder Lake: the X1 Extreme Gen 5's 8086:51c8):
//   1. PCI: the DSP's dynamic clock gating and power gating off while it boots (Linux does the
//      same: PCI 0x48 bit 1 cleared, PCI 0x44 bit 2 set; put back afterwards)
//   2. GPROCEN on (the DSP's registers in BAR4 answer), the controller reset
//   3. core 0: stalled and reset, powered off, then powered on, out of reset, running; its ROM
//      starts and says so in the first memory window (BAR4 + 0x80000)
//   4. the firmware image (after its extended manifest, "XMan") in memory, behind an output
//      stream that's handed to the DSP (PPCTL) with its end marked (SPIB)
//   5. an IPC to the ROM, "purge firmware, it comes on DMA stream 0", then the stream runs; the
//      ROM checks Intel's signature and jumps in ("FW_ENTERED")
//   6. the firmware sends FW_READY (an IPC3 message, its body in the outbox, BAR4 + 0x81000):
//      its version and where its mailboxes are
// Written from Zephyr's cavstool.py (Apache 2.0) for the steps, SOF's IPC3 headers (BSD) for the
// messages, and what Linux did on the X1 (hw/mic-x1-1, private) for the order and the PCI bits.
#include "sof.h"

void (*sof_log)(const char *fmt, ...);
#define LOG(...) do { if (sof_log) sof_log(__VA_ARGS__); } while (0)

typedef struct SOF_PCI SOF_PCI;                 // UEFI's PCI I/O protocol (the parts we use)
struct SOF_PCI {
    void *PollMem, *PollIo, *MemRead, *MemWrite, *IoRead, *IoWrite, *PciRead, *PciWrite, *CopyMem;
    EFI_STATUS (*Map)(SOF_PCI *, u32 op, void *host, UINTN *bytes, u64 *device, void **mapping);
    void *Unmap;
    EFI_STATUS (*AllocateBuffer)(SOF_PCI *, u32 type, u32 memtype, UINTN pages, void **host, u64 attrs);
    void *FreeBuffer, *Flush;
    EFI_STATUS (*GetLocation)(SOF_PCI *, UINTN *seg, UINTN *bus, UINTN *dev, UINTN *fn);
    EFI_STATUS (*Attributes)(SOF_PCI *, u32 op, u64 attrs, u64 *result);
};
static EFI_GUID SOF_PCI_ID = { 0x4cf5b200, 0x68b8, 0x4ca5, { 0x9e, 0xec, 0xb2, 0x3e, 0x3f, 0x50, 0x02, 0x9a } };

// BAR4: the DSP
#define ADSPCS   0x04          // core control: reset bits 0-7, stall 8-15, power wanted 16-23, power on 24-31
#define HIPCTDR  0xc0          // DSP -> host: message (bit 31 busy)
#define HIPCTDA  0xc4          //   host's "done"
#define HIPCTDD  0xc8          //   its extension
#define HIPCIDR  0xd0          // host -> DSP: message (bit 31 busy)
#define HIPCIDA  0xd4          //   DSP's "done" (bit 31)
#define HIPCIDD  0xd8
#define WIN0     0x80000       // memory window 0: firmware status, then (4 KB in) the outbox
#define OUTBOX   0x81000
#define CORE0_RESET 0x1
#define CORE0_STALL 0x100
#define CORE0_POWER 0x10000
#define CORE0_ON    0x1000000

#define R32(base, off) (*(volatile u32 *)((base) + (off)))
#define H32(off) R32(s->hda, off)
#define D32(off) R32(s->dsp, off)

static u32 cfg32(int dev, int fn, int off) {     // bus 0 configuration, through ports 0xcf8/0xcfc
    u32 a = 0x80000000u | (u32)dev << 11 | (u32)fn << 8 | (u32)(off & 0xfc), v;
    __asm__ volatile("outl %0, %1" :: "a"(a), "Nd"((u16)0xcf8));
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"((u16)0xcfc));
    return v;
}
static void cfg_write32(int dev, int fn, int off, u32 v) {
    u32 a = 0x80000000u | (u32)dev << 11 | (u32)fn << 8 | (u32)(off & 0xfc);
    __asm__ volatile("outl %0, %1" :: "a"(a), "Nd"((u16)0xcf8));
    __asm__ volatile("outl %0, %1" :: "a"(v), "Nd"((u16)0xcfc));
}

// Wait up to ms for (register & mask) == want. 1 if it got there.
static int wait_for(u64 addr, u32 mask, u32 want, int ms) {
    for (int i = 0; i < ms * 100; i++) {
        if ((*(volatile u32 *)addr & mask) == want) return 1;
        BS->Stall(10);
    }
    return (*(volatile u32 *)addr & mask) == want;
}

int sof_find(SOF *s) {
    memset(s, 0, sizeof *s);
    s->dev = -1;
    for (int d = 0; d < 32 && s->dev < 0; d++)
        for (int f = 0; f < 8; f++) {
            u32 id = cfg32(d, f, 0);
            if ((id & 0xffff) == 0xffff) { if (!f) break; continue; }
            if (cfg32(d, f, 8) >> 16 == 0x0401) { s->dev = d; s->fn = f; break; }   // audio with a DSP
            if (!f && !(cfg32(d, 0, 0x0c) >> 23 & 1)) break;
        }
    if (s->dev < 0) { LOG("no Intel audio controller with a DSP (PCI class 0401) on bus 0\n"); return 0; }
    u32 id = cfg32(s->dev, s->fn, 0);
    s->vendor = (u16)id; s->device = (u16)(id >> 16);
    u32 b0 = cfg32(s->dev, s->fn, 0x10), b4 = cfg32(s->dev, s->fn, 0x20);
    s->hda = b0 & ~15u; if ((b0 >> 1 & 3) == 2) s->hda |= (u64)cfg32(s->dev, s->fn, 0x14) << 32;
    s->dsp = b4 & ~15u; if ((b4 >> 1 & 3) == 2) s->dsp |= (u64)cfg32(s->dev, s->fn, 0x24) << 32;
    LOG("controller 00:%d.%d, %x:%x, BAR0 %X, BAR4 %X\n", s->dev, s->fn, s->vendor, s->device, s->hda, s->dsp);
    if (!s->hda || !s->dsp) { LOG("a BAR isn't set up\n"); return 0; }

    EFI_HANDLE *h = 0;
    UINTN n = 0;
    if (!ERR(BS->LocateHandleBuffer(2, &SOF_PCI_ID, 0, &n, &h))) {
        for (UINTN i = 0; i < n; i++) {
            SOF_PCI *p; UINTN sg, b, d, f;
            if (ERR(BS->HandleProtocol(h[i], &SOF_PCI_ID, (void **)&p)) || ERR(p->GetLocation(p, &sg, &b, &d, &f))) continue;
            if (!sg && !b && (int)d == s->dev && (int)f == s->fn) s->pio = p;
        }
        BS->FreePool(h);
    }
    if (!s->pio) { LOG("no UEFI PCI I/O for it\n"); return 0; }
    ((SOF_PCI *)s->pio)->Attributes(s->pio, 2, 0x200 | 0x400, 0);   // memory and bus master on

    u16 gcap = (u16)H32(0);
    s->iss = gcap >> 8 & 15; s->oss = gcap >> 12 & 15;
    // Intel's extra capabilities: a list from BAR0 + 0x14 (each: next at bits 0-15, id 16-27)
    u32 at = H32(0x14) & 0xffff;
    for (int i = 0; i < 16 && at && at < 0x4000; i++) {
        u32 hdr = H32(at), cid = hdr >> 16 & 0xfff;
        if (cid == 3) s->pp = at;                       // processing pipe (PPCTL: the DSP)
        if (cid == 4) s->spb = at;                      // software position in buffer
        u32 next = hdr & 0xffff;
        if (next == at) break;
        at = next;
    }
    LOG("GCAP %x: %d in, %d out streams; processing pipe at %x, SPIB at %x\n", gcap, s->iss, s->oss, s->pp, s->spb);
    if (!s->pp || !s->spb || !s->oss) { LOG("missing a capability the DSP needs\n"); return 0; }
    return 1;
}

void sof_status(SOF *s) {
    u32 ppctl = H32(s->pp + 4);
    LOG("GCTL %x  STATESTS %x  PPCTL %x  PCI 0x44 %x  0x48 %x\n", H32(8), H32(0x0c) >> 16 & 0xffff, ppctl,
        cfg32(s->dev, s->fn, 0x44), cfg32(s->dev, s->fn, 0x48));
    if (!(ppctl >> 30 & 1)) { LOG("GPROCEN is off: the DSP's registers aren't readable now (not touched)\n"); return; }
    LOG("ADSPCS %x  ROM/FW status %x  HIPCTDR %x  HIPCIDR %x  HIPCIDA %x\n",
        D32(ADSPCS), D32(WIN0), D32(HIPCTDR), D32(HIPCIDR), D32(HIPCIDA));
}

static void flush_range(void *p, UINTN n) {
    for (u8 *a = (u8 *)((UINTN)p & ~63ull); a < (u8 *)p + n; a += 64) __asm__ volatile("clflush (%0)" :: "r"(a) : "memory");
    __asm__ volatile("mfence" ::: "memory");
}

static void core0_down(SOF *s) {
    D32(ADSPCS) |= CORE0_STALL;
    D32(ADSPCS) |= CORE0_RESET;
    wait_for(s->dsp + ADSPCS, CORE0_RESET, CORE0_RESET, 50);
    D32(ADSPCS) &= ~CORE0_POWER;
    wait_for(s->dsp + ADSPCS, CORE0_ON, 0, 50);
}

int sof_boot(SOF *s, const u8 *fw, UINTN len) {
    SOF_PCI *pio = s->pio;
    if (len > 8 && memeq(fw, "XMan", 4)) {                         // the extended manifest: for drivers, not the ROM
        u32 skip = *(const u32 *)(fw + 4);
        if (skip >= len) { LOG("bad extended manifest\n"); return 0; }
        LOG("firmware: %u bytes, skipping its %u-byte extended manifest\n", (u64)len, (u64)skip);
        fw += skip; len -= skip;
    }
    if (len < 4096 || !memeq(fw, "$CPD", 4)) { LOG("not a signed cAVS image (no $CPD)\n"); return 0; }

    // The image, then a vestigial 128-byte buffer (HD Audio wants two), and the list of the two
    UINTN size = (len + 127) & ~(UINTN)127;
    UINTN pages = (4096 + size + 128 + 4095) / 4096, bytes = pages * 4096;
    void *host = 0, *mapping;
    u64 dma;
    if (ERR(pio->AllocateBuffer(pio, 0, 4, pages, &host, 0))) { LOG("no memory for the image\n"); return 0; }
    if (ERR(pio->Map(pio, 2, host, &bytes, &dma, &mapping)) || bytes != pages * 4096) { LOG("can't map the image for DMA\n"); return 0; }
    memset(host, 0, pages * 4096);
    memcpy((u8 *)host + 4096, fw, len);
    u64 *bdl = host;
    bdl[0] = dma + 4096;        bdl[1] = size;
    bdl[2] = dma + 4096 + size; bdl[3] = 128;
    flush_range(host, pages * 4096);
    LOG("image at DMA address %X, %u bytes\n", dma, (u64)len);

    int ostream = s->iss;                                           // the first output stream
    u64 sd = s->hda + 0x80 + (u64)ostream * 0x20;
    s->pgctl = cfg32(s->dev, s->fn, 0x44);
    s->cgctl = cfg32(s->dev, s->fn, 0x48);
    s->ppctl = H32(s->pp + 4);
    s->saved = 1;

    // 1. clock and power gating off while it boots
    cfg_write32(s->dev, s->fn, 0x48, s->cgctl & ~2u);
    cfg_write32(s->dev, s->fn, 0x44, s->pgctl | 4u);
    // 2. GPROCEN, and the controller reset
    H32(s->pp + 4) |= 1u << 30;
    H32(8) &= ~1u;
    if (!wait_for(s->hda + 8, 1, 0, 100)) LOG("controller didn't go into reset\n");
    BS->Stall(100);
    H32(8) |= 1u;
    if (!wait_for(s->hda + 8, 1, 1, 100)) { LOG("controller didn't come out of reset\n"); goto fail; }
    BS->Stall(1000);
    H32(s->pp + 4) |= 1u << 30;
    LOG("controller reset; GCTL %x PPCTL %x ADSPCS %x\n", H32(8), H32(s->pp + 4), D32(ADSPCS));

    // 3a. core 0 stalled, reset, off
    core0_down(s);
    LOG("core 0 off: ADSPCS %x\n", D32(ADSPCS));

    // 4. the stream: reset, then the image behind it, handed to the DSP, its end marked
    R32(sd, 0) = 1;
    if (!wait_for(sd, 1, 1, 10)) LOG("stream didn't reset\n");
    R32(sd, 0) = 0;
    wait_for(sd, 1, 0, 10);
    R32(sd, 0) = 1u << 20;                                          // stream tag 1
    R32(sd, 0x1c) = (u32)(dma >> 32);
    R32(sd, 0x18) = (u32)dma;
    R32(sd, 0x08) = (u32)len;
    *(volatile u16 *)(sd + 0x0c) = 1;                               // two entries
    H32(s->pp + 4) |= 1u << ostream;                                // this stream goes to the DSP
    H32(s->spb + 4) |= 1u << ostream;                               // its end is marked:
    H32(s->spb + 8 + ostream * 8) = (u32)len;                       //   here

    // 3b. core 0 powered (cores 1-3 stay in reset and stalled: only bits of core 0 change)
    D32(ADSPCS) |= CORE0_POWER;
    if (!wait_for(s->dsp + ADSPCS, CORE0_ON, CORE0_ON, 50)) { LOG("core 0 didn't power on: ADSPCS %x\n", D32(ADSPCS)); goto fail; }
    LOG("core 0 powered: ADSPCS %x\n", D32(ADSPCS));
    // 5a. the ROM's instructions before it runs (Linux's order): "purge firmware, from DMA stream 0"
    D32(HIPCIDR) = 1u << 31 | 1u << 24 | 1u << 14 | 0u << 9;
    // core 0 out of reset, running: the ROM starts and takes the IPC
    D32(ADSPCS) &= ~CORE0_RESET;
    if (!wait_for(s->dsp + ADSPCS, CORE0_RESET, 0, 50)) { LOG("core 0 stayed in reset: ADSPCS %x\n", D32(ADSPCS)); goto fail; }
    D32(ADSPCS) &= ~CORE0_STALL;
    LOG("core 0 running: ADSPCS %x\n", D32(ADSPCS));
    int took = wait_for(s->dsp + HIPCIDA, 1u << 31, 1u << 31, 500);
    LOG("ROM %s the IPC: HIPCIDR %x HIPCIDA %x\n", took ? "took" : "didn't answer", D32(HIPCIDR), D32(HIPCIDA));
    if (took) D32(HIPCIDA) = 1u << 31;                              // seen: clear its "done"
    u32 st = 0;
    for (int i = 0; i < 300; i++) { st = D32(WIN0); if ((st & 0xffffff) == 1 || (st >> 24 & 15) == 5) break; BS->Stall(10000); }
    LOG("ROM status %x\n", st);

    // 5b. the stream runs: the ROM reads the image, checks Intel's signature, jumps in
    R32(sd, 0) |= 2;
    int entered = 0;
    for (int i = 0; i < 500 && !entered; i++) { st = D32(WIN0); entered = (st & 0x0fffffff) == 5; if (!entered) BS->Stall(10000); }
    LOG("after the image: status %x, IPC done %x%s\n", st, D32(HIPCIDA), entered ? " (firmware entered)" : "");
    // the stream off (both steps, with a pause between: cavstool found the DSP hangs otherwise)
    R32(sd, 0) &= ~2u;
    BS->Stall(100000);
    R32(sd, 0) |= 1;
    BS->Stall(1000);
    R32(sd, 0) = 0;
    H32(s->pp + 4) &= ~(1u << ostream);
    H32(s->spb + 4) &= ~(1u << ostream);
    if (D32(HIPCIDA) >> 31) D32(HIPCIDA) = 1u << 31;                // ack the ROM's "done"
    if (!entered) { LOG("the ROM didn't start the firmware (signature refused? status %x)\n", st); goto fail; }

    // 6. FW_READY
    u32 msg = 0;
    LOG("waiting for FW_READY: HIPCTDR %x HIPCTDA %x HIPCIDR %x HIPCIDA %x\n", D32(HIPCTDR), D32(HIPCTDA), D32(HIPCIDR), D32(HIPCIDA));
    for (int i = 0; i < 1000; i++) {
        msg = D32(HIPCTDR);
        if (msg >> 31) break;
        if (D32(HIPCIDA) >> 31) D32(HIPCIDA) = 1u << 31;            // any late "done" from the ROM
        BS->Stall(10000);
    }
    if (!(msg >> 31)) {
        LOG("no FW_READY from the firmware in 10 s. HIPCTDR %x HIPCTDA %x HIPCIDR %x HIPCIDA %x ADSPCS %x\n",
            D32(HIPCTDR), D32(HIPCTDA), D32(HIPCIDR), D32(HIPCIDA), D32(ADSPCS));
        for (u32 base = WIN0; base <= OUTBOX; base += OUTBOX - WIN0) {
            volatile u32 *q = (volatile u32 *)(s->dsp + base);
            LOG("window at %x:\n", base);
            for (int i = 0; i < 64; i += 8)
                LOG("  %x: %x %x %x %x %x %x %x %x\n", base + i * 4, q[i], q[i + 1], q[i + 2], q[i + 3], q[i + 4], q[i + 5], q[i + 6], q[i + 7]);
        }
        goto fail;
    }
    u32 ext = D32(HIPCTDD);
    volatile u32 *r = (volatile u32 *)(s->dsp + OUTBOX);
    LOG("message from the firmware: %x ext %x; outbox: size %u cmd %x\n", msg, ext, (u64)r[0], r[1]);
    if (r[1] == 0x70000000) {                                       // SOF_IPC_FW_READY
        s->dspbox = r[2]; s->hostbox = r[3]; s->dspbox_size = r[4]; s->hostbox_size = r[5];
        const volatile u8 *v = (const volatile u8 *)&r[6];          // sof_ipc_fw_version
        s->major = v[4] | v[5] << 8; s->minor = v[6] | v[7] << 8;
        s->micro = v[8] | v[9] << 8; s->build = v[10] | v[11] << 8;
        for (int i = 0; i < 11; i++) s->date[i] = v[12 + i];
        for (int i = 0; i < 9; i++) s->time[i] = v[24 + i];
        for (int i = 0; i < 6; i++) s->tag[i] = v[34 + i];
        s->abi = v[40] | v[41] << 8 | v[42] << 16 | (u32)v[43] << 24;
        // (Intel's release builds say "dtermin." and "fwready." for the date and time, build 65535,
        // and put the real build number in the tag)
        LOG("FW_READY: SOF %d.%d.%d, build %s, ABI %d:%d:%d\n", s->major, s->minor, s->micro,
            s->tag, s->abi >> 24, s->abi >> 12 & 0xfff, s->abi & 0xfff);
    }
    LOG("outbox, first 256 bytes:\n");
    for (int i = 0; i < 64; i += 8)
        LOG("  %x: %x %x %x %x %x %x %x %x\n", OUTBOX + i * 4, r[i], r[i + 1], r[i + 2], r[i + 3], r[i + 4], r[i + 5], r[i + 6], r[i + 7]);
    D32(HIPCTDR) = 1u << 31;                                        // took it
    D32(HIPCTDA) = 1u << 31;                                        // done
    cfg_write32(s->dev, s->fn, 0x48, s->cgctl);
    cfg_write32(s->dev, s->fn, 0x44, s->pgctl);
    return r[1] == 0x70000000;

fail:
    sof_status(s);
    sof_off(s);
    return 0;
}

void sof_off(SOF *s) {
    if (!s->saved) return;
    sof_rec_stop(s);
    if (H32(s->pp + 4) >> 30 & 1) core0_down(s);
    H32(s->pp + 4) = s->ppctl;
    cfg_write32(s->dev, s->fn, 0x48, s->cgctl);
    cfg_write32(s->dev, s->fn, 0x44, s->pgctl);
    LOG("DSP off: PPCTL %x\n", H32(s->pp + 4));
}

// ---------------------------------------------------------------- messages (IPC3)
// A message goes into the DSP's inbox (window 1: BAR4 + 0xa0000, 8 KB), then HIPCIDR's busy bit
// rings the bell; the DSP answers by setting HIPCIDA's done bit, its reply written back over the
// message in the inbox (its own messages use the outbox, window 0 + 4 KB). The windows come from
// the firmware's extended manifest. Messages the DSP starts itself (HIPCTDR busy: positions,
// traces) are acknowledged and otherwise ignored.
#define INBOX 0xa0000
#define GLB_TPLG   0x30000000u
#define GLB_STREAM 0x60000000u
#define GLB_DAI    0x80000000u
#define CMD(x)     ((u32)(x) << 16)

static void ipc_from_dsp(SOF *s) {
    if (!(D32(HIPCTDR) >> 31)) return;
    LOG("  (the DSP said %x: %x)\n", D32(HIPCTDR), R32(s->dsp, OUTBOX + 4));
    D32(HIPCTDR) = 1u << 31;
    D32(HIPCTDA) = 1u << 31;
}
// Send one message (size bytes, a multiple of 4); 0 if the DSP answered without an error
static int ipc(SOF *s, const char *what, const void *msg, u32 size) {
    for (int i = 0; i < 1000 && (D32(HIPCIDR) >> 31); i++) BS->Stall(100);
    const u32 *m = msg;
    for (u32 i = 0; i < size / 4; i++) R32(s->dsp, INBOX + i * 4) = m[i];
    __asm__ volatile("mfence" ::: "memory");
    D32(HIPCIDR) = 1u << 31;
    int done = 0;
    for (int i = 0; i < 100000 && !done; i++) {          // up to 1 s
        ipc_from_dsp(s);
        done = D32(HIPCIDA) >> 31;
        if (!done) BS->Stall(10);
    }
    if (!done) { LOG("%s: no answer (HIPCIDR %x)\n", what, D32(HIPCIDR)); return -1; }
    u32 rcmd = R32(s->dsp, INBOX + 4);                   // sof_ipc_reply: size, cmd, error
    int err = (int)R32(s->dsp, INBOX + 8);
    D32(HIPCIDA) = 1u << 31;
    if (rcmd >> 28 != 1) {                               // not a reply (SOF_IPC_GLB_REPLY): the DSP only said done
        LOG("%s: %x -> done (no reply in the inbox: %x)\n", what, m[1], rcmd);
        return 0;
    }
    LOG("%s: %x -> reply %x, error %d\n", what, m[1], rcmd, err);
    return err ? -1 : 0;
}

#define PACKED __attribute__((packed, aligned(4)))
typedef struct PACKED { u32 size, cmd; } MHDR;
typedef struct PACKED {                  // sof_ipc_comp, then sof_ipc_comp_config
    MHDR hdr; u32 id, type, pipeline_id, core, ext_data_length;
    MHDR chdr; u32 periods_sink, periods_source, reserved1, frame_fmt, xrun_action, reserved[2];
} MCOMP;
typedef struct PACKED { MHDR hdr; u32 id, type, pipeline_id, core, ext_data_length, size, caps, flags, reserved; } MBUFFER;
typedef struct PACKED { MHDR hdr; u32 comp_id, pipeline_id, sched_id, core, period, priority, mips, frames, xrun_limit, time_domain; } MPIPE;
typedef struct PACKED { MHDR hdr; u32 a, b; } MPAIR;                 // connect (source, sink); pipe complete, trigger (comp id)
typedef struct PACKED {
    u32 reserved0; u16 id, mic_a, mic_b, pol_a, pol_b, clk_edge, skew, reserved[3];
} MPDM;
typedef struct PACKED {                  // sof_ipc_dai_config with sof_ipc_dai_dmic_params
    MHDR hdr; u32 type, dai_index; u16 format; u8 group_id, flags; u32 reserved[8];
    u32 d_reserved0, version, clk_min, clk_max, fifo_fs, d_reserved1;
    u16 fifo_bits, fifo_bits_b, duty_min, duty_max;
    u32 num_pdm_active, wake_up_time, min_clock_on_time, unmute_ramp_time, d_reserved[5];
    MPDM pdm[4];
} MDMIC;
typedef struct PACKED {                  // sof_ipc_pcm_params
    MHDR hdr; u32 comp_id, flags, reserved[2];
    u32 p_size; u32 b_size, phy_addr, pages, bytes, b_reserved[3];
    u32 direction, frame_fmt, buffer_fmt, rate;
    u16 stream_tag, channels, valid_bytes, container_bytes;
    u32 host_period_bytes;
    u16 no_stream_position; u8 cont_update_posn, reserved0; u16 ext_data_length; u8 reserved_b[2];
    u16 chmap[8];
} MPCM;

// The pipeline, simpler than Linux's (no high-pass filter or volume stage: rec does those):
//   DMIC0 (DAI 2) -> buffer 3 -> host 4 (to our ring), scheduled from the DAI, pipeline 1
enum { PIPE = 1, DAI = 2, BUF = 3, HOST = 4, PIPELINE_ID = 10 };
#define RING_BYTES  65536
#define PERIOD      16384
static const u8 UUID_HOST[16] = { 0x0c, 0x10, 0x9d, 0x8b, 0x78, 0x6d, 0x8f, 0x41, 0x90, 0xa3, 0xe0, 0xe8, 0x05, 0xd0, 0x85, 0x2b };
static const u8 UUID_DAI[16]  = { 0x27, 0x0d, 0xb0, 0xc2, 0xbc, 0xff, 0x50, 0x41, 0xa5, 0x1a, 0x24, 0x5c, 0x79, 0xc5, 0xe5, 0x4b };

// COMP_NEW for a host or DAI component: sof_ipc_comp, sof_ipc_comp_config, then its own fields
// (host: direction, no_irq, dmac_config; DAI: direction, dai_index, type, reserved), then the
// UUID that picks the firmware's driver (at the very end: hdr.size - ext_data_length)
static int endpoint(SOF *s, const char *what, u32 id, u32 type, u32 sink, u32 source,
                    const u32 *fields, int n, const u8 *uuid) {
    u32 w[32];
    MCOMP *c = (MCOMP *)w;
    u32 size = sizeof(MCOMP) + (u32)n * 4 + 16;
    memset(w, 0, sizeof w);
    c->hdr.size = size; c->hdr.cmd = GLB_TPLG | CMD(0x001);
    c->id = id; c->type = type; c->pipeline_id = PIPELINE_ID; c->ext_data_length = 16;
    c->chdr.size = sizeof(MHDR) + 7 * 4;
    c->periods_sink = sink; c->periods_source = source; c->frame_fmt = 2;   // S32_LE
    memcpy(&w[sizeof(MCOMP) / 4], fields, (UINTN)n * 4);
    memcpy(&w[sizeof(MCOMP) / 4 + n], uuid, 16);
    return ipc(s, what, w, size);
}

int sof_rec_start(SOF *s) {
    SOF_PCI *pio = s->pio;
    // our ring (four periods) and its buffer list, where the controller can write
    UINTN pages = (4096 + RING_BYTES) / 4096, bytes = pages * 4096;
    void *host = 0, *mapping;
    u64 dma;
    if (ERR(pio->AllocateBuffer(pio, 0, 4, pages, &host, 0)) ||
        ERR(pio->Map(pio, 2, host, &bytes, &dma, &mapping)) || bytes != pages * 4096) { LOG("no DMA memory for recording\n"); return 0; }
    memset(host, 0, pages * 4096);
    u64 *bdl = host;
    for (int i = 0; i < RING_BYTES / PERIOD; i++) { bdl[i * 2] = dma + 4096 + (u64)i * PERIOD; bdl[i * 2 + 1] = PERIOD; }
    flush_range(host, pages * 4096);
    s->ring = (volatile u8 *)host + 4096;
    s->ring_bytes = RING_BYTES;

    // the host side: input stream 0, tag 1, handed to the DSP
    s->sd = s->hda + 0x80;
    u64 sd = s->sd;
    R32(sd, 0) = 0;
    R32(sd, 0) = 1; wait_for(sd, 1, 1, 10);
    R32(sd, 0) = 0; wait_for(sd, 1, 0, 10);
    R32(sd, 0x18) = (u32)dma; R32(sd, 0x1c) = (u32)(dma >> 32);
    R32(sd, 0x08) = RING_BYTES;
    *(volatile u16 *)(sd + 0x0c) = RING_BYTES / PERIOD - 1;
    *(volatile u16 *)(sd + 0x12) = 0x31;                            // 48 kHz, 32-bit container, stereo
    R32(sd, 0) = 1u << 20 | 1u << 18;                               // tag 1, traffic priority (as Linux)
    H32(s->pp + 4) |= 1u << 0;                                      // input stream 0 goes to the DSP

    // the pipeline
    MPIPE p = { { sizeof p, GLB_TPLG | CMD(0x010) }, PIPE, PIPELINE_ID, DAI, 0, 1000, 0, 5000, 0, 0, 1 };
    if (ipc(s, "new pipeline", &p, sizeof p)) return 0;
    static const u32 dai_fields[4] = { 1, 0, 2, 0 };                 // capture, DMIC number 0, type DMIC
    if (endpoint(s, "new DAI (DMIC0)", DAI, 2, 2, 0, dai_fields, 4, UUID_DAI)) return 0;   // SOF_COMP_DAI

    MDMIC d;
    memset(&d, 0, sizeof d);
    d.hdr.size = sizeof d; d.hdr.cmd = GLB_DAI | CMD(0x001);         // DAI_CONFIG
    d.type = 2; d.dai_index = 0; d.format = 6;                       // DMIC, PDM
    d.version = 1; d.clk_min = 2400000; d.clk_max = 4800000; d.fifo_fs = 48000;
    d.fifo_bits = 32; d.duty_min = 40; d.duty_max = 60;
    d.num_pdm_active = 1; d.unmute_ramp_time = 200;
    for (int i = 0; i < 4; i++) d.pdm[i].id = (u16)i;
    d.pdm[0].mic_a = d.pdm[0].mic_b = 1;                             // both mics, on PDM controller 0
    if (ipc(s, "DMIC settings", &d, sizeof d)) return 0;

    MBUFFER b = { { sizeof b, GLB_TPLG | CMD(0x020) }, BUF, 12, PIPELINE_ID, 0, 0, 768, 113, 0, 0 };   // 2 ms; RAM|HP|DMA|cache
    if (ipc(s, "new buffer", &b, sizeof b)) return 0;
    static const u32 host_fields[3] = { 1, 0, 0 };                   // capture, IRQs, no DMA quirks
    if (endpoint(s, "new host", HOST, 1, 0, 2, host_fields, 3, UUID_HOST)) return 0;   // SOF_COMP_HOST
    MPAIR c1 = { { sizeof c1, GLB_TPLG | CMD(0x003) }, DAI, BUF };
    MPAIR c2 = { { sizeof c2, GLB_TPLG | CMD(0x003) }, BUF, HOST };
    if (ipc(s, "connect DAI -> buffer", &c1, sizeof c1) || ipc(s, "connect buffer -> host", &c2, sizeof c2)) return 0;
    MPAIR done = { { 12, GLB_TPLG | CMD(0x013) }, PIPE, 0 };
    if (ipc(s, "pipeline complete", &done, 12)) return 0;

    MPCM m;
    memset(&m, 0, sizeof m);
    m.hdr.size = sizeof m; m.hdr.cmd = GLB_STREAM | CMD(0x001);      // PCM_PARAMS
    m.comp_id = HOST;
    m.p_size = sizeof m - 24; m.b_size = 28; m.bytes = RING_BYTES; m.pages = RING_BYTES / 4096;
    m.direction = 1; m.frame_fmt = 2; m.buffer_fmt = 0; m.rate = 48000;
    m.stream_tag = 1; m.channels = 2; m.valid_bytes = 4; m.container_bytes = 4;
    m.host_period_bytes = PERIOD; m.no_stream_position = 1;
    m.chmap[0] = 3; m.chmap[1] = 4;                                  // front left, front right
    if (ipc(s, "stream settings", &m, sizeof m)) return 0;

    // go: our side first, then the DSP's (Linux's order)
    R32(sd, 0) |= 2;
    MPAIR go = { { 12, GLB_STREAM | CMD(0x004) }, HOST, 0 };
    if (ipc(s, "start", &go, 12)) { R32(sd, 0) &= ~2u; return 0; }
    s->recording = 1;
    return 1;
}

u32 sof_rec_pos(SOF *s) { return R32(s->sd, 4) % s->ring_bytes; }   // LPIB

void sof_rec_stop(SOF *s) {
    if (!s->recording) return;
    s->recording = 0;
    MPAIR stop = { { 12, GLB_STREAM | CMD(0x005) }, HOST, 0 };
    ipc(s, "stop", &stop, 12);
    R32(s->sd, 0) &= ~2u;
    wait_for(s->sd, 2, 0, 10);
    MPAIR free_ = { { 12, GLB_STREAM | CMD(0x003) }, HOST, 0 };
    ipc(s, "stream free", &free_, 12);
    H32(s->pp + 4) &= ~1u;
}

// The message sizes SOF's headers (ABI 3.22) give
_Static_assert(sizeof(MCOMP) == 64, "sof_ipc_comp + sof_ipc_comp_config");
_Static_assert(sizeof(MBUFFER) == 44, "sof_ipc_buffer");
_Static_assert(sizeof(MPIPE) == 48, "sof_ipc_pipe_new");
_Static_assert(sizeof(MPDM) == 24, "sof_ipc_dai_dmic_pdm_ctrl");
_Static_assert(sizeof(MDMIC) == 216, "sof_ipc_dai_config + dmic");
_Static_assert(sizeof(MPCM) == 108, "sof_ipc_pcm_params");

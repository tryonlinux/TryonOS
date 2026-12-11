// Stage 2 of the NVIDIA driver: boot NVIDIA's firmware (GSP-RM) on the GSP's RISC-V core.
// Stage 1 (FWSEC-FRTS) has to have run first, since this power-on.
//
// The plan, as llm.asm's ga10x_m1.inc does it (and Linux's nova-core, for R570):
//   1. Lay out the top of video memory: what will go where inside WPR2 (wpr_layout).
//   2. Put everything the GSP will read into memory it may reach by DMA: the 84 MB firmware
//      image, a three-level page table listing its 4 KB pages ("radix3"), its signature,
//      its bootloader, the message queues, log buffers, and a 256-byte summary of it all
//      (the "WPR meta").
//   3. Point the GSP (set to boot as RISC-V) at the list of its buffers ("LibOS arguments").
//   4. Run BooterLoad, signed by NVIDIA, on the SEC2 falcon, given the WPR meta: it checks
//      the firmware, copies it into WPR2 and starts the GSP.
//   5. Send two messages (our system's facts, and three settings), then wait for the
//      firmware to set up its queue and say "init done". On the way it may ask us to run
//      another signed program for it ("load exec HS binary"), which we do.
#include "nvidia.h"

enum {
    FUSE_SEC2_UCODE1 = 0x824140,    // fuses: which BooterLoad signature this GPU accepts
    PTIMER_TIME_0 = 0x9400, PTIMER_TIME_1 = 0x9410,
    FLUSH_SYSMEM_LO = 0x100c10, FLUSH_SYSMEM_HI = 0x100c40,   // where the GPU flushes writes to
    FALCON_OS = 0x080, MAILBOX0 = 0x040, MAILBOX1 = 0x044,
    RISCV_CPUCTL = 0x388, RISCV_BR_RETCODE = 0x65c,
    BSI_SECURE_SCRATCH_14 = 0x1180f8,
    RPC_SET_SYSTEM_INFO = 72, RPC_SET_REGISTRY = 73,
    EV_INIT_DONE = 0x1001, EV_LOAD_EXEC_HS = 0x1027,
};
#define rd nv_rd
#define wr nv_wr

// ---------------------------------------------------------------- the firmware file (ELF)
typedef struct { const u8 *p; u64 size; } PART;

// Finds a section of the firmware's ELF file by name.
static PART section(const u8 *elf, UINTN len, const char *name) {
    PART none = { 0, 0 };
    if (len < 64 || *(u32 *)elf != 0x464c457f || elf[4] != 2 || *(u16 *)(elf + 58) != 64) return none;
    u64 sh = *(u64 *)(elf + 40);
    u32 n = *(u16 *)(elf + 60), strndx = *(u16 *)(elf + 62);
    if (sh + n * 64ull > len || strndx >= n) return none;
    const u8 *strs = elf + *(u64 *)(elf + sh + strndx * 64 + 24);
    for (u32 i = 0; i < n; i++) {
        const u8 *s = elf + sh + i * 64;
        u64 off = *(u64 *)(s + 24), size = *(u64 *)(s + 32);
        if (off + size > len) continue;
        if (seq((const char *)strs + *(u32 *)s, name)) { PART p = { elf + off, size }; return p; }
    }
    return none;
}

// ---------------------------------------------------------------- memory the GSP reads
typedef struct { u8 *p; u64 dev; UINTN size; } BUF;

static int get(NV *nv, BUF *b, UINTN size) {
    b->size = size;
    b->p = nv_dma_alloc(nv, size, &b->dev);
    if (!b->p) nv_val("no memory the GPU can reach, for bytes", size);
    return b->p != 0;
}

// A log buffer: the GSP writes its log here. The first 8 bytes are its write position;
// then the address of each of its pages.
static int log_buf(NV *nv, BUF *b, UINTN size) {
    if (!get(nv, b, size)) return 0;
    u64 *pte = (u64 *)b->p;
    for (UINTN i = 0; i < size / 4096; i++) pte[1 + i] = b->dev + i * 4096;
    return 1;
}

// One entry of the LibOS argument list: a name (up to 8 letters), where, how big.
static void region(u8 *e, const char *tag, BUF *b) {
    u64 id = 0;
    for (int i = 0; i < 8 && tag[i]; i++) id = id << 8 | (u8)tag[i];
    *(u64 *)e = id;
    *(u64 *)(e + 8) = b->dev;
    *(u64 *)(e + 16) = b->size;
    e[24] = 1;                                  // contiguous
    e[25] = 1;                                  // in system memory
}

static NV_BOOT *boot_info;
static BUF libos, wprmeta;

static int same9(const u8 *a, const char *b) { for (int i = 0; i < 9; i++) if (a[i] != (u8)b[i]) return 0; return 1; }

// ---------------------------------------------------------------- "load exec HS binary"
// The firmware asks us to run a signed program, already in video memory, on the GSP falcon.
// Then the GSP goes back to RISC-V and SEC2 (with BooterReload) resumes the firmware.
void nv_gsp_event(NV *nv, const u8 *p) {
    u64 imem_src = *(u64 *)p, dmem_src = *(u64 *)(p + 8);
    u32 imem_va = *(u32 *)(p + 32), imem_pa = *(u32 *)(p + 36), imem_size = *(u32 *)(p + 40);
    u32 dmem_va = *(u32 *)(p + 44), dmem_pa = *(u32 *)(p + 48), dmem_size = *(u32 *)(p + 52);
    u32 sig = *(u32 *)(p + 56), engines = *(u32 *)(p + 60), ucode = *(u32 *)(p + 64);
    nv_val("  its code, in video memory at", imem_src);
    nv_val("  code size", imem_size);
    if (!nv_wait(nv, NV_GSP.base + MAILBOX0, 0x80000000, 0x80000000, 5000)) { nv_say("  the GSP never paused for it"); return; }
    if (!nv_falcon_reset(nv, &NV_GSP, 0)) return;
    nv_falcon_dma_setup(nv, &NV_GSP, 1);
    if (!nv_falcon_dma(nv, &NV_GSP, 1, imem_pa, imem_va, imem_src, imem_size, 0) ||
        !nv_falcon_dma(nv, &NV_GSP, 0, dmem_pa, dmem_va == 0xffffffff ? 0 : dmem_va, dmem_src, dmem_size,
                       dmem_va == 0xffffffff ? 0 : 1 << 16)) {
        nv_say("  copying it in failed"); return;
    }
    u32 mb0 = 0xfe, mb1 = rd(nv, NV_GSP.base + MAILBOX1);
    int halted = nv_falcon_run_hs(nv, &NV_GSP, sig, engines, ucode, imem_va, &mb0, &mb1);
    nv_val(halted ? "  it ran; mailbox 0" : "  it didn't finish; mailbox 0", mb0);
    if (!nv_falcon_reset(nv, &NV_GSP, 1)) return;
    __asm__ volatile("mfence" ::: "memory");
    wr(nv, NV_GSP.base + MAILBOX0, (u32)libos.dev);
    wr(nv, NV_GSP.base + MAILBOX1, (u32)(libos.dev >> 32));
    nv_falcon_start(nv, &NV_SEC2);              // BooterReload, loaded by the GSP, resumes it
    if (!nv_wait(nv, BSI_SECURE_SCRATCH_14, 1 << 26, 1 << 26, 5000)) { nv_say("  SEC2 never resumed the firmware"); return; }
    wr(nv, NV_GSP.base + FALCON_OS, boot_info->rb_app_version);
    nv_say("  the firmware is running again");
}

// The first two messages: our system's facts (GspSystemInfo), and three settings.
static int first_messages(NV *nv, MSGQ *q, u64 notify_dev) {
    static u8 info[952];
    memset(info, 0, sizeof info);
    *(u64 *)info = nv->bar0;
    *(u64 *)(info + 8) = nv->bar1;
    *(u64 *)(info + 16) = nv->bar3;
    *(u64 *)(info + 32) = (u64)nv->bus << 8 | nv->dev;
    *(u64 *)(info + 48) = notify_dev;
    *(u64 *)(info + 72) = 0x00007ffffffff000ull;           // the largest user address
    *(u32 *)(info + 80) = 0x88000;                          // where its PCI config is mirrored
    *(u32 *)(info + 84) = 0x1000;
    *(u32 *)(info + 88) = nv->pci_id;
    *(u32 *)(info + 92) = nv->pci_sub;
    *(u32 *)(info + 96) = nv->pci_rev;
    *(u64 *)(info + 112) = 1;                               // its PCI config is reachable
    info[125] = 1;                                          // reset by FLR works
    *(u32 *)(info + 836) = 3;                               // as llm.asm: "passed through" (KVM)
    info[842] = 1;
    *(u32 *)(info + 900) = nv->link_cap;
    *(u64 *)(info + 920) = 4096;
    *(u32 *)(info + 940) = nv->dev_ctl2;
    static const char *names[3] = { "RMSecBusResetEnable", "RMForcePcieConfigSave", "RMDevidCheckIgnore" };
    static u8 reg[256];
    memset(reg, 0, sizeof reg);
    u32 at = 8 + 3 * 16;
    for (int i = 0; i < 3; i++) {                           // name, type 1 (a number), value 1, size 4
        u8 *e = reg + 8 + i * 16;
        *(u32 *)e = at; e[4] = 1; *(u32 *)(e + 8) = 1; *(u32 *)(e + 12) = 4;
        for (const char *s = names[i]; *s; s++) reg[at++] = *s;
        reg[at++] = 0;
    }
    *(u32 *)reg = at;
    *(u32 *)(reg + 4) = 3;
    if (!nv_rpc_send(q, RPC_SET_SYSTEM_INFO, info, sizeof info) || !nv_rpc_send(q, RPC_SET_REGISTRY, reg, at)) {
        nv_say("couldn't queue the first messages"); return 0;
    }
    return 1;
}

// gpu check: everything is built, but the GPU isn't touched. Checks what can be checked.
static int dry_run(NV *nv, MSGQ *q, BUF *radix, BUF *fw, u64 pages, u64 mids, u64 leaves, u64 *m) {
    u64 *r = (u64 *)radix->p;
    int ok = 1;
    for (u64 i = 0; i < pages; i++) {           // walk the page table, as the GSP will
        u64 *mid = (u64 *)(radix->p + (r[i >> 18] - radix->dev));
        u64 *leaf = (u64 *)(radix->p + (mid[(i >> 9) & 511] - radix->dev));
        if (leaf[i & 511] != fw->dev + i * 4096) { ok = 0; nv_val("page table wrong at page", i); break; }
    }
    nv_val("firmware pages", pages);
    nv_val("  page table: level 1 pages", mids);
    nv_val("  level 2 pages", leaves);
    if (ok) nv_say("  page table walks right");
    static const char *names[] = { "magic", "revision", "radix3", "image size", "bootloader", "its size",
        "  code", "  data", "  manifest", "signature", "its size", "reserved start", "non-WPR heap", "its size",
        "WPR2 start", "heap", "heap size", "firmware", "bootloader in WPR2", "FRTS", "FRTS size", "WPR2 end",
        "video memory", "VGA workspace", "its size" };
    for (int i = 0; i < 25; i++) nv_val(names[i], m[i]);
    if (!first_messages(nv, q, 0)) return 0;
    u32 *c = (u32 *)(q->mem + 0x1000);
    nv_val("command queue write slot", c[4]);
    u8 *msg = q->mem + 0x2000;                  // the first message, as queued
    u64 x = 0;
    u32 total = (*(u32 *)(msg + 24) - 32 + 55) & ~7u;
    for (u32 i = 0; i < total; i += 8) x ^= *(u64 *)(msg + i);
    nv_val("  first message: function", *(u32 *)(msg + 28));
    nv_val("  its size", total);
    nv_say((u32)x == (u32)(x >> 32) ? "  its checksum adds up" : "  its checksum is WRONG");
    nv_say(ok ? "stage 2 dry run looks right" : "stage 2 dry run found a problem");
    return ok;
}

// ---------------------------------------------------------------- stage 2
int nv_boot_gsp(NV *nv, MSGQ *q, const u8 *elf, UINTN elf_len, const u8 *boot, UINTN boot_len) {
    nv_say("-- stage 2: booting NVIDIA's firmware on the GSP");
    PART image = section(elf, elf_len, ".fwimage"), version = section(elf, elf_len, ".fwversion");
    PART sig = section(elf, elf_len, ".fwsignature_ga10x");
    if (!image.p || !sig.p || !version.p || version.size < 9 || !same9(version.p, "610.43.02")) {
        nv_say("gsp_ga10x.bin isn't the 610.43.02 firmware we expect"); return 0;
    }
    NV_BOOT *b = (NV_BOOT *)boot;
    if (boot_len < sizeof *b || b->magic != 0x31544f42 || b->bl_at + b->bl_size > boot_len ||
        b->sig_at + b->sig_count * b->sig_size > boot_len || b->rb_at + b->rb_size > boot_len ||
        b->bl_sig_at < b->bl_data_off || b->sig_size != 384) {
        nv_say("boot-ga10x.bin isn't as expected (remake it with tools/nvidia_boot.py)"); return 0;
    }
    boot_info = b;
    nv_val("firmware image (bytes)", image.size);

    // 1. Where things go, from the top of video memory down
    u64 end = nv->vga & ~0x1ffffull;                        // WPR2 ends here,
    u64 frts = end - 0x100000;                              //   FRTS (from stage 1),
    u64 boot_at = (frts - b->rb_size) & ~0xfffull;          //   the bootloader,
    u64 fw_at = (boot_at - image.size) & ~0xffffull;        //   the firmware,
    u64 heap_size = ((96 << 10) * ((nv->fb + (1 << 30) - 1) >> 30) + 0xfffff) / 0x100000 * 0x100000
                    + (126ull << 20);
    u64 heap = (fw_at - heap_size) & ~0xfffffull;           //   its heap,
    u64 start = heap - 0x100000;                            //   the WPR meta: WPR2 starts here
    u64 non_wpr = start - 0x100000;                         // and 1 MB of heap outside it
    if (frts != nv->frts) { nv_val("FRTS isn't where stage 1 put it", frts); return 0; }
    nv_val("WPR2 will be from", start);
    nv_val("  to", end);

    // 2. Everything the GSP reads, where it can reach it
    BUF fw, radix, fwsig, bootldr, logs[8], args, rmmon, notify, flush, booter;
    if (!get(nv, &fw, image.size)) return 0;
    memcpy(fw.p, image.p, image.size);
    u64 pages = (image.size + 4095) / 4096, leaves = (pages + 511) / 512, mids = (leaves + 511) / 512;
    if (!get(nv, &radix, (1 + mids + leaves) * 4096)) return 0;
    u64 *r = (u64 *)radix.p;                    // level 0: the level 1 pages; level 1: the
    for (u64 i = 0; i < mids; i++) r[i] = radix.dev + (1 + i) * 4096;          // level 2 pages;
    for (u64 i = 0; i < leaves; i++) r[512 + i] = radix.dev + (1 + mids + i) * 4096;
    for (u64 i = 0; i < pages; i++) r[512 * (1 + mids) + i] = fw.dev + i * 4096;   // level 2: the image
    if (!get(nv, &fwsig, sig.size)) return 0;
    memcpy(fwsig.p, sig.p, sig.size);
    if (!get(nv, &bootldr, b->rb_size)) return 0;
    memcpy(bootldr.p, boot + b->rb_at, b->rb_size);

    if (!nv_msgq_init(q, nv)) { nv_say("no memory for the message queues"); return 0; }
    static const char *tags[8] = { "LOGINIT", "LOGINTR", "LOGRM", "LOGMNOC", "LOGDBG", "LOGROOT", "LOGRMON", "LOGKRNL" };
    static const u32 sizes[8] = { 65536, 262144, 262144, 65536, 65536, 4096, 4096, 65536 };
    for (int i = 0; i < 8; i++) if (!log_buf(nv, &logs[i], sizes[i])) return 0;
    if (!get(nv, &args, 4096) || !get(nv, &rmmon, 4096) || !get(nv, &notify, 4096) || !get(nv, &flush, 4096) ||
        !get(nv, &libos, 4096) || !get(nv, &wprmeta, 4096) || !get(nv, &booter, b->bl_size)) return 0;

    // The arguments the firmware reads first: where its message queues are, and so on
    u8 *a = args.p;
    *(u64 *)a = q->mem_dev;                      // the queues' memory,
    *(u32 *)(a + 8) = 129;                      //   pages,
    *(u32 *)(a + 16) = 0x1000;                  //   the command queue,
    *(u32 *)(a + 24) = 0x41000;                 //   the status queue
    *(u32 *)(a + 32) = 16; *(u32 *)(a + 40) = 4096; *(u32 *)(a + 48) = 65536;
    *(u32 *)(a + 56) = 4;  *(u32 *)(a + 60) = 12;
    a[80] = 1;                                  // its stack in DMEM
    *(u64 *)(a + 120) = rmmon.dev;              // a state monitor buffer
    *(u64 *)(a + 128) = 4096;
    for (int i = 0; i < 8; i++) region(libos.p + i * 32, tags[i], &logs[i]);
    region(libos.p + 8 * 32, "RMARGS", &args);

    // The WPR meta: everything about the firmware, and where it all goes
    u64 *m = (u64 *)wprmeta.p;
    m[0] = 0xdc3aae21371a60b3ull;   m[1] = 1;                       // magic, revision
    m[2] = radix.dev;               m[3] = image.size;              // the firmware
    m[4] = bootldr.dev;             m[5] = b->rb_size;              // its bootloader
    m[6] = b->rb_code_off;          m[7] = b->rb_data_off;          m[8] = b->rb_manifest_off;
    m[9] = fwsig.dev;               m[10] = sig.size;               // its signature
    m[11] = non_wpr;                m[12] = non_wpr;                m[13] = 0x100000;
    m[14] = start;                  m[15] = heap;                   m[16] = fw_at - heap;
    m[17] = fw_at;                  m[18] = boot_at;
    m[19] = frts;                   m[20] = 0x100000;
    m[21] = end;                    m[22] = nv->fb;
    m[23] = nv->vga;                m[24] = nv->fb - nv->vga;

    // BooterLoad, with the signature this GPU's fuses accept (gpu check: the newest one)
    memcpy(booter.p, boot + b->bl_at, b->bl_size);
    u32 fuse = nv->bar0 ? nv_fuse_version(nv, FUSE_SEC2_UCODE1 + 4 * (b->bl_ucode_id - 1)) : 0;
    nv_val("SEC2 fuse version", fuse);
    if (fuse >= b->sig_count) { nv_say("BooterLoad has no signature for this fuse version"); return 0; }
    u32 index = b->sig_count - 1 - fuse;
    memcpy(booter.p + b->bl_sig_at, boot + b->sig_at + index * b->sig_size, b->sig_size);

    if (!nv->bar0) return dry_run(nv, q, &radix, &fw, pages, mids, leaves, m);

    // The GPU's clock, and where it flushes its writes to system memory
    wr(nv, PTIMER_TIME_1, 0x18ec9c56);
    wr(nv, PTIMER_TIME_0, 0xe55a0000);
    wr(nv, FLUSH_SYSMEM_LO, (u32)(flush.dev >> 8));
    wr(nv, FLUSH_SYSMEM_HI, (u32)(flush.dev >> 40) & 0x7f);

    // 3. The GSP, set to boot as RISC-V, told where its arguments are
    if (!nv_falcon_reset(nv, &NV_GSP, 1)) return 0;
    __asm__ volatile("mfence" ::: "memory");
    wr(nv, NV_GSP.base + MAILBOX0, (u32)libos.dev);
    wr(nv, NV_GSP.base + MAILBOX1, (u32)(libos.dev >> 32));

    // 4. BooterLoad on SEC2
    nv_say("resetting SEC2, loading BooterLoad");
    if (!nv_falcon_reset(nv, &NV_SEC2, 0)) return 0;
    nv_falcon_dma_setup(nv, &NV_SEC2, 0);
    if ((b->bl_code_off | b->bl_data_off) & 255) { nv_say("BooterLoad's parts aren't 256-byte aligned"); return 0; }
    if (!nv_falcon_dma(nv, &NV_SEC2, 1, 0, b->bl_code_off, booter.dev, b->bl_code_size, 0) ||
        !nv_falcon_dma(nv, &NV_SEC2, 0, 0, 0, booter.dev + b->bl_data_off, b->bl_data_size, 0)) {
        nv_say("copying BooterLoad in failed"); return 0;
    }
    if (!nv_falcon_dmem_matches(nv, &NV_SEC2, 0, booter.p + b->bl_data_off, b->bl_data_size)) return 0;
    nv_say("starting BooterLoad");
    u32 mb0 = (u32)wprmeta.dev, mb1 = (u32)(wprmeta.dev >> 32);
    int halted = nv_falcon_run_hs(nv, &NV_SEC2, b->bl_sig_at - b->bl_data_off, b->bl_engines, b->bl_ucode_id,
                                  b->bl_code_off, &mb0, &mb1);
    nv_val(halted ? "BooterLoad finished; mailbox 0 (0 = ok)" : "BooterLoad didn't finish; mailbox 0", mb0);
    nv_val("  GSP RISC-V CPUCTL", rd(nv, NV_GSP.riscv + RISCV_CPUCTL));
    nv_val("  WPR2 start", (u64)(rd(nv, 0x1fa824) & ~15u) << 8);
    nv_val("  WPR2 end", (u64)(rd(nv, 0x1fa828) & ~15u) << 8);
    if (!halted || mb0) { nv_say("stage 2 failed at BooterLoad"); return 0; }

    // 5. Our system's facts, three settings, and wait
    if (!first_messages(nv, q, notify.dev)) return 0;
    wr(nv, NV_GSP.base + FALCON_OS, b->rb_app_version);
    nv_say("messages sent; waiting for the firmware");

    int ready = 0;
    for (int i = 0; i < 6000 && !(ready = nv_status_ready(q)); i++) BS->Stall(1000);
    if (!ready) {
        nv_say("the firmware never set up its status queue (6 seconds)");
        nv_val("  GSP RISC-V CPUCTL", rd(nv, NV_GSP.riscv + RISCV_CPUCTL));
        nv_val("  GSP mailbox 0", rd(nv, NV_GSP.base + MAILBOX0));
        nv_val("  GSP mailbox 1", rd(nv, NV_GSP.base + MAILBOX1));
        nv_val("  boot ROM result", rd(nv, NV_GSP.riscv + RISCV_BR_RETCODE));
        for (int i = 0; i < 8; i++) nv_val(tags[i], *(u64 *)logs[i].p);
        write_file("/home/gsp-logs.bin", logs[0].p, logs[0].size);
        return 0;
    }
    nv_say("the firmware's status queue is up");
    for (int ms = 0; ms < 30000; ) {
        u32 fn = nv_rpc_receive(q);
        if (!fn) { BS->Stall(1000); ms++; continue; }
        u32 result = *(u32 *)(q->msg + 16 + 16);
        nv_val("message from the firmware", fn);
        if (fn == EV_INIT_DONE) {
            nv_val("  INIT DONE, result (0 = ok)", result);
            nv_say(result ? "stage 2 failed: init done with an error" : "STAGE 2 PASSED: NVIDIA's firmware is running");
            return !result;
        }
        if (fn == EV_LOAD_EXEC_HS && *(u32 *)(q->msg + 16 + 8) == 112) {
            nv_say("  it asks us to run a signed program for it");
            nv_gsp_event(nv, q->msg + 16 + 32);
        }
    }
    nv_say("no INIT DONE within 30 seconds");
    nv_val("  GSP RISC-V CPUCTL", rd(nv, NV_GSP.riscv + RISCV_CPUCTL));
    for (int i = 0; i < 8; i++) nv_val(tags[i], *(u64 *)logs[i].p);
    return 0;
}

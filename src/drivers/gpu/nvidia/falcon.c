// The GPU's falcons: small processors inside it that run NVIDIA's signed programs. Each has
// registers at a base address: its own (base), its memory interface (fbif), and those of
// its RISC-V side and boot ROM (riscv). The GSP can run as a falcon or as RISC-V.
// Ported from llm.asm's ga10x_m1.inc (flcn_reset_*, flcn_dma_xfer, flcn_exec_hs).
#include "nvidia.h"

const FALCON NV_GSP  = { "GSP",  0x110000, 0x111000, 0x110600 };
const FALCON NV_SEC2 = { "SEC2", 0x840000, 0x841000, 0x840600 };

enum {
    MAILBOX0 = 0x040, MAILBOX1 = 0x044, FALCON_RM = 0x084, HWCFG2 = 0x0f4, CPUCTL = 0x100,
    BOOTVEC = 0x104, DMACTL = 0x10c, DMATRFBASE = 0x110, DMATRFMOFFS = 0x114, DMATRFCMD = 0x118,
    DMATRFFBOFFS = 0x11c, DMATRFBASE1 = 0x128, CPUCTL_ALIAS = 0x130, ENGINE = 0x3c0,
    TRANSCFG0 = 0x000, FBIF_CTL = 0x024,                            // add fbif
    MOD_SEL = 0x180, BROM_UCODE_ID = 0x198, BROM_ENGIDMASK = 0x19c,  // add riscv
    BROM_PARAADDR0 = 0x210, BCR_CTRL = 0x668,
};

int nv_wait(NV *nv, u32 r, u32 mask, u32 want, int ms) {
    for (int i = 0; i < ms * 10; i++) {
        if ((nv_rd(nv, r) & mask) == want) return 1;
        BS->Stall(100);
    }
    return 0;
}

u32 nv_fuse_version(NV *nv, u32 fuse_reg) {
    u32 fuse = nv_rd(nv, fuse_reg), v = 0;
    while (v < 32 && fuse >> v) v++;
    return v;
}

// Resets it; then it's a falcon (ready to load a program), or set to boot as RISC-V.
int nv_falcon_reset(NV *nv, const FALCON *f, int riscv) {
    nv_wr(nv, f->base + ENGINE, 1);
    BS->Stall(10);
    nv_wr(nv, f->base + ENGINE, 0);
    if (!nv_wait(nv, f->base + HWCFG2, 1 << 12, 0, 1000) || !nv_wait(nv, f->base + DMACTL, 6, 0, 1000)) {
        nv_say("falcon reset: it never finished clearing its memory");
        return 0;
    }
    if (riscv) { nv_wr(nv, f->riscv + BCR_CTRL, 0x111); return 1; }
    if (nv_rd(nv, f->riscv + BCR_CTRL) & 1 << 4) {        // it's set to RISC-V: back to falcon
        nv_wr(nv, f->riscv + BCR_CTRL, 0);
        if (!nv_wait(nv, f->riscv + BCR_CTRL, 1, 1, 1000)) { nv_say("falcon reset: couldn't switch to falcon"); return 0; }
    }
    nv_wr(nv, f->base + FALCON_RM, nv_rd(nv, 0));
    return 1;
}

// Where its DMA reads from: our memory (physical addresses, CPU-coherent), or video memory.
void nv_falcon_dma_setup(NV *nv, const FALCON *f, int from_fb) {
    nv_wr(nv, f->fbif + FBIF_CTL, nv_rd(nv, f->fbif + FBIF_CTL) | 1 << 7);
    nv_wr(nv, f->base + DMACTL, 0);
    u32 t = nv_rd(nv, f->fbif + TRANSCFG0);
    nv_wr(nv, f->fbif + TRANSCFG0, from_fb ? (t & ~((1u << 16) | 0xf)) | 4 : (t & ~7u) | 5);
}

// It copies size bytes from base + mem_off (base 256-byte aligned) into its memory at to,
// 256 bytes at a time. Code is copied marked secure. extra: more command bits.
int nv_falcon_dma(NV *nv, const FALCON *f, int imem, u32 to, u32 mem_off, u64 base, u32 size, u32 extra) {
    u32 cmd = 6 << 8 | (imem ? 1 << 4 | 1 << 2 : 0) | extra;
    if (!nv_wait(nv, f->base + DMATRFCMD, 1, 0, 1000)) return 0;
    nv_wr(nv, f->base + DMATRFBASE, (u32)(base >> 8));
    nv_wr(nv, f->base + DMATRFBASE1, (u32)(base >> 40) & 0x1ff);
    for (u32 done = 0; done < size; done += 256) {
        if (!nv_wait(nv, f->base + DMATRFCMD, 1, 0, 1000)) return 0;
        nv_wr(nv, f->base + DMATRFMOFFS, to + done);
        nv_wr(nv, f->base + DMATRFFBOFFS, mem_off + done);
        nv_wr(nv, f->base + DMATRFCMD, cmd);
    }
    return nv_wait(nv, f->base + DMATRFCMD, 2, 2, 2000);
}

// Reads its data memory back through its registers: 1 if the first n bytes at `at` match.
int nv_falcon_dmem_matches(NV *nv, const FALCON *f, u32 at, const u8 *want, u32 n) {
    nv_wr(nv, f->base + 0x1c0, 1 << 25 | at);            // DMEMC: read, address counts up
    u32 bad = 0, first = 0;
    for (u32 i = 0; i < n; i += 4) {
        u32 v = nv_rd(nv, f->base + 0x1c4);
        if (v != *(u32 *)(want + i) && !bad++) first = i;
    }
    if (bad) { nv_val("  data read back: words that differ", bad); nv_val("  first at", first); }
    else nv_say("  data read back: matches");
    return !bad;
}

void nv_falcon_start(NV *nv, const FALCON *f) {
    if (nv_rd(nv, f->base + CPUCTL) & 1 << 6) nv_wr(nv, f->base + CPUCTL_ALIAS, 2);
    else nv_wr(nv, f->base + CPUCTL, 2);
}

// Tells its boot ROM where the signature is and which program this is, starts it, and
// waits (5 seconds at most) for it to halt.
int nv_falcon_run_hs(NV *nv, const FALCON *f, u32 pkc, u32 engines, u32 ucode_id, u32 bootvec,
                     u32 *mb0, u32 *mb1) {
    nv_wr(nv, f->riscv + BROM_PARAADDR0, pkc);
    nv_wr(nv, f->riscv + BROM_ENGIDMASK, engines);
    nv_wr(nv, f->riscv + BROM_UCODE_ID, ucode_id & 0xff);
    nv_wr(nv, f->riscv + MOD_SEL, 1);
    nv_wr(nv, f->base + BOOTVEC, bootvec);
    nv_wr(nv, f->base + MAILBOX0, *mb0);
    nv_wr(nv, f->base + MAILBOX1, *mb1);
    nv_falcon_start(nv, f);
    int halted = nv_wait(nv, f->base + CPUCTL, 1 << 4, 1 << 4, 5000);
    *mb0 = nv_rd(nv, f->base + MAILBOX0);
    *mb1 = nv_rd(nv, f->base + MAILBOX1);
    return halted;
}

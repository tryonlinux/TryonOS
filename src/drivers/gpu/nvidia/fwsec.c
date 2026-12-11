// Stage 1 of the NVIDIA driver: find FWSEC in the VBIOS, and run it on the GSP falcon to do
// FRTS (see nvidia.h). Ported from llm.asm's ga10x_m1.inc and vbios_fwsec.asm; the VBIOS layout
// is explained in tools/vbios_info.py, which does the same reading on the Mac.
#include "nvidia.h"

enum {
    BOOT_0 = 0x000000,              // which chip
    SCRATCH_0E = 0x001438,          // FWSEC's FRTS error code, in bits 16-31
    USABLE_FB_MB = 0x1183a4,        // video memory, in MB
    GFW_PRIV_MASK = 0x118128,       // bit 0: GFW_BOOT is readable
    GFW_BOOT = 0x118234,            // bits 0-7: 0xff when the GPU's own startup has finished
    WPR2_LO = 0x1fa824, WPR2_HI = 0x1fa828,   // the WPR2 region: bits 4-31 are the address >> 12
    VGA_WORKSPACE = 0x625f04,       // bit 3: on; bits 8-31: where (>> 8)
    FUSE_GSP_UCODE1 = 0x8241c0,     // fuses: the oldest FWSEC signature this GPU still accepts
};
#define rd nv_rd
#define wr nv_wr

// ---------------------------------------------------------------- finding FWSEC in the VBIOS
static u32 b8(NV *nv, u32 o) { return o < nv->rom_len ? nv->rom[o] : 0; }
static u32 b16(NV *nv, u32 o) { return b8(nv, o) | b8(nv, o + 1) << 8; }
static u32 b32(NV *nv, u32 o) { return b16(nv, o) | b16(nv, o + 2) << 16; }

int nv_find_fwsec(NV *nv) {
    // The chain of images: x86, EFI, then NVIDIA's two firmware ones (code 0xe0)
    u32 at = 0, first_len = 0, fw_at[2] = { 0 }, fw_len[2] = { 0 }, nfw = 0;
    for (int n = 0; n < 8 && at + 0x1a < nv->rom_len; n++) {
        u32 sig = b16(nv, at);
        if (sig != 0xaa55 && sig != 0x4e56 && sig != 0xbb77) break;
        u32 p = at + b16(nv, at + 0x18);
        u32 pcir = b32(nv, p);
        if (pcir != 0x52494350 && pcir != 0x5344504e) break;       // "PCIR", "NPDS"
        u32 size = b16(nv, p + 0x10) * 512, code = b8(nv, p + 0x14);
        u32 npde = p + ((b16(nv, p + 0x0a) + 15) & ~15u);
        if (b32(nv, npde) == 0x4544504e) size = b16(nv, npde + 8) * 512;   // "NPDE"
        if (n == 0) first_len = size;
        if (code == 0xe0 && nfw < 2) { fw_at[nfw] = at; fw_len[nfw] = size; nfw++; }
        if (!size) break;
        at += size;
    }
    if (nfw < 2) { nv_say("VBIOS: NVIDIA's firmware images aren't there"); return 0; }

    // The BIT table, and its 'p' token: where the falcon table is
    u32 bit = 0;
    while (bit + 12 < nv->rom_len && !(b16(nv, bit) == 0xb8ff && b32(nv, bit + 2) == 0x00544942)) bit++;
    if (bit + 12 >= nv->rom_len) { nv_say("VBIOS: no BIT table"); return 0; }
    u32 hs = b8(nv, bit + 8), ts = b8(nv, bit + 9), tc = b8(nv, bit + 10), ptr = 0;
    for (u32 i = 0; i < tc; i++) {
        u32 t = bit + hs + i * ts;
        if (b8(nv, t) == 'p') ptr = b32(nv, b16(nv, t + 4));
    }
    if (!ptr) { nv_say("VBIOS: no falcon data in the BIT table"); return 0; }

    // Its pointers count as if the first image and the first firmware image were side by side
    u32 bias = first_len + fw_len[0];
    u32 table = fw_at[1] + ptr - bias;
    hs = b8(nv, table + 1); u32 es = b8(nv, table + 2), n = b8(nv, table + 3);
    nv->desc = 0;
    for (u32 i = 0; i < n; i++) {
        u32 e = table + hs + i * es;
        if (b8(nv, e) == 0x85) nv->desc = fw_at[1] + b32(nv, e + 2) - bias;   // FWSEC (production)
    }
    if (!nv->desc) { nv_say("VBIOS: no FWSEC in its falcon table"); return 0; }

    // Its descriptor, version 3
    u32 d = nv->desc, h = b32(nv, d);
    if (!(h & 1) || (h >> 8 & 0xff) != 3) { nv_val("VBIOS: FWSEC's descriptor isn't version 3", h); return 0; }
    nv->image = d + (h >> 16);
    nv->stored = b32(nv, d + 4);    nv->pkc = b32(nv, d + 8);        nv->iface = b32(nv, d + 12);
    nv->imem_phys = b32(nv, d + 16); nv->imem_size = b32(nv, d + 20); nv->imem_virt = b32(nv, d + 24);
    nv->dmem_phys = b32(nv, d + 28); nv->dmem_size = b32(nv, d + 32);
    nv->engines = b16(nv, d + 36);  nv->ucode_id = b8(nv, d + 38);   nv->sigs = b8(nv, d + 39);
    nv->sig_versions = b16(nv, d + 40);
    if (nv->image + nv->stored > nv->rom_len || nv->imem_size + nv->dmem_size > nv->stored ||
        44 + nv->sigs * 384u > (h >> 16) || nv->stored > 1 << 20) {
        nv_say("VBIOS: FWSEC's sizes don't add up"); return 0;
    }
    nv_val("FWSEC found, descriptor at", nv->desc);
    nv_val("  program size", nv->stored);
    nv_val("  signatures", nv->sigs);
    return 1;
}

// ---------------------------------------------------------------- getting it ready
// FWSEC's data holds a table of "interfaces"; number 4 is the DMEM mapper, where we tell it
// what to do: command 0x15 (FRTS), with the region (1 MB, in video memory) in its buffer.
static int ask_for_frts(NV *nv, u8 *dmem) {
    u32 len = nv->dmem_size, it = nv->iface;
    if (nv->frts & 4095 || nv->frts >> 44) return 0;
    if (it + 4 > len || dmem[it] != 1) return 0;
    u32 hs = dmem[it + 1], es = dmem[it + 2], n = dmem[it + 3];
    if (hs < 4 || es < 8 || n < 2 || it + hs + es * n > len) return 0;
    u32 map = 0;
    for (u32 i = 0; i < n; i++) {
        u32 *e = (u32 *)(dmem + it + hs + i * es);
        if (e[0] == 4) map = e[1];
    }
    if (!map || map + 64 > len) return 0;
    u8 *m = dmem + map;
    if (*(u32 *)m != 0x50414d44 || *(u16 *)(m + 4) != 3 || *(u16 *)(m + 6) < 64) return 0;   // "DMAP" v3
    u32 cmd = *(u32 *)(m + 8), cmd_len = *(u32 *)(m + 12);
    if (cmd_len < 48 || cmd + 48 > len) return 0;
    if (cmd < map + 64 && cmd + 48 > map) return 0;     // the buffer mustn't overlap the mapper

    *(u32 *)(m + 44) = 0x15;                            // the command: FRTS
    u32 *c = (u32 *)(dmem + cmd);
    c[0] = 1;  c[1] = 24;                               // "read VBIOS" part: version, size,
    c[2] = 0;  c[3] = 0;  c[4] = 0;  c[5] = 2;          //   no image given, flags 2
    c[6] = 1;  c[7] = 20;                               // the FRTS region: version, size,
    c[8] = (u32)(nv->frts >> 12);                       //   where (in 4 KB pages),
    c[9] = 0x100;                                       //   1 MB (in 4 KB pages),
    c[10] = 2;                                          //   in video memory
    c[11] = 0;
    return 1;
}

int nv_prepare_fwsec(NV *nv, u32 fuse_version) {
    // The signature: one per FWSEC version the GPU might accept; it takes the one made for
    // the version in its fuses (signature_versions has a bit for each one included)
    if (fuse_version > 15 || !(nv->sig_versions >> fuse_version & 1)) {
        nv_val("FWSEC has no signature for this GPU's fuse version", fuse_version); return 0;
    }
    u32 index = 0;
    for (u32 v = 0; v < fuse_version; v++) index += nv->sig_versions >> v & 1;
    if (index >= nv->sigs) { nv_say("FWSEC's signature list is shorter than expected"); return 0; }

    nv->buf_size = (nv->stored + 255) & ~255u;
    nv->buf = nv_dma_alloc(nv, nv->buf_size, &nv->buf_dev);
    if (!nv->buf) { nv_say("no memory for FWSEC"); return 0; }
    memset(nv->buf, 0, nv->buf_size);
    memcpy(nv->buf, nv->rom + nv->image, nv->stored);

    u8 *dmem = nv->buf + nv->imem_size;                 // its data follows its code
    if (!ask_for_frts(nv, dmem)) { nv_say("FWSEC's DMEM mapper isn't as expected: not running it"); return 0; }
    if (nv->pkc + 384 > nv->dmem_size) { nv_say("FWSEC's signature place is outside its data"); return 0; }
    memcpy(dmem + nv->pkc, nv->rom + nv->desc + 44 + index * 384, 384);
    nv_val("FWSEC ready: asked for FRTS at", nv->frts);
    nv_val("  using signature", index);
    return 1;
}

// ---------------------------------------------------------------- running it on the GSP falcon
// Resets the GSP, loads FWSEC by DMA, checks it arrived, runs it, and checks WPR2.
static int run_fwsec(NV *nv) {
    nv_say("resetting the GSP");
    if (!nv_falcon_reset(nv, &NV_GSP, 0)) return 0;
    nv_falcon_dma_setup(nv, &NV_GSP, 0);
    u64 buf = nv->buf_dev;
    if ((nv->imem_size | nv->imem_virt) & 255) { nv_say("FWSEC's parts aren't 256-byte aligned"); return 0; }
    nv_say("copying FWSEC into the GSP by DMA");
    if (!nv_falcon_dma(nv, &NV_GSP, 1, nv->imem_phys, nv->imem_virt, buf - nv->imem_virt, nv->imem_size, 0) ||
        !nv_falcon_dma(nv, &NV_GSP, 0, nv->dmem_phys, 0, buf + nv->imem_size, nv->dmem_size, 0)) {
        nv_say("the copy (DMA) never finished"); return 0;
    }
    if (!nv_falcon_dmem_matches(nv, &NV_GSP, nv->dmem_phys, nv->buf + nv->imem_size, nv->dmem_size)) {
        nv_say("the GPU read the wrong bytes: DMA is still blocked. Not starting it.");
        return 0;
    }
    nv_say("starting FWSEC");
    u32 mb0 = 0, mb1 = 0;
    int halted = nv_falcon_run_hs(nv, &NV_GSP, nv->pkc, nv->engines, nv->ucode_id, nv->imem_virt, &mb0, &mb1);
    nv_say(halted ? "FWSEC finished" : "FWSEC didn't finish within 5 seconds");
    nv_val("  mailbox 0", mb0);
    u32 err = rd(nv, SCRATCH_0E) >> 16, lo = rd(nv, WPR2_LO), hi = rd(nv, WPR2_HI);
    nv_val("  FRTS error code (0 = none)", err);
    nv_val("  WPR2 start", (u64)(lo & ~15u) << 8);
    nv_val("  WPR2 end", (u64)(hi & ~15u) << 8);
    int ok = halted && !err && (hi & ~15u) && (u64)(lo & ~15u) << 8 == nv->frts;
    nv_say(ok ? "STAGE 1 PASSED: FRTS is set up where we asked" : "stage 1 failed: WPR2 not set up");
    return ok;
}

int nv_frts(NV *nv) {
    nv_val("chip (BOOT_0)", rd(nv, BOOT_0));
    u32 mask = rd(nv, GFW_PRIV_MASK);
    nv_val("GPU startup (GFW_BOOT, 0xff = done)", mask & 1 ? rd(nv, GFW_BOOT) & 0xff : 0xdead);
    u32 hi = rd(nv, WPR2_HI);
    if (hi & ~15u) {
        nv_val("WPR2 is already set up: someone ran FWSEC since the laptop started. WPR2_HI", hi);
        nv_say("tinyos reuses a GPU it started itself, but not across a restart.");
        nv_say("Turn the laptop fully off (not restart), then try again.");
        return 0;
    }

    // Where FRTS goes: 1 MB just below the display's VGA workspace, or the top of video memory
    nv->fb = (u64)rd(nv, USABLE_FB_MB) << 20;
    u32 vga = rd(nv, VGA_WORKSPACE);
    u64 top = nv->fb - 0x100000;
    nv_val("video memory (bytes)", nv->fb);
    nv_val("VGA workspace register", vga);
    if (vga & 1 << 3) {
        u64 ws = (u64)(vga & ~0xffu) << 8;
        if (ws >= nv->fb) { nv_say("VGA workspace is past the end of video memory: stopping"); return 0; }
        top = ws < top ? ws : nv->fb - 0x20000;
    }
    nv->vga = top;
    nv->frts = (top & ~0x1ffffull) - 0x100000;
    if (nv->fb < (64 << 20)) { nv_say("video memory size looks wrong: stopping"); return 0; }

    if (!nv_find_fwsec(nv)) return 0;
    if (nv->engines != 0x400) { nv_val("FWSEC isn't for the GSP (engine mask)", nv->engines); return 0; }
    if (nv->ucode_id < 1 || nv->ucode_id > 16) { nv_val("odd FWSEC ucode id", nv->ucode_id); return 0; }
    nv_report_iommu();
    u32 version = nv_fuse_version(nv, FUSE_GSP_UCODE1 + 4 * (nv->ucode_id - 1));
    nv_val("GSP fuse version", version);
    if (!nv_prepare_fwsec(nv, version)) return 0;

    return run_fwsec(nv);
}

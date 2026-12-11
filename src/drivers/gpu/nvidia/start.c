// Starting the NVIDIA GPU for a program: find it on PCI, read its VBIOS and NVIDIA's firmware
// (from /nvidia on the stick), then stages 1 to 3. Used by gpu start and gpuchat.
#include "nvidia.h"

// PCI configuration space through the old 0xcf8/0xcfc ports (every PC has them).
static u32 pci_read(int bus, int dev, int fn, int off) {
    u32 a = 0x80000000u | (u32)bus << 16 | (u32)dev << 11 | (u32)fn << 8 | (u32)(off & 0xfc);
    u32 v;
    __asm__ volatile("outl %0, %1" :: "a"(a), "Nd"((u16)0xcf8));
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"((u16)0xcfc));
    return v;
}
static void pci_write16(int bus, int dev, int fn, int off, u16 v) {
    u32 a = 0x80000000u | (u32)bus << 16 | (u32)dev << 11 | (u32)fn << 8 | (u32)(off & 0xfc);
    __asm__ volatile("outl %0, %1" :: "a"(a), "Nd"((u16)0xcf8));
    __asm__ volatile("outw %0, %1" :: "a"(v), "d"((u16)(0xcfc + (off & 2))));
}

// Finds the NVIDIA GPU, switches on its memory and DMA, and fills in nv. 1 if it's there,
// awake, Ampere, and its VBIOS can be read.
int nv_open(NV *nv) {
    memset(nv, 0, sizeof *nv);
    for (int bus = 0; bus < 256; bus++)
        for (int dev = 0; dev < 32; dev++)
            for (int fn = 0; fn < 8; fn++) {
                u32 id = pci_read(bus, dev, fn, 0);
                if ((id & 0xffff) == 0xffff) { if (fn == 0) break; continue; }
                int multi = pci_read(bus, dev, fn, 0x0c) >> 23 & 1;
                if ((id & 0xffff) == 0x10de && pci_read(bus, dev, fn, 8) >> 24 == 3) {
                    u64 bar[6] = { 0 };
                    for (int b = 0; b < 6; b++) {   // memory BARs (64-bit ones take two)
                        u32 lo = pci_read(bus, dev, fn, 0x10 + b * 4);
                        if (lo & 1) continue;
                        bar[b] = lo & ~15u;
                        if ((lo >> 1 & 3) == 2 && b < 5) { bar[b] |= (u64)pci_read(bus, dev, fn, 0x14 + b * 4) << 32; b++; }
                    }
                    if (!bar[0]) continue;
                    nv->bar0 = bar[0]; nv->bar1 = bar[1]; nv->bar3 = bar[3];
                    nv->bus = bus; nv->dev = dev; nv->fn = fn;
                    pci_write16(bus, dev, fn, 4, (u16)pci_read(bus, dev, fn, 4) | 6);   // memory and DMA on
                    goto found;
                }
                if (fn == 0 && !multi) break;
            }
    nv_say("no NVIDIA GPU on PCI (on a hybrid laptop: Discrete Graphics in the BIOS setup?)");
    return 0;
found:;
    u32 boot0 = nv_rd(nv, 0), chip = boot0 >> 20 & 0x1ff;
    if (boot0 == 0xffffffff || !boot0) { nv_say("the NVIDIA GPU doesn't answer (asleep?)"); return 0; }
    if (chip < 0x172 || chip > 0x177) { nv_val("not an Ampere GPU (RTX 30): chip", chip); return 0; }
    if ((nv_rd(nv, 0x300000) & 0xffff) != 0xaa55) { nv_say("the GPU's VBIOS can't be read"); return 0; }
    enum { ROM = 1 << 20 };
    u32 *rom = malloc(ROM);
    if (!rom) { nv_say("no memory for the VBIOS"); return 0; }
    for (u32 i = 0; i < ROM / 4; i++) rom[i] = nv_rd(nv, 0x300000 + i * 4);
    nv->rom = (u8 *)rom; nv->rom_len = ROM;
    nv->pci_id = pci_read(nv->bus, nv->dev, nv->fn, 0);
    nv->pci_sub = pci_read(nv->bus, nv->dev, nv->fn, 0x2c);
    nv->pci_rev = pci_read(nv->bus, nv->dev, nv->fn, 8) & 0xff;
    int cap = pci_read(nv->bus, nv->dev, nv->fn, 0x34) & 0xfc;   // its PCI Express capability
    for (int guard = 0; cap && guard < 48; guard++) {
        u32 c = pci_read(nv->bus, nv->dev, nv->fn, cap);
        if ((c & 0xff) == 0x10) {
            nv->link_cap = pci_read(nv->bus, nv->dev, nv->fn, cap + 0x0c);
            nv->dev_ctl2 = pci_read(nv->bus, nv->dev, nv->fn, cap + 0x28);
            break;
        }
        cap = c >> 8 & 0xfc;
    }
    nv_val("NVIDIA GPU, registers (BAR0) at", nv->bar0);
    return nv_pci_open(nv);
}

// Stages 1 to 3: 1 if the GPU is ready for work. Without the /nvidia firmware, stage 1 only.
// If an earlier program started it (and the laptop hasn't been off since), it's reused.
int nv_start(NV *nv, MSGQ *q) {
    int again = nv_resume(nv);                  // started by an earlier program?
    if (again) return again > 0;
    UINTN elf_len = 0, boot_len = 0;
    nv_say("reading NVIDIA's firmware from /nvidia (84 MB)");
    u8 *elf = (u8 *)read_file("/nvidia/gsp_ga10x.bin", &elf_len);
    u8 *boot = (u8 *)read_file("/nvidia/boot-ga10x.bin", &boot_len);
    if (!elf || !boot) nv_say("no /nvidia/gsp_ga10x.bin or /nvidia/boot-ga10x.bin: only stage 1 this time");
    nv_say("-- stage 1: FWSEC-FRTS");
    if (!nv_frts(nv) || !elf || !boot) return 0;
    int ok = nv_boot_gsp(nv, q, elf, elf_len, boot, boot_len) && nv_channel(nv, q);
    free(elf); free(boot);                      // copied for the GPU: not needed any more
    return ok;
}

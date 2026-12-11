// gpu: what graphics hardware this computer has, and whether its NVIDIA GPU (if any) looks
// ready for running the AI on it (see TODO.md: the llm.asm route, for Ampere GPUs).
// It reads PCI configuration (which devices, where their registers are, power state)
// and three of the GPU's registers (its chip ID, memory size, and the start of its VBIOS).
// If the NVIDIA GPU's memory access is off, it turns it on for the reads and back off after.
// Save what it says for later with: gpu > gpu.txt
// gpu start: the first stage of starting the NVIDIA GPU (src/drivers/gpu/nvidia), with a log
// in /home/gpu-log.txt. gpu check FILE: the same VBIOS reading on a saved VBIOS, no GPU needed.
#include "../../lib.h"
#include "../../drivers/gpu/nvidia/nvidia.h"

ABOUT("[rom | start | check FILE]", "show the graphics hardware, and whether the NVIDIA GPU could run the AI (rom: save its VBIOS)")

// What the NVIDIA driver says: on the screen, and (for gpu start) in /home/gpu-log.txt, saved
// after every line, so if the computer freezes the log still shows how far it got.
static char logbuf[32768];
static UINTN loglen;
static int logging;
static void log_text(const char *s) {
    print("%s", s);
    while (*s && loglen < sizeof logbuf - 1) logbuf[loglen++] = *s++;
}
void nv_say(const char *text) {
    print("  ");
    log_text(text);
    log_text("\n");
    if (logging) write_file("/home/gpu-log.txt", logbuf, loglen);
}
void nv_val(const char *label, u64 v) {
    char line[200], *p = line;
    while (*label && p < line + 170) *p++ = *label++;
    *p++ = ':'; *p++ = ' '; *p++ = '0'; *p++ = 'x';
    int n = 60;
    while (n && !(v >> n & 15)) n -= 4;
    for (; n >= 0; n -= 4) *p++ = "0123456789abcdef"[v >> n & 15];
    *p = 0;
    nv_say(line);
}

// gpu check FILE: find FWSEC in a saved VBIOS and get it ready, as gpu start would
static int check(const char *file) {
    UINTN len;
    u8 *rom = (u8 *)read_file(file, &len);
    if (!rom) { print("can't read %s\n", file); return 1; }
    NV nv = { 0 };
    nv.rom = rom; nv.rom_len = (u32)len;
    nv.frts = 0xffe00000;                       // where it goes on a 4 GB GPU
    if (!nv_find_fwsec(&nv)) return 1;
    u32 version = 15;                           // the newest signature it has
    while (version && !(nv.sig_versions >> version & 1)) version--;
    if (!nv_prepare_fwsec(&nv, version)) return 1;
    print("FWSEC in %s looks right: gpu start could run it.\n", file);
    UINTN elf_len, boot_len;                    // and stage 2, if the firmware is on the stick
    u8 *elf = (u8 *)read_file("/nvidia/gsp_ga10x.bin", &elf_len);
    u8 *boot = (u8 *)read_file("/nvidia/boot-ga10x.bin", &boot_len);
    if (!elf || !boot) { print("(no /nvidia firmware files: stage 2 not checked)\n"); return 0; }
    nv.fb = 1ull << 32; nv.vga = nv.fb - 0x100000;
    static MSGQ q;
    return !nv_boot_gsp(&nv, &q, elf, elf_len, boot, boot_len);
}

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
static u32 mmio(u64 addr) { return *(volatile u32 *)addr; }

static void label(const char *s) { con_attr(0x0b); print("  %-14s", s); con_attr(0x07); }
static void hex(u64 v) {
    char b[17]; int n = 0;
    do { b[n++] = "0123456789abcdef"[v & 15]; v >>= 4; } while (v);
    print("0x");
    while (n) putch(b[--n]);
}

static const char *chip_name(u32 chip) {
    switch (chip) {
    case 0x172: return "GA102 (Ampere, SM86)";
    case 0x173: return "GA103 (Ampere, SM86)";
    case 0x174: return "GA104 (Ampere, SM86)";
    case 0x176: return "GA106 (Ampere, SM86)";
    case 0x177: return "GA107 (Ampere, SM86)";
    }
    if (chip >= 0x190 && chip < 0x1a0) return "Ada Lovelace (RTX 40)";
    if (chip >= 0x160 && chip < 0x170) return "Turing (RTX 20 / GTX 16)";
    return "not Ampere";
}

static EFI_GUID GOP_ID = { 0x9042a9de, 0x23dc, 0x4a38, { 0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a } };

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char a[400], *w[3];
    scpy(a, args);
    int nw = split(a, w, 3);
    if (nw == 2 && seq(w[0], "check")) return check(w[1]);
#ifdef GPU_TEST_IOMMU
    nv_report_iommu();                          // make -B build/bin/gpu.efi TEST=-DGPU_TEST_IOMMU
    { NV t = { 0 }; u64 d; u8 *b;               // PCI I/O and a DMA buffer, on QEMU's display device
      t.dev = 2; if (!nv_pci_open(&t)) t.dev = 1;
      if (t.pci || nv_pci_open(&t)) { b = nv_dma_alloc(&t, 70000, &d); if (b) { b[0] = 1; nv_say("buffer ok"); } } }
    return 0;
#endif
    int start = nw == 1 && seq(w[0], "start");
    u64 nv_bar0 = 0;
    u64 fb = 0;
    GOP *gop;
    if (!ERR(BS->LocateProtocol(&GOP_ID, 0, (void **)&gop))) fb = gop->Mode->FrameBufferBase;

    int found = 0, nvidia = 0, ampere = 0, nv_on = 0, nv_vga = 0, nv_rom = 0, nv_screen = 0, nv_at = -1;
    u64 best_bar = 0;                           // the display device whose memory holds the screen
    int best = -1;
    for (int bus = 0; bus < 256; bus++)
        for (int dev = 0; dev < 32; dev++)
            for (int fn = 0; fn < 8; fn++) {
                u32 id = pci_read(bus, dev, fn, 0);
                if ((id & 0xffff) == 0xffff) { if (fn == 0) break; continue; }
                u32 cls = pci_read(bus, dev, fn, 8);
                int multi = pci_read(bus, dev, fn, 0x0c) >> 23 & 1;
                if (cls >> 24 == 3) {           // a display device
                    found++;
                    u32 vendor = id & 0xffff, device = id >> 16, sub = cls >> 16 & 0xff;
                    print("\n");
                    con_attr(0x0e);
                    print("%s %s  (PCI %d:%d.%d)\n", vendor == 0x10de ? "NVIDIA" : vendor == 0x8086 ? "Intel" : vendor == 0x1002 ? "AMD" : "other",
                          sub == 0 ? "VGA (can drive the screen)" : sub == 2 ? "3D controller (no screen of its own: hybrid graphics)" : "display device",
                          bus, dev, fn);
                    con_attr(0x07);
                    label("vendor:device"); hex(vendor); print(":"); hex(device); print("\n");
                    u64 bar[6] = { 0 };
                    for (int b = 0; b < 6; b++) {   // memory BARs (64-bit ones take two)
                        u32 lo = pci_read(bus, dev, fn, 0x10 + b * 4);
                        if (lo & 1) continue;
                        u64 a = lo & ~15u;
                        if ((lo >> 1 & 3) == 2 && b < 5) { a |= (u64)pci_read(bus, dev, fn, 0x14 + b * 4) << 32; bar[b] = a; b++; }
                        else bar[b] = a;
                    }
                    label("registers"); hex(bar[0]); print("  (BAR0)\n");
                    for (int b = 1; b < 6; b++) if (bar[b]) { label(b == 1 ? "memory window" : "other"); hex(bar[b]); print("  (BAR%d)\n", b); }
                    for (int b = 0; b < 6; b++) if (bar[b] && bar[b] <= fb && bar[b] > best_bar) { best_bar = bar[b]; best = bus << 16 | dev << 8 | fn; }
                    int dstate = -1;            // power state, from the power management capability
                    if (pci_read(bus, dev, fn, 4) >> 20 & 1) {
                        int cap = pci_read(bus, dev, fn, 0x34) & 0xfc;
                        for (int guard = 0; cap && guard < 48; guard++) {
                            u32 c = pci_read(bus, dev, fn, cap);
                            if ((c & 0xff) == 1) { dstate = pci_read(bus, dev, fn, cap + 4) & 3; break; }
                            cap = c >> 8 & 0xfc;
                        }
                    }
                    if (dstate >= 0) { label("power"); print("D%d%s\n", dstate, dstate == 0 ? " (on)" : " (asleep: its registers can't be read)"); }
                    if (vendor == 0x10de) {
                        nvidia = 1;
                        nv_vga = sub == 0;
                        nv_at = bus << 16 | dev << 8 | fn;
                        // Its registers only answer when "memory space" is on in its PCI command
                        // register. A driver turns it on; with the Intel GPU driving the screen,
                        // nothing has. We turn it on just to read, then put it back as it was.
                        u16 command = (u16)pci_read(bus, dev, fn, 4);
                        if (dstate <= 0 && bar[0] && !(command & 2)) {
                            label("memory access"); print("was off (no driver has set it up): on for a moment to read\n");
                            pci_write16(bus, dev, fn, 4, command | 2);
                        }
                        if (dstate <= 0 && bar[0]) {
                            u32 boot0 = mmio(bar[0]);
                            if (boot0 == 0xffffffff || boot0 == 0) { label("chip"); print("can't read it (off?)\n"); }
                            else {
                                nv_on = 1;
                                nv_bar0 = bar[0];
                                u32 chip = boot0 >> 20 & 0x1ff;
                                label("chip"); print("%s  (BOOT_0 ", chip_name(chip)); hex(boot0); print(")\n");
                                if (chip >= 0x172 && chip <= 0x177) {
                                    ampere = 1;
                                    u32 mb = mmio(bar[0] + 0x1183a4);
                                    if (mb && mb < 1 << 20) { label("video memory"); print("%d MB\n", mb); }
                                }
                                u32 rom = mmio(bar[0] + 0x300000);
                                nv_rom = (rom & 0xffff) == 0xaa55;
                                label("VBIOS"); print(nv_rom ? "readable from the GPU\n" : "not readable directly (the laptop's firmware may hold it)\n");
                                if (nv_rom && seq(args, "rom")) {      // gpu rom: save it (1 MB, 4 bytes at a time)
                                    enum { ROM = 1 << 20 };
                                    u32 *copy = malloc(ROM);
                                    if (copy) {
                                        for (u32 i = 0; i < ROM / 4; i++) copy[i] = mmio(bar[0] + 0x300000 + i * 4);
                                        label("saved");
                                        print(write_file("gpu-vbios.rom", copy, ROM) ? "gpu-vbios.rom (1 MB)\n" : "couldn't save gpu-vbios.rom\n");
                                        free(copy);
                                    }
                                }
                            }
                        }
                        if (start && nv_bar0) pci_write16(bus, dev, fn, 4, command | 6);   // memory and DMA on
                        else if (!(command & 2)) pci_write16(bus, dev, fn, 4, command);   // as it was
                    }
                }
                if (fn == 0 && !multi) break;
            }
    if (!found) print("No display devices found on the PCI bus.\n");
    if (fb) {
        print("\n");
        label("screen at"); hex(fb);
        if (best >= 0) print("  (in the memory of PCI %d:%d.%d)", best >> 16, best >> 8 & 0xff, best & 0xff);
        print("\n");
        nv_screen = nv_vga && best >= 0 && best == nv_at;
    }

    print("\n");
    con_attr(0x0f); print("For running the AI on the GPU (llm.asm's way):\n"); con_attr(0x07);
    if (!nvidia) print("  No NVIDIA GPU visible. On a hybrid-graphics laptop it may be switched off:\n"
                       "  in the BIOS setup (F1 at start), Config > Display > Graphics Device:\n"
                       "  Discrete Graphics. Then run gpu again.\n");
    else if (!nv_on) print("  The NVIDIA GPU is there but asleep. Try Discrete Graphics in the BIOS setup.\n");
    else if (!ampere) print("  This NVIDIA GPU isn't Ampere (RTX 30): llm.asm's GPU code is for Ampere only.\n");
    else {
        print("  Ampere: the same kind of GPU code (SM86) as llm.asm's RTX 3090.\n");
        print(nv_rom ? "  Its VBIOS can be read: needed to start NVIDIA's firmware on it.\n"
                     : "  Its VBIOS isn't readable directly: another way to get it is needed.\n");
        print(nv_screen ? "  It drives the screen now (Discrete Graphics mode).\n"
                        : "  The Intel GPU drives the screen (hybrid mode): the NVIDIA one is free for work.\n");
    }
    if (!start) { print("\n(Save this with: gpu > gpu.txt)\n"); return 0; }

    // gpu start: stage 1
    print("\n");
    con_attr(0x0f); print("Starting the NVIDIA GPU (stages 1 to 4). Log: /home/gpu-log.txt\n"); con_attr(0x07);
    if (!ampere || !nv_rom) { print("  Needs an awake Ampere GPU with a readable VBIOS (see above).\n"); return 1; }
    logging = 1;
    nv_say("TryonOS gpu start");

    NV nv;
    static MSGQ q;
    int ok = nv_open(&nv) && nv_start(&nv, &q) && nv_smoke();
    nv_say(ok ? "done" : "stopped");
    print("\nPlug the stick into the Mac: the log is /home/gpu-log.txt.\n");
    return !ok;
}

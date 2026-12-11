// probe: a report of all the hardware in this computer, saved to /home/probe.txt to bring back
// to the Mac. It's for writing drivers: what's there, who made it, and how it's wired up.
//   system     SMBIOS: maker, model, BIOS version, memory sticks, battery, built-in devices
//   cpu        CPUID: name, family/model, features
//   firmware   UEFI's devices: screen modes and the panel's EDID, disks, touchpad, network, TPM
//   acpi       every ACPI table; the devices the tables describe (their _HID names); NHLT, the
//              table that says how the microphones are wired (to the codec, or digital mics
//              on Intel's audio DSP)
//   pci        every PCI device: IDs, class, power state, PCIe link
//   usb        every USB device the firmware found (camera, fingerprint reader, Bluetooth ...)
//   ec         Lenovo only: the embedded controller's 256 bytes (battery, fans, lid ...)
//   audio      each HD Audio controller and a full dump of each codec on it (every widget, pin,
//              amplifier and connection), like Linux's /proc/asound/card0/codec#0
// Reads only, except: audio takes the HD Audio controller out of reset if the firmware left it
// there and sends the codecs "get" commands; ec sends the EC read commands. Leave either out
// with -noaudio or -noec. Serial numbers and UUIDs are left out, so the report can be shared.
// The file is saved after every part, so if the computer freezes it still shows how far it got.
#include "../../lib.h"

ABOUT("[-noaudio] [-noec]", "report all the hardware (PCI, USB, ACPI, sound codecs ...) to /home/probe.txt")

#define REPORT "/home/probe.txt"

// ---------------------------------------------------------------- the report
static char *ob;
static UINTN on, omax;
static void oc(char c) { if (on < omax - 1) ob[on++] = c; }
static void onum(u64 v, int base, int w, int zero, int left, int neg) {
    char b[24]; int n = 0;
    do { b[n++] = "0123456789abcdef"[v % base]; v /= base; } while (v);
    if (neg) b[n++] = '-';
    if (!left) while (w-- > n) oc(zero ? '0' : ' ');
    for (int i = n; i--; ) oc(b[i]);
    if (left) while (w-- > n) oc(' ');
}
// %s %S %c %d, %u %x (u32), %lu %lx (u64); width, 0 and - as usual
static void out(const char *f, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, f);
    for (; *f; f++) {
        if (*f != '%') { oc(*f); continue; }
        f++;
        int left = 0, zero = 0, w = 0, lng = 0;
        if (*f == '-') { left = 1; f++; }
        if (*f == '0') { zero = 1; f++; }
        while (*f >= '0' && *f <= '9') w = w * 10 + (*f++ - '0');
        if (*f == 'l') { lng = 1; f++; }
        if (*f == 'd') { int v = __builtin_va_arg(ap, int); onum(v < 0 ? -(i64)v : v, 10, w, zero, left, v < 0); }
        else if (*f == 'u' || *f == 'x') {
            u64 v = lng ? __builtin_va_arg(ap, u64) : __builtin_va_arg(ap, u32);
            onum(v, *f == 'x' ? 16 : 10, w, zero, left, 0);
        } else if (*f == 'c') oc((char)__builtin_va_arg(ap, int));
        else if (*f == 's' || *f == 'S') {
            const char *s = 0; const CHAR16 *ws = 0; int n = 0;
            if (*f == 's') { s = __builtin_va_arg(ap, const char *); if (!s) s = "(none)"; n = slen(s); }
            else { ws = __builtin_va_arg(ap, const CHAR16 *); if (!ws) ws = u"(none)"; while (ws[n]) n++; }
            if (!left) for (int i = n; i < w; i++) oc(' ');
            for (int i = 0; i < n; i++) { int c = s ? (u8)s[i] : ws[i]; oc(c >= 32 && c < 127 ? (char)c : '?'); }
            if (left) for (int i = n; i < w; i++) oc(' ');
        } else oc(*f);
    }
    __builtin_va_end(ap);
}
static void heading(const char *s) { out("\n==================== %s\n", s); }
static void save(void) { write_file(REPORT, ob, on); }
static void hexbytes(const u8 *p, int n) { for (int i = 0; i < n; i++) out("%02x ", p[i]); }

// ---------------------------------------------------------------- ports, PCI, memory
static u8 inb(u16 port) { u8 v; __asm__ volatile("inb %1, %0" : "=a"(v) : "Nd"(port)); return v; }
static void outb(u16 port, u8 v) { __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(port)); }
static u32 pci_addr(int bus, int dev, int fn, int off) {
    return 0x80000000u | (u32)bus << 16 | (u32)dev << 11 | (u32)fn << 8 | (u32)(off & 0xfc);
}
static u32 pci32(int bus, int dev, int fn, int off) {
    u32 v;
    __asm__ volatile("outl %0, %1" :: "a"(pci_addr(bus, dev, fn, off)), "Nd"((u16)0xcf8));
    __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"((u16)0xcfc));
    return v;
}
static u16 pci16(int b, int d, int f, int off) { return (u16)(pci32(b, d, f, off) >> (off & 2) * 8); }
static u8 pci8(int b, int d, int f, int off) { return (u8)(pci32(b, d, f, off) >> (off & 3) * 8); }
static void pci_write16(int bus, int dev, int fn, int off, u16 v) {
    __asm__ volatile("outl %0, %1" :: "a"(pci_addr(bus, dev, fn, off)), "Nd"((u16)0xcf8));
    __asm__ volatile("outw %0, %1" :: "a"(v), "d"((u16)(0xcfc + (off & 2))));
}
#define R8(a)  (*(volatile u8 *)(a))
#define R16(a) (*(volatile u16 *)(a))
#define R32(a) (*(volatile u32 *)(a))

static int same(const void *a, const char *b, int n) { const u8 *p = a; while (n--) if (*p++ != (u8)*b++) return 0; return 1; }
#define cfg_table config_table                  // UEFI's configuration tables (SMBIOS, ACPI): lib.c

static EFI_GUID SMBIOS_ID  = { 0xeb9d2d31, 0x2d88, 0x11d3, { 0x9a, 0x16, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d } };
static EFI_GUID SMBIOS3_ID = { 0xf2fd1544, 0x9794, 0x4a2c, { 0x99, 0x2e, 0xe5, 0xbb, 0xcf, 0x20, 0xe3, 0x94 } };
static EFI_GUID ACPI_ID    = { 0x8868e871, 0xe4f1, 0x11d3, { 0xbc, 0x22, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81 } };
static EFI_GUID BLOCK_ID   = { 0x964e5b21, 0x6459, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };
static EFI_GUID POINTER_ID = { 0x31878c87, 0x0b75, 0x11d5, { 0x9a, 0x4f, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d } };
static EFI_GUID ABSPTR_ID  = { 0x8d59d32b, 0xc655, 0x4ae9, { 0x9b, 0x15, 0xf2, 0x59, 0x04, 0x99, 0x2a, 0x43 } };
static EFI_GUID SNP_ID     = { 0xa19832b9, 0xac25, 0x11d3, { 0x9a, 0x2d, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d } };
static EFI_GUID USBIO_ID   = { 0x2b2f68d6, 0x0cd2, 0x44cf, { 0x8e, 0x8b, 0xbb, 0xa2, 0x0b, 0x1b, 0x5b, 0x75 } };
static EFI_GUID TCG2_ID    = { 0x607f766c, 0x7455, 0x42be, { 0x93, 0x0b, 0xe4, 0xd7, 0x6d, 0xb2, 0x72, 0x0f } };
static EFI_GUID RNG_ID     = { 0x3152bca5, 0xeade, 0x433d, { 0x86, 0x2e, 0xc0, 0x1c, 0xdc, 0x29, 0x1f, 0x44 } };
static EFI_GUID SERIAL_ID  = { 0xbb25cf6f, 0xf1d4, 0x11d2, { 0x9a, 0x0c, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x81 } };
static EFI_GUID NVME_ID    = { 0x52c78312, 0x8edc, 0x4233, { 0x98, 0xf2, 0x1a, 0x1a, 0xa5, 0xe3, 0x88, 0xa5 } };
static EFI_GUID KEYEX_ID   = { 0xdd9e7534, 0x7762, 0x4698, { 0x8c, 0x14, 0xf5, 0x85, 0x17, 0xa6, 0x25, 0xaa } };
static EFI_GUID GOP_ID     = { 0x9042a9de, 0x23dc, 0x4a38, { 0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a } };
static EFI_GUID EDID_ACTIVE_ID = { 0xbd8c1056, 0x9f36, 0x44ec, { 0x92, 0xa8, 0xa6, 0x33, 0x7f, 0x81, 0x79, 0x86 } };
static EFI_GUID EDID_FOUND_ID  = { 0x1c0c34f6, 0xd380, 0x41fa, { 0xa0, 0x49, 0x8a, 0xd0, 0x6c, 0x1a, 0x66, 0xaa } };
static EFI_GUID DEVPATH_ID = { 0x09576e91, 0x6d3f, 0x11d2, { 0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b } };
static EFI_GUID TOTEXT_ID  = { 0x8b843e20, 0x8132, 0x4852, { 0x90, 0xcc, 0x55, 0x1a, 0x4e, 0x4a, 0x7f, 0x1c } };
static EFI_GUID PCIIO_ID   = { 0x4cf5b200, 0x68b8, 0x4ca5, { 0x9e, 0xec, 0xb2, 0x3e, 0x3f, 0x50, 0x02, 0x9a } };

static UINTN handles(EFI_GUID *g, EFI_HANDLE **h) {
    UINTN n = 0;
    *h = 0;
    if (ERR(BS->LocateHandleBuffer(2, g, 0, &n, h))) return 0;
    return n;
}
// "PciRoot(0x0)/Pci(0x14,0x0)/USB(0x3,0x0)": where a device is
static void device_path(EFI_HANDLE h) {
    struct { void *node; CHAR16 *(*path)(void *, u8, u8); } *t;
    void *dp;
    if (ERR(BS->LocateProtocol(&TOTEXT_ID, 0, (void **)&t)) || ERR(BS->HandleProtocol(h, &DEVPATH_ID, &dp))) return;
    CHAR16 *s = t->path(dp, 0, 0);
    if (s) { out("    at %S\n", s); BS->FreePool(s); }
}

static const char *smb_str(u8 *s, int index) {
    if (!index) return "";
    char *p = (char *)s + s[1];
    while (--index && *p) p += slen(p) + 1;
    return *p ? p : "";
}
// ---------------------------------------------------------------- system (SMBIOS)
// The SMBIOS structures (3.0 entry point, else 2.x), and where they end
static u8 *smbios(u8 **end, int say) {
    u8 *e = cfg_table(&SMBIOS3_ID), *t;
    if (e && same(e, "_SM3_", 5)) {
        t = (u8 *)*(u64 *)(e + 0x10); *end = t + *(u32 *)(e + 0x0c);
        if (say) out("SMBIOS %d.%d\n", e[7], e[8]);
        return t;
    }
    if ((e = cfg_table(&SMBIOS_ID)) && same(e, "_SM_", 4)) {
        t = (u8 *)(UINTN)*(u32 *)(e + 0x18); *end = t + *(u16 *)(e + 0x16);
        if (say) out("SMBIOS %d.%d\n", e[6], e[7]);
        return t;
    }
    return 0;
}
// Is this a Lenovo? (SMBIOS type 1's maker)
static int is_lenovo(void) {
    u8 *end, *t = smbios(&end, 0);
    while (t && t + 4 <= end && t[0] != 127 && t[1] >= 4) {
        if (t[0] == 1) return seq(smb_str(t, t[4]), "LENOVO");
        u8 *p = t + t[1];
        while (p + 1 < end && (p[0] || p[1])) p++;
        t = p + 2;
    }
    return 0;
}
static void system_info(void) {
    heading("system (SMBIOS)");
    u8 *end, *t = smbios(&end, 1);
    if (!t) { out("no SMBIOS tables\n"); return; }
    int count[256] = { 0 };
    while (t + 4 <= end && t[0] != 127) {
        u8 type = t[0], len = t[1];
        if (len < 4) break;
        count[type]++;
        if (type == 0)
            out("BIOS:     %s, version %s, %s\n", smb_str(t, t[4]), smb_str(t, t[5]), smb_str(t, t[8]));
        else if (type == 1) {
            out("computer: %s %s, version %s\n", smb_str(t, t[4]), smb_str(t, t[5]), smb_str(t, t[6]));
            if (len > 0x1a) out("          SKU %s, family %s\n", smb_str(t, t[0x19]), smb_str(t, t[0x1a]));
        } else if (type == 2)
            out("board:    %s %s, version %s\n", smb_str(t, t[4]), smb_str(t, t[5]), smb_str(t, t[6]));
        else if (type == 4 && len > 0x17) {
            out("CPU:      %s (%s), %u MHz max, %u MHz now", smb_str(t, t[0x10]), smb_str(t, t[4]),
                (u32)*(u16 *)(t + 0x14), (u32)*(u16 *)(t + 0x16));
            if (len > 0x25) out(", %d cores, %d threads", t[0x23], t[0x25]);
            out("\n");
        } else if (type == 17 && len > 0x1a) {
            u32 mb = *(u16 *)(t + 0x0c);
            if (mb == 0x7fff && len > 0x1f) mb = *(u32 *)(t + 0x1c);
            else if (mb & 0x8000) mb = (mb & 0x7fff) / 1024;
            const char *kind = "";
            switch (t[0x12]) {
            case 0x1a: kind = "DDR4"; break; case 0x1e: kind = "LPDDR4"; break;
            case 0x22: kind = "DDR5"; break; case 0x23: kind = "LPDDR5"; break; case 0x18: kind = "DDR3"; break;
            }
            if (mb) out("memory:   %s: %u MB %s %u MT/s, %s %s\n", smb_str(t, t[0x10]), mb, kind,
                        (u32)*(u16 *)(t + 0x15), smb_str(t, t[0x17]), smb_str(t, t[0x1a]));
            else out("memory:   %s: empty\n", smb_str(t, t[0x10]));
        } else if (type == 22 && len > 0x0e)
            out("battery:  %s %s (%s), chemistry %s, design %u x%u mWh, %u mV\n", smb_str(t, t[5]), smb_str(t, t[8]),
                smb_str(t, t[4]), smb_str(t, t[9]), (u32)*(u16 *)(t + 0x0a), len > 0x15 ? t[0x15] : 1,
                (u32)*(u16 *)(t + 0x0c));
        else if (type == 41 && len > 0x0a) {
            static const char *kinds[] = { "?", "other", "unknown", "video", "SCSI", "Ethernet", "Token Ring",
                                           "sound", "PATA", "SATA", "SAS", "Wi-Fi", "Bluetooth", "WWAN", "eMMC", "NVMe", "UFS" };
            u8 k = t[5] & 0x7f;
            out("on board: %s: %s%s, PCI %x:%x.%x\n", smb_str(t, t[4]), k < 17 ? kinds[k] : "?",
                t[5] & 0x80 ? "" : " (disabled)", t[8], t[9] >> 3, t[9] & 7);
        }
        u8 *p = t + len;                                        // skip the strings
        while (p + 1 < end && (p[0] || p[1])) p++;
        t = p + 2;
    }
    out("structure types (type x count):");
    for (int i = 0; i < 256; i++) if (count[i]) out(" %d x%d", i, count[i]);
    out("\n");
}

// ---------------------------------------------------------------- CPU
static void cpu_info(void) {
    heading("cpu");
    u32 r[4];
    char vendor[13], name[49] = "";
    cpuid(0, r);
    u32 max = r[0];
    memcpy(vendor, &r[1], 4); memcpy(vendor + 4, &r[3], 4); memcpy(vendor + 8, &r[2], 4); vendor[12] = 0;
    cpuid(0x80000000, r);
    if (r[0] >= 0x80000004) { for (u32 i = 0; i < 3; i++) { cpuid(0x80000002 + i, r); memcpy(name + i * 16, r, 16); } name[48] = 0; }
    char *n = name;
    while (*n == ' ') n++;
    cpuid(1, r);
    u32 fam = r[0] >> 8 & 15, model = r[0] >> 4 & 15, step = r[0] & 15;
    if (fam == 15) fam += r[0] >> 20 & 255;
    if (fam == 6 || fam >= 15) model |= (r[0] >> 16 & 15) << 4;
    out("%s, %s\nfamily 0x%x model 0x%x stepping %u, %d logical processors in use\n", n, vendor, fam, model, step, cpu_count());
    u32 c1 = r[2], d1 = r[3], b7 = 0, c7 = 0, d7 = 0;
    if (max >= 7) { cpuid(7, r); b7 = r[1]; c7 = r[2]; d7 = r[3]; }
    out("features:");
    struct { u32 *reg; int bit; const char *name; } f[] = {
        { &d1, 26, "SSE2" }, { &c1, 0, "SSE3" }, { &c1, 9, "SSSE3" }, { &c1, 19, "SSE4.1" }, { &c1, 20, "SSE4.2" },
        { &c1, 25, "AES-NI" }, { &c1, 28, "AVX" }, { &c1, 12, "FMA" }, { &c1, 30, "RDRAND" }, { &c1, 5, "VT-x" },
        { &b7, 5, "AVX2" }, { &b7, 16, "AVX-512" }, { &b7, 18, "RDSEED" }, { &b7, 29, "SHA" }, { &c7, 11, "AVX-VNNI?" },
        { &d7, 15, "hybrid (P and E cores)" },
    };
    for (unsigned i = 0; i < sizeof f / sizeof f[0]; i++) if (*f[i].reg >> f[i].bit & 1) out(" %s", f[i].name);
    out("\n");
    if (max >= 6) { cpuid(6, r); out("power: HWP %s, turbo %s\n", r[0] >> 7 & 1 ? "yes" : "no", r[0] >> 1 & 1 ? "yes" : "no"); }
    u64 total, avail, largest;
    memory_info(&total, &avail, &largest);
    out("memory: %lu MB usable, %lu MB free\n", total >> 20, avail >> 20);
}

// ---------------------------------------------------------------- UEFI's devices
static void edid(u8 *e, u32 size) {
    if (size < 128 || !same(e, "\0\xff\xff\xff\xff\xff\xff\0", 8)) { out("  EDID: %u bytes, not recognised\n", size); return; }
    u16 m = (u16)(e[8] << 8 | e[9]);
    out("  EDID: maker %c%c%c, product 0x%04x, %u x %u cm, EDID %d.%d",
        '@' + (m >> 10 & 31), '@' + (m >> 5 & 31), '@' + (m & 31), (u32)(e[10] | e[11] << 8), e[21], e[22], e[18], e[19]);
    u8 *d = e + 54;
    if (d[0] | d[1]) out(", native %u x %u", (u32)(d[2] | (d[4] >> 4) << 8), (u32)(d[5] | (d[7] >> 4) << 8));
    for (int i = 0; i < 4; i++) {
        u8 *x = e + 54 + i * 18;
        if (x[0] || x[1] || (x[3] != 0xfc && x[3] != 0xfe)) continue;
        char s[14]; int k = 0;
        for (; k < 13 && x[5 + k] != '\n'; k++) s[k] = (char)x[5 + k];
        s[k] = 0;
        out(", \"%s\"", s);
    }
    out("\n");
}
static void firmware_info(void) {
    heading("firmware devices (UEFI)");
    u32 rev = ST->Hdr.Revision;
    out("firmware: %S, revision 0x%x, UEFI %d.%d\n", ST->FirmwareVendor, ST->FirmwareRevision, rev >> 16, (rev & 0xffff) / 10);
    EFI_HANDLE *h;
    UINTN n = handles(&GOP_ID, &h);
    for (UINTN i = 0; i < n; i++) {
        GOP *g;
        if (ERR(BS->HandleProtocol(h[i], &GOP_ID, (void **)&g))) continue;
        out("screen %d: mode %u of %u, %u x %u, framebuffer at 0x%lx (%lu KB)\n", (int)i, g->Mode->Mode, g->Mode->MaxMode,
            g->Mode->Info->Width, g->Mode->Info->Height, g->Mode->FrameBufferBase, (u64)g->Mode->FrameBufferSize >> 10);
        out("  modes:");
        for (u32 m = 0; m < g->Mode->MaxMode; m++) {
            GOP_MODE_INFO *info; UINTN sz;
            EFI_STATUS (*query)(GOP *, u32, UINTN *, GOP_MODE_INFO **) = (void *)g->QueryMode;
            if (!ERR(query(g, m, &sz, &info))) { out(" %ux%u", info->Width, info->Height); BS->FreePool(info); }
        }
        out("\n");
        struct { u32 size; u8 *edid; } *ed;
        if (!ERR(BS->HandleProtocol(h[i], &EDID_ACTIVE_ID, (void **)&ed)) || !ERR(BS->HandleProtocol(h[i], &EDID_FOUND_ID, (void **)&ed))) {
            if (ed->size && ed->edid) edid(ed->edid, ed->size);
        }
        device_path(h[i]);
    }
    if (h) BS->FreePool(h);

    n = handles(&BLOCK_ID, &h);
    int disks = 0;
    for (UINTN i = 0; i < n; i++) {
        struct { u64 rev; u8 *media; } *b;
        if (ERR(BS->HandleProtocol(h[i], &BLOCK_ID, (void **)&b))) continue;
        u8 *m = b->media;
        if (m[6]) continue;                                     // a partition, not a whole disk
        disks++;
        out("disk: %lu MB, %u-byte blocks%s%s%s\n", ((*(u64 *)(m + 24) + 1) * *(u32 *)(m + 12)) >> 20, *(u32 *)(m + 12),
            m[4] ? ", removable" : "", m[5] ? "" : ", no media", m[7] ? ", read-only" : "");
        device_path(h[i]);
    }
    if (h) BS->FreePool(h);
    if (!disks) out("disk: none\n");

    struct { const char *name; EFI_GUID *id; } list[] = {
        { "keyboard (text input ex)", &KEYEX_ID }, { "pointer (mouse, touchpad, TrackPoint)", &POINTER_ID },
        { "absolute pointer (touchscreen, pen)", &ABSPTR_ID }, { "network card (simple network)", &SNP_ID },
        { "NVMe", &NVME_ID }, { "serial port", &SERIAL_ID }, { "TPM 2.0 (TCG2)", &TCG2_ID }, { "random numbers (RNG)", &RNG_ID },
        { "PCI device (PCI I/O)", &PCIIO_ID },
    };
    for (unsigned k = 0; k < sizeof list / sizeof list[0]; k++) {
        n = handles(list[k].id, &h);
        out("%s: %d\n", list[k].name, (int)n);
        if (list[k].id != &PCIIO_ID && list[k].id != &NVME_ID)
            for (UINTN i = 0; i < n; i++) device_path(h[i]);
        if (h) BS->FreePool(h);
    }
}

// ---------------------------------------------------------------- ACPI
static u8 *acpi_tables[128];
static int acpi_count;
static u8 *find_table(const char *sig) {
    for (int i = 0; i < acpi_count; i++) if (same(acpi_tables[i], sig, 4)) return acpi_tables[i];
    return 0;
}

// Devices named in AML: Device (NAME) { Name (_HID, "XXXX0000") ... }, or an EISA ID number
static struct { char dev[5], hid[16]; int count; } found[600];
static int nfound;
static void add_hid(const char *dev, const char *hid) {
    for (int i = 0; i < nfound; i++) if (seq(found[i].dev, dev) && seq(found[i].hid, hid)) { found[i].count++; return; }
    if (nfound == 600) return;
    scpy(found[nfound].dev, dev);
    int k = 0;
    for (; k < 15 && hid[k]; k++) found[nfound].hid[k] = hid[k];
    found[nfound].hid[k] = 0;
    found[nfound++].count = 1;
}
static void scan_aml(u8 *t) {
    u32 len = *(u32 *)(t + 4);
    char dev[5] = "????";
    for (u32 i = 36; i + 12 < len; i++) {
        if (t[i] == 0x5b && t[i + 1] == 0x82) {                 // DeviceOp PkgLength NameString
            u32 j = i + 2;
            j += 1 + (t[j] >> 6);
            while (j < len && (t[j] == '\\' || t[j] == '^')) j++;
            if (t[j] == 0x2e) j += 1 + 4;                       // DualNamePrefix: the second name
            else if (t[j] == 0x2f) { j += 2 + 4 * (t[j + 1] - 1); }
            if (j + 4 < len) { memcpy(dev, t + j, 4); dev[4] = 0; }
            for (int k = 0; k < 4; k++) if (dev[k] < '0' || dev[k] > 'Z') { scpy(dev, "????"); break; }
            continue;
        }
        if (t[i] != 0x08 || !(same(t + i + 1, "_HID", 4) || same(t + i + 1, "_CID", 4))) continue;
        u8 *v = t + i + 5;
        char hid[16];
        if (v[0] == 0x0d) {                                     // a string
            int k = 0;
            while (k < 15 && v[1 + k] >= 32 && v[1 + k] < 127) { hid[k] = (char)v[1 + k]; k++; }
            hid[k] = 0;
        } else if (v[0] == 0x0c) {                              // an EISA ID: 3 letters, 4 hex digits
            u16 m = (u16)(v[1] << 8 | v[2]);
            const char *x = "0123456789ABCDEF";
            hid[0] = '@' + (m >> 10 & 31); hid[1] = '@' + (m >> 5 & 31); hid[2] = '@' + (m & 31);
            hid[3] = x[v[3] >> 4]; hid[4] = x[v[3] & 15]; hid[5] = x[v[4] >> 4]; hid[6] = x[v[4] & 15]; hid[7] = 0;
        } else continue;
        if (same(t + i + 1, "_CID", 4)) { char c[16] = "cid:"; scpy(c + 4, hid); c[15] = 0; add_hid(dev, c); }
        else add_hid(dev, hid);
    }
}
static const char *hid_name(const char *h) {
    static const char *names[][2] = {
        { "PNP0C0A", "battery" }, { "ACPI0003", "AC adapter" }, { "PNP0C0D", "lid" }, { "PNP0C0C", "power button" },
        { "PNP0C0E", "sleep button" }, { "PNP0C09", "embedded controller" }, { "PNP0C50", "HID over I2C (touchpad, touchscreen)" },
        { "PNP0303", "PS/2 keyboard" }, { "PNP0F13", "PS/2 mouse / TrackPoint" }, { "PNP0A08", "PCI Express root" },
        { "PNP0A03", "PCI root" }, { "PNP0B00", "real-time clock" }, { "PNP0103", "HPET timer" }, { "PNP0C14", "WMI" },
        { "ACPI0007", "processor" }, { "ACPI000E", "time and alarm" }, { "PNP0C0B", "fan" }, { "INT3400", "Intel DPTF (thermal)" },
        { "INT3403", "Intel DPTF sensor" }, { "CSC3551", "Cirrus Logic speaker amplifier" }, { "TIAS2781", "TI speaker amplifier" },
        { "TXNW2781", "TI speaker amplifier" }, { "INT33BE", "camera sensor (IPU)" }, { "MSFT0101", "TPM 2.0" },
        { "PNP0C0F", "PCI interrupt link" }, { "PNP0C02", "motherboard resources" }, { "ACPI000C", "processor aggregator" },
        { "PNP0C80", "memory device" }, { "INTC1040", "Intel PMC" }, { "PNP0200", "DMA controller" }, { "PNP0100", "PIT timer" },
        { "PNP0800", "PC speaker" }, { "PNP0C04", "maths coprocessor" }, { "PNP0000", "interrupt controller" },
    };
    if (same(h, "cid:", 4)) h += 4;
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) if (seq(h, names[i][0])) return names[i][1];
    return "";
}
static void nhlt(u8 *t) {
    u32 len = *(u32 *)(t + 4);
    out("NHLT (how the microphones and digital audio links are wired), %d endpoints:\n", t[36]);
    u8 *p = t + 37;
    for (int i = 0; i < t[36] && p + 26 <= t + len; i++) {
        u32 elen = *(u32 *)p;
        static const char *links[] = { "HD Audio", "DSP", "PDM (digital mics)", "SSP (I2S)", "?", "SoundWire" };
        static const char *dirs[] = { "playback", "capture", "playback+loopback", "feedback" };
        out("  endpoint %d: link %s, instance %d, vendor 0x%04x device 0x%04x, type %d, %s, virtual bus %d\n", i,
            p[4] < 6 ? links[p[4]] : "?", p[5], (u32)*(u16 *)(p + 6), (u32)*(u16 *)(p + 8), p[16], p[17] < 4 ? dirs[p[17]] : "?", p[18]);
        u32 caps = *(u32 *)(p + 19);
        out("    config (%u bytes): ", caps);
        hexbytes(p + 23, caps < 24 ? (int)caps : 24);
        if (p[4] == 2 && caps >= 3) {
            out("\n    mic array type 0x%02x", p[25]);
            static const char *arrays[] = { "2 mics, small", "2 mics, big", "4 mics, line", "4 mics, L shape", "4 mics, L shape 2", "vendor-defined" };
            if (p[25] >= 0x0a && p[25] <= 0x0f) out(" (%s)", arrays[p[25] - 0x0a]);
            if (p[25] == 0x0f && caps >= 4) out(", %d mics", p[26]);
        }
        out("\n");
        if (elen < 26) break;
        p += elen;
    }
}
static void acpi_info(void) {
    heading("acpi");
    u8 *rsdp = cfg_table(&ACPI_ID);
    if (!rsdp || !same(rsdp, "RSD PTR ", 8)) { out("no ACPI 2.0 tables\n"); return; }
    u8 *xsdt = (u8 *)*(u64 *)(rsdp + 24);
    u32 len = *(u32 *)(xsdt + 4);
    for (u32 o = 36; o + 8 <= len && acpi_count < 127; o += 8) acpi_tables[acpi_count++] = (u8 *)*(u64 *)(xsdt + o);
    u8 *fadt = find_table("FACP");
    if (fadt) {
        u32 flen = *(u32 *)(fadt + 4);
        u8 *dsdt = flen >= 148 && *(u64 *)(fadt + 140) ? (u8 *)*(u64 *)(fadt + 140) : (u8 *)(UINTN)*(u32 *)(fadt + 40);
        if (dsdt) acpi_tables[acpi_count++] = dsdt;
    }
    out("tables (signature, size, maker, name):\n");
    for (int i = 0; i < acpi_count; i++) {
        u8 *t = acpi_tables[i];
        char sig[5], oem[7], id[9];
        memcpy(sig, t, 4); sig[4] = 0; memcpy(oem, t + 10, 6); oem[6] = 0; memcpy(id, t + 16, 8); id[8] = 0;
        out("  %s %7u  %-6s %s\n", sig, *(u32 *)(t + 4), oem, id);
    }
    u8 *n = find_table("NHLT");
    if (n) nhlt(n);
    else out("no NHLT table: no digital microphones on a DSP described (mics, if any, go through the codec)\n");
    for (int i = 0; i < acpi_count; i++)
        if (same(acpi_tables[i], "DSDT", 4) || same(acpi_tables[i], "SSDT", 4)) scan_aml(acpi_tables[i]);
    out("devices the ACPI tables describe (device: _HID or _CID):\n");
    for (int i = 0; i < nfound; i++) {
        out("  %-4s %-14s", found[i].dev, found[i].hid);
        if (found[i].count > 1) out(" x%d", found[i].count);
        const char *what = hid_name(found[i].hid);
        if (*what) out("  %s", what);
        out("\n");
    }
}

// ---------------------------------------------------------------- PCI
static const char *vendor_name(u32 v) {
    switch (v) {
    case 0x8086: return "Intel"; case 0x10de: return "NVIDIA"; case 0x1002: case 0x1022: return "AMD";
    case 0x10ec: return "Realtek"; case 0x144d: return "Samsung"; case 0x15b7: return "SanDisk/WD";
    case 0x1e0f: return "KIOXIA"; case 0x1c5c: return "SK hynix"; case 0x17aa: return "Lenovo";
    case 0x1344: return "Micron"; case 0x2646: return "Kingston"; case 0x14e4: return "Broadcom";
    case 0x168c: return "Qualcomm Atheros"; case 0x17cb: return "Qualcomm"; case 0x1b21: return "ASMedia";
    case 0x1217: return "O2 Micro"; case 0x1180: return "Ricoh"; case 0x1234: return "QEMU"; case 0x1af4: return "virtio";
    case 0x1b36: return "Red Hat (QEMU)"; case 0x14c3: return "MediaTek"; case 0x1987: return "Phison";
    }
    return "";
}
static const char *class_name(u32 c) {                       // class << 8 | subclass
    switch (c) {
    case 0x0100: return "SCSI"; case 0x0106: return "SATA"; case 0x0108: return "NVMe storage";
    case 0x0200: return "Ethernet"; case 0x0280: return "network (Wi-Fi)"; case 0x0300: return "VGA display";
    case 0x0302: return "3D display (GPU)"; case 0x0380: return "display"; case 0x0400: return "video";
    case 0x0401: return "audio (with DSP)"; case 0x0403: return "HD Audio"; case 0x0480: return "multimedia";
    case 0x0500: return "RAM controller"; case 0x0580: return "memory"; case 0x0600: return "host bridge";
    case 0x0601: return "ISA bridge (LPC)"; case 0x0604: return "PCI bridge"; case 0x0680: return "bridge";
    case 0x0700: return "serial"; case 0x0780: return "communication (ME/HECI)"; case 0x0805: return "SD host";
    case 0x0880: return "system"; case 0x0c03: return "USB"; case 0x0c05: return "SMBus"; case 0x0c80: return "serial bus (I2C/SPI)";
    case 0x0c0a: return "USB4/Thunderbolt"; case 0x0d11: return "Bluetooth"; case 0x1180: return "signal processing (thermal)";
    case 0x0d80: return "wireless"; case 0x1080: return "encryption"; case 0x0880 + 1: return "";
    }
    if (c >> 8 == 0x0c) return "serial bus";
    return "";
}
typedef struct { int bus, dev, fn; u32 id, cls; } PCIDEV;
static PCIDEV pcis[256];
static int npci;
static void pci_info(void) {
    heading("pci");
    out("bus:dev.fn vendor:device class   subsystem  what\n");
    for (int bus = 0; bus < 256; bus++)
        for (int dev = 0; dev < 32; dev++)
            for (int fn = 0; fn < 8; fn++) {
                u32 id = pci32(bus, dev, fn, 0);
                if ((id & 0xffff) == 0xffff || !id) { if (!fn) break; continue; }
                u32 cls = pci32(bus, dev, fn, 8) >> 8;
                u8 htype = pci8(bus, dev, fn, 0x0e);
                u32 sub = (htype & 0x7f) == 0 ? pci32(bus, dev, fn, 0x2c) : 0;
                if (npci < 256) { pcis[npci].bus = bus; pcis[npci].dev = dev; pcis[npci].fn = fn; pcis[npci].id = id; pcis[npci].cls = cls; npci++; }
                out("%02x:%02x.%x   %04x:%04x   %02x%02x%02x %04x:%04x  %s %s\n", bus, dev, fn, id & 0xffff, id >> 16,
                    cls >> 16, cls >> 8 & 255, cls & 255, sub & 0xffff, sub >> 16, vendor_name(id & 0xffff), class_name(cls >> 8));
                u16 cmd = pci16(bus, dev, fn, 4);
                out("           %s%s", cmd & 2 ? "memory on" : "memory off", cmd & 4 ? ", DMA on" : "");
                if ((htype & 0x7f) == 1) out(", bridge to bus %02x-%02x", pci8(bus, dev, fn, 0x19), pci8(bus, dev, fn, 0x1a));
                else
                    for (int b = 0; b < 6; b++) {
                        u32 bar = pci32(bus, dev, fn, 0x10 + b * 4);
                        if (!bar) continue;
                        if (bar & 1) { out(", BAR%d io 0x%x", b, bar & ~3u); continue; }
                        u64 a = bar & ~15u;
                        if ((bar >> 1 & 3) == 2 && b < 5) { a |= (u64)pci32(bus, dev, fn, 0x14 + b * 4) << 32; out(", BAR%d 0x%lx", b, a); b++; }
                        else out(", BAR%d 0x%lx", b, a);
                    }
                if (pci16(bus, dev, fn, 6) & 0x10) {                    // capabilities
                    int p = pci8(bus, dev, fn, 0x34) & 0xfc, guard = 48;
                    while (p && guard--) {
                        u8 capid = pci8(bus, dev, fn, p);
                        if (capid == 1) out(", D%d", pci16(bus, dev, fn, p + 4) & 3);
                        if (capid == 0x10) {
                            u16 ls = pci16(bus, dev, fn, p + 0x12);
                            u32 lc = pci32(bus, dev, fn, p + 0x0c);
                            if (ls & 0x3f0) out(", PCIe gen %d x%d (can do gen %d x%d)", ls & 15, ls >> 4 & 63, lc & 15, lc >> 4 & 63);
                        }
                        p = pci8(bus, dev, fn, p + 1) & 0xfc;
                    }
                }
                out("\n");
                if (!fn && !(htype & 0x80)) break;              // not multi-function
            }
    out("%d devices\n", npci);
}

// ---------------------------------------------------------------- USB
typedef struct USBIO USBIO;
struct USBIO {
    void *control, *bulk, *async_int, *sync_int, *iso, *async_iso;
    EFI_STATUS (*device)(USBIO *, u8 *desc);
    void *config;
    EFI_STATUS (*interface)(USBIO *, u8 *desc);
    void *endpoint;
    EFI_STATUS (*string)(USBIO *, u16 lang, u8 index, CHAR16 **s);
};
static const char *usb_class(int c, int sub) {
    switch (c) {
    case 1: return sub == 2 ? "audio streaming" : sub == 1 ? "audio control" : "audio";
    case 2: return "communication"; case 3: return "HID (keyboard, mouse, touchpad)"; case 6: return "camera (still)";
    case 7: return "printer"; case 8: return "storage"; case 9: return "hub"; case 0x0a: return "CDC data";
    case 0x0b: return "smart card"; case 0x0d: return "security"; case 0x0e: return "video (camera)";
    case 0x10: return "audio/video"; case 0xe0: return "wireless (Bluetooth)"; case 0xef: return "misc";
    case 0xfe: return "application"; case 0xff: return "vendor-specific (fingerprint reader?)";
    }
    return "";
}
static void usb_info(void) {
    heading("usb");
    EFI_HANDLE *h;
    UINTN n = handles(&USBIO_ID, &h);
    out("%d USB interfaces the firmware found (one device can have several):\n", (int)n);
    for (UINTN i = 0; i < n; i++) {
        USBIO *u;
        u8 d[18] = { 0 }, f[9] = { 0 };
        if (ERR(BS->HandleProtocol(h[i], &USBIO_ID, (void **)&u)) || ERR(u->device(u, d))) continue;
        u->interface(u, f);
        out("%04x:%04x USB %x.%02x interface %d: class %02x.%02x.%02x %s", (u32)(d[8] | d[9] << 8), (u32)(d[10] | d[11] << 8),
            d[3], d[2], f[2], f[5], f[6], f[7], usb_class(f[5], f[6]));
        CHAR16 *s;
        if (d[14] && !ERR(u->string(u, 0x409, d[14], &s))) { out(" -- %S", s); BS->FreePool(s); }
        if (d[15] && !ERR(u->string(u, 0x409, d[15], &s))) { out(" %S", s); BS->FreePool(s); }
        out("\n");
        device_path(h[i]);
    }
    if (h) BS->FreePool(h);
}

// ---------------------------------------------------------------- embedded controller
static int ec_wait(int bit, int want) {
    for (int i = 0; i < 20000; i++) { if ((inb(0x66) >> bit & 1) == want) return 1; BS->Stall(1); }
    return 0;
}
static void ec_info(void) {
    heading("embedded controller (ports 0x62/0x66)");
    u8 st = inb(0x66);
    if (st == 0xff) { out("no EC at ports 0x62/0x66\n"); return; }
    if (st & 1) inb(0x62);                                      // something left unread: drop it
    u8 ram[256];
    for (int a = 0; a < 256; a++) {
        if (!ec_wait(1, 0)) { out("EC busy at 0x%02x: stopped\n", a); return; }
        outb(0x66, 0x80);                                       // read
        if (!ec_wait(1, 0)) { out("EC didn't take the command at 0x%02x\n", a); return; }
        outb(0x62, (u8)a);
        if (!ec_wait(0, 1)) { out("EC didn't answer at 0x%02x\n", a); return; }
        ram[a] = inb(0x62);
    }
    for (int r = 0; r < 256; r += 16) { out("  %02x: ", r); hexbytes(ram + r, 16); out("\n"); }
    out("(run probe plugged in and on battery: the bytes that change are the battery's)\n");
}

// ---------------------------------------------------------------- HD Audio
typedef struct PCI_IO PCI_IO;
struct PCI_IO {
    void *PollMem, *PollIo, *MemRead, *MemWrite, *IoRead, *IoWrite, *PciRead, *PciWrite, *CopyMem;
    EFI_STATUS (*Map)(PCI_IO *, u32 op, void *host, UINTN *bytes, u64 *device, void **mapping);
    EFI_STATUS (*Unmap)(PCI_IO *, void *mapping);
    EFI_STATUS (*AllocateBuffer)(PCI_IO *, u32 type, u32 memtype, UINTN pages, void **host, u64 attrs);
    EFI_STATUS (*FreeBuffer)(PCI_IO *, UINTN pages, void *host);
    void *Flush;
    EFI_STATUS (*GetLocation)(PCI_IO *, UINTN *seg, UINTN *bus, UINTN *dev, UINTN *fn);
    EFI_STATUS (*Attributes)(PCI_IO *, u32 op, u64 attrs, u64 *result);
};

static u64 hda;                                                 // the controller's registers
static int use_corb;                                            // 0: immediate commands; 1: the CORB/RIRB rings
static volatile u32 *corb, *rirb;
static u32 ring, corb_wp, rirb_rp;
static int verbs_failed;

// One codec command: (codec, node, verb). 12-bit verbs: v12 << 8 | 8-bit payload; 4-bit: v4 << 16 | 16-bit payload.
static u32 cmd(int cad, int nid, u32 verb, int *ok) {
    u32 v = (u32)cad << 28 | (u32)nid << 20 | (verb & 0xfffff);
    *ok = 0;
    if (!use_corb) {
        for (int i = 0; i < 1000 && (R16(hda + 0x68) & 1); i++) BS->Stall(1);
        R16(hda + 0x68) = 2;                                   // clear "response valid"
        R32(hda + 0x60) = v;
        R16(hda + 0x68) = 1;                                   // send
        for (int i = 0; i < 2000; i++) {
            if ((R16(hda + 0x68) & 3) == 2) { *ok = 1; return R32(hda + 0x64); }
            BS->Stall(1);
        }
        verbs_failed++;
        return 0;
    }
    corb_wp = (corb_wp + 1) % ring;
    corb[corb_wp] = v;
    __asm__ volatile("mfence" ::: "memory");
    R16(hda + 0x48) = (u16)corb_wp;
    for (int i = 0; i < 5000; i++) {
        while ((R16(hda + 0x58) & 0xff) != rirb_rp) {
            rirb_rp = (rirb_rp + 1) % ring;
            u32 resp = rirb[rirb_rp * 2], ex = rirb[rirb_rp * 2 + 1];
            if (ex & 0x10) continue;                            // unsolicited: not ours
            *ok = 1;
            return resp;
        }
        BS->Stall(1);
    }
    verbs_failed++;
    return 0;
}
static u32 get(int cad, int nid, u32 verb) { int ok; return cmd(cad, nid, verb, &ok); }
static u32 param(int cad, int nid, int p) { return get(cad, nid, 0xf0000 | p); }

static PCI_IO *pio;
static void *pio_map;
static void *ring_mem;
static int corb_start(int bus, int dev, int fn) {
    EFI_HANDLE *h;
    UINTN n = handles(&PCIIO_ID, &h);
    pio = 0;
    for (UINTN i = 0; i < n; i++) {
        PCI_IO *p; UINTN s, b, d, f;
        if (ERR(BS->HandleProtocol(h[i], &PCIIO_ID, (void **)&p)) || ERR(p->GetLocation(p, &s, &b, &d, &f))) continue;
        if (!s && (int)b == bus && (int)d == dev && (int)f == fn) pio = p;
    }
    if (h) BS->FreePool(h);
    if (!pio) { out("  (no PCI I/O for it: can't give it memory for the command rings)\n"); return 0; }
    pio->Attributes(pio, 2, 0x200 | 0x400, 0);                  // memory and DMA on
    void *host = 0;
    UINTN bytes = 4096;
    u64 devaddr;
    if (ERR(pio->AllocateBuffer(pio, 0, 4, 1, &host, 0))) { out("  (no DMA memory)\n"); return 0; }
    if (ERR(pio->Map(pio, 2, host, &bytes, &devaddr, &pio_map))) { out("  (couldn't map DMA memory)\n"); return 0; }
    memset(host, 0, 4096);
    ring_mem = host;
    corb = host; rirb = (volatile u32 *)((u8 *)host + 2048);
    R8(hda + 0x4c) = 0; R8(hda + 0x5c) = 0;                     // stop both
    for (int i = 0; i < 1000 && ((R8(hda + 0x4c) | R8(hda + 0x5c)) & 2); i++) BS->Stall(10);
    u8 cap = R8(hda + 0x4e);
    int sz = cap & 0x40 ? 2 : cap & 0x20 ? 1 : 0;
    ring = sz == 2 ? 256 : sz == 1 ? 16 : 2;
    R32(hda + 0x40) = (u32)devaddr; R32(hda + 0x44) = (u32)(devaddr >> 32);
    R8(hda + 0x4e) = (u8)((cap & 0xfc) | sz);
    R16(hda + 0x4a) = 0x8000;                                   // reset the read pointer
    for (int i = 0; i < 1000 && !(R16(hda + 0x4a) & 0x8000); i++) BS->Stall(1);
    R16(hda + 0x4a) = 0;
    for (int i = 0; i < 1000 && (R16(hda + 0x4a) & 0x8000); i++) BS->Stall(1);
    R16(hda + 0x48) = 0;
    R32(hda + 0x50) = (u32)(devaddr + 2048); R32(hda + 0x54) = (u32)((devaddr + 2048) >> 32);
    cap = R8(hda + 0x5e);
    R8(hda + 0x5e) = (u8)((cap & 0xfc) | sz);
    R16(hda + 0x58) = 0x8000;                                   // reset the write pointer
    R16(hda + 0x5a) = 1;
    R8(hda + 0x4c) = 2; R8(hda + 0x5c) = 2;                     // run, no interrupts
    corb_wp = 0; rirb_rp = 0;
    use_corb = 1;
    out("  using the CORB/RIRB command rings (%d entries), DMA at 0x%lx\n", (int)ring, devaddr);
    return 1;
}
static void corb_stop(void) {
    if (!use_corb) return;
    R8(hda + 0x4c) = 0; R8(hda + 0x5c) = 0;
    for (int i = 0; i < 1000 && ((R8(hda + 0x4c) | R8(hda + 0x5c)) & 2); i++) BS->Stall(10);
    if (pio_map) pio->Unmap(pio, pio_map);
    if (ring_mem) pio->FreeBuffer(pio, 1, ring_mem);
    use_corb = 0; pio_map = 0; ring_mem = 0;
}

static const char *widget_type(int t) {
    static const char *n[] = { "Audio Output (DAC)", "Audio Input (ADC)", "Audio Mixer", "Audio Selector", "Pin Complex",
                               "Power Widget", "Volume Knob", "Beep Generator" };
    return t < 8 ? n[t] : t == 15 ? "Vendor Defined" : "?";
}
static void pin_config(u32 c) {
    static const char *conn[] = { "jack", "none", "fixed (built in)", "jack and built in" };
    static const char *devs[] = { "Line Out", "Speaker", "HP Out", "CD", "SPDIF Out", "Digital Out", "Modem Line",
                                  "Modem Handset", "Line In", "Aux", "Mic In", "Telephony", "SPDIF In", "Digital In", "?", "Other" };
    static const char *loc[] = { "", "Rear", "Front", "Left", "Right", "Top", "Bottom", "Special", "?", "?", "?", "?", "?", "?", "?", "?" };
    static const char *where[] = { "external", "internal", "separate chassis", "other" };
    static const char *type[] = { "unknown", "1/8\" jack", "1/4\" jack", "ATAPI", "RCA", "optical", "digital", "analog",
                                  "multichannel", "XLR", "RJ-11", "combination", "?", "?", "?", "other" };
    static const char *col[] = { "unknown", "black", "grey", "blue", "green", "red", "orange", "yellow", "purple", "pink",
                                 "?", "?", "?", "?", "white", "other" };
    out("    config default 0x%08x: %s, %s, %s %s, %s, %s, group %d seq %d%s\n", c, conn[c >> 30], devs[c >> 20 & 15],
        where[c >> 28 & 3], loc[c >> 24 & 15], type[c >> 16 & 15], col[c >> 12 & 15], c >> 4 & 15, c & 15,
        c >> 8 & 1 ? ", no presence detect" : "");
}
static void amp(const char *which, u32 caps) {
    if (!caps) return;
    out("    %s amp: offset %d, %d steps of %d.%02d dB%s", which, caps & 127, (caps >> 8 & 127) + 1,
        ((caps >> 16 & 127) + 1) / 4, ((caps >> 16 & 127) + 1) % 4 * 25, caps >> 31 ? ", can mute" : "");
}
static void dump_codec(int cad) {
    u32 vid = param(cad, 0, 0);
    out("codec %d: vendor 0x%04x device 0x%04x (%s), revision 0x%x\n", cad, vid >> 16, vid & 0xffff,
        vid >> 16 == 0x10ec ? "Realtek" : vid >> 16 == 0x8086 ? "Intel (HDMI/DP audio)" : vid >> 16 == 0x1013 ? "Cirrus Logic" :
        vid >> 16 == 0x14f1 ? "Conexant" : vid >> 16 == 0x111d ? "IDT" : "?", param(cad, 0, 2));
    u32 sub = param(cad, 0, 4);
    for (u32 fg = sub >> 16 & 255; fg < (sub >> 16 & 255) + (sub & 255); fg++) {
        u32 type = param(cad, fg, 5);
        out("  function group 0x%02x: %s%s, subsystem 0x%08x\n", fg, (type & 255) == 1 ? "audio" : (type & 255) == 2 ? "modem" : "other",
            type >> 8 & 1 ? " (unsolicited events)" : "", get(cad, fg, 0xf2000));
        u32 rates = param(cad, fg, 0x0a), amp_in = param(cad, fg, 0x0d), amp_out = param(cad, fg, 0x12);
        out("    caps 0x%08x, PCM 0x%08x, formats 0x%08x, power states 0x%08x, power now 0x%08x\n", param(cad, fg, 8), rates,
            param(cad, fg, 0x0b), param(cad, fg, 0x0f), get(cad, fg, 0xf0500));
        amp("default in", amp_in); amp(" default out", amp_out); out("\n");
        u32 gpio = param(cad, fg, 0x11);
        if (gpio & 255)
            out("    GPIO: %d pins (caps 0x%08x), data 0x%02x, enable 0x%02x, direction 0x%02x\n", gpio & 255, gpio,
                get(cad, fg, 0xf1500), get(cad, fg, 0xf1600), get(cad, fg, 0xf1700));
        u32 w = param(cad, fg, 4);
        for (u32 nid = w >> 16 & 255; nid < (w >> 16 & 255) + (w & 255); nid++) {
            u32 c = param(cad, nid, 9);
            int t = c >> 20 & 15;
            out("  node 0x%02x: %s, caps 0x%08x:%s%s%s%s%s%s\n", nid, widget_type(t), c, c & 1 ? " stereo" : " mono",
                c >> 1 & 1 ? " in-amp" : "", c >> 2 & 1 ? " out-amp" : "", c >> 9 & 1 ? " unsol" : "", c >> 10 & 1 ? " power-ctl" : "",
                c >> 11 & 1 ? " digital" : "");
            if (c >> 1 & 1) {
                amp("in", c >> 3 & 1 ? param(cad, nid, 0x0d) : amp_in);
                out(", now L 0x%02x R 0x%02x\n", get(cad, nid, 0xb2000), get(cad, nid, 0xb0000));
            }
            if (c >> 2 & 1) {
                amp("out", c >> 3 & 1 ? param(cad, nid, 0x12) : amp_out);
                out(", now L 0x%02x R 0x%02x\n", get(cad, nid, 0xba000), get(cad, nid, 0xb8000));
            }
            if (t == 0 || t == 1) {
                out("    stream/channel 0x%02x, format 0x%04x", get(cad, nid, 0xf0600), get(cad, nid, 0xa0000));
                if (c >> 4 & 1) out(", PCM 0x%08x, formats 0x%08x", param(cad, nid, 0x0a), param(cad, nid, 0x0b));
                out("\n");
            }
            if (t == 4) {
                u32 pc = param(cad, nid, 0x0c);
                out("    pin caps 0x%08x:%s%s%s%s%s%s%s, control 0x%02x", pc, pc >> 4 & 1 ? " out" : "", pc >> 5 & 1 ? " in" : "",
                    pc >> 3 & 1 ? " headphone-drive" : "", pc >> 2 & 1 ? " presence-detect" : "", pc >> 16 & 1 ? " EAPD" : "",
                    pc >> 7 & 1 ? " HDMI" : "", pc >> 24 & 1 ? " DP" : "", get(cad, nid, 0xf0700));
                if (pc >> 2 & 1) { u32 s = get(cad, nid, 0xf0900); out(", sense 0x%08x (%s)", s, s >> 31 ? "plugged in" : "empty"); }
                if (pc >> 16 & 1) out(", EAPD 0x%02x", get(cad, nid, 0xf0c00));
                out("\n");
                pin_config(get(cad, nid, 0xf1c00));
            }
            if (c >> 10 & 1) out("    power 0x%08x\n", get(cad, nid, 0xf0500));
            if (c >> 6 & 1) out("    processing caps 0x%08x\n", param(cad, nid, 0x10));
            if (c >> 8 & 1) {
                u32 cl = param(cad, nid, 0x0e);
                int len = cl & 127, lng = cl >> 7 & 1;
                out("    connections (%d):", len);
                for (int i = 0; i < len; i += lng ? 2 : 4) {
                    u32 e = get(cad, nid, 0xf0200 | i);
                    for (int k = 0; k < (lng ? 2 : 4) && i + k < len; k++) {
                        u32 x = lng ? e >> (16 * k) & 0xffff : e >> (8 * k) & 255;
                        int range = lng ? x >> 15 : x >> 7;
                        out(" %s0x%02x", range ? "..." : "", x & (lng ? 0x7fff : 0x7f));
                    }
                }
                if (len > 1 && t != 2) out(", selected %d", get(cad, nid, 0xf0100));
                out("\n");
            }
        }
        if (vid >> 16 == 0x10ec) {                              // Realtek's hidden settings
            out("  Realtek coefficients (node 0x20, index: value):\n");
            for (int i = 0; i < 0x80; i++) {
                if (!(i & 7)) out("    %02x:", i);
                int ok;
                cmd(cad, 0x20, 0x50000 | i, &ok);
                out(" %04x", get(cad, 0x20, 0xc0000) & 0xffff);
                if ((i & 7) == 7) out("\n");
            }
        }
    }
}
static void audio_controller(PCIDEV *p) {
    int b = p->bus, d = p->dev, f = p->fn;
    out("\ncontroller %02x:%02x.%x, %04x:%04x, class %06x\n", b, d, f, p->id & 0xffff, p->id >> 16, p->cls);
    u32 bar0 = pci32(b, d, f, 0x10);
    hda = bar0 & ~15u;
    if ((bar0 >> 1 & 3) == 2) hda |= (u64)pci32(b, d, f, 0x14) << 32;
    if (!hda) { out("  no registers (BAR0 empty)\n"); return; }
    if ((p->cls >> 8) == 0x0401) {
        u32 bar4 = pci32(b, d, f, 0x20);
        u64 dsp = bar4 & ~15u;
        if ((bar4 >> 1 & 3) == 2) dsp |= (u64)pci32(b, d, f, 0x24) << 32;
        out("  has an audio DSP (registers at 0x%lx): digital mics and I2S/SoundWire amps go through it\n", dsp);
    }
    u16 cmdreg = pci16(b, d, f, 4);
    if (!(cmdreg & 2)) { pci_write16(b, d, f, 4, cmdreg | 2); out("  (memory access was off: on for the probe)\n"); }
    u16 gcap = R16(hda);
    out("  registers at 0x%lx: HD Audio %d.%d, %d out / %d in / %d bidirectional streams, 64-bit %s\n", hda, R8(hda + 3), R8(hda + 2),
        gcap >> 12, gcap >> 8 & 15, gcap >> 3 & 31, gcap & 1 ? "yes" : "no");
    u32 gctl = R32(hda + 8);
    out("  GCTL 0x%08x, STATESTS 0x%04x, CORB %s, RIRB %s\n", gctl, R16(hda + 0x0e), R8(hda + 0x4c) & 2 ? "running" : "stopped",
        R8(hda + 0x5c) & 2 ? "running" : "stopped");
    if (!(gctl & 1)) {
        out("  in reset: taking it out\n");
        R32(hda + 8) = gctl | 1;
        for (int i = 0; i < 1000 && !(R32(hda + 8) & 1); i++) BS->Stall(10);
        BS->Stall(2000);                                        // codecs announce themselves within 521 us
        out("  GCTL 0x%08x, STATESTS 0x%04x\n", R32(hda + 8), R16(hda + 0x0e));
    }
    save();
    u16 codecs = R16(hda + 0x0e) & 0x7fff;
    if (!codecs) { out("  no codecs answered\n"); return; }
    use_corb = 0; verbs_failed = 0;
    int ok;
    if ((R8(hda + 0x4c) & 2) || (cmd(__builtin_ctz(codecs), 0, 0xf0000, &ok), !ok)) {
        out("  immediate commands %s: trying the command rings\n", R8(hda + 0x4c) & 2 ? "can't be used (rings running)" : "didn't answer");
        R16(hda + 0x68) = 2;
        if (!corb_start(b, d, f)) return;
    } else out("  using immediate commands\n");
    for (int cad = 0; cad < 15; cad++) if (codecs >> cad & 1) { verbs_failed = 0; dump_codec(cad); if (verbs_failed) out("  (%d commands got no answer)\n", verbs_failed); save(); }
    corb_stop();
    if (!(gctl & 1)) out("  (left out of reset)\n");
}
static void audio_info(void) {
    heading("audio (HD Audio controllers and codecs)");
    int n = 0;
    for (int i = 0; i < npci; i++)
        if ((pcis[i].cls >> 16) == 4 && ((pcis[i].cls >> 8 & 255) == 3 || (pcis[i].cls >> 8 & 255) == 1)) { n++; audio_controller(&pcis[i]); }
    if (!n) out("no HD Audio controller on PCI\n");
}

// ---------------------------------------------------------------- the program
static void part(const char *name, void (*fn)(void)) {
    print("  %s ... ", name);
    UINTN before = on;
    fn();
    save();
    print("done (%u lines)\n", (u64)({ int k = 0; for (UINTN i = before; i < on; i++) k += ob[i] == '\n'; k; }));
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char a[200], *w[4];
    scpy(a, args);
    int nw = split(a, w, 4), no_audio = 0, no_ec = 0;
    for (int i = 0; i < nw; i++) {
        if (seq(w[i], "-noaudio")) no_audio = 1;
        else if (seq(w[i], "-noec")) no_ec = 1;
        else { print("usage: probe [-noaudio] [-noec]\n"); return 1; }
    }
    omax = 2 << 20;
    if (ERR(BS->AllocatePool(2, omax, (void **)&ob))) { print("not enough memory\n"); return 1; }
    EFI_TIME t;
    out("TryonOS %s hardware probe", TRYONOS_VERSION);
    if (!ERR(ST->RuntimeServices->GetTime(&t, 0))) out(", %d-%02d-%02d %02d:%02d", t.Year, t.Month, t.Day, t.Hour, t.Minute);
    out("\n");
    int was_caught = output_caught;
    print("Probing the hardware; the report goes to %s (saved after each part):\n", REPORT);
    part("system", system_info);
    part("cpu", cpu_info);
    part("firmware devices", firmware_info);
    part("acpi", acpi_info);
    part("pci", pci_info);
    part("usb", usb_info);
    // only on Lenovo: other makers' ECs may not like being read this way
    int lenovo = !no_ec && is_lenovo();
    if (lenovo) part("embedded controller", ec_info);
    else print("  embedded controller: skipped (%s)\n", no_ec ? "-noec" : "not a Lenovo");
    if (!no_audio) part("audio", audio_info);
    else print("  audio: skipped (-noaudio)\n");
    out("\nend of report\n");
    save();
    if (was_caught) print("%s", ob);
    print("Saved %s (%u KB). Read it with: more %s\n", REPORT, (u32)(on >> 10) + 1, REPORT);
    BS->FreePool(ob);
    return 0;
}

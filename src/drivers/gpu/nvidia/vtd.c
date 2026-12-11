// Is the computer's IOMMU (Intel VT-d) on? If it is, devices like the GPU can't read memory
// by themselves (DMA) unless they're given access, and the NVIDIA driver needs DMA. The
// firmware turns it on before booting when "DMA protection" is set in its setup. We read the
// ACPI DMAR table to find each VT-d unit, and ask it: translation on? protected regions on?
#include "nvidia.h"

static int same(const u8 *a, const char *b, int n) { while (n--) if (*a++ != (u8)*b++) return 0; return 1; }

void nv_report_iommu(void) {
    // The ACPI tables, from UEFI's configuration table list
    static EFI_GUID acpi2 = { 0x8868e871, 0xe4f1, 0x11d3, { 0xbc, 0x22, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81 } };
    u8 *rsdp = config_table(&acpi2);
    if (!rsdp || !same(rsdp, "RSD PTR ", 8)) { nv_say("IOMMU: no ACPI tables found"); return; }
    u8 *xsdt = (u8 *)*(u64 *)(rsdp + 24);
    u32 len = *(u32 *)(xsdt + 4);
    u8 *dmar = 0;
    for (u32 o = 36; o + 8 <= len; o += 8) {
        u8 *t = (u8 *)*(u64 *)(xsdt + o);
        if (same(t, "DMAR", 4)) dmar = t;
    }
    if (!dmar) { nv_say("IOMMU: no DMAR table, so no VT-d: DMA is unrestricted"); return; }
    len = *(u32 *)(dmar + 4);
    for (u32 o = 48; o + 16 <= len; ) {
        u16 type = *(u16 *)(dmar + o), size = *(u16 *)(dmar + o + 2);
        if (size < 4) break;
        if (type == 0) {                                // a VT-d unit (DRHD)
            u64 base = *(u64 *)(dmar + o + 8);
            nv_val("IOMMU unit at", base);
            nv_val("  covers all other devices (1) or listed ones (0)", dmar[o + 4] & 1);
            u32 gsts = *(volatile u32 *)(base + 0x1c), pmen = *(volatile u32 *)(base + 0x64);
            nv_val("  translation on (status bit 31)", gsts >> 31);
            nv_val("  protected memory on (PMEN bit 31)", pmen >> 31);
        }
        o += size;
    }
}

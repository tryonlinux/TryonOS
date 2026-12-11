// Memory the GPU can read and write by itself (DMA). With the computer's IOMMU on (VT-d DMA
// protection, which ThinkPads turn on before booting), the GPU can only reach memory the
// firmware has granted it. UEFI's PCI I/O protocol does that: AllocateBuffer gives memory
// suitable for the device, and Map grants the device access and says at which address the
// device sees it. So DMA protection stays on, just with a door open for this one buffer.
#include "nvidia.h"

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
enum { MAP_COMMON_BUFFER = 2, ATTR_ENABLE = 2, ATTR_MEMORY = 0x200, ATTR_BUS_MASTER = 0x400, BOOT_DATA = 4 };
static EFI_GUID PCI_IO_ID = { 0x4cf5b200, 0x68b8, 0x4ca5, { 0x9e, 0xec, 0xb2, 0x3e, 0x3f, 0x50, 0x02, 0x9a } };

// Finds UEFI's PCI I/O for the GPU at bus:dev.fn, and has it switch on memory and DMA.
int nv_pci_open(NV *nv) {
    EFI_STATUS (*locate)(u32, EFI_GUID *, void *, UINTN *, EFI_HANDLE **) = (void *)BS->LocateHandleBuffer;
    UINTN n = 0;
    EFI_HANDLE *h = 0;
    if (ERR(locate(2, &PCI_IO_ID, 0, &n, &h))) { nv_say("PCI I/O: none (no way to grant DMA)"); return 0; }
    for (UINTN i = 0; i < n; i++) {
        PCI_IO *p;
        UINTN s, b, d, f;
        if (ERR(BS->HandleProtocol(h[i], &PCI_IO_ID, (void **)&p))) continue;
        if (ERR(p->GetLocation(p, &s, &b, &d, &f)) || s || (int)b != nv->bus || (int)d != nv->dev || (int)f != nv->fn) continue;
        nv->pci = p;
        EFI_STATUS e = p->Attributes(p, ATTR_ENABLE, ATTR_MEMORY | ATTR_BUS_MASTER, 0);
        nv_val(ERR(e) ? "PCI I/O: found the GPU; enabling DMA said" : "PCI I/O: found the GPU, DMA on", e);
        BS->FreePool(h);
        return 1;
    }
    BS->FreePool(h);
    nv_say("PCI I/O: the GPU isn't among UEFI's PCI devices");
    return 0;
}

// size bytes (zeroed) the GPU can reach: returns the address we use, and in *device the one it uses.
// Without PCI I/O (gpu check), just ordinary memory, at the same address for both.
u8 *nv_dma_alloc(NV *nv, UINTN size, u64 *device) {
    UINTN pages = (size + 4095) / 4096;
    if (!nv->pci) {
        u64 a = 0;
        if (ERR(BS->AllocatePages(0, 2, pages, &a))) return 0;
        *device = a;
        memset((void *)a, 0, pages * 4096);
        return (u8 *)a;
    }
    PCI_IO *p = nv->pci;
    void *host = 0, *mapping = 0;
    if (ERR(p->AllocateBuffer(p, 0, BOOT_DATA, pages, &host, 0))) { nv_say("PCI I/O: no DMA memory"); return 0; }
    UINTN bytes = pages * 4096;
    EFI_STATUS e = p->Map(p, MAP_COMMON_BUFFER, host, &bytes, device, &mapping);
    if (ERR(e) || bytes != pages * 4096) { nv_val("PCI I/O: couldn't grant the GPU access", e); return 0; }
    if (*device != (u64)host) { nv_val("DMA buffer: the GPU sees it elsewhere", *device); }
    memset(host, 0, pages * 4096);
    return host;
}

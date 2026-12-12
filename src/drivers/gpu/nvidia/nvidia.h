// Attribution and upstream source mapping: README.md in this directory.
// llm.asm copyright (c) 2026 Alexey Fateev (alesha-pro); MIT: ../../../../third_party/llm.asm/LICENSE.
// The NVIDIA GPU driver, for Ampere GPUs (RTX 30), following the llm.asm project's bring-up
// (github.com/alesha-pro/llm.asm, MIT) and Linux's nova-core driver. It's built in stages
// (TODO.md, the GPU entry); so far:
//   stage 1 (fwsec.c): FWSEC-FRTS. The VBIOS holds FWSEC, a program signed by NVIDIA that
//            the GPU's security processor (the GSP falcon) checks and runs. Asked to do
//            "FRTS", it sets up a locked region at the top of video memory (WPR2).
//   stage 2 (gsp.c): boots NVIDIA's firmware (GSP-RM, the 84 MB gsp_ga10x.bin) on the GSP's
//            RISC-V core: BooterLoad on the SEC2 falcon checks and starts it, then we talk
//            to it through message queues (msgq.c) until it says "init done".
// Helpers: falcon.c (the GPU's small processors), pciio.c (memory the GPU may reach by DMA),
// vtd.c (is DMA protection on?).
// Unlike the BIOS bridge's drivers, it's used by programs (gpu start), so it uses lib.h.
#include "../../../lib.h"

typedef struct {
    u64 bar0;                       // the GPU's registers (0 when only checking a saved VBIOS)
    u64 bar1, bar3;                 // its other memory windows
    const u8 *rom; u32 rom_len;     // its VBIOS
    int bus, dev, fn;               // where it is on PCI, and what its PCI config says:
    u32 pci_id, pci_sub, pci_rev, link_cap, dev_ctl2;
    void *pci;                      // UEFI's PCI I/O for it (pciio.c), 0 for gpu check

    // FWSEC (production), as nv_find_fwsec finds it in the VBIOS: offsets into rom, and
    // the fields of its descriptor (version 3)
    u32 desc, image;
    u32 stored, pkc, iface, imem_phys, imem_size, imem_virt, dmem_phys, dmem_size;
    u16 engines, sig_versions;
    u8 ucode_id, sigs;

    // video memory, and where FRTS goes in it
    u64 fb, vga, frts;

    // FWSEC copied and patched, ready for the GPU to load
    u8 *buf; u32 buf_size;
    u64 buf_dev;                    // where the GPU sees buf (the IOMMU may move it)
} NV;

// boot-ga10x.bin, made by tools/nvidia_boot.py from NVIDIA's open source (MIT): BooterLoad
// and the GSP's bootloader. Offsets are from the start of the file.
typedef struct {
    u32 magic;                      // "BOT1"
    u32 bl_at, bl_size, bl_code_off, bl_code_size, bl_data_off, bl_data_size, bl_sig_at,
        bl_engines, bl_ucode_id;
    u32 sig_at, sig_count, sig_size;
    u32 rb_at, rb_size, rb_app_version, rb_manifest_off, rb_data_off, rb_code_off;
} NV_BOOT;

// The program provides these: what the driver says as it goes (on the screen, and in a log)
void nv_say(const char *text);
void nv_val(const char *label, u64 value);      // label: 0x...

// Registers
static inline u32 nv_rd(NV *nv, u32 r) { return *(volatile u32 *)(nv->bar0 + r); }
static inline void nv_wr(NV *nv, u32 r, u32 v) { *(volatile u32 *)(nv->bar0 + r) = v; }
int nv_wait(NV *nv, u32 r, u32 mask, u32 want, int ms);   // until (r & mask) == want

// The GPU's falcons (falcon.c)
typedef struct { const char *name; u32 base, riscv, fbif; } FALCON;
extern const FALCON NV_GSP, NV_SEC2;
int nv_falcon_reset(NV *nv, const FALCON *f, int riscv);  // and leave it a falcon, or RISC-V
void nv_falcon_dma_setup(NV *nv, const FALCON *f, int from_fb);  // read sysmem, or video memory
// Copies size bytes, from GPU address base + mem_off, into its code (imem) or data memory
int nv_falcon_dma(NV *nv, const FALCON *f, int imem, u32 to, u32 mem_off, u64 base, u32 size, u32 extra);
int nv_falcon_dmem_matches(NV *nv, const FALCON *f, u32 at, const u8 *want, u32 n);
// Runs signed ("heavy secure") code already loaded: 1 if it halted. Mailboxes in and out.
int nv_falcon_run_hs(NV *nv, const FALCON *f, u32 pkc, u32 engines, u32 ucode_id, u32 bootvec,
                     u32 *mb0, u32 *mb1);
void nv_falcon_start(NV *nv, const FALCON *f);
u32 nv_fuse_version(NV *nv, u32 fuse_reg);       // the highest bit set, counted from 1

int nv_find_fwsec(NV *nv);                      // 1 if the VBIOS has FWSEC as we expect it
int nv_prepare_fwsec(NV *nv, u32 fuse_version); // copy it, ask it for FRTS, pick its signature
int nv_frts(NV *nv);                            // stage 1 on the GPU: 1 if WPR2 is set up

void nv_report_iommu(void);                     // is DMA protection (VT-d) on? (vtd.c)
int nv_pci_open(NV *nv);                        // UEFI's PCI I/O for the GPU (pciio.c)
u8 *nv_dma_alloc(NV *nv, UINTN size, u64 *device);  // zeroed memory the GPU can reach by DMA

// The message queues to NVIDIA's firmware (msgq.c)
typedef struct {
    NV *nv;
    u8 *mem; u64 mem_dev;           // 129 pages: a page table, then the command and status queues
    u32 tx_seq, rpc_seq;
    u8 *msg;                        // 64 KB for one message, in or out
} MSGQ;
int nv_msgq_init(MSGQ *q, NV *nv);
int nv_rpc_send(MSGQ *q, u32 function, const void *body, u32 len);
int nv_status_ready(MSGQ *q);                   // the firmware has set its queue up
u32 nv_rpc_receive(MSGQ *q);                    // a message's function (its body: q->msg + 48), or 0

// Stage 2 (gsp.c): q is set up and stays in use afterwards
int nv_boot_gsp(NV *nv, MSGQ *q, const u8 *elf, UINTN elf_len, const u8 *boot, UINTN boot_len);
void nv_gsp_event(NV *nv, const u8 *params);    // "load exec HS binary": run it for the firmware
// Stage 3 (compute.c): a channel with the compute and copy engines, and our own page tables
int nv_channel(NV *nv, MSGQ *q);
int nv_resume(NV *nv);                          // 1: started by an earlier program and ready; -1: not answering
int nv_smoke(void);                             // stage 4: a first program on the GPU
// Starting it (start.c): find it, then stages 1 to 3
int nv_open(NV *nv);
int nv_start(NV *nv, MSGQ *q);
// For programs, once stage 3 is done:
u64 nv_vram_alloc(u64 size);                    // video memory: its GPU address, 0 if none left
u64 nv_vram_free(void);
u32 nv_starts(void);                            // how many times the GPU has been set up since power-on (gpuchatd: still ours?)
u8 *nv_sys_alloc(u64 size);                     // our memory, the same address for CPU and GPU
int nv_copy(u64 dst, u64 src, u64 size);        // by the copy engine, waiting for it
void nv_submit(u64 va, u32 n);                  // run n words of pushbuffer at GPU address va
int nv_launch(u64 prog, u32 size, u32 gx, u32 gy, u32 threads, u32 regs, u32 shmem, u32 smem_cfg,
              const void *args, u32 len);       // run a GPU program and wait (compute.c)
u32 nv_gpget(void);                             // how far the GPU has read the channel's ring
void nv_report_stuck(void);                     // log where the GPU stopped, and the firmware's messages
// A launch description (QMD v3) for a GPU program at prog (size bytes), with its constants
// (cbuf0) at GPU address cbuf, which the CPU writes at cbuf_cpu; regs registers per thread.
void nv_fill_qmd(u32 *d, u64 prog, u32 size, u64 cbuf, u8 *cbuf_cpu, u32 regs, u32 shmem);

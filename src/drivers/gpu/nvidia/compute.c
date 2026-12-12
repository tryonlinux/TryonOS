// Stages 3 and 4 of the NVIDIA driver: through NVIDIA's firmware (running since stage 2),
// set the GPU up for work, then run a first program on it.
//   3. Objects: a client, the device, its subdevice, an address space ("VA space") whose
//      page tables we keep ourselves (GMMU version 2, in memory the GPU reads by DMA), a
//      channel group and context, and a channel with the compute and copy engines on it.
//      A channel is a ring of pointers to "pushbuffers": lists of commands for an engine.
//   4. The smoke test: 256 GPU threads each write tid * 3 + 0x1000 into video memory; the
//      copy engine brings the 1 KB back to our memory, and we check every value.
// Ported from llm.asm's ga10x_m2.inc and gmmu_v2.asm (its "M2" milestone), R610 firmware.
#include "nvidia.h"

enum {
    RPC_SET_PD = 54, RPC_GET_STATIC_INFO = 65, RPC_CONTROL = 76, RPC_ALLOC = 103,
    EV_LOAD_EXEC_HS = 0x1027,
    // classes of objects
    ROOT_CLIENT = 0x41, DEVICE_0 = 0x80, SUBDEVICE_0 = 0x2080, VASPACE_A = 0x90f1,
    CHANNEL_GROUP_A = 0xa06c, CONTEXT_SHARE_A = 0x9067, CHANNEL_GPFIFO_A = 0xc56f,
    AMPERE_COMPUTE_B = 0xc7c0, AMPERE_B = 0xc797, AMPERE_DMA_COPY_B = 0xc7b5,
    // controls
    CE_MTHDBUF_SIZE = 0x20802a08, PERF_BOOST = 0x20800a9a, GR_CTX_BUF_INFO = 0x20800a32,
    PROMOTE_CTX = 0x2080012b, GPFIFO_SCHEDULE = 0xa06c0101, WORK_SUBMIT_TOKEN = 0xc36f0108,
    // our names (handles) for the objects
    H_CLIENT = 0xc1000001, H_DEVICE, H_SUBDEV, H_VASPACE, H_CHGRP, H_CTXSHARE, H_CHANNEL,
    H_COMPUTE, H_COPY_UNUSED, H_COPY, H_3D = 0x42000009,
    // registers
    DOORBELL = 0xbb0090,
    TLB_PDB = 0xb830a0, TLB_PDB_HI = 0xb830a4, TLB_INVALIDATE = 0xb830b0,
    // USERD, a channel's shared state: where the GPU has read to, and where we've written to
    USERD_GPGET = 136, USERD_GPPUT = 140, GPFIFO_ENTRIES = 4096,
};
// GPU virtual addresses. Below 256 GB: our memory, at the same address the CPU uses (see
// nv_sys_alloc). From 256 GB: our fixed buffers, then video memory as it's handed out.
// Semaphores must be below 1 TB (40 bits).
#define VA_GPFIFO  0x4000000000ull      // the channel's ring (32 KB)
#define VA_PB      0x4000020000ull      // pushbuffer (64 KB), semaphore at +0x8000
#define VA_QMD     0x4000030000ull      // launch description (QMD), its constants at +0x100,
                                        //   its "done" semaphore at +0x2000, results at +0x3000
#define VA_CODE    0x4000040000ull      // the GPU program
#define VA_GRCTX   0x4800000000ull      // graphics context buffers, 16 MB apart
#define VA_VRAM    0x5000000000ull      // video memory, handed out by nv_vram_alloc
#define SYS_LIMIT  0x4000000000ull
#define LOCAL_WINDOW  0x0000729300000000ull
#define SHARED_WINDOW 0x0000729400000000ull
#define rd nv_rd
#define wr nv_wr

typedef struct { u8 *p; u64 dev; } MEM;

static NV *nv;
static MSGQ *q;

// What has to outlive the program. NVIDIA's firmware keeps running after the program ends
// (until the laptop is turned fully off), and so do our channel, its ring, our page tables
// and the video memory map: UEFI doesn't free memory when a program ends. So that state
// lives in memory of its own, and stage 3 leaves a note (a UEFI configuration table) saying
// where; the next program to start the GPU finds it and goes straight on (nv_resume).
enum { SYS_BLOCKS = 256 };
typedef struct {
    u64 magic, bar0;
    u32 boot0, arena_used, put, token;
    MEM arena, gpfifo, userd, pb, qmd, code;
    u64 sem_seq;
    u64 vram_next, vram_limit, vram_va;         // video memory: next free, end; next free GPU address
    u64 vram_start, vram_va_start;              // the same, just after stage 3's own
    u32 nsys;                                   // our memory programs had (nv_sys_alloc), to reuse
    struct { u64 addr, size; u32 used; } sys[SYS_BLOCKS];
    u32 starts;                                 // programs that have set the GPU up (each hands back video memory)
} GPU_STATE;
static GPU_STATE *gs;
static EFI_GUID GPU_STATE_ID = { 0x3d6f1e27, 0x8a4c, 0x4b19, { 0xa2, 0x5e, 0x6c, 0x91, 0x0f, 0x47, 0xd8, 0x3b } };
#define GPU_STATE_MAGIC 0x6574617473757067ull
#define arena      (gs->arena)
#define arena_used (gs->arena_used)
#define gpfifo     (gs->gpfifo)
#define userd      (gs->userd)
#define pb         (gs->pb)
#define qmd        (gs->qmd)
#define code       (gs->code)
#define put        (gs->put)
#define token      (gs->token)
#define sem_seq    (gs->sem_seq)
#define vram_next  (gs->vram_next)
#define vram_limit (gs->vram_limit)
#define vram_va    (gs->vram_va)

static int get(MEM *m, UINTN size) {
    m->p = nv_dma_alloc(nv, size, &m->dev);
    if (!m->p) nv_val("no memory the GPU can reach, for bytes", size);
    return m->p != 0;
}

// ---------------------------------------------------------------- talking to the firmware
// Sends a message and waits (20 s) for the answer with the same function, handling any
// events that come first. The answer's body is at q->msg + 48.
static int call(u32 function, const void *body, u32 len) {
    if (!nv_rpc_send(q, function, body, len)) { nv_val("couldn't send message", function); return 0; }
    for (int ms = 0; ms < 20000; ) {
        u32 fn = nv_rpc_receive(q);
        if (!fn) { BS->Stall(1000); ms++; continue; }
        if (fn == function) {
            u32 result = *(u32 *)(q->msg + 16 + 16);
            if (result) { nv_val("  the firmware answered with an error, for message", function); nv_val("  error", result); }
            return !result;
        }
        nv_val("  (event from the firmware", fn);
        if (fn == EV_LOAD_EXEC_HS) nv_gsp_event(nv, q->msg + 16 + 32);
    }
    nv_val("no answer within 20 seconds, to message", function);
    return 0;
}

static u8 body[4096];

// Creates an object of a class, named h, under parent.
static int alloc(u32 client, u32 parent, u32 h, u32 class, const void *params, u32 size) {
    u32 *b = (u32 *)body;
    memset(body, 0, 32);
    b[0] = client; b[1] = parent; b[2] = h; b[3] = class; b[5] = size;
    if (size) memcpy(body + 32, params, size);
    if (!call(RPC_ALLOC, body, 32 + size)) { nv_val("  creating an object of class", class); return 0; }
    u32 status = *(u32 *)(q->msg + 48 + 16);
    if (status) { nv_val("  couldn't create an object of class", class); nv_val("  status", status); }
    return !status;
}

// Asks an object to do something (cmd); the answer comes back in params.
static int control(u32 client, u32 object, u32 cmd, void *params, u32 size) {
    u32 *b = (u32 *)body;
    memset(body, 0, 40);
    b[0] = client; b[1] = object; b[2] = cmd; b[4] = size;
    if (size) memcpy(body + 40, params, size);
    if (!call(RPC_CONTROL, body, 40 + size)) { nv_val("  control", cmd); return 0; }
    u32 status = *(u32 *)(q->msg + 48 + 12);
    if (status) { nv_val("  control failed", cmd); nv_val("  status", status); return 0; }
    if (size) memcpy(params, q->msg + 48 + 40, size);
    return 1;
}

// ---------------------------------------------------------------- the GPU's page tables
// Ampere's GMMU, version 2: 49-bit addresses, five levels (bits 47, 38, 29, 21, 12). The
// level at bit 21 has 16-byte entries: a 2 MB page at +0, or a pointer to a 4 KB-page table
// at +8. All the tables come from one 2 MB arena in our memory.

static u64 *table(u64 entry) {                  // the table a directory entry points to
    return (u64 *)(arena.p + ((entry >> 8) << 12) - arena.dev);
}
static u64 *new_table(u64 *entry) {
    if (arena_used >= 512) return 0;
    u64 dev = arena.dev + arena_used++ * 4096ull;
    *entry = dev >> 4 | 2 << 1 | 8;             // in coherent system memory, volatile
    return (u64 *)(arena.p + (dev - arena.dev));
}

// Maps one page (4 KB or 2 MB) at va to address pa, in video memory (aperture 0) or our
// memory (aperture 2); volatile: not cached by the GPU.
static int map(u64 va, u64 pa, int big, int aperture, int vol) {
    u64 pte = 1 | (u64)aperture << 1 | (u64)vol << 3 | pa >> 4 | 6ull << 56;
    u64 *t = (u64 *)arena.p;
    for (int shift = 47; shift > 21; shift -= 9) {
        u64 *e = &t[va >> shift & 511];
        t = *e ? table(*e) : new_table(e);
        if (!t) return 0;
    }
    u64 *dual = &t[(va >> 21 & 255) * 2];
    if (big) { if (dual[0] || dual[1]) return 0; dual[0] = pte; return 1; }
    if (dual[0] & 1) return 0;
    t = dual[1] ? table(dual[1]) : new_table(&dual[1]);
    if (!t || (t[va >> 12 & 511] && t[va >> 12 & 511] != pte)) return 0;   // (the same is fine)
    t[va >> 12 & 511] = pte;
    return 1;
}
static int map_sys(u64 va, MEM *m, UINTN size) {
    for (UINTN o = 0; o < size; o += 4096) if (!map(va + o, m->dev + o, 0, 2, 1)) return 0;
    return 1;
}

// The GPU caches page tables: tell it to forget them all.
static void tlb_invalidate(void) {
    __asm__ volatile("mfence" ::: "memory");
    wr(nv, TLB_PDB, (u32)(arena.dev >> 12) << 4 | 2);
    wr(nv, TLB_PDB_HI, (u32)(arena.dev >> 40) & 0xfffff);
    wr(nv, TLB_INVALIDATE, 0x800000c3);         // now, all address spaces, all addresses
    nv_wait(nv, TLB_INVALIDATE, 0x80000000, 0, 1000);
}

// ---------------------------------------------------------------- giving the GPU work

static u32 method(int subchannel, u32 m, u32 count) { return 2u << 28 | count << 16 | subchannel << 13 | m >> 2; }

// Puts n words of pushbuffer (at VA_PB) on the channel's ring and rings its doorbell.
void nv_submit(u64 va, u32 n);
static void submit(u32 n) { nv_submit(VA_PB, n); }

// Waits (10 s) until the GPU writes a value >= want at p.
static int wait64(volatile u64 *p, u64 want) {
    for (int i = 0; i < 1000000; i++) {         // (every 10 us: whisper waits on many small jobs)
        if (*p >= want) return 1;
        BS->Stall(10);
    }
    return 0;
}
void nv_submit(u64 va, u32 n) {
    ((u64 *)gpfifo.p)[put % GPFIFO_ENTRIES] = va | 1ull << 41 | (u64)n << 42;
    put++;
    __asm__ volatile("sfence" ::: "memory");
    *(volatile u32 *)(userd.p + USERD_GPPUT) = put % GPFIFO_ENTRIES;
    __asm__ volatile("sfence" ::: "memory");
    wr(nv, DOORBELL, token);
}
u32 nv_gpget(void) { return *(volatile u32 *)(userd.p + USERD_GPGET); }

// The GPU seems stuck: log how far it got, and every message the firmware has sent since
// (a memory fault or channel error arrives as one, with the faulting address in its body).
void nv_report_stuck(void) {
    nv_val("  how far it read (GPGET)", nv_gpget());
    nv_val("  how far we wrote (PUT)", put % GPFIFO_ENTRIES);
    nv_val("  last semaphore number we asked for", sem_seq);
    if (!q) { nv_say("  (no firmware queue to read)"); return; }
    int n = 0;
    for (u32 fn; n < 16 && (fn = nv_rpc_receive(q)); n++) {
        nv_val("  message from the firmware", fn);
        u32 len = *(u32 *)(q->msg + 16 + 8);                    // the whole message's length
        u32 *body = (u32 *)(q->msg + 48);
        u32 words = len > 32 ? (len - 32) / 4 : 0;
        if (words > 48) words = 48;
        for (u32 i = 0; i < words; i += 4) {
            char line[80], *p = line;
            for (u32 k = i; k < i + 4 && k < words; k++) {
                for (int s = 28; s >= 0; s -= 4) *p++ = "0123456789abcdef"[body[k] >> s & 15];
                *p++ = ' ';
            }
            *p = 0;
            nv_say(line);
        }
        if (fn == EV_LOAD_EXEC_HS) nv_gsp_event(nv, q->msg + 16 + 32);
    }
    if (!n) nv_say("  no messages from the firmware");
}

// Adds "write the next number to our semaphore" to a pushbuffer; returns the number.
static u64 release(u32 *w, u32 *n) {
    u64 va = VA_PB + 0x8000, v = ++sem_seq;
    w[(*n)++] = method(0, 0x005c, 5);
    w[(*n)++] = (u32)va; w[(*n)++] = (u32)(va >> 32);
    w[(*n)++] = (u32)v;  w[(*n)++] = (u32)(v >> 32);
    w[(*n)++] = 0x01100001;                     // release, 64-bit, wait for idle first
    w[(*n)++] = method(0, 0x0020, 1);
    w[(*n)++] = 0;
    return v;
}
static int run_pb(u32 *w, u32 n, const char *what) {
    u64 v = release(w, &n);
    submit(n);
    if (wait64((volatile u64 *)(pb.p + 0x8000), v)) return 1;
    nv_say(what);
    nv_val("  the GPU's read position (GPGET)", *(volatile u32 *)(userd.p + USERD_GPGET));
    return 0;
}

// ---------------------------------------------------------------- memory for programs
// Video memory: whole 2 MB pages, at increasing GPU addresses from VA_VRAM. 0 if none left.
u64 nv_vram_alloc(u64 size) {
    u64 pages = (size + 0x1fffff) >> 21, va = vram_va;
    if (!pages) pages = 1;
    if (vram_next + (pages << 21) > vram_limit) { nv_val("out of video memory, wanting bytes", size); return 0; }
    for (u64 i = 0; i < pages; i++)
        if (!map(va + (i << 21), vram_next + (i << 21), 1, 0, 0)) { nv_say("video memory: mapping failed"); return 0; }
    vram_next += pages << 21;
    vram_va += pages << 21;
    tlb_invalidate();
    return va;
}
u64 nv_vram_free(void) { return vram_limit - vram_next; }
u32 nv_starts(void) {                           // changes whenever a program takes the GPU over
    GPU_STATE *s = config_table(&GPU_STATE_ID);
    return s && s->magic == GPU_STATE_MAGIC ? s->starts : 0;
}

// Our memory, zeroed, at the same address for the CPU and the GPU, so programs can use one
// pointer for both (as llm.asm's code does). 0 if that can't be done.
u8 *nv_sys_alloc(u64 size) {
    MEM m;
    size = (size + 4095) & ~4095ull;
    int best = -1;                              // a block an earlier program had: already mapped
    for (u32 i = 0; i < gs->nsys; i++)
        if (!gs->sys[i].used && gs->sys[i].size >= size && (best < 0 || gs->sys[i].size < gs->sys[best].size)) best = (int)i;
    if (best >= 0) {
        gs->sys[best].used = 1;
        memset((void *)gs->sys[best].addr, 0, gs->sys[best].size);
        return (u8 *)gs->sys[best].addr;
    }
    if (!get(&m, size)) return 0;
    if (m.dev != (u64)m.p || m.dev + size > SYS_LIMIT) { nv_val("memory the GPU sees elsewhere, at", m.dev); return 0; }
    for (u64 o = 0; o < size; o += 4096)
        if (!map(m.dev + o, m.dev + o, 0, 2, 1)) { nv_say("our memory: mapping failed (page tables full?)"); return 0; }
    tlb_invalidate();
    if (gs->nsys < SYS_BLOCKS) { gs->sys[gs->nsys].addr = m.dev; gs->sys[gs->nsys].size = size; gs->sys[gs->nsys++].used = 1; }
    return m.p;
}

// The copy engine: size bytes from GPU address src to dst, and wait (10 s) for it. 1 if done.
int nv_copy(u64 dst, u64 src, u64 size) {
    u32 *w = (u32 *)pb.p, n = 0;
    w[n++] = method(4, 0x0400, 4);
    w[n++] = (u32)(src >> 32); w[n++] = (u32)src; w[n++] = (u32)(dst >> 32); w[n++] = (u32)dst;
    w[n++] = method(4, 0x0418, 1); w[n++] = (u32)size;
    w[n++] = method(4, 0x0300, 1); w[n++] = 0x182;          // copy, pitch to pitch
    return run_pb(w, n, "the copy engine didn't finish");
}

// ---------------------------------------------------------------- running a program
// Runs the GPU program at GPU address prog (size bytes of code) on gx x gy blocks of `threads`
// threads, with its arguments (len bytes) at c[0][0x160], and waits (10 s) for it to finish.
// smem_cfg: 0 for the usual split of the 128 KB L1, else the QMD's carveout code (llm.asm's
// batch kernels use 17: 64 KB shared). 1 if it finished. One at a time (whisper uses it).
static u64 launch_seq;
int nv_launch(u64 prog, u32 size, u32 gx, u32 gy, u32 threads, u32 regs, u32 shmem, u32 smem_cfg,
              const void *args, u32 len) {
    u32 *d = (u32 *)qmd.p;
    if (len > 0x300 - 0x160) return 0;
    nv_fill_qmd(d, prog, size, VA_QMD + 0x100, qmd.p + 0x100, regs, shmem);
    d[12] = gx; d[13] = gy; d[14] = 1;
    d[18] = threads << 16 | 0x30;
    if (smem_cfg) {
        d[17] = (d[17] & ~(0x3fu << 18)) | smem_cfg << 18;
        d[20] = (d[20] & ~(0x3fu << 17)) | smem_cfg << 17;
    }
    memcpy(qmd.p + 0x100 + 0x160, args, len);
    u64 v = ++launch_seq;                       // when done, the GPU writes v at +0x2000
    d[24] = (u32)(VA_QMD + 0x2000);
    d[25] = (u32)((VA_QMD + 0x2000) >> 32 & 0xff) | 0xa0880000;
    d[26] = (u32)v; d[27] = (u32)(v >> 32);
    __asm__ volatile("sfence" ::: "memory");
    u32 *w = (u32 *)pb.p, n = 0;
    w[n++] = method(1, 0x1698, 1); w[n++] = 0x1011;             // invalidate caches
    w[n++] = method(1, 0x02b4, 1); w[n++] = (u32)(VA_QMD >> 8); // launch this QMD
    w[n++] = method(1, 0x02c0, 1); w[n++] = 9;
    submit(n);
    if (wait64((volatile u64 *)(qmd.p + 0x2000), v)) return 1;
    nv_say("a GPU program didn't finish");
    nv_report_stuck();
    return 0;
}

// ---------------------------------------------------------------- the first GPU program
// out[tid] = tid * 3 + base, for the 256 threads of one block: Ampere (SM86) machine code,
// hand-assembled in llm.asm (data.inc, m2_sass_hello; encodings from kernels/sm86/sass_sm86.inc).
static u64 ctrl(u64 stall, u64 yield, u64 wbar, u64 rbar, u64 wait) {
    return (stall & 15) << 41 | (yield & 1) << 45 | (wbar & 7) << 46 | (rbar & 7) << 49 | (wait & 63) << 52;
}
#define ALU(st)      ctrl(st, 1, 7, 7, 0)
#define WAIT(w, st)  ctrl(st, 1, 7, 7, w)
#define WR(b, st)    ctrl(st, 1, b, 7, 0)
static u32 kernel(u64 *k) {
    u64 pt = 7ull << 12;                        // no predicate: always
    int n = 0;
    k[n++] = 0x0919 | pt | 0ull << 16;                          // S2R R0, SR_TID_X
    k[n++] = 0x21ull << 8 | WR(0, 1);
    for (int r = 2; r <= 4; r++) {                              // MOV R2..R4, c[0][0x160..0x168]
        k[n++] = 0x0624 | pt | (u64)r << 16 | 255ull << 24 | ((0x160 + (r - 2) * 4ull) >> 2) << 40;
        k[n++] = 0x078e00ff | ALU(r == 4 ? 4 : 2);
    }
    k[n++] = 0x0825 | pt | 6ull << 16 | 0ull << 24 | 4ull << 32;  // IMAD.WIDE.U32 R6, R0, 4, R2
    k[n++] = 0x078e0000 | 2 | WAIT(1, 6);
    k[n++] = 0x0824 | pt | 5ull << 16 | 0ull << 24 | 3ull << 32;  // IMAD R5, R0, 3, R4
    k[n++] = 0x078e0000 | 4 | ALU(6);
    k[n++] = 0x0986 | pt | 6ull << 24 | 5ull << 32;               // STG.E [R6], R5
    k[n++] = 0x0c101900 | 0x3f | ALU(6);
    k[n++] = 0x094d | pt;                                       // EXIT
    k[n++] = 0x03800000 | ALU(5);
    k[n++] = 0xfffffff000007947ull;                             // branch to self (end)
    k[n++] = 0x000fc0000383ffffull;
    for (int i = 0; i < 8; i++) { k[n++] = 0x7918; k[n++] = ctrl(0, 0, 7, 7, 0); }   // NOPs
    return n * 8;
}

// The QMD: how to launch a program (version 3, for compute class 0xc7c0).
void nv_fill_qmd(u32 *d, u64 prog, u32 size, u64 cbuf, u8 *cbuf_cpu, u32 regs, u32 shmem) {
    memset(d, 0, 256);
    d[4] = 0x7f; d[5] = 0x20000000; d[11] = 0x44030000;
    d[12] = d[13] = d[14] = 1;                  // grid 1 x 1 x 1
    if (shmem < 0x400) shmem = 0x400;
    d[17] = (shmem & 0x3ffff) | 9 << 18 | 0x1a << 25;
    d[18] = 0x00010030; d[19] = 0x00010001;
    d[20] = (regs & 0x1ff) << 8 | 1 | 9 << 17;
    d[23] = 1 << 27;
    d[32] = (u32)cbuf; d[33] = (u32)(cbuf >> 32 & 0x1ffff) | 0x30 << 19;   // constants: 768 bytes
    d[48] = (u32)prog; d[49] = (u32)(prog >> 32 & 0x1ffff);
    d[8] = (u32)(prog >> 8);
    u32 pages = size >> 8;
    if (!pages) pages = 1;
    if (pages > 0x1ff) pages = 0x1ff;
    d[51] = (u32)(prog >> 40 & 0x1ff) | pages << 9 | 0x86u << 24;          // SM 8.6
    *(u64 *)(cbuf_cpu + 0x18) = SHARED_WINDOW;
    *(u64 *)(cbuf_cpu + 0x20) = LOCAL_WINDOW;
    *(u64 *)(cbuf_cpu + 0x28) = 0xfffdc0;
}

// ---------------------------------------------------------------- stage 3
int nv_channel(NV *gpu, MSGQ *queue) {
    nv = gpu; q = queue;
    nv_say("-- stage 3: objects, page tables, a channel");
    u64 at;
    if (ERR(BS->AllocatePages(0, 4 /* boot services data: not ours to free */, (sizeof *gs + 4095) / 4096, &at))) { nv_say("no memory"); return 0; }
    gs = (GPU_STATE *)at;
    memset(gs, 0, sizeof *gs);

    // What the firmware knows: video memory regions, and its own object names
    static u8 info[1600];
    memset(info, 0, sizeof info);
    if (!call(RPC_GET_STATIC_INFO, info, sizeof info)) return 0;
    memcpy(info, q->msg + 48, sizeof info);
    u32 regions = *(u32 *)(info + 320);
    u32 int_client = *(u32 *)(info + 1544), int_subdev = *(u32 *)(info + 1552);
    nv_val("static info: video memory", *(u64 *)(info + 1344));
    if (regions > 16) { nv_say("static info looks wrong"); return 0; }
    u64 best = 0, best_size = 0;
    for (u32 i = 0; i < regions; i++) {
        u8 *r = info + 328 + i * 56;
        u64 base = *(u64 *)r, limit = *(u64 *)(r + 8), reserved = *(u64 *)(r + 16);
        nv_val("  memory region from", base);
        nv_val("    to", limit);
        if (limit < base || r[30] || r[31]) continue;           // protected or blacklisted
        u64 usable = limit - base + 1 - reserved;
        if (usable > best_size) { best_size = usable; best = base; }
    }
    if (!best_size) { nv_say("no usable video memory region"); return 0; }
    vram_next = ((best > 0x4000000 ? best : 0x4000000) + 0x1fffff) & ~0x1fffffull;
    vram_limit = (best + best_size) & ~0x1fffffull;
    vram_va = VA_VRAM;

    u32 mthdbuf_size = 0;
    if (!control(int_client, int_subdev, CE_MTHDBUF_SIZE, &mthdbuf_size, 4)) return 0;
    if (!mthdbuf_size) mthdbuf_size = 0x5000;
    if (mthdbuf_size > 131072) { nv_val("odd method buffer size", mthdbuf_size); return 0; }
    u32 boost[2] = { 0x52, 3600 };              // full clocks, for an hour (fine if refused)
    if (control(int_client, int_subdev, PERF_BOOST, boost, 8)) nv_say("clocks boosted");

    // Client, device, subdevice, and an address space with our own page tables
    u32 p[160];
    memset(p, 0, sizeof p); p[0] = H_CLIENT;
    if (!alloc(H_CLIENT, H_CLIENT, H_CLIENT, ROOT_CLIENT, p, 4)) return 0;
    memset(p, 0, sizeof p);
    if (!alloc(H_CLIENT, H_CLIENT, H_DEVICE, DEVICE_0, p, 56)) return 0;
    if (!alloc(H_CLIENT, H_DEVICE, H_SUBDEV, SUBDEVICE_0, p, 4)) return 0;
    p[1] = 8;                                   // its page tables are ours
    *(u64 *)&p[2] = 0x0001fffffb000000ull;      // size
    *(u64 *)&p[10] = 0x1000;                    // base
    if (!alloc(H_CLIENT, H_DEVICE, H_VASPACE, VASPACE_A, p, 56)) return 0;
    nv_say("client, device, address space: made");

    MEM mthdbuf, inst;
    if (!get(&arena, 512 * 4096) || !get(&gpfifo, 32768) || !get(&pb, 65536) || !get(&qmd, 65536) ||
        !get(&code, 65536) || !get(&inst, 4096) || !get(&userd, 4096) ||
        !get(&mthdbuf, mthdbuf_size)) return 0;
    arena_used = 1;                             // page 0: the top-level table
    if (!map_sys(VA_GPFIFO, &gpfifo, 32768) || !map_sys(VA_PB, &pb, 65536) || !map_sys(VA_QMD, &qmd, 65536) ||
        !map_sys(VA_CODE, &code, 65536)) { nv_say("page tables: mapping failed"); return 0; }
    u32 *b = (u32 *)body;                       // point the address space at them
    memset(body, 0, 48);
    b[0] = H_CLIENT; b[1] = H_DEVICE;
    *(u64 *)(body + 16) = arena.dev;
    b[6] = 4;                                   // top-level entries
    b[7] = 8 | 1;                               // all channels; tables in coherent system memory
    b[8] = H_VASPACE;
    b[10] = 1; b[11] = 0xffffffff;
    if (!call(RPC_SET_PD, body, 48)) { nv_say("setting the page directory failed"); return 0; }
    nv_val("page tables set; free video memory from", vram_next);
    nv_val("  to", vram_limit);

    memset(p, 0, sizeof p); p[3] = 1;           // a channel group, for graphics/compute
    if (!alloc(H_CLIENT, H_DEVICE, H_CHGRP, CHANNEL_GROUP_A, p, 20)) return 0;
    memset(p, 0, sizeof p); p[0] = H_VASPACE;
    if (!alloc(H_CLIENT, H_CHGRP, H_CTXSHARE, CONTEXT_SHARE_A, p, 12)) return 0;

    // The channel: its ring, instance memory, USERD and method buffer
    memset(p, 0, 376);
    u8 *c = (u8 *)p;
    *(u64 *)(c + 8) = VA_GPFIFO;
    *(u32 *)(c + 16) = GPFIFO_ENTRIES;
    *(u32 *)(c + 24) = H_CTXSHARE;
    *(u32 *)(c + 136) = 1;                      // graphics engine
    *(u64 *)(c + 152) = inst.dev;   *(u64 *)(c + 160) = 4096;  *(u32 *)(c + 168) = 1;
    *(u64 *)(c + 176) = userd.dev;  *(u64 *)(c + 184) = 512;   *(u32 *)(c + 192) = 1;
    *(u64 *)(c + 200) = inst.dev;   *(u64 *)(c + 208) = 512;   *(u32 *)(c + 216) = 1;
    *(u64 *)(c + 224) = mthdbuf.dev; *(u64 *)(c + 232) = mthdbuf_size; *(u32 *)(c + 240) = 1;
    *(u32 *)(c + 252) = 0x15;                   // privileged, no error notifier, no ECC
    if (!alloc(H_CLIENT, H_CHGRP, H_CHANNEL, CHANNEL_GPFIFO_A, p, 376)) return 0;
    if (!alloc(H_CLIENT, H_CHANNEL, H_COMPUTE, AMPERE_COMPUTE_B, 0, 0)) return 0;
    if (!alloc(H_CLIENT, H_CHANNEL, H_3D, AMPERE_B, 0, 0)) return 0;   // for the first context
    token = 0xffffffff;
    if (!control(H_CLIENT, H_CHANNEL, WORK_SUBMIT_TOKEN, &token, 4)) return 0;
    if (!alloc(H_CLIENT, H_CHANNEL, H_COPY, AMPERE_DMA_COPY_B, 0, 0)) return 0;
    nv_val("channel made; its doorbell token", token);

    // The graphics context buffers: sizes from the firmware, memory from us, mapped
    static u8 sizes[1664];
    memset(sizes, 0, sizeof sizes);
    if (!control(int_client, int_subdev, GR_CTX_BUF_INFO, sizes, sizeof sizes)) return 0;
    static u8 promote[560];
    memset(promote, 0, sizeof promote);
    *(u32 *)promote = 1;
    *(u32 *)(promote + 12) = H_CLIENT;
    *(u32 *)(promote + 16) = H_CHGRP;
    static const u8 bufs[11][3] = {             // buffer id, size index, initialize?  (main last)
        { 2, 0x10, 1 }, { 3, 0x11, 0 }, { 4, 0x12, 0 }, { 5, 0x13, 0 }, { 6, 0x14, 0 }, { 7, 0x15, 0 },
        { 8, 0x16, 1 }, { 9, 0x17, 1 }, { 10, 0x18, 1 }, { 11, 0x18, 1 }, { 0, 0x00, 1 } };
    u32 count = 0;
    u64 va = VA_GRCTX;
    for (int i = 0; i < 11; i++) {
        u32 size = *(u32 *)(sizes + bufs[i][1] * 8);
        if (!size || size == 0xffffffff) continue;
        UINTN mapped = ((UINTN)size + (bufs[i][0] ? 0x10000 : 0x200000) + 4095) & ~4095ull;
        MEM m;
        if (!get(&m, mapped) || !map_sys(va, &m, mapped)) { nv_say("context buffer: no memory or mapping"); return 0; }
        u8 *e = promote + 48 + count * 32;
        if (bufs[i][2]) { *(u64 *)e = m.dev; *(u64 *)(e + 16) = size; *(u32 *)(e + 24) = 5; e[30] = 1; }
        *(u64 *)(e + 8) = va;
        *(u16 *)(e + 28) = bufs[i][0];
        count++;
        va += 0x1000000;
    }
    *(u32 *)(promote + 40) = count;
    nv_val("context buffers", count);
    tlb_invalidate();
    if (!control(H_CLIENT, H_SUBDEV, PROMOTE_CTX, promote, sizeof promote)) return 0;
    u32 enable = 1;
    if (!control(H_CLIENT, H_CHGRP, GPFIFO_SCHEDULE, &enable, 3)) return 0;
    tlb_invalidate();
    nv_say("channel scheduled");

    u32 *w = (u32 *)pb.p, n = 0;
    put = 0; sem_seq = 0;
    *(u64 *)(pb.p + 0x8000) = 0;
    w[n++] = method(0, 0x005c, 5);              // a bare semaphore first: is the channel alive?
    w[n++] = (u32)(VA_PB + 0x8000); w[n++] = (u32)((VA_PB + 0x8000) >> 32);
    w[n++] = (u32)++sem_seq; w[n++] = 0;
    w[n++] = 0x01000001;
    submit(n);
    if (!wait64((volatile u64 *)(pb.p + 0x8000), sem_seq)) {
        nv_say("the channel never ran our first command");
        nv_val("  GPGET", *(volatile u32 *)(userd.p + USERD_GPGET));
        return 0;
    }
    nv_say("the channel runs commands");
    u64 lmem = nv_vram_alloc(16 << 20);         // the GPU programs' local memory
    if (!lmem) return 0;
    n = 0;                                      // compute engine on subchannel 1
    w[n++] = method(1, 0x0000, 1); w[n++] = AMPERE_COMPUTE_B;
    w[n++] = method(1, 0x07b0, 2); w[n++] = (u32)(LOCAL_WINDOW >> 32); w[n++] = (u32)LOCAL_WINDOW;
    w[n++] = method(1, 0x02a0, 2); w[n++] = (u32)(SHARED_WINDOW >> 32); w[n++] = (u32)SHARED_WINDOW;
    w[n++] = method(1, 0x0790, 2); w[n++] = (u32)(lmem >> 32); w[n++] = (u32)lmem;
    w[n++] = method(1, 0x02e4, 3); w[n++] = 0; w[n++] = 0x40000; w[n++] = 0xff;
    if (!run_pb(w, n, "setting up the compute engine didn't finish")) return 0;
    n = 0;                                      // copy engine on subchannel 4
    w[n++] = method(4, 0x0000, 1); w[n++] = AMPERE_DMA_COPY_B;
    if (!run_pb(w, n, "setting up the copy engine didn't finish")) return 0;
    nv_say("STAGE 3 PASSED: channel scheduled, compute and copy engines ready");
    gs->vram_start = vram_next; gs->vram_va_start = vram_va;
    gs->bar0 = nv->bar0; gs->boot0 = rd(nv, 0);
    gs->magic = GPU_STATE_MAGIC;
    gs->starts = 1;
    if (ERR(BS->InstallConfigurationTable(&GPU_STATE_ID, gs))) nv_say("(couldn't leave a note for next time: power off between runs)");
    return 1;
}

// The GPU started by an earlier program (since the laptop was turned on): 1 if it's still
// running and ready, with the video memory programs had handed back; 0 if there's no such
// GPU; -1 if there is but it doesn't answer.
int nv_resume(NV *gpu) {
    GPU_STATE *s = config_table(&GPU_STATE_ID);
    if (!s || s->magic != GPU_STATE_MAGIC || s->bar0 != gpu->bar0 || s->boot0 != nv_rd(gpu, 0)) return 0;
    gs = s; nv = gpu; q = 0;
    nv_say("the GPU is still running from last time: stages 1 to 3 are done");
    u32 *w = (u32 *)pb.p, n = 0;                // is the channel alive? a semaphore through it
    if (!run_pb(w, n, "the GPU's channel doesn't answer any more")) return -1;
    // Video memory: the last program's pages, unmapped, and handed out again from the start
    for (u64 va = gs->vram_va_start; va < vram_va; va += 1 << 21) {
        u64 *t = (u64 *)arena.p;
        for (int shift = 47; t && shift > 21; shift -= 9) { u64 e = t[va >> shift & 511]; t = e ? table(e) : 0; }
        if (t) t[(va >> 21 & 255) * 2] = 0;
    }
    vram_next = gs->vram_start; vram_va = gs->vram_va_start;
    gs->starts++;
    tlb_invalidate();
    for (u32 i = 0; i < gs->nsys; i++) gs->sys[i].used = 0;    // and our memory, to reuse
    nv_val("video memory free (bytes)", nv_vram_free());
    return 1;
}

// ---------------------------------------------------------------- stage 4
int nv_smoke(void) {
    nv_say("-- stage 4: the first GPU program");
    u64 out_va = nv_vram_alloc(1 << 21);
    if (!out_va) return 0;
    u32 *w = (u32 *)pb.p, n;

    u32 size = kernel((u64 *)code.p);
    u32 *d = (u32 *)qmd.p;
    nv_fill_qmd(d, VA_CODE, size, VA_QMD + 0x100, qmd.p + 0x100, 16, 0x400);
    d[18] = 256 << 16 | 0x30;                   // 256 threads
    *(u64 *)(qmd.p + 0x100 + 0x160) = out_va;   // the program's arguments: where, and base
    *(u32 *)(qmd.p + 0x100 + 0x168) = 0x1000;
    *(u64 *)(qmd.p + 0x2000) = 0;               // when done, the GPU writes 0xcafebabe12345678 here
    d[24] = (u32)(VA_QMD + 0x2000);
    d[25] = (u32)((VA_QMD + 0x2000) >> 32 & 0xff) | 0xa0880000;
    d[26] = 0x12345678; d[27] = 0xcafebabe;
    __asm__ volatile("sfence" ::: "memory");
    n = 0;
    w[n++] = method(1, 0x1698, 1); w[n++] = 0x1011;             // invalidate caches
    w[n++] = method(1, 0x02b4, 1); w[n++] = (u32)(VA_QMD >> 8); // launch this QMD
    w[n++] = method(1, 0x02c0, 1); w[n++] = 9;
    nv_say("launching 256 threads");
    submit(n);
    if (!wait64((volatile u64 *)(qmd.p + 0x2000), 0xcafebabe12345678ull)) {
        nv_say("the program never finished");
        nv_val("  GPGET", *(volatile u32 *)(userd.p + USERD_GPGET));
        return 0;
    }
    nv_say("the program finished; copying its results back");

    memset(qmd.p + 0x3000, 0, 1024);            // copy engine: 1 KB, video memory -> ours
    if (!nv_copy(VA_QMD + 0x3000, out_va, 1024)) return 0;

    u32 *out = (u32 *)(qmd.p + 0x3000);
    for (u32 t = 0; t < 256; t++)
        if (out[t] != t * 3 + 0x1000) {
            nv_val("wrong result for thread", t);
            nv_val("  got", out[t]);
            nv_val("  expected", t * 3 + 0x1000);
            return 0;
        }
    nv_val("out[0]", out[0]);
    nv_val("out[255]", out[255]);
    nv_say("STAGE 4 PASSED: 256 GPU threads computed the right answers");
    return 1;
}

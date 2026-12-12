// gpuchat: chat (chat.c, included below) with the AI model run on the NVIDIA GPU.
// The GPU is started by TryonOS's own driver (src/drivers/gpu/nvidia, stages 1 to 3); the
// model itself is run by llm.asm's GPU code (github.com/alesha-pro/llm.asm, MIT): its
// hand-written GPU programs and the x86 code that arranges them, assembled by NASM from
// llm.asm's own source (see the Makefile). That code was written for Linux, where it talks
// to NVIDIA's kernel driver; the functions below stand in for that driver and for the few
// Linux calls it makes. llm.asm's code uses Linux's way of calling functions (sysv_abi).
#define GPU_CHAT
#define FORWARD gpu_scores
#include "../../lib.h"
#include "../../drivers/gpu/nvidia/nvidia.h"

#ifndef CHAT_DAEMON                             // (gpuchatd builds this file too: src/bin/system/gpuchatd.c)
ABOUT("[model] [-list] [-p prompt]", "chat with an AI that runs on the NVIDIA GPU (start the laptop fully off first)")
#endif

static int gpu_start(void);
static float *gpu_scores(const int *tokens, int n, int pos, int want_scores);
#pragma clang diagnostic ignored "-Wunused-function"   // chat.c's CPU model isn't used here
#include "chat.c"

#define SYSV __attribute__((sysv_abi))

// Test (make -B build/bin/gpuchat.efi TEST=-DGPUCHAT_TEST_FAKE): no GPU needed. Video memory
// is ordinary memory, copies are memcpy, and work given to the GPU is never done, so
// llm.asm's whole set-up runs for real (reading the model, uploading it, building its chains
// of GPU programs) and a prompt and a token are "run"; the log says how far it got.
// With TEST="-DGPUCHAT_TEST_FAKE -DGPUCHAT_TEST_SPLIT", the model is split (as for a model
// too big for the GPU) even if it would fit.
#ifdef GPUCHAT_TEST_FAKE
enum { fake = 1 };
#else
enum { fake = 0 };
#endif
static u64 fake_vram;                           // video memory the fake GPU handed out
SYSV u64 sys_mmap_anon_c(u64 size);

// ---------------------------------------------------------------- the log
// What the driver says goes to /home/gpu-log.txt (saved after every line, so it survives a
// freeze), and dimly on the screen while starting.
static char logbuf[32768];
static UINTN loglen;
void nv_say(const char *s) {
#ifndef CHAT_DAEMON                             // (gpuchatd: just the log)
    con_attr(0x08); print("  %s\n", s); con_attr(0x07);
#endif
    while (*s && loglen < sizeof logbuf - 2) logbuf[loglen++] = *s++;
    if (loglen < sizeof logbuf - 1) logbuf[loglen++] = '\n';
    write_file("/home/gpu-log.txt", logbuf, loglen);
}
void nv_val(const char *label, u64 v) {
    char line[200];
    int n = 0;
    while (*label && n < 170) line[n++] = *label++;
    line[n++] = ':'; line[n++] = ' '; line[n++] = '0'; line[n++] = 'x';
    int sh = 60;
    while (sh && !(v >> sh & 15)) sh -= 4;
    for (; sh >= 0; sh -= 4) line[n++] = "0123456789abcdef"[v >> sh & 15];
    line[n] = 0;
    nv_say(line);
}

// ---------------------------------------------------------------- for llm.asm: its GPU driver
// (in llm.asm: nvrm.asm, which does the same through Linux's NVIDIA driver)
enum { ALLOC_SYSMEM = 1, ALLOC_CPU = 2 };
__attribute__((aligned(64))) u8 g_gpu[208];     // its GPU state; it reads the SM version (+196)

SYSV i64 gpu_init_c(u32 index) {
    (void)index;
    *(u32 *)(g_gpu + 192) = 0xc7c0;             // compute class: Ampere
    *(u32 *)(g_gpu + 196) = 0x86;               // GPU programs for SM 8.6
    return 0;                                   // the channel is already made (stage 3)
}
// Memory: ours (the same address for CPU and GPU), or video memory, which the CPU can't
// reach here (no BAR1 window): llm.asm then uploads through the copy engine instead.
SYSV u64 gpu_alloc_c(u64 size, u64 flags) {
    if (fake && !(flags & ALLOC_SYSMEM)) {
        if (flags & ALLOC_CPU) return 0;
        fake_vram += (size + 0x1fffff) & ~0x1fffffull;
    }
    if (fake) return sys_mmap_anon_c(size);
    if (flags & ALLOC_SYSMEM) return (u64)nv_sys_alloc(size);
    if (flags & ALLOC_CPU) return 0;
    return nv_vram_alloc(size);
}
SYSV void gpu_submit_compute_c(u64 va, u64 n) { if (!fake) nv_submit(va, (u32)n); }
SYSV void gpu_submit_copy_c(u64 va, u64 n) { if (!fake) nv_submit(va, (u32)n); }
SYSV void gpu_wait_u64_c(volatile u64 *p, u64 want) {
    if (fake) return;
    u64 t0 = time_us();
    int said = 0;
    for (u64 i = 0; *p < want; i++) {
        __asm__ volatile("pause");
        if (said < 2 && !(i & 0xfffff) && time_us() - t0 > (said ? 60000000u : 20000000u)) {
            nv_say(said ? "still not finished after 60 seconds" : "the GPU hasn't finished after 20 seconds (still waiting; power off to give up)");
            nv_val("  waiting for semaphore value", want);
            nv_val("  it holds", *p);
            nv_val("  at", (u64)p);
            nv_report_stuck();
            said++;
        }
    }
}
SYSV void gpu_dma_copy_c(u64 dst, u64 src, u64 size) {
    if (fake) { memcpy((void *)dst, (void *)src, size); return; }
    if (!nv_copy(dst, src, size)) nv_val("  copying bytes", size);
}
SYSV void gpu_fill_qmd_base_c(u32 *qmd, u64 prog, u64 size, u64 cbuf0, u32 regs, u32 shmem) {
    nv_fill_qmd(qmd, prog, (u32)size, cbuf0, (u8 *)cbuf0, regs, shmem);
}
SYSV void sys_write_str_c(const char *s) { nv_say(s); }
SYSV void sys_print_hex64_c(u64 v) { nv_val("llm.asm", v); }

// ---------------------------------------------------------------- for llm.asm: Linux calls
// It opens, measures and maps the model file: here it's already in memory (chat.c's file).
SYSV i64 sys_openat_ro_c(const char *path) { (void)path; return 3; }
SYSV i64 sys_close_c(i64 fd) { (void)fd; return 0; }
static const u8 *gpu_file;                     // the model file as llm.asm sees it (see gpu_start)
static u64 gpu_file_size;
SYSV i64 sys_fstat_c(i64 fd, u8 *st) { (void)fd; *(u64 *)(st + 48) = gpu_file_size; return 0; }
SYSV u64 sys_mmap_file_c(u64 size, i64 fd) { (void)size; (void)fd; return (u64)gpu_file; }
SYSV u64 sys_mmap_anon_c(u64 size) {                // zeroed memory (freed when gpuchat ends)
    u8 *a = alloc_big(size);
    if (!a) return (u64)-12;
    memset(a, 0, (size + 4095) & ~4095ull);
    return (u64)a;
}
SYSV i64 sys_munmap_c(u64 a, u64 size) { (void)size; free_big((void *)a); return 0; }
SYSV int gg_tokenizer_init_c(void) { return 0; }   // chat.c has its own tokenizer
SYSV int str_eq_c(void) { return 0; }             // for llm.asm's command line: not used
SYSV int parse_f32_c(void) { return 0; }

// llm.asm was written for its own GPU driver and for Linux system calls, which change no
// register but rax, and it relies on that: it keeps values in r8-r11 across these calls
// (e.g. the semaphore's address in r9 across gpu_submit_compute). C functions may change
// those registers, so llm.asm calls each one through this: save every register it might
// rely on (and xmm0-15), call the C version (name_c), restore, return with rax as it left.
// (Found 2026-12-10: after nv_submit changed, r9 came back as 0x144 and gpuchat waited on
// address 0x144 forever.)
#define KEEP_REGS(name) __asm__(".text\n.globl " #name "\n" #name ":\n"                       \
    "push %rcx\npush %rdx\npush %rsi\npush %rdi\npush %r8\npush %r9\npush %r10\npush %r11\n" \
    "push %rbp\nmov %rsp, %rbp\nand $-16, %rsp\nsub $256, %rsp\n"                          \
    "movdqa %xmm0, 0(%rsp)\nmovdqa %xmm1, 16(%rsp)\nmovdqa %xmm2, 32(%rsp)\nmovdqa %xmm3, 48(%rsp)\n"         \
    "movdqa %xmm4, 64(%rsp)\nmovdqa %xmm5, 80(%rsp)\nmovdqa %xmm6, 96(%rsp)\nmovdqa %xmm7, 112(%rsp)\n"       \
    "movdqa %xmm8, 128(%rsp)\nmovdqa %xmm9, 144(%rsp)\nmovdqa %xmm10, 160(%rsp)\nmovdqa %xmm11, 176(%rsp)\n"  \
    "movdqa %xmm12, 192(%rsp)\nmovdqa %xmm13, 208(%rsp)\nmovdqa %xmm14, 224(%rsp)\nmovdqa %xmm15, 240(%rsp)\n" \
    "call " #name "_c\n"                                                                      \
    "movdqa 0(%rsp), %xmm0\nmovdqa 16(%rsp), %xmm1\nmovdqa 32(%rsp), %xmm2\nmovdqa 48(%rsp), %xmm3\n"         \
    "movdqa 64(%rsp), %xmm4\nmovdqa 80(%rsp), %xmm5\nmovdqa 96(%rsp), %xmm6\nmovdqa 112(%rsp), %xmm7\n"       \
    "movdqa 128(%rsp), %xmm8\nmovdqa 144(%rsp), %xmm9\nmovdqa 160(%rsp), %xmm10\nmovdqa 176(%rsp), %xmm11\n"  \
    "movdqa 192(%rsp), %xmm12\nmovdqa 208(%rsp), %xmm13\nmovdqa 224(%rsp), %xmm14\nmovdqa 240(%rsp), %xmm15\n" \
    "mov %rbp, %rsp\npop %rbp\n"                                                              \
    "pop %r11\npop %r10\npop %r9\npop %r8\npop %rdi\npop %rsi\npop %rdx\npop %rcx\nret\n");
KEEP_REGS(gpu_init) KEEP_REGS(gpu_alloc) KEEP_REGS(gpu_submit_compute) KEEP_REGS(gpu_submit_copy)
KEEP_REGS(gpu_wait_u64) KEEP_REGS(gpu_dma_copy) KEEP_REGS(gpu_fill_qmd_base) KEEP_REGS(sys_write_str)
KEEP_REGS(sys_print_hex64) KEEP_REGS(sys_openat_ro) KEEP_REGS(sys_close) KEEP_REGS(sys_fstat)
KEEP_REGS(sys_mmap_file) KEEP_REGS(sys_mmap_anon) KEEP_REGS(sys_munmap) KEEP_REGS(gg_tokenizer_init)
KEEP_REGS(str_eq) KEEP_REGS(parse_f32)
SYSV void gpu_dma_copy(u64 dst, u64 src, u64 size);   // for the C code below
SYSV u64 sys_mmap_anon(u64 size);

// llm.asm's model code (gpu_model.asm)
SYSV i64 gpu_model_init(const char *path, u64 max_seq, u32 gpu);
SYSV u32 gpu_forward(u32 token, u32 pos, u32 want_logits);
SYSV u32 gpu_prefill_batch(const u32 *tokens, u64 n, u64 pos, u32 want_logits);
SYSV void gpu_read_logits(float *out);
extern u8 g_gmod[];                             // its state: +8 the embedding table, +152 X, +304 PX
extern u32 kv_fp16;                             // 1: the KV cache in 16-bit numbers

// ---------------------------------------------------------------- the model file's layout
// GGUF: "GGUF", version, how many tensors and settings; the settings (name, type, value);
// the tensors (name, dimensions, number format, offset); then, aligned, the numbers.
typedef struct { const char *name; u32 len, ndims; u64 dims[4]; u32 type; u64 off; } TINFO;
static TINFO *tinfo;
static u32 tcount;
static u64 nsettings, data_at;                  // data_at: where the numbers start in the file
static const u8 *settings_at, *settings_end;
enum { T_F32 = 0, T_F16 = 1, T_Q8_0 = 8, T_Q4_K = 12, T_Q6_K = 14 };

static u64 g64(const u8 **p) { u64 v; memcpy(&v, *p, 8); *p += 8; return v; }
static u32 g32(const u8 **p) { u32 v; memcpy(&v, *p, 4); *p += 4; return v; }
static void gskip(const u8 **p, u32 type) {
    static const u8 size[13] = { 1, 1, 2, 2, 4, 4, 4, 1, 0, 0, 8, 8, 8 };
    if (type == 8) { u64 n = g64(p); *p += n; }
    else if (type == 9) {
        u32 et = g32(p);
        u64 n = g64(p);
        if (et == 8 || et == 9) for (u64 i = 0; i < n; i++) gskip(p, et);
        else *p += n * size[et];
    } else *p += size[type < 13 ? type : 0];
}
static int name_is(const TINFO *t, const char *s) { return t->len == (u32)slen(s) && memeq(t->name, s, t->len); }
static int layer_of(const TINFO *t) {          // blk.N.something -> N, else -1
    if (t->len < 6 || !memeq(t->name, "blk.", 4)) return -1;
    int n = 0;
    for (u32 i = 4; i < t->len && t->name[i] != '.'; i++) n = n * 10 + t->name[i] - '0';
    return n;
}
static void scan_model(void) {
    const u8 *p = file + 8;
    tcount = (u32)g64(&p);
    nsettings = g64(&p);
    settings_at = p;
    for (u64 i = 0; i < nsettings; i++) { u64 n = g64(&p); p += n; gskip(&p, g32(&p)); }
    settings_end = p;
    tinfo = malloc(tcount * sizeof *tinfo);
    for (u32 i = 0; i < tcount; i++) {
        TINFO *t = &tinfo[i];
        t->len = (u32)g64(&p); t->name = (const char *)p; p += t->len;
        t->ndims = g32(&p);
        for (u32 d = 0; d < t->ndims && d < 4; d++) t->dims[d] = g64(&p);
        t->type = g32(&p);
        t->off = g64(&p);
    }
    data_at = ((u64)(p - file) + 31) & ~31ull;  // (Qwen's files keep the usual alignment, 32)
}
// Bytes a tensor takes in video memory, in llm.asm's layout (gguf_loader.asm, plan).
static u64 vram_bytes(const TINFO *t) {
    u64 cols = t->dims[0], rows = t->ndims > 1 ? t->dims[1] : 1;
    if (t->ndims == 1) return cols * 4;
    if (t->type == T_Q4_K) return rows * (cols / 256 * 160);
    if (t->type == T_Q6_K) return rows * ((cols / 256 * 210 + 31) & ~31ull);
    return rows * (cols / 32 * 34);             // Q8_0, and F16/F32 turned into Q8_0
}
// Video memory llm.asm needs besides the weights (gpu_model.asm, gpu_model_init), for
// `layers` layers of KV cache and a vocabulary of `vocab`, plus room for rounding.
static u64 vram_extra(int layers, int vocab, int kv16) {
    u64 dim = cfg.dim, q = (u64)cfg.heads * cfg.head_dim, kv = (u64)cfg.kv_heads * cfg.head_dim, h = cfg.hidden;
    u64 maxk = h > dim ? h : dim;
    if (q > maxk) maxk = q;
    u64 cache = (u64)layers * ctx * kv * 2 * (kv16 ? 2 : 4);
    u64 prefill = 512 * (dim * 4 + (q + 2 * kv) * 4 + (q > dim ? q : dim) * 4 + 2 * h * 4 + maxk + maxk / 8 + maxk * 2);
    u64 acts = ((dim + q + kv + h) * 2 + vocab) * 4;
    return cache + prefill + acts + (80ull << 20);  // code, rope tables, scratch, 2 MB pages
}

// ---------------------------------------------------------------- a model too big for the GPU
// The GPU gets a stand-in GGUF: the same settings and tensors, but only layers 0..gpu_layers-1, a
// vocabulary of 512 and an embedding table of 512 rows, which we fill before each call with
// the rows of the tokens being read (as tokens 0, 1, 2 ...): the real 151,936-row table would
// take 620 MB of video memory. It's a few MB, placed below the real file in memory, and its
// tensors' offsets reach up into the real file, so the weights aren't copied.
enum { SPLIT_VOCAB = 512 };
static int gpu_layers;                          // the GPU runs layers 0..gpu_layers-1; 0: all
static u8 *xfer;                                // ours and the GPU's: embedding rows, then x
static u64 emb_va, emb_row;                     // the GPU's embedding table, and its row size
static const u8 *emb_src;                       // the real one (Q8_0), in the file

static u8 *put64(u8 *w, u64 v) { memcpy(w, &v, 8); return w + 8; }
static u8 *put32(u8 *w, u32 v) { memcpy(w, &v, 4); return w + 4; }
static int key_is(const u8 *k, u64 n, const char *s) { return n == (u64)slen(s) && memeq(k, s, n); }
static int key_ends(const u8 *k, u64 n, const char *s) { u64 m = slen(s); return n >= m && memeq(k + n - m, s, m); }

static int make_standin(void) {
    UINTN cap = (UINTN)(settings_end - settings_at) + tcount * 160ull + 65536;
    u8 *s = alloc_big_below(cap, (u64)file), *w = s;   // below the file: offsets must be positive
    if (!s) { nv_say("no memory below the model for the stand-in GGUF"); return 0; }
    u32 kept = 0;
    for (u32 i = 0; i < tcount; i++) {
        int l = layer_of(&tinfo[i]);
        kept += l >= 0 ? l < gpu_layers : name_is(&tinfo[i], "token_embd.weight") || name_is(&tinfo[i], "output_norm.weight");
    }
    w = put32(w, 0x46554747); w = put32(w, 3); w = put64(w, kept); w = put64(w, nsettings);
    const u8 *p = settings_at;
    for (u64 i = 0; i < nsettings; i++) {
        const u8 *start = p;
        u64 n = g64(&p);
        const u8 *key = p;
        p += n;
        u32 type = g32(&p);
        gskip(&p, type);
        u8 *kw = w;                             // the name, then a new value, or the old one
        w = put64(w, n); memcpy(w, key, n); w += n;
        if (key_is(key, n, "tokenizer.ggml.tokens") || key_is(key, n, "tokenizer.ggml.merges")) {
            int count = key_is(key, n, "tokenizer.ggml.tokens") ? SPLIT_VOCAB : 0;
            w = put32(w, 9); w = put32(w, 8); w = put64(w, count);
            for (int j = 0; j < count; j++) w = put64(w, 0);       // empty strings
        } else if (key_is(key, n, "tokenizer.ggml.token_type")) {
            w = put32(w, 9); w = put32(w, 5); w = put64(w, SPLIT_VOCAB);
            memset(w, 0, SPLIT_VOCAB * 4); w += SPLIT_VOCAB * 4;
        } else if (key_ends(key, n, ".block_count")) {
            w = put32(w, 4); w = put32(w, gpu_layers);
        } else if (key_is(key, n, "tokenizer.ggml.eos_token_id") || key_is(key, n, "tokenizer.ggml.bos_token_id")) {
            w = put32(w, 4); w = put32(w, 0);
        } else {
            w = kw; memcpy(w, start, p - start); w += p - start;
        }
    }
    u8 *offsets[1024];
    u32 no = 0;
    const TINFO *found[1024];
    for (u32 i = 0; i < tcount && no < 1024; i++) {
        const TINFO *t = &tinfo[i];
        int l = layer_of(t), emb = name_is(t, "token_embd.weight");
        if (l >= 0 ? l >= gpu_layers : !emb && !name_is(t, "output_norm.weight")) continue;
        w = put64(w, t->len); memcpy(w, t->name, t->len); w += t->len;
        w = put32(w, t->ndims);
        for (u32 d = 0; d < t->ndims; d++) w = put64(w, emb && d == 1 ? SPLIT_VOCAB : t->dims[d]);
        w = put32(w, t->type);
        offsets[no] = w; found[no++] = t;
        w = put64(w, 0);
        if (emb) emb_src = file + data_at + t->off;
    }
    u8 *data = s + (((u64)(w - s) + 31) & ~31ull);
    if ((u64)(w - s) > cap) { nv_say("stand-in GGUF: too big"); return 0; }
    for (u32 i = 0; i < no; i++) put64(offsets[i], (u64)(file + data_at + found[i]->off - data));
    gpu_file = s;
    gpu_file_size = (u64)(file + total - s);
    return 1;
}

// A Q8_0 row (blocks of: 16-bit scale, 32 bytes) in llm.asm's layout: the bytes, then the
// scales (gguf_loader.asm, pack_q8_row).
static void pack_q8(u8 *out, const u8 *in, int cols) {
    for (int b = 0; b < cols / 32; b++) {
        memcpy(out + b * 32, in + b * 34 + 2, 32);
        memcpy(out + cols + b * 2, in + b * 34, 2);
    }
}

// ---------------------------------------------------------------- gpuchat
// Fits the model to the GPU's memory: all of it (with the KV cache in 32 or 16-bit numbers),
// or its first layers, the rest on the CPU. 0 if not even one layer fits.
static int plan(u64 free) {
    u64 all = 0, layer = 0, outside = 0;
    for (u32 i = 0; i < tcount; i++) {
        int l = layer_of(&tinfo[i]);
        u64 b = vram_bytes(&tinfo[i]);
        all += b;
        if (l == 0) layer += b;
        else if (l < 0 && !name_is(&tinfo[i], "output.weight") && !name_is(&tinfo[i], "token_embd.weight")) outside += b;
    }
    gpu_layers = 0;
    int force = 0;
#ifdef GPUCHAT_TEST_SPLIT
    force = 1;
#endif
    if (!force && all + vram_extra(cfg.layers, cfg.vocab, 0) <= free) { kv_fp16 = 0; return 1; }
    if (!force && all + vram_extra(cfg.layers, cfg.vocab, 1) <= free) { kv_fp16 = 1; return 1; }
    kv_fp16 = 1;
    u64 fixed = outside + SPLIT_VOCAB * (u64)(cfg.dim / 32 * 34) + vram_extra(0, SPLIT_VOCAB, 1);
    u64 per = layer + (u64)ctx * cfg.kv_heads * cfg.head_dim * 2 * 2;
    gpu_layers = fixed < free ? (int)((free - fixed) / per) : 0;
    if (force) gpu_layers = cfg.layers / 2;
    if (gpu_layers >= cfg.layers) gpu_layers = cfg.layers - 1;
    return gpu_layers > 0;
}

static int gpu_start(void) {
    con_attr(0x0f); print("Starting the NVIDIA GPU (log: /home/gpu-log.txt)\n"); con_attr(0x07);
    nv_say("TryonOS gpuchat");
    static NV nv;
    static MSGQ q;
    if (!fake && (!nv_open(&nv) || !nv_start(&nv, &q))) {
        print("gpuchat: the GPU didn't start (see /home/gpu-log.txt). Turn the laptop fully off and on before trying again.\n");
        return 0;
    }
    enable_avx2();                              // llm.asm's math uses AVX
    scan_model();
    u64 free = fake ? 0xebc00000ull : nv_vram_free();
    if (!plan(free)) {
        print("gpuchat: not even one layer of this model fits in the GPU's memory (try -c 1024)\n");
        return 0;
    }
    gpu_file = file; gpu_file_size = total;
    if (gpu_layers) {
        int q8 = 0;
        for (u32 i = 0; i < tcount; i++) if (name_is(&tinfo[i], "token_embd.weight")) q8 = tinfo[i].type == T_Q8_0;
        if (!q8) { print("gpuchat: this model is too big for the GPU, and splitting it needs a Q8_0 model\n"); return 0; }
        // the CPU's half (chat.c), as chat would set it up
        if (!find_weights()) { print("gpuchat: the CPU can't read this model's layers (%s): it needs Q8_0\n", missing); return 0; }
        if (!make_buffers()) { print("gpuchat: not enough memory for a %d-token conversation (try -c 2048)\n", ctx); return 0; }
        if (!make_standin()) return 0;
        cpu_from = gpu_layers;
        nv_val("too big for the GPU: layers on the GPU", gpu_layers);
        nv_val("  on the CPU", cfg.layers - gpu_layers);
    } else {
        logits = malloc((u64)cfg.vocab * 4);
        if (!logits) { print("gpuchat: no memory\n"); return 0; }
        nv_say(kv_fp16 ? "all of the model on the GPU (KV cache in 16-bit numbers)" : "all of the model on the GPU");
    }
    nv_say("-- stage 5: llm.asm's model code: loading the model into video memory");
    i64 e = gpu_model_init(model_path, ctx, 0);
    if (e) {
        nv_val("gpu_model_init failed, error (negative)", (u64)-e);
        print("gpuchat: llm.asm's model code couldn't load the model (see /home/gpu-log.txt)%s\n",
              e == -200 ? ": out of video memory, try -c 2048" : "");
        return 0;
    }
    if (gpu_layers) {
        emb_va = *(u64 *)(g_gmod + 8);
        emb_row = (u64)cfg.dim / 32 * 34;
        u64 need = (u64)BATCH * cfg.dim * 4;
        xfer = fake ? (u8 *)sys_mmap_anon(need) : nv_sys_alloc(need);
        if (!xfer) { print("gpuchat: no memory\n"); return 0; }
    }
    if (fake) {
        static const int prompt[5] = { 151644, 872, 198, 9707, 151645 };   // <|im_start|>user\nHello<|im_end|>
        nv_val("fake GPU: model code set up; vocabulary", cfg.vocab);
        nv_val("  video memory it took (MB)", fake_vram >> 20);
        nv_val("  layers on the GPU (0 = all)", gpu_layers);
        nv_val("  KV cache in 16-bit numbers", kv_fp16);
        gpu_scores(prompt, 5, 0, 1);
        nv_say("fake GPU: read a 5-token prompt");
        if (gpu_layers) {                            // the GPU's embedding rows: token 9707 is row 3
            static u8 want[8192];
            pack_q8(want, emb_src + 9707ull * emb_row, cfg.dim);
            nv_say(memeq((u8 *)emb_va + 3 * emb_row, want, emb_row) ? "  embedding rows: right" : "  embedding rows: WRONG");
        }
        float *s = gpu_scores(prompt, 1, 5, 1);
        nv_say(s ? "fake GPU: read one more token; test done" : "fake GPU: no scores");
        return 0;
    }
    nv_val("model loaded; video memory left (bytes)", nv_vram_free());
    return 1;
}

// Reads n tokens, the first at position pos; returns the scores for the next token if asked.
static int cpu_only;                            // gpuchatd, when the GPU wouldn't start: chat.c's CPU model
static float *gpu_scores(const int *tokens, int n, int pos, int want_scores) {
    if (cpu_only) return forward(tokens, n, pos, want_scores);
    if (gpu_layers) {                                // the GPU's layers, then the CPU's (chat.c)
        static u32 ids[BATCH];
        for (int i = 0; i < n; i++) { pack_q8(xfer + i * emb_row, emb_src + (u64)tokens[i] * emb_row, cfg.dim); ids[i] = i; }
        gpu_dma_copy(emb_va, (u64)xfer, n * emb_row);
        u32 r = n == 1 ? gpu_forward(0, (u32)pos, 0) : gpu_prefill_batch(ids, (u64)n, (u64)pos, 0);
        if (r == 0xffffffff) { nv_val("the GPU model refused tokens at position", (u64)pos); return 0; }
        gpu_dma_copy((u64)xfer, *(u64 *)(g_gmod + (n == 1 ? 152 : 304)), (u64)n * cfg.dim * 4);   // X or PX
        memcpy(x, xfer, (u64)n * cfg.dim * 4);
        return forward(tokens, n, pos, want_scores);
    }
    u32 r = n == 1 ? gpu_forward((u32)tokens[0], (u32)pos, (u32)want_scores)
                   : gpu_prefill_batch((const u32 *)tokens, (u64)n, (u64)pos, (u32)want_scores);
    if (r == 0xffffffff) { nv_val("the GPU model refused tokens at position", (u64)pos); return 0; }
    if (!want_scores) return 0;
    gpu_read_logits(logits);
    return logits;
}

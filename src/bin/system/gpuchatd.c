// gpuchatd: keeps a chat model (4b unless told otherwise) ready on the NVIDIA GPU for "hey
// paddy". TryonOS starts it at boot when wake is on and wake ai is gpuchat, and wake on starts it.
// Like chatd it's a UEFI driver that stays in memory and returns at once; a timer reads the model
// file into memory in the background (256 KB, then 5 ms for everything else, and so on: the slow
// part, from the stick). Starting the GPU and putting the model on it takes a few seconds and has
// to be done from the shell: the shell does it (prepare) when it's waiting at its prompt.
//
// Every program that uses the GPU hands its video memory back first (nv_resume), so after
// gpuchat or whisper -gpu the model has to go on again: the shell does that the same way. gpuchat
// borrows the file from here, so it doesn't read it from the stick again either.
//
// The GPU only starts once per power-on, from fully off. If it won't, the model runs on the CPU
// (chat.c's own code), slower.
//   gpuchatd                how it's doing
//   gpuchatd -m 8b          another model (only when it starts; it must fit on the GPU)
#include "../../lib.h"
ABOUT("[-m model]", "keep a chat model ready on the NVIDIA GPU for hey paddy (wake on starts it)")

// Memory that stays: alloc_big would put it in the list of blocks freed when a program ends.
// (Listed so service stop gpuchatd can free them, unless the model went on the GPU.)
static struct { u64 addr, pages; } blocks[1024];
static void *cd_alloc(u64 n) {
    u64 addr;
    UINTN pages = (UINTN)((n + 4095) / 4096);
    if (ERR(BS->AllocatePages(0, 4 /* EfiBootServicesData */, pages, &addr))) return 0;
    for (int i = 0; i < 1024; i++) if (!blocks[i].addr) { blocks[i].addr = addr; blocks[i].pages = pages; break; }
    return (void *)addr;
}
static void cd_free(void *p) { (void)p; }       // (llm.asm's munmap: kept, it's set up again the same)
#define alloc_big(n) cd_alloc(n)
#define free_big(p) cd_free(p)
#define CHAT_DAEMON
#pragma clang diagnostic ignored "-Wunused-function"      // (chat's menus, -list ... aren't used here)
#pragma clang diagnostic ignored "-Wunused-variable"
#include "../apps/gpuchat.c"

FILE *open_abs(const char *path);              // (lib.c)

static int status;                              // 0 reading, 2 read (the GPU next), 1 ready, -1 failed
static char want[64] = "4b";
static FILE *mf;
static u64 mread;
static u32 ours;                                // nv_starts() when the model went on the GPU
static EFI_EVENT timer;
static void again(void) { ((EFI_STATUS (*)(EFI_EVENT, u32, u64))BS->SetTimer)(timer, 2, 50000); }    // in 5 ms

static void tick(EFI_EVENT e, void *context) {
    (void)e; (void)context;
    if (status) return;
    UINTN n = total - mread > (256 << 10) ? (256 << 10) : (UINTN)(total - mread);
    if (n && (ERR(mf->Read(mf, &n, file + mread)) || !n)) { mf->Close(mf); status = -1; return; }
    mread += n;
    if (mread < total) { again(); return; }
    mf->Close(mf);
    file_end = file + total;
    init_f16();
    if (read_header()) { status = -1; return; }
    ctx = 4096;                                 // as gpuchat: for 4b that means the KV cache in 16-bit numbers,
                                                // the way gpuchat runs it (2048 picked 32-bit, untried with Q4_K)
    if (cfg.max_ctx && ctx > cfg.max_ctx) ctx = cfg.max_ctx;
    init_tokenizer();
    hist = cd_alloc((u64)ctx * sizeof *hist);
    status = hist ? 2 : -1;
}

// From the shell: the GPU started (or found running) and the model put on it
// Quietly (what starting the GPU says goes to /home/gpu-log.txt); only a failure is shown, on
// lines of its own.
static int svc_prepare(void) {
    if (status != 2) return status;
    if (!cpu_only) {
        static char said[4096];
        capture_begin(said, sizeof said, 1);
        int ok = gpu_start();
        capture_end();
        if (ok) { ours = nv_starts(); status = 1; kept = 0; return 1; }   // (the instructions are read again)
        cpu_only = 1;                           // no GPU this time: chat.c's model on the CPU
        con_attr(0x08);
        print("\nhey paddy: the GPU didn't start (turn the laptop fully off and on for it): %s runs on the CPU, slower\n", want);
        con_attr(0x07);
        avx2 = enable_avx2();
        if (!find_weights() || !make_buffers()) { status = -1; print("hey paddy: %s can't run on the CPU either\n", want); return -1; }
    }
    status = 1; kept = 0;
    return 1;
}
static int svc_state(int *pct) {
    if (pct) *pct = total ? (int)(mread * 100 / total) : 0;
    if (status == 1 && !cpu_only && nv_starts() != ours) status = 2;   // another program had the GPU since
    return status;
}
// For ps and service (lib.h's services). Once the model has been on the GPU, its memory is
// kept when stopped: the GPU's own setup may still point into it.
static int list_state(int *pct) { int s = svc_state(pct); return s == 2 ? 1 : s; }
static u64 list_mem(void) {
    u64 n = 0;
    for (int i = 0; i < 1024; i++) if (blocks[i].addr) n += blocks[i].pages * 4096;
    return n;
}
static void quit(void) {                        // service stop gpuchatd
    UINTN old = BS->RaiseTPL(8);
    BS->CloseEvent(timer);
    BS->InstallConfigurationTable(&GPUCHAT_SERVICE_ID, 0);
    if (status == 0 && mf) mf->Close(mf);
    if (!ours)
        for (int i = 0; i < 1024; i++) if (blocks[i].addr) { BS->FreePages(blocks[i].addr, blocks[i].pages); blocks[i].addr = 0; }
    status = -1;
    BS->RestoreTPL(old);
}
static const char *svc_model(void) { return want; }
static int svc_on_gpu(void) { return svc_state(0) == 1 && !cpu_only; }
static const u8 *svc_file(u64 *size, const char **path) {
    if (status != 1 && status != 2) return 0;
    *size = total; *path = model_path;
    return file;
}
static int svc_ask(const char *text, char *out, int max, int speak) {
    if (svc_state(0) == 2) svc_prepare();
    if (status != 1) return -1;
    cores = cores_start();
    cores_stop();
    if (!kept) { make_paddy(); pos = 0; feed(instructions, 1, 0); kept = pos; }   // the instructions: read once
    pos = kept; full = 0; forgot = 0;           // then a new conversation each time
    static char q[2200];
    paddy_question(text, q, sizeof q);
    spoken_replies = speak;                     // with voiced: each sentence spoken as it's written
    turn(q);
    const char *r = reply;
    while (*r == ' ' || *r == '\n') r++;
    int len = slen(r) < max - 1 ? slen(r) : max - 1;
    memcpy(out, r, (UINTN)len);
    out[len] = 0;
    return len;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char a[200], *w[8];
    int boot = 0;
    scpy(a, args);
    int nw = split(a, w, 8);
    for (int i = 0; i < nw; i++) {
        if (seq(w[i], "-boot")) boot = 1;
        else if (seq(w[i], "-m") && i + 1 < nw && slen(w[i + 1]) < 60) scpy(want, w[++i]);
    }
    CHAT_SERVICE *cs = config_table(&GPUCHAT_SERVICE_ID);
    if (cs && cs->magic == CHAT_SERVICE_MAGIC) {                     // already running: say how it's doing
        int pct, s = cs->state(&pct);
        if (!boot) {
            if (s == 1) print("gpuchatd: %s is ready\n", cs->model());
            else if (s == 2) print("gpuchatd: %s is read; it goes on the GPU when the shell is next waiting\n", cs->model());
            else if (s == 0) print("gpuchatd: reading %s (%d%%)\n", cs->model(), pct);
            else print("gpuchatd: %s didn't load (see /home/gpu-log.txt)\n", cs->model());
        }
        return 1;
    }
    int parts = find_model(want);
    if (parts != 1) {
        if (!boot) print(parts ? "gpuchatd: %s is in parts: gpuchatd only takes a model in one file\n" : "gpuchatd: no model called %s in /models\n", want);
        return 1;
    }
    total = (u64)file_size_abs(model_path);
    file = cd_alloc(total);
    if (!file || !(mf = open_abs(model_path))) { if (!boot) print("gpuchatd: not enough memory for %s\n", model_path); return 1; }
    static CHAT_SERVICE service = { CHAT_SERVICE_MAGIC, svc_state, svc_model, svc_ask, svc_prepare, svc_file, svc_on_gpu };
    if (ERR(BS->CreateEvent(0x80000200 /* timer, notify */, 8 /* TPL_CALLBACK */, (void *)tick, 0, &timer))) return 1;
    if (ERR(BS->InstallConfigurationTable(&GPUCHAT_SERVICE_ID, &service))) return 1;
    service_add("gpuchatd", want, list_state, quit, list_mem);
    again();
    if (!boot) print("gpuchatd: reading %s in the background\n", model_path);
    return 0;
}

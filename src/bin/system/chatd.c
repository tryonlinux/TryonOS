// chatd: keeps chat's model loaded on the CPU (0.6b unless told otherwise), so "hey paddy" gets
// an answer at once. TryonOS starts it at boot when wake is on (and wake ai is chat), and wake on
// starts it. Like whisperd it's a UEFI driver that stays in memory, returns at once, and reads the
// model in the background: a timer reads 256 KB, lets everything else run for 5 ms, and so on.
// The shell hands it what was said (CHAT_SERVICE in lib.h); that runs chat's own code
// (src/bin/apps/chat.c, built a second time here, with chat -paddy's instructions) on every core,
// and the answer appears on the screen as it's written.
//   chatd                 how it's doing
//   chatd -m 4b           another model (only when it starts)
#include "../../lib.h"
ABOUT("[-m model]", "keep chat's model loaded for hey paddy (wake on starts it)")

// Memory that stays: chat's alloc_big would put it in the list of blocks freed when a program
// ends, and the next program to end would free the model with it.
// (chat never frees what it allocates; they're listed so service stop chatd can.)
static struct { u64 addr, pages; } blocks[1024];
static void *cd_alloc(u64 n) {
    u64 addr;
    UINTN pages = (UINTN)((n + 4095) / 4096);
    if (ERR(BS->AllocatePages(0, 4 /* EfiBootServicesData */, pages, &addr))) return 0;
    for (int i = 0; i < 1024; i++) if (!blocks[i].addr) { blocks[i].addr = addr; blocks[i].pages = pages; break; }
    return (void *)addr;
}
#define alloc_big(n) cd_alloc(n)
#define CHAT_DAEMON
#pragma clang diagnostic ignored "-Wunused-function"      // (chat's menus, -list ... aren't used here)
#pragma clang diagnostic ignored "-Wunused-variable"
#include "../apps/chat.c"

FILE *open_abs(const char *path);              // (lib.c)

static int status;                              // 0 loading, 1 ready, -1 failed
static char want[64] = "0.6b";
static FILE *mf;
static u64 mread;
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
    ctx = 2048;                                 // one question and its answer, with room to spare
    if (cfg.max_ctx && ctx > cfg.max_ctx) ctx = cfg.max_ctx;
    if (!find_weights() || !make_buffers()) { status = -1; return; }
    init_tokenizer();
    hist = cd_alloc((u64)ctx * sizeof *hist);
    status = hist ? 1 : -1;
}

static int svc_state(int *pct) { if (pct) *pct = total ? (int)(mread * 100 / total) : 0; return status; }
// For ps and service (lib.h's services)
static u64 list_mem(void) {
    u64 n = 0;
    for (int i = 0; i < 1024; i++) if (blocks[i].addr) n += blocks[i].pages * 4096;
    return n;
}
static void quit(void) {                        // service stop chatd: the model freed
    UINTN old = BS->RaiseTPL(8);
    BS->CloseEvent(timer);
    BS->InstallConfigurationTable(&CHAT_SERVICE_ID, 0);
    if (status == 0 && mf) mf->Close(mf);
    status = -1;
    for (int i = 0; i < 1024; i++) if (blocks[i].addr) { BS->FreePages(blocks[i].addr, blocks[i].pages); blocks[i].addr = 0; }
    BS->RestoreTPL(old);
}
static const char *svc_model(void) { return want; }
static int svc_prepare(void) { return status; }
static int svc_on_gpu(void) { return 0; }   // (nothing to start: the CPU is always there)
static const u8 *svc_file(u64 *size, const char **path) {
    if (status != 1) return 0;
    *size = total; *path = model_path;
    return file;
}
static int svc_ask(const char *text, char *out, int max, int speak) {
    if (status != 1) return -1;
    avx2 = enable_avx2();
    cores = cores_start();
    cores_stop();
    if (!kept) { make_paddy(); feed(instructions, 1, 0); kept = pos; }   // the instructions: read once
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
    CHAT_SERVICE *cs = config_table(&CHAT_SERVICE_ID);
    if (cs && cs->magic == CHAT_SERVICE_MAGIC) {                     // already running: say how it's doing
        int pct, s = cs->state(&pct);
        if (!boot) {
            if (s > 0) print("chatd: %s is loaded\n", cs->model());
            else if (s == 0) print("chatd: loading %s (%d%%)\n", cs->model(), pct);
            else print("chatd: %s didn't load (is the model in /models whole, and in Q8_0 or Q4_K_M?)\n", cs->model());
        }
        return 1;
    }
    int parts = find_model(want);
    if (parts != 1) {
        if (!boot) print(parts ? "chatd: %s is in parts: chatd only takes a model in one file\n" : "chatd: no model called %s in /models\n", want);
        return 1;
    }
    total = (u64)file_size_abs(model_path);
    file = cd_alloc(total);
    if (!file || !(mf = open_abs(model_path))) { if (!boot) print("chatd: not enough memory for %s\n", model_path); return 1; }
    static CHAT_SERVICE service = { CHAT_SERVICE_MAGIC, svc_state, svc_model, svc_ask, svc_prepare, svc_file, svc_on_gpu };
    if (ERR(BS->CreateEvent(0x80000200 /* timer, notify */, 8 /* TPL_CALLBACK */, (void *)tick, 0, &timer))) return 1;
    if (ERR(BS->InstallConfigurationTable(&CHAT_SERVICE_ID, &service))) return 1;
    service_add("chatd", want, svc_state, quit, list_mem);
    again();
    if (!boot) print("chatd: loading %s in the background\n", model_path);
    return 0;
}

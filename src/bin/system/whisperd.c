// whisperd: keeps a whisper model loaded (tiny.en unless told otherwise), so "hey paddy" is
// understood quickly. TryonOS starts it at boot when wake is on (/home/.wake), and wake on
// starts it. Like voiced it's a UEFI driver that stays in memory, returns at once, and reads the
// model in the background: a timer reads 256 KB, lets everything else run for 5 ms, and so on.
// The shell asks it for the words in a piece of speech (WHISPER_SERVICE in lib.h); that runs
// whisper's own code (src/bin/apps/whisper.c, built a second time here) on every core.
//   whisperd                 how it's doing
//   whisperd -m base.en      another model (only when it starts)
#include "../../lib.h"
ABOUT("[-m model]", "keep whisper loaded for hey paddy (wake on starts it)")

// Memory that stays: whisper's alloc_big would put it in the list of blocks freed when a
// program ends, and the next program to end would free the model with it.
static struct { u64 addr, pages; } blocks[4096];
static void *wd_alloc(u64 n) {
    u64 addr;
    UINTN pages = (UINTN)((n + 4095) / 4096);
    if (ERR(BS->AllocatePages(0, 4 /* EfiBootServicesData */, pages, &addr))) return 0;
    for (int i = 0; i < 4096; i++) if (!blocks[i].addr) { blocks[i].addr = addr; blocks[i].pages = pages; break; }
    return (void *)addr;
}
static void wd_free(void *p) {
    for (int i = 0; i < 4096; i++)
        if (p && blocks[i].addr == (u64)p) { BS->FreePages(blocks[i].addr, blocks[i].pages); blocks[i].addr = 0; return; }
}
#define alloc_big(n) wd_alloc(n)
#define free_big(p) wd_free(p)
#define WHISPER_DAEMON
#pragma clang diagnostic ignored "-Wunused-function"      // (the .wav reading, -list, the GPU ... aren't used here)
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#include "../apps/whisper.c"

FILE *open_abs(const char *path);              // (lib.c)

static int status;                              // 0 loading, 1 ready, -1 failed
static FILE *mf;
static u64 msize, mread;
static EFI_EVENT timer;
static void again(void) { ((EFI_STATUS (*)(EFI_EVENT, u32, u64))BS->SetTimer)(timer, 2, 50000); }    // in 5 ms

static void tick(EFI_EVENT e, void *context) {
    (void)e; (void)context;
    if (status) return;
    UINTN n = msize - mread > (256 << 10) ? (256 << 10) : (UINTN)(msize - mread);
    if (n && (ERR(mf->Read(mf, &n, file + mread)) || !n)) { mf->Close(mf); status = -1; return; }
    mread += n;
    if (mread < msize) { again(); return; }
    mf->Close(mf);
    file_end = file + msize;
    init_f16();
    if (parse() || !find_weights()) { status = -1; return; }
    tokens_init();
    status = work_alloc() ? 1 : -1;
}

static int svc_state(int *pct) { if (pct) *pct = msize ? (int)(mread * 100 / msize) : 0; return status; }
static int svc_text(const i16 *s, u32 n, char *out, int max) {
    if (status != 1) return -1;
    float *f = wd_alloc((u64)n * 4 + 4);
    if (!f) return -1;
    for (u32 i = 0; i < n; i++) f[i] = s[i] * (1.0f / 32768);
    samples = f; nsamples = n; wav_seconds = (double)n / 16000;
    quiet = 1; outname[0] = 0; outlen = 0;
#ifdef __x86_64__
    if (enable_avx2()) { u32 r[4]; cpuid(1, r); fast = r[2] >> 29 & 1; }
#endif
    cores = cores_start();
    int seek = 0;
    if (make_mel(samples, nsamples)) transcribe(-1, 0, 0, &seek);
    cores_stop();
    wd_free(f);
    int len = outlen < (u64)max - 1 ? (int)outlen : max - 1;
    memcpy(out, outbuf, (UINTN)len);
    while (len > 0 && out[len - 1] == ' ') len--;
    out[len] = 0;
    return len;
}

// For ps and service (lib.h's services)
static u64 list_mem(void) {
    u64 n = 0;
    for (int i = 0; i < 4096; i++) if (blocks[i].addr) n += blocks[i].pages * 4096;
    return n;
}
static void quit(void) {                        // service stop whisperd: the model freed
    UINTN old = BS->RaiseTPL(8);
    BS->CloseEvent(timer);
    BS->InstallConfigurationTable(&WHISPER_SERVICE_ID, 0);
    if (status == 0 && mf) mf->Close(mf);
    status = -1;
    for (int i = 0; i < 4096; i++) if (blocks[i].addr) { BS->FreePages(blocks[i].addr, blocks[i].pages); blocks[i].addr = 0; }
    BS->RestoreTPL(old);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char a[400], *w[8], want[80] = "tiny.en";
    int boot = 0;
    scpy(a, args);
    int nw = split(a, w, 8);
    for (int i = 0; i < nw; i++) {
        if (seq(w[i], "-boot")) boot = 1;
        else if (seq(w[i], "-m") && i + 1 < nw && slen(w[i + 1]) < 70) scpy(want, w[++i]);
    }
    WHISPER_SERVICE *ws = config_table(&WHISPER_SERVICE_ID);
    if (ws && ws->magic == WHISPER_SERVICE_MAGIC) {                  // already running: say how it's doing
        int pct, s = ws->state(&pct);
        if (!boot) {
            if (s > 0) print("whisperd: whisper is loaded\n");
            else if (s == 0) print("whisperd: loading whisper (%d%%)\n", pct);
            else print("whisperd: whisper didn't load (is the model in /models whole?)\n");
        }
        return 1;
    }
    char path[400];
    if (!find_model(path, want)) { if (!boot) print("whisperd: no model %s in /models (make fetch)\n", want); return 1; }
    i64 size = file_size_abs(path);
    file = wd_alloc((u64)size);
    if (!file || !(mf = open_abs(path))) { if (!boot) print("whisperd: not enough memory for %s\n", path); return 1; }
    msize = (u64)size;
    outbuf = wd_alloc(1 << 20); outcap = 1 << 20;
    beam_size = MAXB;
    static WHISPER_SERVICE service = { WHISPER_SERVICE_MAGIC, svc_state, svc_text };
    if (!outbuf || ERR(BS->CreateEvent(0x80000200 /* timer, notify */, 8 /* TPL_CALLBACK */, (void *)tick, 0, &timer))) return 1;
    if (ERR(BS->InstallConfigurationTable(&WHISPER_SERVICE_ID, &service))) return 1;
    service_add("whisperd", want, svc_state, quit, list_mem);
    again();
    if (!boot) print("whisperd: loading %s in the background\n", path);
    return 0;
}

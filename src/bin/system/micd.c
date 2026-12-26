// micd: keeps the built-in microphones ready. TryonOS starts it at boot (before voiced); it's a
// UEFI driver, so it stays in memory after it returns, and it returns at once so the shell isn't
// kept waiting. A timer then starts Intel's audio DSP (src/drivers/sound/sof: about 0.2 s, once)
// and keeps it recording; every 10 ms the timer takes what the DSP wrote (48 kHz stereo, 32-bit),
// makes it 16 kHz mono (both mics mixed, the DC offset taken out, every 3 samples averaged) and
// keeps the last 30 s in memory. Nothing is saved anywhere: rec takes what it wants from here.
//
// With "hey paddy" listening on (wake on, kept in /home/.wake; off unless that says on), it also
// notices stretches of speech: 30 ms louder than the room starts one, 0.7 s of quiet ends it (or
// 15 s). The shell takes them while it waits at the prompt and asks whisper what was said.
//   micd          how it's doing        micd -log    every step of starting the DSP (/home/micd.txt)
#include "../../lib.h"
#include "../../drivers/sound/sof/sof.h"
ABOUT("[-log]", "keep the built-in microphones ready (TryonOS starts it at boot)")

#define KEEP     (MIC_RATE * 30)                // 30 s of 16 kHz
#define GAIN     31.6f                          // +30 dB: the mics are quiet (speech ~ -42 dB)
static float ring[KEEP];
static u64 total;                               // samples made so far
static SOF dsp;
static int status;                              // 0 starting, 1 recording, -1 failed
static const char *reason = "";
static u32 rp;                                  // where we are in the DSP's ring
static float x1, y1, acc;
static int k3;
static EFI_EVENT timer;

// ---------------------------------------------------------------- a log of starting the DSP
static char logbuf[16384];
static UINTN loglen;
static void lout(char c) { if (loglen < sizeof logbuf - 1) logbuf[loglen++] = c; }
static void lnum(u64 v, int base) {
    char b[24]; int n = 0;
    do { b[n++] = "0123456789abcdef"[v % base]; v /= base; } while (v);
    while (n) lout(b[--n]);
}
static void logf(const char *fmt, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    for (const char *p = fmt; *p; p++) {
        if (*p != '%' || !p[1]) { lout(*p); continue; }
        switch (*++p) {
        case 'd': { int v = __builtin_va_arg(ap, int); if (v < 0) { lout('-'); v = -v; } lnum((u64)v, 10); break; }
        case 'u': lnum(__builtin_va_arg(ap, u64), 10); break;
        case 'x': lout('0'); lout('x'); lnum(__builtin_va_arg(ap, u32), 16); break;
        case 'X': lout('0'); lout('x'); lnum(__builtin_va_arg(ap, u64), 16); break;
        case 's': { const char *s = __builtin_va_arg(ap, const char *); while (s && *s) lout(*s++); break; }
        default: lout('%'); lout(*p);
        }
    }
    __builtin_va_end(ap);
}

// ---------------------------------------------------------------- speech, for "hey paddy"
static int wake_on;
static float noise = -1;                        // the room's level (mean square of 10 ms)
static float frame_e;
static int frame_n, loud_run, quiet_run, talking;
static u64 talk_from;
static struct { u64 from, to; } said[4];
static int said_r, said_w;

static void speech_frame(void) {                // every 10 ms of 16 kHz (160 samples)
    float e = frame_e / 160;
    frame_e = 0; frame_n = 0;
    if (noise < 0) noise = e;
    if (e < noise) noise = e; else noise += (e - noise) * 0.002f;   // follows the quiet, slowly up
    int loud = e > noise * 10 && e > 1e-9f;                          // 10 dB over the room
    if (!talking) {
        loud_run = loud ? loud_run + 1 : 0;
        if (loud_run >= 3) {                                         // 30 ms: someone's talking
            talking = 1; quiet_run = 0;
            u64 back = 3 * 160 + MIC_RATE * 3 / 10;                 // and 0.3 s before
            talk_from = total > back ? total - back : 0;
        }
        return;
    }
    quiet_run = loud ? 0 : quiet_run + 1;
    u64 len = total - talk_from;
    if (quiet_run >= 70 || len >= MIC_RATE * 15) {                   // 0.7 s of quiet, or 15 s
        talking = 0; loud_run = 0;
        u64 to = total - (u64)(quiet_run > 20 ? quiet_run - 20 : 0) * 160;   // keep 0.2 s of the quiet
        if (to - talk_from >= MIC_RATE * 4 / 10 && (said_w + 1) % 4 != said_r) {   // at least 0.4 s
            said[said_w].from = talk_from; said[said_w].to = to;
            said_w = (said_w + 1) % 4;
        }
    }
}

// ---------------------------------------------------------------- the timer
static void take(void) {                        // what the DSP wrote since last time
    u32 pos = sof_rec_pos(&dsp);
    while (rp != pos) {
        volatile i32 *f = (volatile i32 *)(dsp.ring + rp);
        if ((rp & 63) == 0) __asm__ volatile("clflush (%0)" :: "r"(f) : "memory");   // see the controller's writes
        float x = ((float)f[0] + (float)f[1]) * (1.0f / 4294967296.0f);  // mono, -1..1
        rp = (rp + 8) % dsp.ring_bytes;
        float y = x - x1 + 0.995f * y1;                                  // DC out (~40 Hz high-pass)
        x1 = x; y1 = y;
        acc += y;
        if (++k3 < 3) continue;                                          // 48 -> 16 kHz
        float v = acc * (1.0f / 3);
        acc = 0; k3 = 0;
        ring[total % KEEP] = v;
        total++;
        if (wake_on) { frame_e += v * v; if (++frame_n == 160) speech_frame(); }
    }
}
static void start(void) {
    UINTN len;
    u8 *fw;
    sof_log = logf;
    if (!sof_find(&dsp)) { status = -1; reason = "no Intel audio DSP here"; return; }
    if (!(fw = (u8 *)read_file("/sof/sof-adl.ri", &len))) { status = -1; reason = "no /sof/sof-adl.ri (make fetch, then make usb)"; return; }
    int ok = sof_boot(&dsp, fw, len);
    free(fw);
    if (!ok) { status = -1; reason = "the DSP's firmware didn't start (micd -log)"; return; }
    if (!sof_rec_start(&dsp)) { sof_off(&dsp); status = -1; reason = "the DSP didn't start recording (micd -log)"; return; }
    status = 1;
}
static void tick(EFI_EVENT e, void *context) {
    (void)e; (void)context;
    if (status == 0) {
        start();
        write_file("/home/micd.txt", logbuf, loglen);               // every step, for micd -log
        if (status == 1) ((EFI_STATUS (*)(EFI_EVENT, u32, u64))BS->SetTimer)(timer, 1, 100000);   // every 10 ms
        return;
    }
    if (status == 1) take();
}

// ---------------------------------------------------------------- the service
static int svc_state(void) { return status; }
static const char *svc_why(void) { return reason; }
static u64 svc_now(void) { return total; }
static u32 svc_get(u64 from, i16 *out, u32 n) {
    UINTN old = BS->RaiseTPL(8);                                     // the timer waits meanwhile
    u64 oldest = total > KEEP ? total - KEEP : 0;
    u32 got = 0;
    for (u64 i = from < oldest ? oldest : from; i < from + n && i < total; i++) {
        float v = ring[i % KEEP] * GAIN, a = v < 0 ? -v : v;
        if (a > 0.7f) a = 0.7f + 0.3f * (1 - 1 / (1 + (a - 0.7f) * 3.3f));   // round peaks off
        out[got++] = (i16)((v < 0 ? -a : a) * 32767);
    }
    BS->RestoreTPL(old);
    return got;
}
static int svc_wake(int on) {
    if (on >= 0 && on != wake_on) {
        UINTN old = BS->RaiseTPL(8);
        wake_on = on; talking = 0; loud_run = 0; frame_n = 0; frame_e = 0; noise = -1;
        said_r = said_w;
        BS->RestoreTPL(old);
    }
    return wake_on;
}
static int svc_heard(u64 *from, u64 *to) {
    if (said_r == said_w) return 0;
    UINTN old = BS->RaiseTPL(8);
    *from = said[said_r].from; *to = said[said_r].to;
    said_r = (said_r + 1) % 4;
    BS->RestoreTPL(old);
    return 1;
}

// For ps and service (lib.h's services)
static int list_state(int *pct) { if (pct) *pct = 0; return status; }
static u64 list_mem(void) { return sizeof ring; }
static void quit(void) {                                             // service stop micd
    UINTN old = BS->RaiseTPL(8);
    BS->CloseEvent(timer);
    BS->InstallConfigurationTable(&MIC_SERVICE_ID, 0);
    if (status == 1) { sof_rec_stop(&dsp); sof_off(&dsp); }
    status = -1; reason = "micd was stopped (service start micd starts it again)";
    wake_on = 0; said_r = said_w;
    BS->RestoreTPL(old);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    int boot = seq(args, "-boot");
    MIC_SERVICE *m = config_table(&MIC_SERVICE_ID);
    if (m && m->magic == MIC_SERVICE_MAGIC) {                        // already running: say how it's doing
        int s = m->state();
        if (s > 0) print("micd: the microphones are on (%u s heard); hey paddy: %s\n", m->now() / MIC_RATE, m->wake(-1) ? "on" : "off");
        else if (s == 0) print("micd: starting the microphones\n");
        else print("micd: no microphones: %s\n", m->why());
        UINTN n;
        char *t = seq(args, "-log") ? read_file("/home/micd.txt", &n) : 0;
        if (t) { page(t, n); free(t); }
        return 1;                                                    // (this copy is unloaded)
    }
    if (file_size_abs("/sof/sof-adl.ri") < 0) {
        if (!boot) print("micd: no /sof/sof-adl.ri (on the Mac: make fetch, then make usb)\n");
        return 1;
    }
    UINTN len;
    char *w = read_file("/home/.wake", &len);                        // "on" turns hey paddy on
    if (w) { wake_on = (len >= 2 && memeq(w, "on", 2)) || (len >= 4 && memeq(w, "show", 4)); free(w); }
    static MIC_SERVICE service = { MIC_SERVICE_MAGIC, svc_state, svc_why, svc_now, svc_get, svc_wake, svc_heard };
    if (ERR(BS->CreateEvent(0x80000200 /* timer, notify */, 8 /* TPL_CALLBACK */, (void *)tick, 0, &timer))) return 1;
    if (ERR(BS->InstallConfigurationTable(&MIC_SERVICE_ID, &service))) return 1;
    service_add("micd", "the built-in microphones", list_state, quit, list_mem);
    ((EFI_STATUS (*)(EFI_EVENT, u32, u64))BS->SetTimer)(timer, 2, 10000);   // once, in 1 ms: start the DSP
    if (!boot) print("micd: starting the microphones in the background\n");
    return 0;                                                        // a driver that succeeds stays loaded
}

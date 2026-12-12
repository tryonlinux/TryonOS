// dsp: Intel's audio DSP (src/drivers/sound/sof). For now a test of the first step towards the
// built-in microphones: load Sound Open Firmware and see it answer.
//   dsp          its registers (only reads)
//   dsp boot     load /sof/sof-adl.ri, wait for FW_READY, then power the DSP off again
//   dsp boot -keep   the same, but leave it running
// Everything it says also goes to /home/dsp.txt, to bring back to the Mac.
#include "../../lib.h"
#include "../../drivers/sound/sof/sof.h"

ABOUT("[boot [-keep]]", "Intel audio DSP: show it, or load its firmware (for the built-in mics)")

static char logbuf[32768];
static UINTN loglen;

static void out(char c) {
    putch(c);
    if (loglen < sizeof logbuf - 1) logbuf[loglen++] = c;
}
static void outs(const char *s) { while (*s) out(*s++); }
static void outnum(u64 v, int base, int width) {
    char b[24]; int n = 0;
    do { b[n++] = "0123456789abcdef"[v % base]; v /= base; } while (v);
    while (n < width) b[n++] = '0';
    while (n) out(b[--n]);
}
// %d %u (64-bit) %x (32-bit hex) %X (64-bit hex) %s
static void logf(const char *fmt, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    for (const char *p = fmt; *p; p++) {
        if (*p != '%' || !p[1]) { out(*p); continue; }
        switch (*++p) {
        case 'd': { int v = __builtin_va_arg(ap, int); if (v < 0) { out('-'); v = -v; } outnum((u64)v, 10, 1); break; }
        case 'u': outnum(__builtin_va_arg(ap, u64), 10, 1); break;
        case 'x': outs("0x"); outnum(__builtin_va_arg(ap, u32), 16, 1); break;
        case 'X': outs("0x"); outnum(__builtin_va_arg(ap, u64), 16, 1); break;
        case 's': { const char *s = __builtin_va_arg(ap, const char *); outs(s ? s : "(null)"); break; }
        default: out('%'); out(*p);
        }
    }
    __builtin_va_end(ap);
    flush();
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char *w[4];
    int n = split(args, w, 4), boot = n > 0 && seq(w[0], "boot"), keep = n > 1 && seq(w[1], "-keep");
    MIC_SERVICE *m = config_table(&MIC_SERVICE_ID);
    if (boot && m && m->magic == MIC_SERVICE_MAGIC && m->state() >= 0) { print("dsp: micd is using the DSP (the mics): micd says how it's doing\n"); return 1; }
    if (n > 0 && !boot) { print("usage: dsp [boot [-keep]]\n"); return 1; }
    sof_log = logf;
    SOF s;
    int ok = sof_find(&s);
    if (ok) sof_status(&s);
    if (ok && boot) {
        UINTN len;
        u8 *fw = (u8 *)read_file("/sof/sof-adl.ri", &len);
        if (!fw) { logf("no /sof/sof-adl.ri: on the Mac, make fetch (Intel audio DSP firmware), then make usb\n"); ok = 0; }
        else {
            logf("loading the firmware. Sound stops until you restart (the controller is reset).\n");
            u64 t = time_us();
            ok = sof_boot(&s, fw, len);
            logf("%s after %u ms\n", ok ? "the DSP is running SOF" : "it didn't start", (time_us() - t) / 1000);
            if (ok) { sof_status(&s); if (!keep) sof_off(&s); }
        }
    }
    if (write_file("/home/dsp.txt", logbuf, loglen)) print("(saved to /home/dsp.txt)\n");
    return ok ? 0 : 1;
}

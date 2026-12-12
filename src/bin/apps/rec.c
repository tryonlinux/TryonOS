// rec: record from the built-in digital microphones (through Intel's audio DSP, see
// src/drivers/sound/sof) into a .wav file: 16 kHz mono, what whisper wants.
//   rec                  5 seconds into /home/rec.wav
//   rec 10 talk.wav      10 seconds into talk.wav
//   rec -mp3             an .mp3 instead (/home/rec.mp3, 64 kbps: a tenth the size); a name
//                        ending in .mp3 does that too: rec 10 talk.mp3
//   -raw                 also the DSP's own 48 kHz stereo, as <name>-48k.wav (or .mp3)
//   -v                   show every step (they always go to /home/rec-log.txt)
// The DSP gives 48 kHz stereo 32-bit samples; rec mixes them to mono, takes out the mics' DC
// offset (a gentle high-pass), averages every 3 samples to 16 kHz, and raises the level so the
// speech is loud and clear (-12 dB average, up to 50 dB more, peaks softly limited): the mics
// are quiet without the DSP's own gain stage.
#include "../../lib.h"
#include "../../drivers/sound/sof/sof.h"
#ifdef MP3
#include "../../mp3/mp3.h"
#endif

ABOUT("[seconds] [file.wav|file.mp3] [-mp3] [-raw] [-v]", "record from the built-in microphones (16 kHz mono .wav or .mp3)")

static char logbuf[32768];
static UINTN loglen;
static int verbose;

static void out(char c) {
    if (verbose) putch(c);
    if (loglen < sizeof logbuf - 1) logbuf[loglen++] = c;
}
static void outs(const char *s) { while (*s) out(*s++); }
static void outnum(u64 v, int base) {
    char b[24]; int n = 0;
    do { b[n++] = "0123456789abcdef"[v % base]; v /= base; } while (v);
    while (n) out(b[--n]);
}
static void logf(const char *fmt, ...) {         // %d %u (64-bit) %x (32-bit hex) %X (64-bit hex) %s
    __builtin_va_list ap;
    __builtin_va_start(ap, fmt);
    for (const char *p = fmt; *p; p++) {
        if (*p != '%' || !p[1]) { out(*p); continue; }
        switch (*++p) {
        case 'd': { int v = __builtin_va_arg(ap, int); if (v < 0) { out('-'); v = -v; } outnum((u64)v, 10); break; }
        case 'u': outnum(__builtin_va_arg(ap, u64), 10); break;
        case 'x': outs("0x"); outnum(__builtin_va_arg(ap, u32), 16); break;
        case 'X': outs("0x"); outnum(__builtin_va_arg(ap, u64), 16); break;
        case 's': { const char *s = __builtin_va_arg(ap, const char *); outs(s ? s : "(null)"); break; }
        default: out('%'); out(*p);
        }
    }
    __builtin_va_end(ap);
    if (verbose) flush();
}

static void wav_header(u8 *h, u32 rate, int channels, u32 data_bytes) {
    u32 v[11] = { 0x46464952, 36 + data_bytes, 0x45564157, 0x20746d66, 16,
                  1u | (u32)channels << 16, rate, rate * 2 * (u32)channels, (u32)(2 * channels) | 16u << 16,
                  0x61746164, data_bytes };
    memcpy(h, v, 44);
}
static int save_wav(const char *name, const i16 *s, u32 frames, u32 rate, int channels) {
    UINTN n = 44 + (UINTN)frames * 2 * channels;
    u8 *buf = malloc(n);
    if (!buf) return 0;
    wav_header(buf, rate, channels, (u32)(n - 44));
    memcpy(buf + 44, s, n - 44);
    int ok = write_file(name, buf, n);
    free(buf);
    return ok;
}
// .wav or .mp3, by the name's ending
static int save(const char *name, const i16 *s, u32 frames, u32 rate, int channels) {
    int L = slen(name);
    if (L < 4 || !sieq(name + L - 4, ".mp3")) return save_wav(name, s, frames, rate, channels);
#ifdef MP3
    int kbps = mp3_kbps(channels, (int)rate);
    u64 room = mp3_room(frames, (int)rate, kbps), n;
    u8 *buf = malloc(room);
    if (!buf) return 0;
    n = mp3_encode(s, frames, channels, (int)rate, kbps, buf, room);
    int ok = n && write_file(name, buf, n);
    free(buf);
    return ok;
#else
    print("rec: mp3 isn't built in (make fetch gets minimp3 and shine, then make)\n");
    return 0;
#endif
}
static int db(double peak) {                     // dB below full scale, for peak (0..1)
    if (peak < 0.00001) return -100;
    return (int)(20 * m_log(peak) / m_log(10) - 0.5);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char *w[8], name[200] = "/home/rec.wav";
    int n = split(args, w, 8), secs = 5, raw = 0, mp3 = 0;
    for (int i = 0; i < n; i++) {
        if (seq(w[i], "-raw")) raw = 1;
        else if (seq(w[i], "-mp3")) mp3 = 1;
        else if (seq(w[i], "-v")) verbose = 1;
        else if (w[i][0] >= '0' && w[i][0] <= '9') { secs = 0; for (char *c = w[i]; *c >= '0' && *c <= '9'; c++) secs = secs * 10 + *c - '0'; }
        else if (slen(w[i]) < 180) scpy(name, w[i]);
        else { print("rec: name too long\n"); return 1; }
    }
    if (secs < 1 || secs > 600) { print("rec: 1 to 600 seconds\n"); return 1; }
    int L = slen(name);
    const char *kind = L >= 4 && sieq(name + L - 4, ".mp3") ? "mp3" : "wav";
    if (mp3 && kind[0] == 'w') {                 // -mp3: rec.wav -> rec.mp3 (other names get .mp3 added)
        if (L >= 4 && sieq(name + L - 4, ".wav")) name[L - 4] = 0;
        scat(name, ".mp3");
        kind = "mp3";
    }
    sof_log = logf;
#ifdef REC_TEST
    // make -B build/bin/apps/rec.efi TEST=-DREC_TEST: /home/in.wav (16-bit) saved as name
    {
        UINTN len;
        u8 *f = (u8 *)read_file("/home/in.wav", &len);
        if (!f || len < 44) { print("rec test: no /home/in.wav\n"); return 1; }
        u16 c; u32 r; memcpy(&c, f + 22, 2); memcpy(&r, f + 24, 4);
        u64 t0 = time_us();
        int okk = save(name, (const i16 *)(f + 44), (u32)((len - 44) / 2 / c), r, c);
        print("rec test: %d ch, %d Hz -> %s: %s (%d ms)\n", c, (int)r, name, okk ? "ok" : "FAILED", (int)((time_us() - t0) / 1000));
        return 0;
    }
#endif

    u32 frames = (u32)secs * 48000, out16 = (u32)secs * 16000;
    i16 *mono = malloc((UINTN)out16 * 2), *st48 = raw ? malloc((UINTN)frames * 4) : 0;
    double *hp = malloc((UINTN)out16 * sizeof(double));
    if (!mono || !hp || (raw && !st48)) { print("rec: not enough memory\n"); return 1; }

    u32 got = 0, done16 = 0;
    double peak = 0;
    int ok = 0;
    MIC_SERVICE *m = config_table(&MIC_SERVICE_ID);
    if (m && m->magic != MIC_SERVICE_MAGIC) m = 0;
    if (m && raw) { print("rec: -raw needs the DSP to itself, and micd has it: recording without -raw\n"); raw = 0; }
    if (m) {
        // micd keeps the mics recording: take the next secs seconds from it
        for (int i = 0; i < 300 && m->state() == 0; i++) BS->Stall(10000);   // still starting: up to 3 s
        if (m->state() < 0) { print("rec: no microphones: %s\n", m->why()); return 1; }
        i16 *chunk = malloc(MIC_RATE * 2);
        if (!chunk) { print("rec: not enough memory\n"); return 1; }
        print("recording %d seconds: talk now\n", secs);
        u64 from = m->now(), t0 = time_us(), moved = t0, last = from;
        while (done16 < out16) {
            BS->Stall(250000);
            u64 now = m->now();
            if (now != last) { last = now; moved = time_us(); }
            if (time_us() - moved > 1000000) { print("rec: no sound is coming from micd\n"); break; }
            u32 want = (u32)(now - from - done16), lpk = 0;
            if (want > out16 - done16) want = out16 - done16;
            if (want > MIC_RATE) want = MIC_RATE;
            u32 n = m->get(from + done16, chunk, want);
            for (u32 i = 0; i < n; i++) {
                double v = chunk[i] / 32767.0, a = v < 0 ? -v : v;
                hp[done16 + i] = v;
                if (a > peak) peak = a;
                if (chunk[i] > (i16)lpk) lpk = (u32)chunk[i];
            }
            done16 += n;
            int bars = (db(lpk / 32767.0) + 60) / 2;                     // a level meter
            print("  %2d s  ", (int)((time_us() - t0) / 1000000));
            for (int i = 0; i < 30; i++) putch(i < bars ? '#' : '.');
            print("  %d dB\n", db(lpk / 32767.0));
        }
        ok = done16 > 0;
    } else {
        SOF s;
        UINTN fwlen;
        u8 *fw = 0;
        print("starting the microphones ...\n");
        if (!sof_find(&s)) print("rec: no Intel audio DSP here (the built-in mics need one)\n");
        else if (!(fw = (u8 *)read_file("/sof/sof-adl.ri", &fwlen))) print("rec: no /sof/sof-adl.ri: make fetch, then make usb, on the Mac\n");
        else if (!sof_boot(&s, fw, fwlen)) print("rec: the DSP's firmware didn't start\n");
        else if (!sof_rec_start(&s)) print("rec: the DSP didn't start recording\n");
        else ok = 1;

        double x1 = 0, y1 = 0, acc = 0;
        int k3 = 0;
        if (ok) {
            print("recording %d seconds: talk now\n", secs);
            u32 rp = 0, last = 0;
            u64 t0 = time_us(), moved = t0, shown = t0;
            double lpeak = 0;
            while (got < frames) {
                u32 pos = sof_rec_pos(&s), avail = (pos + s.ring_bytes - rp) % s.ring_bytes / 8;
                u64 now = time_us();
                if (pos != last) { last = pos; moved = now; }
                if (now - moved > 1000000) { logf("no sound for 1 s: ring position stuck at %u\n", (u64)pos); print("rec: no sound is coming from the DSP\n"); ok = 0; break; }
                for (u32 i = 0; i < avail && got < frames; i++) {
                    volatile i32 *f = (volatile i32 *)(s.ring + rp);
                    if ((rp & 63) == 0) __asm__ volatile("clflush (%0)" :: "r"(f) : "memory");   // see the controller's writes
                    i32 l = f[0], r = f[1];
                    rp = (rp + 8) % s.ring_bytes;
                    if (raw) { st48[got * 2] = (i16)(l >> 16); st48[got * 2 + 1] = (i16)(r >> 16); }
                    got++;
                    double x = ((double)l + (double)r) / 4294967296.0;      // mono, -1..1
                    double y = x - x1 + 0.995 * y1;                          // DC out (~40 Hz high-pass)
                    x1 = x; y1 = y;
                    acc += y;
                    if (++k3 == 3) {                                         // 48 -> 16 kHz
                        double v = acc / 3;
                        acc = 0; k3 = 0;
                        if (done16 < out16) hp[done16++] = v;
                        double a = v < 0 ? -v : v;
                        if (a > peak) peak = a;
                        if (a > lpeak) lpeak = a;
                    }
                }
                if (now - shown > 250000) {                                  // a level meter
                    int bars = (db(lpeak) + 60) / 2;
                    print("  %2d s  ", (int)((now - t0) / 1000000));
                    for (int i = 0; i < 30; i++) putch(i < bars ? '#' : '.');
                    print("  %d dB\n", db(lpeak));
                    lpeak = 0; shown = now;
                }
                BS->Stall(2000);
            }
        }
        sof_off(&s);
    }

    if (ok && done16) {
        // The level: from how loud the speech is on average, not its single loudest peak. The
        // speech is the 20 ms blocks within 20 dB of the loudest block; it's raised to -12 dB
        // average (normal for speech), at most 50 dB, and peaks round off instead of clipping.
        double maxblk = 0, sum = 0;
        u32 nblk = done16 / 320, active = 0;
        for (u32 b = 0; b < nblk; b++) {
            double e = 0;
            for (u32 i = b * 320; i < b * 320 + 320; i++) e += hp[i] * hp[i];
            if (e > maxblk) maxblk = e;
        }
        for (u32 b = 0; b < nblk; b++) {
            double e = 0;
            for (u32 i = b * 320; i < b * 320 + 320; i++) e += hp[i] * hp[i];
            if (e > maxblk / 100) { sum += e; active++; }
        }
        double speech = active ? m_sqrt(sum / (active * 320.0)) : peak;
        double gain = speech > 0 ? 0.25 / speech : 1;
        if (gain > 316) gain = 316;                                      // at most +50 dB
        if (gain < 1) gain = 1;
        for (u32 i = 0; i < done16; i++) {
            double v = hp[i] * gain, a = v < 0 ? -v : v;
            if (a > 0.6) {                                               // soft limit above -4.4 dB
                double t = m_exp(2 * (a - 0.6) / 0.4);
                a = 0.6 + 0.4 * (t - 1) / (t + 1);
                v = v < 0 ? -a : a;
            }
            mono[i] = (i16)(v * 32767);
        }
        logf("peak %d dB, speech %d dB average, raised %d dB\n", db(peak), db(speech), -db(1 / gain));
        if (save(name, mono, done16, 16000, 1)) print("saved %s: %d s, 16 kHz mono (speech raised %d dB)\n", name, (int)(done16 / 16000), -db(1 / gain));
        else print("rec: can't write %s\n", name);
        if (raw) {
            char n48[200];
            scpy(n48, name);
            int L = slen(n48);
            if (L > 4 && n48[L - 4] == '.') n48[L - 4] = 0;
            scat(n48, kind[0] == 'm' ? "-48k.mp3" : "-48k.wav");
            if (save(n48, st48, got, 48000, 2)) print("saved %s: the DSP's own 48 kHz stereo\n", n48);
        }
    }
    write_file("/home/rec-log.txt", logbuf, loglen);
    if (!ok) print("(what happened is in /home/rec-log.txt)\n");
    return ok ? 0 : 1;
}

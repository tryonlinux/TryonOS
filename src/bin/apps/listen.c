// listen: play a .wav or .mp3 file (music, a talk, a recording) through the speakers or headphones.
//
//   Space, p    pause / play             left / right   back / ahead 10 s
//   up / down   louder / quieter         PgUp / PgDn    back / ahead 1 minute
//   q, Esc      quit
//
// Any .wav: 8, 16, 24 or 32-bit, or 32-bit float; mono or stereo (more channels are mixed
// down); any sample rate (made 48 kHz on the way out). Any .mp3 (decoded first, by minimp3:
// src/mp3). Needs TryonOS's sound driver (HD Audio,
// in the ThinkPad build): the PC speaker can only beep.
#include "../../lib.h"
#ifdef MP3
#include "../../mp3/mp3.h"
#endif

ABOUT("file.wav|file.mp3", "play a .wav or .mp3 file (space pause, left/right skip, up/down volume, q stop)")

static u8 *data;                            // the sound in the file
static u64 frames;                          // how many frames (one sample per channel)
static int fmt, ch, bits, bps;
static u32 rate;

#ifdef MP3
static void decoding(u64 done, u64 len) { print("\rdecoding the mp3... %d%%", (int)(done * 100 / len)); }
static const char *open_mp3(u8 *w, u64 size) {
    if (!mp3_is(w, size)) return "that isn't a .wav or .mp3 file";
    int c, r;
    u64 n = mp3_scan(w, size, &c, &r);
    if (!n) return "the .mp3 file is damaged (no sound in it)";
    short *pcm = alloc_big(n * c * 2 + 16);
    if (!pcm) return "not enough memory to decode it";
    frames = mp3_decode(w, size, pcm, n, decoding);
    print("\r                         \r");
    free_big(w);
    data = (u8 *)pcm; fmt = 1; bits = 16; bps = 2; ch = c; rate = (u32)r;
    return 0;
}
#else
static const char *open_mp3(u8 *w, u64 size) {
    (void)size;
    return w[0] == 'I' || w[0] == 0xff ? "mp3 isn't built in (make fetch gets minimp3 and shine, then make)"
                                       : "that isn't a .wav file";
}
#endif
static const char *open_wav(const char *name) {
    char path[400];
    full_path(name, path);
    i64 size = file_size_abs(path);
    if (size < 0) return "can't find that file";
    u8 *w = alloc_big((u64)size + 16);
    if (!w) return "not enough memory to read it";
    print("loading...");
    if (!read_abs(path, w, (u64)size, 0)) return "couldn't read it";
    print("\r          \r");
    if (size < 12 || !memeq(w, "RIFF", 4) || !memeq(w + 8, "WAVE", 4)) return open_mp3(w, (u64)size);
    u64 dlen = 0;
    for (u8 *p = w + 12; p + 8 <= w + size; ) {
        u32 len; memcpy(&len, p + 4, 4);
        u8 *body = p + 8;
        u64 have = (u64)(w + size - body);
        if (memeq(p, "fmt ", 4) && len >= 16) {
            u16 v; memcpy(&v, body, 2); fmt = v;
            memcpy(&v, body + 2, 2); ch = v;
            memcpy(&rate, body + 4, 4);
            memcpy(&v, body + 14, 2); bits = v;
            if (fmt == 0xfffe && len >= 26) { memcpy(&v, body + 24, 2); fmt = v; }
        } else if (memeq(p, "data", 4)) { data = body; dlen = len < have ? len : have; break; }
        p = body + len + (len & 1);
    }
    if (!data || !ch || !rate) return "the .wav file is damaged (no sound in it)";
    if (!((fmt == 1 && (bits == 8 || bits == 16 || bits == 24 || bits == 32)) || (fmt == 3 && bits == 32)))
        return "that kind of .wav isn't supported (16-bit is the usual kind)";
    bps = bits / 8;
    frames = dlen / ((u64)bps * ch);
    return 0;
}
static float sample(u64 f, int c) {         // -1 .. 1
    if (f >= frames) return 0;
    const u8 *q = data + (f * ch + c) * bps;
    if (fmt == 3) { float v; memcpy(&v, q, 4); return v; }
    if (bits == 8) return (q[0] - 128) / 128.0f;
    if (bits == 16) { i16 x; memcpy(&x, q, 2); return x / 32768.0f; }
    if (bits == 24) return (i32)((u32)q[0] << 8 | (u32)q[1] << 16 | (u32)q[2] << 24) / 2147483648.0f;
    i32 x; memcpy(&x, q, 4); return x / 2147483648.0f;
}
static void lr(u64 f, float *l, float *r) {
    if (ch == 1) { *l = *r = sample(f, 0); return; }
    *l = sample(f, 0); *r = sample(f, 1);
    if (ch > 2) {                           // more: the rest into both sides
        float m = 0;
        for (int c = 2; c < ch; c++) m += sample(f, c);
        m /= ch - 2;
        *l = (*l + m) / 2; *r = (*r + m) / 2;
    }
}
static void clock(char *s, double t) {      // 1:02:03 or 2:03
    u64 x = (u64)t, h = x / 3600, m = x / 60 % 60, sec = x % 60;
    int n = 0;
    if (h) { if (h >= 10) s[n++] = '0' + h / 10 % 10; s[n++] = '0' + h % 10; s[n++] = ':'; s[n++] = '0' + m / 10; }
    else if (m >= 10) s[n++] = '0' + m / 10;
    s[n++] = '0' + m % 10; s[n++] = ':'; s[n++] = '0' + sec / 10; s[n++] = '0' + sec % 10; s[n] = 0;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char a[400], *w[4];
    scpy(a, args);
    if (split(a, w, 4) < 1) { print("usage: listen file.wav (or file.mp3)\n"); return 1; }
#ifndef LISTEN_TEST
    if (sound_stream_waiting() < 0) { print("listen: there's no sound driver here (it's in the ThinkPad build: HDA=1)\n"); return 1; }
#endif
    const char *err = open_wav(w[0]);
    if (err) { print("listen: %s: %s\n", w[0], err); return 1; }
#ifdef LISTEN_TEST
    // make -B build/bin/apps/listen.efi TEST=-DLISTEN_TEST: what's decoded goes into /home/out.wav
    if (fmt == 1 && bits == 16) {
        u64 n = frames * ch * 2;
        u8 *o = alloc_big(n + 44);
        u32 v[11] = { 0x46464952, 36 + (u32)n, 0x45564157, 0x20746d66, 16, 1u | (u32)ch << 16, rate,
                      rate * 2 * (u32)ch, (u32)(2 * ch) | 16u << 16, 0x61746164, (u32)n };
        memcpy(o, v, 44); memcpy(o + 44, data, n);
        print("listen test: %d frames, %d ch, %d Hz -> /home/out.wav: %s\n", (int)frames, ch, (int)rate,
              write_file("/home/out.wav", o, n + 44) ? "ok" : "FAILED");
    }
    return 0;
#endif

    double step = (double)rate / 48000, pos = 0;   // pos: where we are in the file, in its frames
    double total = (double)frames / rate;
    char t1[16], t2[16];
    clock(t2, total);
    con_attr(0x0f); print("%s", w[0]); con_attr(0x08);
    print("  %s, %d Hz, %s%s\n", t2, (int)rate, ch == 1 ? "mono" : ch == 2 ? "stereo" : "surround", "");
    print("Space: pause/play   left/right: 10 s   PgUp/PgDn: 1 min   up/down: volume   q: quit\n");
    con_attr(0x07);

    static short buf[4800 * 2];
    int paused = 0, shown = -1, last_vol = -1;
    for (;;) {
        int k = pollkey();
        if (k == 'q' || k == 'Q' || k == K_ESC || k == CTRL('c')) break;
        double here = pos - sound_stream_waiting() * step;           // what's being heard
        if (here < 0) here = 0;
        if (k == ' ' || k == 'p' || k == 'P') { paused = !paused; sound_stream_clear(); pos = here; }
        int jump = k == K_LEFT ? -10 : k == K_RIGHT ? 10 : k == K_PGUP ? -60 : k == K_PGDN ? 60 : 0;
        if (jump) {
            sound_stream_clear();
            pos = here + (double)jump * rate;
            if (pos < 0) pos = 0;
            if (pos > frames) pos = (double)frames;
            here = pos;
        }
        if (k == K_UP || k == '+' || k == '=') sound_volume(sound_volume(-1) + 1);
        if (k == K_DOWN || k == '-') { int v = sound_volume(-1); if (v > 0) sound_volume(v - 1); }
        if (!paused) {                       // keep 0.5 s handed over
            while (sound_stream_waiting() < 24000 && pos < frames) {
                int n = 0;
                for (; n < 4800 && pos < frames; n++) {
                    u64 f = (u64)pos;
                    float fr = (float)(pos - f), l0, r0, l1, r1;
                    lr(f, &l0, &r0); lr(f + 1, &l1, &r1);
                    float l = l0 + (l1 - l0) * fr, r = r0 + (r1 - r0) * fr;
                    buf[n * 2] = (short)(l > 1 ? 32767 : l < -1 ? -32767 : l * 32767);
                    buf[n * 2 + 1] = (short)(r > 1 ? 32767 : r < -1 ? -32767 : r * 32767);
                    pos += step;
                }
                int took = 0;
                while (took < n) { int t = sound_stream(buf + took * 2, n - took); if (t <= 0) break; took += t; }
                if (took < n) { pos -= (n - took) * step; break; }
            }
            if (pos >= frames && sound_stream_waiting() == 0) break;  // the end
        }
        // the line: 12:34 / 1:23:28  [#######-------]  volume 5   (paused)
        int sec = (int)(here / rate), vol = sound_volume(-1);
        if (sec != shown || vol != last_vol || k >= 0) {
            shown = sec; last_vol = vol;
            clock(t1, here / rate);
            char bar[34];
            int fill = (int)(here / (frames ? frames : 1) * 30);
            for (int i = 0; i < 30; i++) bar[i] = i < fill ? '#' : '-';
            bar[30] = 0;
            print("\r  %s / %s  [%s]  volume %d %s   ", t1, t2, bar, vol, paused ? "  paused" : " playing");
        }
        sleep_ms(20);
    }
    sound_stream_clear();
    print("\n");
    return 0;
}

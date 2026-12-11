// apu.c: the Game Boy's sound: two square waves (the first with a pitch sweep), a wave played
// from 32 4-bit samples, and noise. Each has a length timer and (but the wave) a volume
// envelope, all stepped by the frame sequencer 512 times a second. Mixed into 48 kHz stereo
// with the stereo panning (NR51) and master volume (NR50), then a high-pass filter like the
// real one takes away the steady offset.
#include "gb.h"

static const gb_u8 duty_wave[4] = { 0x01, 0x81, 0x87, 0x7e };    // 12.5%, 25%, 50%, 75%
static float sum_l, sum_r;                  // averaged between samples (not part of a save state)
static gb_u32 sum_n;

void apu_reset(Gb *g) {
    for (int i = 0; i < 4; i++) { GbChannel z = { 0 }; g->ch[i] = z; }
    g->ch[3].lfsr = 0x7fff;
    g->fs_step = 0;
    gb_u8 *io = g->io;
    static const gb_u8 init[0x17] = { 0x80, 0xbf, 0xf3, 0xff, 0xbf, 0xff, 0x3f, 0x00, 0xff, 0xbf,
        0x7f, 0xff, 0x9f, 0xff, 0xbf, 0xff, 0xff, 0x00, 0x00, 0xbf, 0x77, 0xf3, 0xf1 };
    for (int i = 0; i < 0x17; i++) io[0x10 + i] = init[i];
    g->ch[0].duty = 2; g->ch[0].vol = 0; g->ch[0].dac = 1;
    sum_l = sum_r = 0; sum_n = 0;
}

static int powered(Gb *g) { return (g->io[0x26] & 0x80) != 0; }

static gb_u16 sweep_calc(Gb *g) {
    GbChannel *c = &g->ch[0];
    gb_u16 d = c->sw_shadow >> c->sw_shift, f;
    if (c->sw_neg) { f = c->sw_shadow - d; c->sw_negated = 1; }
    else f = c->sw_shadow + d;
    if (f > 2047) c->on = 0;
    return f;
}

void apu_frame_seq(Gb *g) {
    if (!powered(g)) return;
    int s = g->fs_step;
    g->fs_step = (s + 1) & 7;
    if (!(s & 1)) {                         // length: 256 Hz
        for (int i = 0; i < 4; i++) {
            GbChannel *c = &g->ch[i];
            if (c->len_on && c->len && --c->len == 0) c->on = 0;
        }
    }
    if (s == 2 || s == 6) {                 // sweep: 128 Hz
        GbChannel *c = &g->ch[0];
        if (c->sw_timer && --c->sw_timer == 0) {
            c->sw_timer = c->sw_period ? c->sw_period : 8;
            if (c->sw_on && c->sw_period) {
                gb_u16 f = sweep_calc(g);
                if (f <= 2047 && c->sw_shift) {
                    c->freq = f; c->sw_shadow = f;
                    sweep_calc(g);
                }
            }
        }
    }
    if (s == 7) {                           // envelopes: 64 Hz
        for (int i = 0; i < 4; i++) {
            if (i == 2) continue;
            GbChannel *c = &g->ch[i];
            if (!c->env_period) continue;
            if (c->env_timer && --c->env_timer == 0) {
                c->env_timer = c->env_period;
                if (c->env_dir && c->vol < 15) c->vol++;
                else if (!c->env_dir && c->vol > 0) c->vol--;
            }
        }
    }
}

static int noise_period(Gb *g) {
    gb_u8 r = g->io[0x22];
    static const int div[8] = { 8, 16, 32, 48, 64, 80, 96, 112 };
    return div[r & 7] << (r >> 4);
}

static void trigger(Gb *g, int i) {
    GbChannel *c = &g->ch[i];
    c->on = c->dac;
    if (!c->len) c->len = i == 2 ? 256 : 64;
    if (i == 2) { c->timer = (2048 - c->freq) * 2; c->pos = 0; }
    else if (i == 3) { c->timer = noise_period(g); c->lfsr = 0x7fff; }
    else c->timer = (2048 - c->freq) * 4;
    if (i != 2) {
        gb_u8 nr2 = g->io[0x12 + i * 5];
        c->vol = nr2 >> 4; c->env_dir = (nr2 >> 3) & 1; c->env_period = nr2 & 7;
        c->env_timer = c->env_period ? c->env_period : 8;
    }
    if (i == 0) {
        gb_u8 nr10 = g->io[0x10];
        c->sw_period = (nr10 >> 4) & 7; c->sw_neg = (nr10 >> 3) & 1; c->sw_shift = nr10 & 7;
        c->sw_shadow = c->freq;
        c->sw_timer = c->sw_period ? c->sw_period : 8;
        c->sw_on = c->sw_period || c->sw_shift;
        c->sw_negated = 0;
        if (c->sw_shift) sweep_calc(g);
    }
}

void apu_write(Gb *g, gb_u16 a, gb_u8 v) {
    gb_u8 r = a & 0x7f, *io = g->io;
    if (r >= 0x30) { g->wave[r - 0x30] = v; return; }
    if (r == 0x26) {
        if (!(v & 0x80) && powered(g)) {    // off: every register cleared
            for (int i = 0x10; i < 0x26; i++) io[i] = 0;
            for (int i = 0; i < 4; i++) { GbChannel z = { 0 }; g->ch[i] = z; }
            g->ch[3].lfsr = 0x7fff;
        }
        if ((v & 0x80) && !powered(g)) g->fs_step = 0;
        io[0x26] = (io[0x26] & 0x7f) | (v & 0x80);
        return;
    }
    if (!powered(g) || r > 0x26) return;
    io[r] = v;
    int i = r < 0x15 ? 0 : r < 0x1a ? 1 : r < 0x1f ? 2 : r < 0x24 ? 3 : -1;
    if (i < 0) return;
    GbChannel *c = &g->ch[i];
    int k = r - (0x10 + i * 5);             // 0 NRx0, 1 NRx1 ... 4 NRx4
    switch (k) {
    case 0:
        if (i == 0) {
            c->sw_neg = (v >> 3) & 1;
            if (!c->sw_neg && c->sw_negated) c->on = 0;    // negate turned off after it was used
        } else if (i == 2) { c->dac = (v & 0x80) != 0; if (!c->dac) c->on = 0; }
        break;
    case 1:
        if (i == 2) c->len = 256 - v;
        else { c->len = 64 - (v & 63); if (i < 2) c->duty = v >> 6; }
        break;
    case 2:
        if (i == 2) c->wvol = (v >> 5) & 3;
        else { c->dac = (v & 0xf8) != 0; if (!c->dac) c->on = 0; }
        break;
    case 3:
        if (i < 3) c->freq = (gb_u16)((c->freq & 0x700) | v);
        break;
    case 4: {
        if (i < 3) c->freq = (gb_u16)((c->freq & 0xff) | (v & 7) << 8);
        int was = c->len_on;
        c->len_on = (v >> 6) & 1;
        // turning the length on in the half of the sequence that doesn't clock it clocks it once
        if (!was && c->len_on && (g->fs_step & 1) && c->len && --c->len == 0 && !(v & 0x80)) c->on = 0;
        if (v & 0x80) {
            trigger(g, i);
            if (c->len_on && (g->fs_step & 1) && c->len == (i == 2 ? 256 : 64)) c->len--;
        }
        break;
    }
    }
}

gb_u8 apu_read(Gb *g, gb_u16 a) {
    gb_u8 r = a & 0x7f;
    if (r >= 0x30) return g->wave[r - 0x30];
    static const gb_u8 mask[0x17] = { 0x80, 0x3f, 0x00, 0xff, 0xbf, 0xff, 0x3f, 0x00, 0xff, 0xbf,
        0x7f, 0xff, 0x9f, 0xff, 0xbf, 0xff, 0xff, 0x00, 0x00, 0xbf, 0x00, 0x00, 0x70 };
    if (r > 0x26) return 0xff;
    if (r == 0x26) {
        gb_u8 v = (g->io[0x26] & 0x80) | 0x70;
        for (int i = 0; i < 4; i++) if (g->ch[i].on) v |= (gb_u8)(1 << i);
        return v;
    }
    return g->io[r] | mask[r - 0x10];
}

void apu_step(Gb *g, int clocks) {
    float l = 0, rr = 0;
    if (powered(g)) {
        gb_u8 pan = g->io[0x25];
        for (int i = 0; i < 4; i++) {
            GbChannel *c = &g->ch[i];
            if (!c->on) continue;
            c->timer -= clocks;
            while (c->timer <= 0) {
                if (i < 2) { c->timer += (2048 - c->freq) * 4; c->duty_pos = (c->duty_pos + 1) & 7; }
                else if (i == 2) {
                    c->timer += (2048 - c->freq) * 2;
                    c->pos = (c->pos + 1) & 31;
                    gb_u8 b = g->wave[c->pos >> 1];
                    c->sample = (c->pos & 1) ? (b & 15) : (b >> 4);
                } else {
                    c->timer += noise_period(g);
                    gb_u16 x = (c->lfsr ^ (c->lfsr >> 1)) & 1;
                    c->lfsr = (gb_u16)((c->lfsr >> 1) | x << 14);
                    if (g->io[0x22] & 8) c->lfsr = (gb_u16)((c->lfsr & ~0x40) | x << 6);
                }
            }
            int d;
            if (i < 2) d = (duty_wave[c->duty] >> (7 - c->duty_pos) & 1) ? c->vol : 0;
            else if (i == 2) d = c->wvol ? c->sample >> (c->wvol - 1) : 0;
            else d = (c->lfsr & 1) ? 0 : c->vol;
            float s = d - 7.5f;
            if (pan & (0x10 << i)) l += s;
            if (pan & (1 << i)) rr += s;
        }
        gb_u8 vol = g->io[0x24];
        l *= ((vol >> 4) & 7) + 1;
        rr *= (vol & 7) + 1;
    }
    sum_l += l * clocks; sum_r += rr * clocks; sum_n += (gb_u32)clocks;
    g->sample_acc += (gb_u32)clocks * GB_RATE;
    if (g->sample_acc < 4194304) return;
    g->sample_acc -= 4194304;
    float L = sum_l / sum_n, R = sum_r / sum_n;
    sum_l = sum_r = 0; sum_n = 0;
    // high-pass: what the capacitor on the real one's output does
    float ol = L - g->hp_l, orr = R - g->hp_r;
    g->hp_l = L - ol * 0.996f; g->hp_r = R - orr * 0.996f;
    if (g->audio_len < GB_AUDIO_MAX) {
        int il = (int)(ol * 60), ir = (int)(orr * 60);
        if (il > 32767) il = 32767;
        if (il < -32768) il = -32768;
        if (ir > 32767) ir = 32767;
        if (ir < -32768) ir = -32768;
        if (g->muted) il = ir = 0;
        g->audio[g->audio_len * 2] = (short)il;
        g->audio[g->audio_len * 2 + 1] = (short)ir;
        g->audio_len++;
    }
}

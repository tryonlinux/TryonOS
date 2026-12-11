// gb.c: the Game Boy's memory map, cartridges (MBC1, 2, 3 with its clock, 5), the timer,
// buttons, OAM DMA and HDMA, the link port, and save states. See gb.h.
#include "gb.h"

#define STATE_VERSION 1

static void mcopy(void *d, const void *s, gb_u32 n) { gb_u8 *a = d; const gb_u8 *b = s; while (n--) *a++ = *b++; }
static void mzero(void *d, gb_u32 n) { gb_u8 *a = d; while (n--) *a++ = 0; }

// ---------------------------------------------------------------- the cartridge
static int mbc_of(gb_u8 type) {
    switch (type) {
    case 0x00: case 0x08: case 0x09: return 0;
    case 0x01: case 0x02: case 0x03: return 1;
    case 0x05: case 0x06: return 2;
    case 0x0f: case 0x10: case 0x11: case 0x12: case 0x13: return 3;
    case 0x19: case 0x1a: case 0x1b: case 0x1c: case 0x1d: case 0x1e: return 5;
    }
    return -1;
}
static int battery_of(gb_u8 t) {
    return t == 0x03 || t == 0x06 || t == 0x09 || t == 0x0f || t == 0x10 || t == 0x13 || t == 0x1b || t == 0x1e;
}
static gb_u32 cart_ram_bytes(const gb_u8 *rom) {
    if (mbc_of(rom[0x147]) == 2) return 512;
    static const gb_u32 sizes[6] = { 0, 2048, 8192, 32768, 131072, 65536 };
    return rom[0x149] < 6 ? sizes[rom[0x149]] : 0;
}
gb_u32 gb_ram_size(const gb_u8 *rom, gb_u32 size) {
    if (size < 0x150) return 0;
    gb_u32 n = cart_ram_bytes(rom);
    return n ? n : 1;                           // never 0, so the caller always has a buffer
}

int gb_load(Gb *gb, gb_u8 *rom, gb_u32 size) {
    if (size < 0x8000 || mbc_of(rom[0x147]) < 0) return 0;
    gb->rom = rom;
    gb->rom_banks = size / 0x4000;
    gb->rom_size = size;
    gb->ram_size = cart_ram_bytes(rom);
    int n = 0;
    for (int i = 0x134; i < (gb->cgb ? 0x143 : 0x144) && rom[i]; i++)
        gb->title[n++] = rom[i] >= 32 && rom[i] < 127 ? (char)rom[i] : ' ';
    gb->title[n] = 0;
    return 1;
}

// The state a boot ROM leaves behind, so no boot ROM is needed.
void gb_reset(Gb *gb) {
    gb_u8 *keep_ram = gb->ram;
    mzero(gb, (gb_u32)((gb_u8 *)&gb->state_end - (gb_u8 *)gb));
    gb->version = STATE_VERSION;
    gb->ram = keep_ram;
    gb->mbc = (gb_u8)mbc_of(gb->rom[0x147]);
    gb->has_battery = (gb_u8)battery_of(gb->rom[0x147]);
    gb->has_rtc = gb->rom[0x147] == 0x0f || gb->rom[0x147] == 0x10;
    gb->cgb = (gb->rom[0x143] & 0x80) != 0;
    if (gb->cgb) { gb->a = 0x11; gb->f = 0x80; gb->b = 0; gb->c = 0; gb->d = 0xff; gb->e = 0x56; gb->h = 0; gb->l = 0x0d; gb->div = 0x1ea0; }
    else { gb->a = 0x01; gb->f = 0xb0; gb->b = 0; gb->c = 0x13; gb->d = 0; gb->e = 0xd8; gb->h = 0x01; gb->l = 0x4d; gb->div = 0xabcc; }
    gb->sp = 0xfffe; gb->pc = 0x100;
    gb->rom_bank = 1; gb->rom_bank_lo = 1; gb->wram_bank = 1;
    for (int i = 0; i < 64; i++) { gb->bgpal[i] = 0xff; gb->objpal[i] = 0xff; }
    gb_u8 *io = gb->io;
    for (int i = 0; i < 0x80; i++) io[i] = 0xff;
    io[0x00] = 0xcf; io[0x01] = 0x00; io[0x02] = 0x7e; io[0x04] = gb->div >> 8;
    io[0x05] = 0; io[0x06] = 0; io[0x07] = 0xf8; io[0x0f] = 0xe1;
    io[0x40] = 0x91; io[0x41] = 0x85; io[0x42] = 0; io[0x43] = 0; io[0x44] = 0; io[0x45] = 0;
    io[0x47] = 0xfc; io[0x48] = 0xff; io[0x49] = 0xff; io[0x4a] = 0; io[0x4b] = 0;
    gb->ie = 0;
    gb->mode = 1; gb->dot = 0; io[0x44] = 0;
    // start at the beginning of a frame with the screen on
    gb->mode = 2;
    apu_reset(gb);
    if (!gb->dmg_colors[0] && !gb->dmg_colors[3])
        { gb->dmg_colors[0] = 0xe8f0d8; gb->dmg_colors[1] = 0xa0b890; gb->dmg_colors[2] = 0x587060; gb->dmg_colors[3] = 0x182828; }
}

static gb_u32 rom_offset(Gb *gb, gb_u16 a) {
    gb_u32 bank;
    if (a < 0x4000) bank = gb->mbc == 1 && gb->mbc1_mode ? (gb_u32)(gb->bank_hi << 5) : 0;
    else bank = gb->rom_bank;
    if (gb->rom_banks) bank %= gb->rom_banks;
    return bank * 0x4000 + (a & 0x3fff);
}
static int ram_index(Gb *gb, gb_u16 a, gb_u32 *at) {     // 0: no RAM there; 2: the clock
    if (!gb->ram_on) return 0;
    if (gb->mbc == 2) { *at = a & 0x1ff; return 1; }
    if (gb->mbc == 3 && gb->ram_bank >= 8) return gb->has_rtc && gb->ram_bank <= 0x0c ? 2 : 0;
    if (!gb->ram_size) return 0;
    gb_u32 bank = gb->ram_bank;
    if (gb->mbc == 1) bank = gb->mbc1_mode ? gb->bank_hi : 0;
    *at = (bank * 0x2000 + (a & 0x1fff)) % gb->ram_size;
    return 1;
}
static void cart_write(Gb *gb, gb_u16 a, gb_u8 v) {
    switch (gb->mbc) {
    case 1:
        if (a < 0x2000) gb->ram_on = (v & 0x0f) == 0x0a;
        else if (a < 0x4000) { gb->rom_bank_lo = v & 0x1f; if (!gb->rom_bank_lo) gb->rom_bank_lo = 1; }
        else if (a < 0x6000) gb->bank_hi = v & 3;
        else gb->mbc1_mode = v & 1;
        gb->rom_bank = (gb_u16)(gb->bank_hi << 5 | gb->rom_bank_lo);
        break;
    case 2:
        if (a < 0x4000) {
            if (a & 0x100) { gb->rom_bank = v & 0x0f; if (!gb->rom_bank) gb->rom_bank = 1; }
            else gb->ram_on = (v & 0x0f) == 0x0a;
        }
        break;
    case 3:
        if (a < 0x2000) gb->ram_on = (v & 0x0f) == 0x0a;
        else if (a < 0x4000) { gb->rom_bank = v & 0x7f; if (!gb->rom_bank) gb->rom_bank = 1; }
        else if (a < 0x6000) gb->ram_bank = v;
        else {
            if (gb->rtc_latch == 0 && v == 1) mcopy(gb->rtc_latched, gb->rtc, 5);
            gb->rtc_latch = v;
        }
        break;
    case 5:
        if (a < 0x2000) gb->ram_on = (v & 0x0f) == 0x0a;
        else if (a < 0x3000) gb->rom_bank = (gb_u16)((gb->rom_bank & 0x100) | v);
        else if (a < 0x4000) gb->rom_bank = (gb_u16)((gb->rom_bank & 0xff) | (v & 1) << 8);
        else if (a < 0x6000) gb->ram_bank = v & 0x0f;
        break;
    }
}

// The MBC3 clock: seconds, minutes, hours, the day's low byte, then the day's top bit,
// halt (bit 6) and the day counter's carry (bit 7).
static void rtc_second(Gb *gb) {
    gb_u8 *r = gb->rtc;
    if (r[4] & 0x40) return;
    if (++r[0] != 60) { r[0] &= 63; return; }
    r[0] = 0;
    if (++r[1] != 60) { r[1] &= 63; return; }
    r[1] = 0;
    if (++r[2] != 24) { r[2] &= 31; return; }
    r[2] = 0;
    if (++r[3]) return;
    if (r[4] & 1) r[4] = (gb_u8)((r[4] & 0xfe) | 0x80); else r[4] |= 1;
}
void gb_rtc_add(Gb *gb, gb_u32 seconds) {
    if (!gb->has_rtc) return;
    if (seconds > 86400u * 600) seconds = 86400u * 600;     // longer than the counter goes anyway
    while (seconds--) rtc_second(gb);
}

// ---------------------------------------------------------------- the timer
static void timer_cycle(Gb *gb) {          // 4 clocks
    if (gb->tima_reload) {
        gb->tima_reload = 0;
        gb->io[0x05] = gb->io[0x06];
        GB_IF(gb) |= INT_TIMER;
    }
    gb_u16 old = gb->div;
    gb->div += 4;
    gb_u8 tac = gb->io[0x07];
    if (tac & 4) {
        static const gb_u16 bit[4] = { 1 << 9, 1 << 3, 1 << 5, 1 << 7 };
        gb_u16 m = bit[tac & 3];
        if ((old & m) && !(gb->div & m) && ++gb->io[0x05] == 0) gb->tima_reload = 1;
    }
    // the sound's frame sequencer steps when DIV's bit 4 (bit 5 at double speed) falls
    gb_u16 fm = gb->double_speed ? 1 << 13 : 1 << 12;
    if ((old & fm) && !(gb->div & fm)) apu_frame_seq(gb);
}
static void div_write(Gb *gb) {            // writing DIV clears it, which can tick TIMA
    gb_u16 old = gb->div;
    gb->div = 0;
    gb_u8 tac = gb->io[0x07];
    static const gb_u16 bit[4] = { 1 << 9, 1 << 3, 1 << 5, 1 << 7 };
    if ((tac & 4) && (old & bit[tac & 3]) && ++gb->io[0x05] == 0) gb->tima_reload = 1;
    gb_u16 fm = gb->double_speed ? 1 << 13 : 1 << 12;
    if (old & fm) apu_frame_seq(gb);
}

// One machine cycle of everything but the CPU: the timer runs with the CPU (twice as fast at
// double speed), the picture and the sound at their own speed.
void gb_cycle(Gb *gb) {
    timer_cycle(gb);
    int clocks = gb->double_speed ? 2 : 4;
    gb->cycles += (gb_u32)clocks;           // in real-time clocks (4,194,304 a second)
    if (gb->io[0x40] & 0x80) ppu_step(gb, clocks);
    apu_step(gb, clocks);
    if (gb->hdma_go) { gb->hdma_go = 0; hdma_hblank(gb); }    // 16 bytes each HBlank
    if (gb->has_rtc && (gb->rtc_cycles += (gb_u32)clocks) >= 4194304) { gb->rtc_cycles -= 4194304; rtc_second(gb); }
}

// ---------------------------------------------------------------- the memory map
static gb_u8 joypad(Gb *gb) {
    gb_u8 sel = gb->io[0x00] & 0x30, v = 0x0f;
    if (!(sel & 0x10)) v &= (gb_u8)~(gb->keys & 0x0f);
    if (!(sel & 0x20)) v &= (gb_u8)~(gb->keys >> 4);
    return 0xc0 | sel | v;
}
static int vram_open(Gb *gb) { return !(gb->io[0x40] & 0x80) || gb->mode != 3; }
static int oam_open(Gb *gb) { return !(gb->io[0x40] & 0x80) || gb->mode < 2; }

gb_u8 gb_read(Gb *gb, gb_u16 a) {
    if (a < 0x8000) return gb->rom[rom_offset(gb, a)];
    if (a < 0xa000) return vram_open(gb) ? gb->vram[gb->vram_bank][a & 0x1fff] : 0xff;
    if (a < 0xc000) {
        gb_u32 at;
        int r = ram_index(gb, a, &at);
        if (r == 1) return gb->mbc == 2 ? (gb_u8)(gb->ram[at] | 0xf0) : gb->ram[at];
        if (r == 2) return gb->rtc_latched[gb->ram_bank - 8];
        return 0xff;
    }
    if (a < 0xd000) return gb->wram[0][a & 0xfff];
    if (a < 0xe000) return gb->wram[gb->wram_bank][a & 0xfff];
    if (a < 0xfe00) return gb_read(gb, a - 0x2000);
    if (a < 0xfea0) return oam_open(gb) ? gb->oam[a - 0xfe00] : 0xff;
    if (a < 0xff00) return 0xff;
    if (a == 0xffff) return gb->ie;
    if (a >= 0xff80) return gb->hram[a & 0x7f];
    gb_u8 r = a & 0x7f, *io = gb->io;
    if (r >= 0x10 && r < 0x40) return apu_read(gb, a);
    switch (r) {
    case 0x00: return joypad(gb);
    case 0x04: return gb->div >> 8;
    case 0x07: return io[r] | 0xf8;
    case 0x0f: return io[r] | 0xe0;
    case 0x41: return (io[r] & 0x78) | 0x80 | ((gb->io[0x40] & 0x80) ? gb->mode : 0) | (io[0x44] == io[0x45] ? 4 : 0);
    case 0x4d: return gb->cgb ? (gb_u8)(0x7e | gb->double_speed << 7 | (io[r] & 1)) : 0xff;
    case 0x4f: return gb->cgb ? 0xfe | gb->vram_bank : 0xff;
    case 0x55: return gb->cgb ? (gb_u8)((gb->hdma_on ? 0 : 0x80) | ((gb->hdma_left - 1) & 0x7f)) : 0xff;
    case 0x68: case 0x6a: return gb->cgb ? io[r] | 0x40 : 0xff;
    case 0x69: return gb->cgb ? gb->bgpal[io[0x68] & 0x3f] : 0xff;
    case 0x6b: return gb->cgb ? gb->objpal[io[0x6a] & 0x3f] : 0xff;
    case 0x70: return gb->cgb ? 0xf8 | gb->wram_bank : 0xff;
    case 0x01: case 0x02: case 0x05: case 0x06: case 0x40: case 0x42: case 0x43: case 0x44:
    case 0x45: case 0x47: case 0x48: case 0x49: case 0x4a: case 0x4b:
        return io[r];
    }
    return 0xff;
}

static void hdma_copy16(Gb *gb) {
    for (int i = 0; i < 16; i++) {
        gb_u8 v = gb_read(gb, gb->hdma_src++);
        gb->vram[gb->vram_bank][(gb->hdma_dst++) & 0x1fff] = v;
    }
    gb->hdma_dst &= 0x1fff;
    if (--gb->hdma_left == 0) gb->hdma_on = 0;
}
void hdma_hblank(Gb *gb) {
    if (!gb->hdma_on || gb->halted) return;
    hdma_copy16(gb);
    for (int i = 0; i < (gb->double_speed ? 16 : 8); i++) gb_cycle(gb);
}

void gb_write(Gb *gb, gb_u16 a, gb_u8 v) {
    if (a < 0x8000) { cart_write(gb, a, v); return; }
    if (a < 0xa000) { if (vram_open(gb)) gb->vram[gb->vram_bank][a & 0x1fff] = v; return; }
    if (a < 0xc000) {
        gb_u32 at;
        int r = ram_index(gb, a, &at);
        if (r == 1) { gb->ram[at] = gb->mbc == 2 ? v & 0x0f : v; gb->ram_dirty = 1; }
        else if (r == 2) {
            gb_u8 *t = &gb->rtc[gb->ram_bank - 8];
            static const gb_u8 mask[5] = { 63, 63, 31, 255, 0xc1 };
            *t = v & mask[gb->ram_bank - 8];
            if (gb->ram_bank == 8) gb->rtc_cycles = 0;
            gb->ram_dirty = 1;
        }
        return;
    }
    if (a < 0xd000) { gb->wram[0][a & 0xfff] = v; return; }
    if (a < 0xe000) { gb->wram[gb->wram_bank][a & 0xfff] = v; return; }
    if (a < 0xfe00) { gb_write(gb, a - 0x2000, v); return; }
    if (a < 0xfea0) { if (oam_open(gb)) gb->oam[a - 0xfe00] = v; return; }
    if (a < 0xff00) return;
    if (a == 0xffff) { gb->ie = v; return; }
    if (a >= 0xff80) { gb->hram[a & 0x7f] = v; return; }
    gb_u8 r = a & 0x7f, *io = gb->io;
    if (r >= 0x10 && r < 0x40) { apu_write(gb, a, v); return; }
    switch (r) {
    case 0x00: io[r] = v & 0x30; return;
    case 0x01: io[r] = v; return;
    case 0x02:
        io[r] = v | 0x7e;
        if ((v & 0x81) == 0x81) {           // a transfer with our own clock: nobody on the other end
            if (gb->serial_out) gb->serial_out(io[0x01]);
            io[0x01] = 0xff;
            io[r] &= 0x7f;
            GB_IF(gb) |= INT_SERIAL;
        }
        return;
    case 0x04: div_write(gb); return;
    case 0x05: if (!gb->tima_reload) io[r] = v; return;
    case 0x06: io[r] = v; return;
    case 0x07: io[r] = v & 7; return;
    case 0x0f: io[r] = v & 0x1f; return;
    case 0x40:
        if ((io[r] & 0x80) && !(v & 0x80)) ppu_lcd_off(gb);
        if (!(io[r] & 0x80) && (v & 0x80)) { gb->dot = 0; gb->mode = 2; gb->frame_skip = 1; io[0x44] = 0; }
        io[r] = v;
        ppu_stat_update(gb);
        return;
    case 0x41: io[r] = v & 0x78; ppu_stat_update(gb); return;
    case 0x44: return;
    case 0x45: io[r] = v; ppu_stat_update(gb); return;
    case 0x46: {                            // OAM DMA (all at once)
        gb_u16 src = (gb_u16)(v << 8);
        for (int i = 0; i < 0xa0; i++) gb->oam[i] = gb_read(gb, (gb_u16)(src + i));
        io[r] = v;
        return;
    }
    case 0x42: case 0x43: case 0x47: case 0x48: case 0x49: case 0x4a: case 0x4b:
        io[r] = v; return;
    }
    if (!gb->cgb) return;
    switch (r) {
    case 0x4d: io[r] = v & 1; return;
    case 0x4f: gb->vram_bank = v & 1; return;
    case 0x51: gb->hdma_src = (gb_u16)((gb->hdma_src & 0x00f0) | v << 8); return;
    case 0x52: gb->hdma_src = (gb_u16)((gb->hdma_src & 0xff00) | (v & 0xf0)); return;
    case 0x53: gb->hdma_dst = (gb_u16)((gb->hdma_dst & 0x00f0) | (v & 0x1f) << 8); return;
    case 0x54: gb->hdma_dst = (gb_u16)((gb->hdma_dst & 0x1f00) | (v & 0xf0)); return;
    case 0x55:
        if (gb->hdma_on && !(v & 0x80)) { gb->hdma_on = 0; return; }     // stops an HBlank copy
        gb->hdma_left = (v & 0x7f) + 1;
        if (v & 0x80) {
            gb->hdma_on = 1;
            if ((io[0x40] & 0x80) == 0 || gb->mode == 0) hdma_hblank(gb);
        } else {                            // all now: 8 machine cycles each 16 bytes
            gb->hdma_on = 1;
            while (gb->hdma_on) { hdma_copy16(gb); for (int i = 0; i < (gb->double_speed ? 16 : 8); i++) gb_cycle(gb); }
        }
        return;
    case 0x68: case 0x6a: io[r] = v & 0xbf; return;
    case 0x69: case 0x6b: {
        gb_u8 *spec = &io[r - 1], *pal = r == 0x69 ? gb->bgpal : gb->objpal;
        pal[*spec & 0x3f] = v;
        if (*spec & 0x80) *spec = (gb_u8)((*spec & 0x80) | ((*spec + 1) & 0x3f));
        return;
    }
    case 0x70: gb->wram_bank = v & 7; if (!gb->wram_bank) gb->wram_bank = 1; return;
    }
}

// ---------------------------------------------------------------- running
void gb_frame(Gb *gb) {
    gb->frame_ready = 0;
    gb->audio_len = 0;
    // a frame is 70224 clocks; with the screen off there's no picture, so stop at the same time
    gb->cycles = 0;
    while (!gb->frame_ready && gb->cycles < 70224u) gb_cpu_step(gb);
}
// Runs for at least n machine cycles' worth of clocks (for the screen-off case and tests).
void gb_run_clocks(Gb *gb, gb_u32 clocks) {
    gb->cycles = 0;
    while (gb->cycles < clocks) gb_cpu_step(gb);
}

// ---------------------------------------------------------------- saving
gb_u32 gb_save_size(Gb *gb) { return gb->ram_size + (gb->has_rtc ? 48 : 0); }
static void put32(gb_u8 *p, gb_u32 v) { p[0] = (gb_u8)v; p[1] = (gb_u8)(v >> 8); p[2] = (gb_u8)(v >> 16); p[3] = (gb_u8)(v >> 24); }
static gb_u32 get32(const gb_u8 *p) { return p[0] | p[1] << 8 | p[2] << 16 | (gb_u32)p[3] << 24; }
void gb_save_write(Gb *gb, gb_u8 *out, gb_u32 unix_time) {
    mcopy(out, gb->ram, gb->ram_size);
    if (!gb->has_rtc) return;
    gb_u8 *p = out + gb->ram_size;
    for (int i = 0; i < 5; i++) put32(p + i * 4, gb->rtc[i]);
    for (int i = 0; i < 5; i++) put32(p + 20 + i * 4, gb->rtc_latched[i]);
    put32(p + 40, unix_time); put32(p + 44, 0);
}
gb_u32 gb_save_read(Gb *gb, const gb_u8 *in, gb_u32 len) {
    mcopy(gb->ram, in, len < gb->ram_size ? len : gb->ram_size);
    if (!gb->has_rtc || len < gb->ram_size + 44) return 0;
    const gb_u8 *p = in + gb->ram_size;
    for (int i = 0; i < 5; i++) { gb->rtc[i] = (gb_u8)get32(p + i * 4); gb->rtc_latched[i] = (gb_u8)get32(p + 20 + i * 4); }
    return get32(p + 40);
}

gb_u32 gb_state_size(Gb *gb) { return 8 + (gb_u32)((gb_u8 *)&gb->state_end - (gb_u8 *)gb) + gb->ram_size; }
void gb_state_write(Gb *gb, gb_u8 *out) {
    gb_u32 n = (gb_u32)((gb_u8 *)&gb->state_end - (gb_u8 *)gb);
    mcopy(out, "GBCSTATE", 8);
    mcopy(out + 8, gb, n);
    mcopy(out + 8 + n, gb->ram, gb->ram_size);
}
int gb_state_read(Gb *gb, const gb_u8 *in, gb_u32 len) {
    gb_u32 n = (gb_u32)((gb_u8 *)&gb->state_end - (gb_u8 *)gb);
    if (len != 8 + n + gb->ram_size) return 0;
    const char *m = "GBCSTATE";
    for (int i = 0; i < 8; i++) if (in[i] != (gb_u8)m[i]) return 0;
    if (get32(in + 8) != STATE_VERSION) return 0;
    mcopy(gb, in + 8, n);
    mcopy(gb->ram, in + 8 + n, gb->ram_size);
    gb->ram_dirty = 1;
    return 1;
}

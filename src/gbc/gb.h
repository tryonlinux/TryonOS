// gb.h: a Game Boy and Game Boy Color, in plain C (src/gbc). No TryonOS calls in here, so the
// same files build on the Mac to run test ROMs (tests/gbc_test.c) and on TryonOS for /bin/games/gbc.
//
// Written from the public hardware documentation (Pan Docs, gbdev.io) and checked with test
// ROMs: Blargg's cpu_instrs, instr_timing and mem_timing, and Matt Currie's dmg-acid2 and
// cgb-acid2. No boot ROM is needed: the machine starts as if one had just finished.
//
//   gb_load(gb, rom, size)     set up for a cartridge (0 if it isn't one we can run)
//   gb_frame(gb)               run until the next picture is ready (gb->screen, 160x144)
//   gb->keys                   the buttons held: GB_A | GB_B | ...
//   gb->audio / audio_len      the sound of that frame, 48 kHz stereo
//   gb->ram / ram_size         the cartridge's battery-backed memory (save it in a .sav)
#pragma once
#include <stdint.h>

typedef uint8_t  gb_u8;
typedef uint16_t gb_u16;
typedef uint32_t gb_u32;

enum { GB_RIGHT = 1, GB_LEFT = 2, GB_UP = 4, GB_DOWN = 8, GB_A = 16, GB_B = 32, GB_SELECT = 64, GB_START = 128 };
enum { GB_W = 160, GB_H = 144, GB_RATE = 48000, GB_AUDIO_MAX = 4096 };

typedef struct {
    gb_u8 on, dac, duty, duty_pos, vol, env_dir, env_period, env_timer, len_on;
    gb_u16 freq, len;
    int timer;
    // channel 1's sweep
    gb_u8 sw_period, sw_neg, sw_shift, sw_timer, sw_on, sw_negated;
    gb_u16 sw_shadow;
    // channel 3: where in the wave, and the volume shift; channel 4: the noise register
    gb_u8 pos, sample, wvol;
    gb_u16 lfsr;
} GbChannel;

typedef struct Gb {
    // ---- saved in a save state from here ...
    gb_u32 version;
    // CPU
    gb_u8 a, f, b, c, d, e, h, l;
    gb_u16 sp, pc;
    gb_u8 ime, ime_next, halted, halt_bug, stopped;
    // the machine
    gb_u8 cgb;                      // running as a Game Boy Color
    gb_u8 double_speed;
    gb_u8 vram[2][0x2000], wram[8][0x1000], oam[0xa0], hram[0x80], io[0x80], ie;
    gb_u8 vram_bank, wram_bank;
    gb_u8 bgpal[64], objpal[64];
    // the cartridge's banks and clock
    gb_u8 mbc, has_battery, has_rtc, ram_on, rom_bank_lo, bank_hi, mbc1_mode;
    gb_u16 rom_bank;
    gb_u8 ram_bank;
    gb_u8 rtc[5], rtc_latched[5], rtc_latch;
    gb_u32 rtc_cycles;
    // timer: the 16-bit counter whose top byte is DIV
    gb_u16 div;
    gb_u8 tima_reload;
    // HDMA (Game Boy Color)
    gb_u16 hdma_src, hdma_dst;
    gb_u8 hdma_left, hdma_on, hdma_go;
    // the picture
    int dot;                        // 0..455 along the line
    gb_u8 mode, stat_line, window_line, window_seen, frame_skip;
    // sound
    GbChannel ch[4];
    gb_u8 wave[16];
    int fs_step;
    float hp_l, hp_r;
    gb_u32 sample_acc;
    // ---- ... to here
    gb_u32 state_end;

    gb_u8 keys;                     // the buttons held (GB_*), set by whoever runs it
    gb_u8 *rom, *ram;
    gb_u32 rom_size, ram_size, rom_banks;
    int ram_dirty;                  // the game wrote to its battery memory since this was last 0
    int frame_ready;
    gb_u32 cycles;                  // clocks run in this gb_frame
    gb_u32 screen[GB_W * GB_H];     // 0xRRGGBB
    gb_u32 dmg_colors[4];           // the shades for Game Boy (not Color) games
    short audio[GB_AUDIO_MAX * 2];
    int audio_len;                  // frames in audio
    int muted;                      // still makes sound (for timing) but zeros
    void (*serial_out)(gb_u8 c);    // test ROMs print through the link port
    char title[17];
} Gb;

int gb_load(Gb *gb, gb_u8 *rom, gb_u32 size);   // rom stays the caller's; gb->ram is malloc'd by the caller after (gb_ram_size)
gb_u32 gb_ram_size(const gb_u8 *rom, gb_u32 size);   // how many bytes of battery memory it needs (+ the clock)
void gb_reset(Gb *gb);
void gb_frame(Gb *gb);              // at most one frame's time (70224 clocks), less if a picture comes sooner
void gb_run_clocks(Gb *gb, gb_u32 clocks);
// The clock in MBC3 cartridges: time passes while the Game Boy is off, so the frontend
// says how many seconds passed since the save was made.
void gb_rtc_add(Gb *gb, gb_u32 seconds);
// .sav files: the battery memory, then (with a clock) the clock's 10 registers as 4-byte
// numbers and an 8-byte time, the layout other emulators use too.
gb_u32 gb_save_size(Gb *gb);
void gb_save_write(Gb *gb, gb_u8 *out, gb_u32 unix_time);
gb_u32 gb_save_read(Gb *gb, const gb_u8 *in, gb_u32 len);   // returns the time it was saved (0: none)
// Save states: everything from version to state_end, then the cartridge memory.
gb_u32 gb_state_size(Gb *gb);
void gb_state_write(Gb *gb, gb_u8 *out);
int gb_state_read(Gb *gb, const gb_u8 *in, gb_u32 len);

// inside the emulator (gb.c, ppu.c, apu.c)
void gb_cycle(Gb *gb);              // one machine cycle (4 clocks) of everything but the CPU
gb_u8 gb_read(Gb *gb, gb_u16 a);
void gb_write(Gb *gb, gb_u16 a, gb_u8 v);
void ppu_step(Gb *gb, int dots);
void ppu_lcd_off(Gb *gb);
void ppu_stat_update(Gb *gb);
void apu_step(Gb *gb, int clocks);
void apu_frame_seq(Gb *gb);
gb_u8 apu_read(Gb *gb, gb_u16 a);
void apu_write(Gb *gb, gb_u16 a, gb_u8 v);
void apu_reset(Gb *gb);
void hdma_hblank(Gb *gb);
void gb_cpu_step(Gb *gb);

#define GB_IF(gb) ((gb)->io[0x0f])
enum { INT_VBLANK = 1, INT_STAT = 2, INT_TIMER = 4, INT_SERIAL = 8, INT_JOYPAD = 16 };

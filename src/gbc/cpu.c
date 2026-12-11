// cpu.c: the Game Boy's CPU (the Sharp SM83): all 500 instructions, interrupts, HALT and STOP.
// Every memory access is one machine cycle and runs the rest of the machine for that cycle
// (gb_cycle), so instruction timing comes out right without a table.
#include "gb.h"

#define FZ 0x80
#define FN 0x40
#define FH 0x20
#define FC 0x10

static gb_u8 rd(Gb *g, gb_u16 a) { gb_cycle(g); return gb_read(g, a); }
static void wr(Gb *g, gb_u16 a, gb_u8 v) { gb_cycle(g); gb_write(g, a, v); }
static void idle(Gb *g) { gb_cycle(g); }
static gb_u8 imm(Gb *g) {
    gb_u8 v = rd(g, g->pc);
    if (g->halt_bug) g->halt_bug = 0; else g->pc++;
    return v;
}
static gb_u16 imm16(Gb *g) { gb_u8 lo = imm(g); return (gb_u16)(lo | imm(g) << 8); }

#define BC ((gb_u16)(g->b << 8 | g->c))
#define DE ((gb_u16)(g->d << 8 | g->e))
#define HL ((gb_u16)(g->h << 8 | g->l))
static void set_bc(Gb *g, gb_u16 v) { g->b = (gb_u8)(v >> 8); g->c = (gb_u8)v; }
static void set_de(Gb *g, gb_u16 v) { g->d = (gb_u8)(v >> 8); g->e = (gb_u8)v; }
static void set_hl(Gb *g, gb_u16 v) { g->h = (gb_u8)(v >> 8); g->l = (gb_u8)v; }

static void push(Gb *g, gb_u16 v) { idle(g); wr(g, --g->sp, (gb_u8)(v >> 8)); wr(g, --g->sp, (gb_u8)v); }
static gb_u16 pop(Gb *g) { gb_u8 lo = rd(g, g->sp++); return (gb_u16)(lo | rd(g, g->sp++) << 8); }

// r8: 0 B, 1 C, 2 D, 3 E, 4 H, 5 L, 6 (HL), 7 A
static gb_u8 get8(Gb *g, int r) {
    switch (r) {
    case 0: return g->b; case 1: return g->c; case 2: return g->d; case 3: return g->e;
    case 4: return g->h; case 5: return g->l; case 6: return rd(g, HL); default: return g->a;
    }
}
static void set8(Gb *g, int r, gb_u8 v) {
    switch (r) {
    case 0: g->b = v; break; case 1: g->c = v; break; case 2: g->d = v; break; case 3: g->e = v; break;
    case 4: g->h = v; break; case 5: g->l = v; break; case 6: wr(g, HL, v); break; default: g->a = v;
    }
}
// rr: 0 BC, 1 DE, 2 HL, 3 SP
static gb_u16 get16(Gb *g, int r) { return r == 0 ? BC : r == 1 ? DE : r == 2 ? HL : g->sp; }
static void set16(Gb *g, int r, gb_u16 v) {
    if (r == 0) set_bc(g, v); else if (r == 1) set_de(g, v); else if (r == 2) set_hl(g, v); else g->sp = v;
}
static int cond(Gb *g, int c) {
    switch (c) {
    case 0: return !(g->f & FZ); case 1: return (g->f & FZ) != 0;
    case 2: return !(g->f & FC); default: return (g->f & FC) != 0;
    }
}

static void alu(Gb *g, int op, gb_u8 v) {
    gb_u8 a = g->a, c = (g->f & FC) ? 1 : 0;
    int r;
    switch (op) {
    case 0: r = a + v;      g->f = (gb_u8)(((r & 0xff) ? 0 : FZ) | (((a & 15) + (v & 15)) > 15 ? FH : 0) | (r > 255 ? FC : 0)); g->a = (gb_u8)r; break;
    case 1: r = a + v + c;  g->f = (gb_u8)(((r & 0xff) ? 0 : FZ) | (((a & 15) + (v & 15) + c) > 15 ? FH : 0) | (r > 255 ? FC : 0)); g->a = (gb_u8)r; break;
    case 2: r = a - v;      g->f = (gb_u8)(((r & 0xff) ? 0 : FZ) | FN | ((a & 15) < (v & 15) ? FH : 0) | (r < 0 ? FC : 0)); g->a = (gb_u8)r; break;
    case 3: r = a - v - c;  g->f = (gb_u8)(((r & 0xff) ? 0 : FZ) | FN | ((a & 15) < (v & 15) + c ? FH : 0) | (r < 0 ? FC : 0)); g->a = (gb_u8)r; break;
    case 4: g->a = a & v;   g->f = (gb_u8)((g->a ? 0 : FZ) | FH); break;
    case 5: g->a = a ^ v;   g->f = g->a ? 0 : FZ; break;
    case 6: g->a = a | v;   g->f = g->a ? 0 : FZ; break;
    default: r = a - v;     g->f = (gb_u8)(((r & 0xff) ? 0 : FZ) | FN | ((a & 15) < (v & 15) ? FH : 0) | (r < 0 ? FC : 0)); break;
    }
}
static gb_u8 inc8(Gb *g, gb_u8 v) {
    gb_u8 r = v + 1;
    g->f = (gb_u8)((g->f & FC) | (r ? 0 : FZ) | ((v & 15) == 15 ? FH : 0));
    return r;
}
static gb_u8 dec8(Gb *g, gb_u8 v) {
    gb_u8 r = v - 1;
    g->f = (gb_u8)((g->f & FC) | (r ? 0 : FZ) | FN | ((v & 15) == 0 ? FH : 0));
    return r;
}
static gb_u16 sp_plus(Gb *g, gb_u8 e) {    // SP + signed e, with the flags of the low byte's add
    gb_u16 sp = g->sp;
    g->f = (gb_u8)((((sp & 15) + (e & 15)) > 15 ? FH : 0) | (((sp & 255) + e) > 255 ? FC : 0));
    return (gb_u16)(sp + (signed char)e);
}

static void cb(Gb *g) {
    gb_u8 op = imm(g);
    int r = op & 7, x = op >> 6, y = op >> 3 & 7;
    gb_u8 v = get8(g, r), c;
    if (x == 1) {                           // BIT y
        g->f = (gb_u8)((g->f & FC) | FH | ((v >> y & 1) ? 0 : FZ));
        return;
    }
    if (x == 2) { set8(g, r, v & (gb_u8)~(1 << y)); return; }     // RES
    if (x == 3) { set8(g, r, v | (gb_u8)(1 << y)); return; }      // SET
    switch (y) {
    case 0: c = v >> 7; v = (gb_u8)(v << 1 | c); break;                       // RLC
    case 1: c = v & 1; v = (gb_u8)(v >> 1 | c << 7); break;                   // RRC
    case 2: c = v >> 7; v = (gb_u8)(v << 1 | ((g->f & FC) ? 1 : 0)); break;   // RL
    case 3: c = v & 1; v = (gb_u8)(v >> 1 | ((g->f & FC) ? 0x80 : 0)); break; // RR
    case 4: c = v >> 7; v = (gb_u8)(v << 1); break;                           // SLA
    case 5: c = v & 1; v = (gb_u8)((v >> 1) | (v & 0x80)); break;             // SRA
    case 6: c = 0; v = (gb_u8)(v << 4 | v >> 4); break;                       // SWAP
    default: c = v & 1; v >>= 1; break;                                       // SRL
    }
    g->f = (gb_u8)((v ? 0 : FZ) | (c ? FC : 0));
    set8(g, r, v);
}

static void interrupt(Gb *g) {
    idle(g); idle(g);
    g->ime = 0;
    wr(g, --g->sp, (gb_u8)(g->pc >> 8));
    gb_u8 pending = g->ie & GB_IF(g) & 0x1f;    // looked at again after the first push
    wr(g, --g->sp, (gb_u8)g->pc);
    if (!pending) { g->pc = 0; idle(g); return; }
    int n = 0;
    while (!(pending >> n & 1)) n++;
    GB_IF(g) &= (gb_u8)~(1 << n);
    g->pc = (gb_u16)(0x40 + n * 8);
    idle(g);
}

void gb_cpu_step(Gb *g) {
    gb_u8 pending = g->ie & GB_IF(g) & 0x1f;
    if (g->halted || g->stopped) {
        if (!pending) { idle(g); return; }
        g->halted = 0;
        if (g->stopped) g->stopped = 0;
    }
    if (g->ime_next) { if (g->ime_next == 1) g->ime = 1; g->ime_next--; }
    if (g->ime && pending) { interrupt(g); return; }

    gb_u8 op = imm(g);
    if (op >= 0x40 && op < 0x80) {          // LD r, r' (and HALT)
        if (op == 0x76) {
            if (!g->ime && pending) g->halt_bug = 1;      // the next byte is read twice
            else g->halted = 1;
            return;
        }
        set8(g, op >> 3 & 7, get8(g, op & 7));
        return;
    }
    if (op >= 0x80 && op < 0xc0) { alu(g, op >> 3 & 7, get8(g, op & 7)); return; }

    int y = op >> 3 & 7, p = op >> 4 & 3;
    switch (op) {
    case 0x00: return;                                                       // NOP
    case 0x10:                                                               // STOP
        imm(g);
        if (g->cgb && (g->io[0x4d] & 1)) {   // the Color's speed switch
            g->double_speed ^= 1;
            g->io[0x4d] = 0;
            g->div = 0;
        } else g->stopped = 1;
        return;
    case 0x01: case 0x11: case 0x21: case 0x31: set16(g, p, imm16(g)); return;
    case 0x02: wr(g, BC, g->a); return;
    case 0x12: wr(g, DE, g->a); return;
    case 0x22: wr(g, HL, g->a); set_hl(g, HL + 1); return;
    case 0x32: wr(g, HL, g->a); set_hl(g, HL - 1); return;
    case 0x0a: g->a = rd(g, BC); return;
    case 0x1a: g->a = rd(g, DE); return;
    case 0x2a: g->a = rd(g, HL); set_hl(g, HL + 1); return;
    case 0x3a: g->a = rd(g, HL); set_hl(g, HL - 1); return;
    case 0x03: case 0x13: case 0x23: case 0x33: set16(g, p, get16(g, p) + 1); idle(g); return;
    case 0x0b: case 0x1b: case 0x2b: case 0x3b: set16(g, p, get16(g, p) - 1); idle(g); return;
    case 0x09: case 0x19: case 0x29: case 0x39: {                           // ADD HL, rr
        gb_u16 hl = HL, v = get16(g, p);
        gb_u32 r = (gb_u32)hl + v;
        g->f = (gb_u8)((g->f & FZ) | (((hl & 0xfff) + (v & 0xfff)) > 0xfff ? FH : 0) | (r > 0xffff ? FC : 0));
        set_hl(g, (gb_u16)r);
        idle(g);
        return;
    }
    case 0x04: case 0x0c: case 0x14: case 0x1c: case 0x24: case 0x2c: case 0x34: case 0x3c:
        set8(g, y, inc8(g, get8(g, y))); return;
    case 0x05: case 0x0d: case 0x15: case 0x1d: case 0x25: case 0x2d: case 0x35: case 0x3d:
        set8(g, y, dec8(g, get8(g, y))); return;
    case 0x06: case 0x0e: case 0x16: case 0x1e: case 0x26: case 0x2e: case 0x36: case 0x3e:
        set8(g, y, imm(g)); return;
    case 0x07: { gb_u8 c = g->a >> 7; g->a = (gb_u8)(g->a << 1 | c); g->f = c ? FC : 0; return; }     // RLCA
    case 0x0f: { gb_u8 c = g->a & 1; g->a = (gb_u8)(g->a >> 1 | c << 7); g->f = c ? FC : 0; return; } // RRCA
    case 0x17: { gb_u8 c = g->a >> 7; g->a = (gb_u8)(g->a << 1 | ((g->f & FC) ? 1 : 0)); g->f = c ? FC : 0; return; }
    case 0x1f: { gb_u8 c = g->a & 1; g->a = (gb_u8)(g->a >> 1 | ((g->f & FC) ? 0x80 : 0)); g->f = c ? FC : 0; return; }
    case 0x27: {                                                             // DAA
        int a = g->a;
        if (!(g->f & FN)) {
            if ((g->f & FC) || a > 0x99) { a += 0x60; g->f |= FC; }
            if ((g->f & FH) || (a & 15) > 9) a += 6;
        } else {
            if (g->f & FC) a -= 0x60;
            if (g->f & FH) a -= 6;
        }
        g->a = (gb_u8)a;
        g->f = (gb_u8)((g->f & (FN | FC)) | (g->a ? 0 : FZ));
        return;
    }
    case 0x2f: g->a = ~g->a; g->f |= FN | FH; return;                       // CPL
    case 0x37: g->f = (gb_u8)((g->f & FZ) | FC); return;                    // SCF
    case 0x3f: g->f = (gb_u8)((g->f & FZ) | ((g->f & FC) ? 0 : FC)); return; // CCF
    case 0x08: { gb_u16 a = imm16(g); wr(g, a, (gb_u8)g->sp); wr(g, a + 1, (gb_u8)(g->sp >> 8)); return; }
    case 0x18: { signed char e = (signed char)imm(g); idle(g); g->pc = (gb_u16)(g->pc + e); return; }
    case 0x20: case 0x28: case 0x30: case 0x38: {
        signed char e = (signed char)imm(g);
        if (cond(g, y - 4)) { idle(g); g->pc = (gb_u16)(g->pc + e); }
        return;
    }
    case 0xc0: case 0xc8: case 0xd0: case 0xd8: idle(g); if (cond(g, y)) { g->pc = pop(g); idle(g); } return;
    case 0xc9: g->pc = pop(g); idle(g); return;
    case 0xd9: g->pc = pop(g); idle(g); g->ime = 1; g->ime_next = 0; return;          // RETI
    case 0xc2: case 0xca: case 0xd2: case 0xda: { gb_u16 a = imm16(g); if (cond(g, y)) { idle(g); g->pc = a; } return; }
    case 0xc3: { gb_u16 a = imm16(g); idle(g); g->pc = a; return; }
    case 0xe9: g->pc = HL; return;
    case 0xc4: case 0xcc: case 0xd4: case 0xdc: { gb_u16 a = imm16(g); if (cond(g, y)) { push(g, g->pc); g->pc = a; } return; }
    case 0xcd: { gb_u16 a = imm16(g); push(g, g->pc); g->pc = a; return; }
    case 0xc7: case 0xcf: case 0xd7: case 0xdf: case 0xe7: case 0xef: case 0xf7: case 0xff:
        push(g, g->pc); g->pc = (gb_u16)(y * 8); return;
    case 0xc1: set_bc(g, pop(g)); return;
    case 0xd1: set_de(g, pop(g)); return;
    case 0xe1: set_hl(g, pop(g)); return;
    case 0xf1: { gb_u16 v = pop(g); g->a = (gb_u8)(v >> 8); g->f = (gb_u8)v & 0xf0; return; }
    case 0xc5: push(g, BC); return;
    case 0xd5: push(g, DE); return;
    case 0xe5: push(g, HL); return;
    case 0xf5: push(g, (gb_u16)(g->a << 8 | g->f)); return;
    case 0xc6: case 0xce: case 0xd6: case 0xde: case 0xe6: case 0xee: case 0xf6: case 0xfe:
        alu(g, y, imm(g)); return;
    case 0xcb: cb(g); return;
    case 0xe0: wr(g, (gb_u16)(0xff00 | imm(g)), g->a); return;
    case 0xf0: g->a = rd(g, (gb_u16)(0xff00 | imm(g))); return;
    case 0xe2: wr(g, (gb_u16)(0xff00 | g->c), g->a); return;
    case 0xf2: g->a = rd(g, (gb_u16)(0xff00 | g->c)); return;
    case 0xea: wr(g, imm16(g), g->a); return;
    case 0xfa: g->a = rd(g, imm16(g)); return;
    case 0xe8: { gb_u8 e = imm(g); g->sp = sp_plus(g, e); idle(g); idle(g); return; }
    case 0xf8: { gb_u8 e = imm(g); set_hl(g, sp_plus(g, e)); idle(g); return; }
    case 0xf9: g->sp = HL; idle(g); return;
    case 0xf3: g->ime = 0; g->ime_next = 0; return;                          // DI
    case 0xfb: if (!g->ime && !g->ime_next) g->ime_next = 2; return;         // EI: after the next one
    }
    // d3 db dd e3 e4 eb ec ed f4 fc fd: no such instruction; the real CPU locks up
    g->pc--;
    g->halted = 1;
    g->ie = 0;
}

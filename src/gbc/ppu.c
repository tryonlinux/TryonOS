// ppu.c: the Game Boy's picture. Each line: 80 dots looking through OAM for sprites (mode 2),
// 172 drawing (mode 3), the rest waiting (HBlank, mode 0); lines 144-153 are VBlank (mode 1).
// A line is drawn all at once when its HBlank starts: background, window, then sprites, with
// the Game Boy's and the Color's priority rules.
#include "gb.h"

void ppu_stat_update(Gb *g) {
    gb_u8 s = g->io[0x41], on = (g->io[0x40] & 0x80) != 0;
    int line = on && (((s & 0x40) && g->io[0x44] == g->io[0x45]) ||
                      ((s & 0x08) && g->mode == 0) || ((s & 0x10) && g->mode == 1) ||
                      ((s & 0x20) && g->mode == 2));
    if (line && !g->stat_line) GB_IF(g) |= INT_STAT;     // only when it goes from off to on
    g->stat_line = (gb_u8)line;
}

static gb_u32 cgb_color(const gb_u8 *pal, int i) {
    int v = pal[i * 2] | pal[i * 2 + 1] << 8;
    int r = v & 31, gr = v >> 5 & 31, b = v >> 10 & 31;
    // a little of each into the others, the way the Color's screen looks less raw than full RGB
    int R = (r * 26 + gr * 4 + b * 2) >> 5, G = (gr * 24 + b * 8) >> 5, B = (r * 6 + gr * 4 + b * 22) >> 5;
    if (R > 31) R = 31;
    if (G > 31) G = 31;
    if (B > 31) B = 31;
    return (gb_u32)((R << 3 | R >> 2) << 16 | (G << 3 | G >> 2) << 8 | (B << 3 | B >> 2));
}

void ppu_lcd_off(Gb *g) {
    g->io[0x44] = 0;
    g->dot = 0;
    g->mode = 0;
    g->window_line = 0;
    g->window_seen = 0;
    gb_u32 white = g->cgb ? 0xffffff : g->dmg_colors[0];
    for (int i = 0; i < GB_W * GB_H; i++) g->screen[i] = white;
}

static void draw_line(Gb *g) {
    gb_u8 *io = g->io, lcdc = io[0x40];
    int ly = io[0x44], scx = io[0x43], scy = io[0x42], wx = io[0x4b] - 7;
    gb_u8 col[GB_W], attr[GB_W];
    gb_u32 *out = g->screen + ly * GB_W;
    int bg_on = g->cgb || (lcdc & 1);
    int win = (lcdc & 0x20) && g->window_seen && io[0x4b] <= 166 && (g->cgb || (lcdc & 1));

    for (int x = 0; x < GB_W; x++) {
        if (!bg_on) { col[x] = 0; attr[x] = 0; continue; }
        int px, py, map;
        if (win && x >= wx) { px = x - wx; py = g->window_line; map = (lcdc & 0x40) ? 0x1c00 : 0x1800; }
        else { px = (x + scx) & 255; py = (ly + scy) & 255; map = (lcdc & 0x08) ? 0x1c00 : 0x1800; }
        int at = map + (py >> 3) * 32 + (px >> 3);
        gb_u8 tile = g->vram[0][at], a = g->cgb ? g->vram[1][at] : 0;
        int addr = (lcdc & 0x10) ? tile * 16 : 0x1000 + (signed char)tile * 16;
        int row = py & 7, bit = px & 7;
        if (a & 0x40) row = 7 - row;
        if (a & 0x20) bit = 7 - bit;
        const gb_u8 *t = g->vram[(a & 8) ? 1 : 0] + addr + row * 2;
        col[x] = (gb_u8)(((t[1] >> (7 - bit)) & 1) << 1 | ((t[0] >> (7 - bit)) & 1));
        attr[x] = a;
    }
    if (win && wx < GB_W) g->window_line++;

    // sprites: the first 10 in OAM on this line
    gb_u8 ocol[GB_W], oatr[GB_W], oset[GB_W];
    for (int x = 0; x < GB_W; x++) oset[x] = 0;
    if (lcdc & 2) {
        int hgt = (lcdc & 4) ? 16 : 8, list[10], n = 0;
        for (int i = 0; i < 40 && n < 10; i++) {
            int y = g->oam[i * 4] - 16;
            if (ly >= y && ly < y + hgt) list[n++] = i;
        }
        if (!g->cgb)                         // the Game Boy: smaller x first, then OAM order
            for (int i = 1; i < n; i++)
                for (int j = i; j > 0 && g->oam[list[j] * 4 + 1] < g->oam[list[j - 1] * 4 + 1]; j--)
                    { int t = list[j]; list[j] = list[j - 1]; list[j - 1] = t; }
        for (int k = 0; k < n; k++) {
            const gb_u8 *o = g->oam + list[k] * 4;
            int y = o[0] - 16, x0 = o[1] - 8, tile = o[2], a = o[3];
            if (hgt == 16) tile &= 0xfe;
            int row = ly - y;
            if (a & 0x40) row = hgt - 1 - row;
            const gb_u8 *t = g->vram[(g->cgb && (a & 8)) ? 1 : 0] + tile * 16 + row * 2;
            for (int i = 0; i < 8; i++) {
                int x = x0 + i;
                if (x < 0 || x >= GB_W || oset[x]) continue;
                int bit = (a & 0x20) ? i : 7 - i;
                int c = ((t[1] >> bit) & 1) << 1 | ((t[0] >> bit) & 1);
                if (!c) continue;
                oset[x] = 1; ocol[x] = (gb_u8)c; oatr[x] = (gb_u8)a;
            }
        }
    }

    for (int x = 0; x < GB_W; x++) {
        int c = col[x], obj = oset[x];
        if (obj && c) {
            if (g->cgb) { if ((lcdc & 1) && ((attr[x] & 0x80) || (oatr[x] & 0x80))) obj = 0; }
            else if (oatr[x] & 0x80) obj = 0;
        }
        if (obj) {
            if (g->cgb) out[x] = cgb_color(g->objpal, (oatr[x] & 7) * 4 + ocol[x]);
            else out[x] = g->dmg_colors[(io[(oatr[x] & 0x10) ? 0x49 : 0x48] >> (ocol[x] * 2)) & 3];
        } else {
            if (g->cgb) out[x] = cgb_color(g->bgpal, (attr[x] & 7) * 4 + c);
            else out[x] = bg_on ? g->dmg_colors[(io[0x47] >> (c * 2)) & 3] : g->dmg_colors[0];
        }
    }
}

void ppu_step(Gb *g, int dots) {
    gb_u8 *io = g->io;
    while (dots--) {
        g->dot++;
        if (io[0x44] < 144) {
            if (g->dot == 80) { g->mode = 3; ppu_stat_update(g); }
            else if (g->dot == 252) {
                if (io[0x44] == io[0x4a]) g->window_seen = 1;
                draw_line(g);
                g->mode = 0;
                ppu_stat_update(g);
                if (g->hdma_on) g->hdma_go = 1;
            }
        }
        if (g->dot < 456) continue;
        g->dot = 0;
        int ly = io[0x44] + 1;
        if (ly == 154) { ly = 0; g->window_line = 0; g->window_seen = 0; }
        io[0x44] = (gb_u8)ly;
        if (ly < 144) g->mode = 2;
        else if (ly == 144) {
            g->mode = 1;
            GB_IF(g) |= INT_VBLANK;
            if (g->frame_skip) g->frame_skip = 0;     // the first picture after turning on is blank
            g->frame_ready = 1;
        }
        ppu_stat_update(g);
    }
}

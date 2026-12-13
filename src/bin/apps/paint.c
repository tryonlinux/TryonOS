// paint: draw and paint, with the keyboard (or a mouse, if the firmware has one), and save PNGs.
//
//   paint                  a new picture (saved as drawing.png, or drawing2.png ... if that's taken)
//   paint cat.png          paint on a picture (a .jpg or other kind is saved beside it as .png)
//
//   arrows        move (hold them: faster; with Shift: one pixel at a time)
//   Space         draw (hold it and move); the mouse's left button too (the right one erases)
//   b brush   e eraser   l line   r box   o oval   (R, O: filled)   f fill   t text
//   1-9 0, [ ]    colours      i     take the colour under the cursor
//   + -           thicker / thinner                u, Ctrl+Z    undo     y   redo
//   Ctrl+S        save        n   a new picture    q, Esc   quit (it asks if it isn't saved)
//
// Line, box and oval: hold Space at one corner, move to the other, let go. Text: press t, type
// (+ - make it bigger or smaller first), Enter for a new line, Esc to stop. Fill fills the
// patch of one colour under the cursor.
#include "../games/game.h"
#ifdef PICTURES
#include "../../image/image.h"
#endif

ABOUT("[picture.png]", "draw and paint with the keyboard or a mouse; saves .png (arrows, Space, q)")

static u32 *scr;                    // the screen
static int SW, SH;
static u32 *pic;                    // the picture, 0xRRGGBB
static int PW, PH;
static char fname[300];
static int changed;
static int nmice, mouse_seen;       // pointers the firmware has (UEFI simple pointer); one has moved

// ---------------------------------------------------------------- colours, tools
static const u32 palette[16] = {
    0x000000, 0xffffff, 0xe53935, 0xfb8c00, 0xfdd835, 0x43a047, 0x1e88e5, 0x8e24aa, 0xf06292, 0x6d4c41,
    0x9e9e9e, 0x424242, 0x00acc1, 0x9ccc65, 0x1a237e, 0xffccbc,
};
static const char *const colour_names[16] = { "black", "white", "red", "orange", "yellow", "green", "blue",
    "purple", "pink", "brown", "grey", "dark grey", "teal", "light green", "navy", "peach" };
static u32 colour = 0x000000;
static int slot = 0;                // which palette colour (-1: one taken with i)
static int size = 6;
enum { BRUSH, ERASER, LINE, BOX, FBOX, OVAL, FOVAL, FILL, TEXT };
static const char *const tool_names[] = { "brush", "eraser", "line", "box", "filled box", "oval", "filled oval", "fill", "text" };
static int tool = BRUSH;

// ---------------------------------------------------------------- undo
#define UNDOS 24
static u32 *undo_buf[UNDOS];
static int undo_n, redo_n;          // steps back that can be taken; forward
static int undo_at;                 // the ring's next slot
static void save_undo(void) {       // before each change
    if (!undo_buf[undo_at]) undo_buf[undo_at] = alloc_big((u64)PW * PH * 4);
    if (!undo_buf[undo_at]) return;
    memcpy(undo_buf[undo_at], pic, (u64)PW * PH * 4);
    undo_at = (undo_at + 1) % UNDOS;
    if (undo_n < UNDOS - 1) undo_n++;
    redo_n = 0;
    changed = 1;
}
static void swap_with(int slot_i) {
    u32 *u = undo_buf[slot_i];
    for (u64 i = 0, n = (u64)PW * PH; i < n; i++) { u32 t = pic[i]; pic[i] = u[i]; u[i] = t; }
}
static void undo(void) {
    if (!undo_n) return;
    undo_at = (undo_at + UNDOS - 1) % UNDOS;
    swap_with(undo_at);                         // the slot now holds what was undone
    undo_n--; redo_n++;
    changed = 1;
}
static void redo(void) {
    if (!redo_n) return;
    swap_with(undo_at);
    undo_at = (undo_at + 1) % UNDOS;
    undo_n++; redo_n--;
    changed = 1;
}

// ---------------------------------------------------------------- drawing on the picture
static void dot(u32 *buf, int x, int y, u32 c) { if (x >= 0 && y >= 0 && x < PW && y < PH) buf[(u64)y * PW + x] = c; }
static void stamp(u32 *buf, int x, int y, int sz, u32 c) {     // a round blob, sz across
    if (sz <= 1) { dot(buf, x, y, c); return; }
    int r = sz / 2, r2 = sz * sz / 4 + (sz & 1 ? sz / 2 : 0);
    for (int dy = -r; dy <= r; dy++)
        for (int dx = -r; dx <= r; dx++)
            if (dx * dx + dy * dy <= r2) dot(buf, x + dx, y + dy, c);
}
static void line(u32 *buf, int x0, int y0, int x1, int y1, int sz, u32 c) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0;
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for (;;) {
        stamp(buf, x0, y0, sz, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * e;
        if (e2 >= dy) { e += dy; x0 += sx; }
        if (e2 <= dx) { e += dx; y0 += sy; }
    }
}
static void box(u32 *buf, int x0, int y0, int x1, int y1, int sz, u32 c, int filled) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (filled) { for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) dot(buf, x, y, c); return; }
    line(buf, x0, y0, x1, y0, sz, c); line(buf, x1, y0, x1, y1, sz, c);
    line(buf, x1, y1, x0, y1, sz, c); line(buf, x0, y1, x0, y0, sz, c);
}
static void oval(u32 *buf, int x0, int y0, int x1, int y1, int sz, u32 c, int filled) {
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    double cx = (x0 + x1) / 2.0, cy = (y0 + y1) / 2.0, rx = (x1 - x0) / 2.0, ry = (y1 - y0) / 2.0;
    if (rx < 0.5) rx = 0.5;
    if (ry < 0.5) ry = 0.5;
    if (filled) {
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++) {
                double u = (x - cx) / rx, v = (y - cy) / ry;
                if (u * u + v * v <= 1.0) dot(buf, x, y, c);
            }
        return;
    }
    int steps = (int)((rx + ry) * 4) + 16, px = 0, py = 0;
    for (int i = 0; i <= steps; i++) {
        double t = 6.283185307179586 * i / steps;
        int x = (int)(cx + rx * m_cos(t) + 0.5), y = (int)(cy + ry * m_sin(t) + 0.5);
        if (i) line(buf, px, py, x, y, sz, c);
        px = x; py = y;
    }
}
static void fill(int x, int y, u32 c) {                 // the patch of one colour under (x, y)
    if (x < 0 || y < 0 || x >= PW || y >= PH) return;
    u32 old = pic[(u64)y * PW + x];
    if (old == c) return;
    int cap = 1 << 20, n = 0;
    int *st = alloc_big((u64)cap * 8);
    if (!st) return;
    st[n * 2] = x; st[n * 2 + 1] = y; n++;
    while (n) {
        n--;
        int sx = st[n * 2], sy = st[n * 2 + 1];
        u32 *row = pic + (u64)sy * PW;
        if (row[sx] != old) continue;
        int l = sx, r = sx;
        while (l > 0 && row[l - 1] == old) l--;
        while (r < PW - 1 && row[r + 1] == old) r++;
        for (int i = l; i <= r; i++) row[i] = c;
        for (int d = -1; d <= 1; d += 2) {              // the rows above and below: one seed a run
            int yy = sy + d;
            if (yy < 0 || yy >= PH) continue;
            u32 *o = pic + (u64)yy * PW;
            for (int i = l; i <= r; i++)
                if (o[i] == old && (i == l || o[i - 1] != old) && n < cap) { st[n * 2] = i; st[n * 2 + 1] = yy; n++; }
        }
    }
    free_big(st);
}
static void letter(u32 *buf, int x, int y, int sc, u32 c, int ch) {   // gfx_glyph's 5x7, sc times
    const u8 *g = gfx_glyph(ch);
    if (!g) return;
    for (int r = 0; r < 7; r++)
        for (int k = 0; k < 5; k++)
            if (g[r] & (16 >> k))
                for (int yy = 0; yy < sc; yy++) for (int xx = 0; xx < sc; xx++) dot(buf, x + k * sc + xx, y + r * sc + yy, c);
}

// ---------------------------------------------------------------- the screen
static int top_h, bot_h, cy0, ch_;  // bars; the canvas: rows cy0 .. cy0 + ch_
static int vx, vy;                  // the picture's point at the canvas's top left
static int ox, oy;                  // where the picture starts on the screen (when it's small)
static int ts;                      // text scale for the bars
static void stext(int x, int y, int sc, u32 c, const char *s) {
    for (; *s; s++, x += 6 * sc) {
        const u8 *g = gfx_glyph((u8)*s);
        if (!g) continue;
        for (int r = 0; r < 7; r++)
            for (int k = 0; k < 5; k++)
                if (g[r] & (16 >> k))
                    for (int yy = 0; yy < sc; yy++)
                        for (int xx = 0; xx < sc; xx++) {
                            int px = x + k * sc + xx, py = y + r * sc + yy;
                            if (px >= 0 && py >= 0 && px < SW && py < SH) scr[py * SW + px] = c;
                        }
    }
}
static void srect(int x, int y, int w, int h, u32 c) {
    for (int j = y; j < y + h; j++) for (int i = x; i < x + w; i++) if (i >= 0 && j >= 0 && i < SW && j < SH) scr[j * SW + i] = c;
}
static void pnum(char *s, int v) {
    char d[16]; int n = 0;
    if (v < 0) { scat(s, "-"); v = -v; }
    do d[n++] = (char)('0' + v % 10); while ((v /= 10) && n < 15);
    int l = slen(s);
    while (n) s[l++] = d[--n];
    s[l] = 0;
}
static void layout(void) {
    ts = SH >= 1000 ? 2 : 1;
    top_h = 7 * ts + 8 * ts;
    bot_h = 2 * top_h + 4 * ts;
    cy0 = top_h;
    ch_ = SH - top_h - bot_h;
    ox = PW < SW ? (SW - PW) / 2 : 0;
    oy = PH < ch_ ? cy0 + (ch_ - PH) / 2 : cy0;
}
static void follow(int x, int y) {                      // keep (x, y) on the screen
    int m = 40;
    if (PW > SW) { if (x - vx < m) vx = x - m; if (x - vx > SW - m) vx = x - SW + m; if (vx < 0) vx = 0; if (vx > PW - SW) vx = PW - SW; } else vx = 0;
    if (PH > ch_) { if (y - vy < m) vy = y - m; if (y - vy > ch_ - m) vy = y - ch_ + m; if (vy < 0) vy = 0; if (vy > PH - ch_) vy = PH - ch_; } else vy = 0;
}
static void status(const char *msg, int cx, int cy) {
    srect(0, 0, SW, top_h, 0x1f2335);
    char s[400] = " ";
    if (msg) scat(s, msg);
    else {
        int k = slen(fname) - 1;
        while (k >= 0 && fname[k] != '/' && fname[k] != '\\') k--;
        scat(s, fname + k + 1);
        if (changed) scat(s, " *");
        scat(s, "    "); scat(s, tool_names[tool]);
        scat(s, "    size "); pnum(s, size);
        scat(s, "    "); scat(s, slot >= 0 ? colour_names[slot] : "picked colour");
        scat(s, "    "); pnum(s, cx); scat(s, ", "); pnum(s, cy);
        scat(s, "    "); pnum(s, PW); scat(s, "x"); pnum(s, PH);
        if (mouse_seen) scat(s, "    mouse");
    }
    stext(4 * ts, 4 * ts, ts, 0xc0caf5, s);
}
static void bottom(void) {
    int y = SH - bot_h;
    srect(0, y, SW, bot_h, 0x1f2335);
    int sw = 22 * ts, gap = 4 * ts, x = 6 * ts;
    for (int i = 0; i < 16; i++) {
        int sel = slot == i;
        srect(x - 2 * ts, y + 3 * ts, sw + 4 * ts, sw + 4 * ts, sel ? 0xffffff : 0x1f2335);
        srect(x, y + 5 * ts, sw, sw, palette[i]);
        if (i < 10) {
            char d[2] = { (char)(i == 9 ? '0' : '1' + i), 0 };
            u32 c = (palette[i] >> 16) + (palette[i] >> 8 & 255) + (palette[i] & 255) > 384 ? 0 : 0xffffff;
            stext(x + 8 * ts, y + 8 * ts, ts, c, d);
        }
        x += sw + gap + 2 * ts;
    }
    srect(x + 8 * ts, y + 5 * ts, sw * 2, sw, colour);          // the colour now
    stext(6 * ts, y + sw + 12 * ts, ts, 0x9aa5ce,
          "arrows move  Space draw  b brush e eraser l line r box o oval (R O filled) f fill t text  i pick  + - size  u undo y redo  Ctrl+S save  n new  q quit");
}
// Draws everything: the picture, then what's being drawn (prev: a shape to show, not yet made),
// the cursor, the bars
static int show_x0, show_y0, show_shape;
static void draw(int cx, int cy, const char *msg) {
    follow(cx, cy);
    for (int y = cy0; y < cy0 + ch_; y++) {
        u32 *row = scr + (u64)y * SW;
        int py = y - oy + vy;
        for (int x = 0; x < SW; x++) {
            int px = x - ox + vx;
            row[x] = px >= 0 && py >= 0 && px < PW && py < PH ? pic[(u64)py * PW + px] : ((x >> 3) + (y >> 3)) & 1 ? 0x2a2a2a : 0x242424;
        }
    }
    if (show_shape) {                                   // the shape so far, on the screen only
        static u32 *tmp;
        static u64 cap;
        u64 need = (u64)PW * PH * 4;
        if (need > cap) { if (tmp) free_big(tmp); tmp = alloc_big(need); cap = tmp ? need : 0; }
        if (tmp) {
            memcpy(tmp, pic, need);
            if (tool == LINE) line(tmp, show_x0, show_y0, cx, cy, size, colour);
            if (tool == BOX || tool == FBOX) box(tmp, show_x0, show_y0, cx, cy, size, colour, tool == FBOX);
            if (tool == OVAL || tool == FOVAL) oval(tmp, show_x0, show_y0, cx, cy, size, colour, tool == FOVAL);
            for (int y = cy0; y < cy0 + ch_; y++) {
                int py = y - oy + vy;
                if (py < 0 || py >= PH) continue;
                for (int x = 0; x < SW; x++) { int px = x - ox + vx; if (px >= 0 && px < PW) scr[(u64)y * SW + x] = tmp[(u64)py * PW + px]; }
            }
        }
    }
    // the cursor: the brush's size as a ring, and a cross, in black and white so it shows anywhere
    int sx = cx - vx + ox, sy = cy - vy + oy, r = size / 2 > 3 ? size / 2 : 3;
    for (int i = -r - 6; i <= r + 6; i++) {
        if (i > -r + 1 && i < r - 1) continue;
        for (int w = -1; w <= 1; w++) {
            u32 c = w ? 0x000000 : 0xffffff;
            int a = sx + i, b = sy + w;
            if (a >= 0 && a < SW && b >= cy0 && b < cy0 + ch_) scr[(u64)b * SW + a] = c;
            a = sx + w; b = sy + i;
            if (a >= 0 && a < SW && b >= cy0 && b < cy0 + ch_) scr[(u64)b * SW + a] = c;
        }
    }
    if (tool == TEXT) {                                 // where the next letter goes
        int sc = size / 2 > 1 ? size / 2 : 1;
        for (int y = sy; y < sy + 7 * sc; y++) if (y >= cy0 && y < cy0 + ch_) for (int x = sx; x < sx + 5 * sc && x < SW; x++)
            if (x >= 0 && ((x + y) & 1)) scr[(u64)y * SW + x] ^= 0x808080;
    }
    status(msg, cx, cy);
    bottom();
    gfx_show();
}

// ---------------------------------------------------------------- the mouse (UEFI's simple pointer)
typedef struct { i32 x, y, z; u8 left, right; } POINTER_STATE;
typedef struct POINTER {
    EFI_STATUS (*Reset)(struct POINTER *, u8);
    EFI_STATUS (*GetState)(struct POINTER *, POINTER_STATE *);
    void *WaitForInput;
    struct { u64 rx, ry, rz; u8 left, right; } *Mode;
} POINTER;
static EFI_GUID POINTER_ID = { 0x31878c87, 0x0b75, 0x11d5, { 0x9a, 0x4f, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d } };
static POINTER *mice[8];
static int mouse_l, mouse_r;
static void find_mice(void) {
    EFI_HANDLE *h; UINTN n = 0;
    if (ERR(BS->LocateHandleBuffer(2, &POINTER_ID, 0, &n, &h))) return;
    for (UINTN i = 0; i < n && nmice < 8; i++) {
        POINTER *p;
        if (!ERR(BS->HandleProtocol(h[i], &POINTER_ID, (void **)&p))) { p->Reset(p, 0); mice[nmice++] = p; }
    }
}
static int read_mice(double *dx, double *dy) {          // 1 if any moved or clicked
    int any = 0;
    for (int i = 0; i < nmice; i++) {
        POINTER_STATE s;
        if (ERR(mice[i]->GetState(mice[i], &s))) continue;     // (not ready: it hasn't moved)
        mouse_seen = 1;
        double rx = mice[i]->Mode && mice[i]->Mode->rx ? (double)mice[i]->Mode->rx : 1, ry = mice[i]->Mode && mice[i]->Mode->ry ? (double)mice[i]->Mode->ry : 1;
        *dx += s.x * 4.0 / rx; *dy += s.y * 4.0 / ry;     // (resolution: counts a millimetre)
        mouse_l = s.left; mouse_r = s.right;
        any = 1;
    }
    return any;
}

// ---------------------------------------------------------------- files
static int ask_key(const char *q, int cx, int cy) {         // a key, with q in the bar
    draw(cx, cy, q);
    for (;;) { int k = pollkey(); if (k >= 0) return k; sleep_ms(10); }
}
static int save(int cx, int cy) {
#ifdef PICTURES
    int len;
    unsigned char *png = image_png(pic, PW, PH, &len);
    int ok = png && write_file(fname, png, (UINTN)len);
    if (png) image_free(png);
    if (ok) changed = 0;
    char m[400];
    scpy(m, ok ? "saved " : "couldn't save ");
    scat(m, fname);
    ask_key(ok ? m : is_protected(fname) ? "can't save in /EFI or /boot (a key)" : "couldn't save it: is the stick full? (a key)", cx, cy);
    return ok;
#else
    (void)cx; (void)cy;
    return 0;
#endif
}
static int open_pic(const char *name) {
#ifdef PICTURES
    UINTN len;
    char *d = read_file(name, &len);
    if (!d) return 0;
    int w, h, fr, *del;
    unsigned *px = image_read((const unsigned char *)d, len, &w, &h, &fr, &del);
    free(d);
    if (!px) { print("paint: %s: %s\n", name, image_why()); return -1; }
    pic = alloc_big((u64)w * h * 4);
    if (!pic) { image_free(px); return -1; }
    for (u64 i = 0, n = (u64)w * h; i < n; i++) {       // see-through parts: on white
        u32 c = px[i], a = c >> 24;
        u32 r = ((c >> 16 & 255) * a + 255 * (255 - a)) / 255, g = ((c >> 8 & 255) * a + 255 * (255 - a)) / 255, b = ((c & 255) * a + 255 * (255 - a)) / 255;
        pic[i] = r << 16 | g << 8 | b;
    }
    image_free(px);
    if (del) image_free(del);
    PW = w; PH = h;
    return 1;
#else
    (void)name;
    return 0;
#endif
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
#ifndef PICTURES
    print("paint: pictures aren't built in (make fetch gets stb_image, then make)\n");
    return 1;
#endif
    char a[400], *w[4];
    scpy(a, args);
    int n = split(a, w, 4), opened = 0;
    if (n >= 1) {
        if (slen(w[0]) > 280) { print("paint: name too long\n"); return 1; }
        scpy(fname, w[0]);
        if (kind(fname) == 1) {
            opened = open_pic(fname);
            if (opened < 0) return 1;
            int l = slen(fname);                        // not a .png: saved beside it as one
            if (!(l > 4 && sieq(fname + l - 4, ".png"))) {
                int d = l;
                while (d > 0 && fname[d - 1] != '.' && fname[d - 1] != '/') d--;
                if (d > 0 && fname[d - 1] == '.') fname[d - 1] = 0;
                scat(fname, ".png");
            }
        } else {
            int l = slen(fname);
            if (!(l > 4 && sieq(fname + l - 4, ".png"))) scat(fname, ".png");
        }
    } else {
        scpy(fname, "drawing.png");
        for (int i = 2; kind(fname) && i < 1000; i++) { scpy(fname, "drawing"); pnum(fname, i); scat(fname, ".png"); }
    }
    gfx_setting = "native";
    gfx_sharp = 1;
    scr = gfx_start(&SW, &SH);
    if (!scr) { print("paint: no graphics screen here\n"); return 1; }
    if (!opened) {
        layout();
        PW = SW; PH = SH - top_h - (2 * top_h + 4 * (SH >= 1000 ? 2 : 1));
        pic = alloc_big((u64)PW * PH * 4);
        if (!pic) { gfx_end(); print("paint: not enough memory\n"); return 1; }
        for (u64 i = 0; i < (u64)PW * PH; i++) pic[i] = 0xffffff;
    }
    layout();
    find_mice();

    double px = PW / 2.0, py = PH / 2.0;                    // the cursor, on the picture
    int lx = (int)px, ly = (int)py;                     // where the brush last was
    int was_down = 0, typing = 0, tx0 = 0;
    u64 last = time_us(), held_since = 0;
    int redraw = 1;
    for (;;) {
        u64 now = time_us();
        double dt = (now - last) / 1e6;
        last = now;
        if (dt > 0.1) dt = 0.1;
        int k = pollkey();
        int cx = (int)px, cy = (int)py;
        // ---- typing text onto the picture
        if (typing) {
            int sc = size / 2 > 1 ? size / 2 : 1;
            if (k == K_ESC) { typing = 0; tool = BRUSH; redraw = 1; k = -1; }   // (Esc only ends the typing)
            else if (k == '\r' || k == '\n') { px = tx0; py += 9 * sc; redraw = 1; }
            else if (k == '\b' || k == 127) { if (px - 6 * sc >= tx0) { px -= 6 * sc; save_undo(); box(pic, (int)px, (int)py, (int)px + 6 * sc - 1, (int)py + 7 * sc - 1, 1, 0xffffff, 1); } redraw = 1; }
            else if (k == '+' || k == '=') { if (size < 64) size += 2; redraw = 1; }
            else if (k == '-') { if (size > 2) size -= 2; redraw = 1; }
            else if (k >= 32 && k < 127) { save_undo(); letter(pic, (int)px, (int)py, sc, colour, k); px += 6 * sc; redraw = 1; }
            else if (k == K_LEFT || k == K_RIGHT || k == K_UP || k == K_DOWN) typing = 0;   // (moving ends it)
            else if (k >= 0) k = -1;                       // (the key was typed)
            if (typing) {
                if (redraw) { draw((int)px, (int)py, "typing: letters go on the picture   Enter new line   + - size   Esc done"); redraw = 0; }
                sleep_ms(10);
                continue;
            }
        }
        // ---- keys
        if (k == 'q' || k == 'Q' || k == K_ESC) {
            if (!changed) break;
            int a2 = ask_key("save it first?   y yes   n no   any other key: keep painting", cx, cy);
            if (a2 == 'y' || a2 == 'Y') { if (save(cx, cy)) break; }
            else if (a2 == 'n' || a2 == 'N') break;
            redraw = 1;
        }
        else if (k == CTRL('s') || k == K_F2) { save(cx, cy); redraw = 1; }
        else if (k == 'u' || k == CTRL('z')) { undo(); redraw = 1; }
        else if (k == 'y' || k == CTRL('y')) { redo(); redraw = 1; }
        else if (k == 'b') { tool = BRUSH; redraw = 1; }
        else if (k == 'e') { tool = ERASER; redraw = 1; }
        else if (k == 'l') { tool = LINE; redraw = 1; }
        else if (k == 'r') { tool = BOX; redraw = 1; }
        else if (k == 'R') { tool = FBOX; redraw = 1; }
        else if (k == 'o') { tool = OVAL; redraw = 1; }
        else if (k == 'O') { tool = FOVAL; redraw = 1; }
        else if (k == 'f') { tool = FILL; redraw = 1; }
        else if (k == 't') { tool = TEXT; typing = 1; tx0 = cx; redraw = 1; continue; }
        else if (k == 'i') { if (cx >= 0 && cy >= 0 && cx < PW && cy < PH) { colour = pic[(u64)cy * PW + cx]; slot = -1; } redraw = 1; }
        else if (k >= '0' && k <= '9') { slot = k == '0' ? 9 : k - '1'; colour = palette[slot]; redraw = 1; }
        else if (k == '[' || k == ']') { slot = ((slot < 0 ? 0 : slot) + (k == ']' ? 1 : 15)) % 16; colour = palette[slot]; redraw = 1; }
        else if (k == '+' || k == '=') { size = size < 8 ? size + 1 : size + 4; if (size > 120) size = 120; redraw = 1; }
        else if (k == '-') { size = size <= 8 ? size - 1 : size - 4; if (size < 1) size = 1; redraw = 1; }
        else if (k == 'n') {
            int a2 = ask_key("a new, empty picture?   y yes   any other key: no", cx, cy);
            if (a2 == 'y' || a2 == 'Y') { save_undo(); for (u64 i = 0; i < (u64)PW * PH; i++) pic[i] = 0xffffff; }
            redraw = 1;
        }
        // ---- moving: a press moves a pixel; held, it speeds up (Shift: slowly)
        int ax = game_axis(K_LEFT, K_RIGHT, 0, 0), ay = game_axis(K_UP, K_DOWN, 0, 0);
        if (k == K_LEFT) px -= 1;
        if (k == K_RIGHT) px += 1;
        if (k == K_UP) py -= 1;
        if (k == K_DOWN) py += 1;
        if (ax || ay) {
            if (!held_since) held_since = now;
            double t = (now - held_since) / 1e6;
            if (t > 0.25) {
                int slow = key_held(K_LSHIFT) || key_held(K_RSHIFT);
                double v = slow ? 25 : 60 + (t - 0.25) * 250;
                if (v > 500) v = 500;
                px += ax * v * dt; py += ay * v * dt;
            }
            redraw = 1;
        } else held_since = 0;
        double mdx = 0, mdy = 0;
        if (nmice && read_mice(&mdx, &mdy) && (mdx || mdy || mouse_l || mouse_r)) { px += mdx; py += mdy; redraw = 1; }
        if (px < 0) px = 0;
        if (py < 0) py = 0;
        if (px > PW - 1) px = PW - 1;
        if (py > PH - 1) py = PH - 1;
        cx = (int)px; cy = (int)py;
        // ---- drawing: Space held (or the mouse's buttons)
        int down = key_held(' ') || mouse_l || mouse_r;
        int t0 = tool;
        if (mouse_r && !mouse_l) tool = ERASER;
        u32 c = tool == ERASER ? 0xffffff : colour;
        if (down && !was_down) {                        // pressed
            save_undo();
            if (tool == FILL) fill(cx, cy, colour);
            else if (tool == BRUSH || tool == ERASER) stamp(pic, cx, cy, size, c);
            else { show_x0 = cx; show_y0 = cy; show_shape = 1; }
            lx = cx; ly = cy;
            redraw = 1;
        } else if (down && (cx != lx || cy != ly)) {     // moving with it held
            if (tool == BRUSH || tool == ERASER) line(pic, lx, ly, cx, cy, size, c);
            lx = cx; ly = cy;
            redraw = 1;
        } else if (!down && was_down && show_shape) {    // let go: the shape is made
            if (tool == LINE) line(pic, show_x0, show_y0, cx, cy, size, colour);
            if (tool == BOX || tool == FBOX) box(pic, show_x0, show_y0, cx, cy, size, colour, tool == FBOX);
            if (tool == OVAL || tool == FOVAL) oval(pic, show_x0, show_y0, cx, cy, size, colour, tool == FOVAL);
            show_shape = 0;
            redraw = 1;
        }
        tool = t0;
        was_down = down;
        if (redraw) { draw(cx, cy, 0); redraw = 0; }
        sleep_ms(8);
    }
    gfx_end();
    return 0;
}

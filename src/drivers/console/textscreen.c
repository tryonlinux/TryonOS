// The text console on a screen of pixels: gives UEFI's text output (TEXT_OUT) on any DISPLAY.
// Letters come from an 8x16 font (the BIOS's own, on BIOS PCs), drawn twice as big on screens
// 2000 or more pixels wide. We keep what each cell should show and what it shows now, and only
// draw cells that changed: and not after every line, but at most every 30 ms, or before
// waiting for a key, so a long listing scrolls by quickly.
#include "../driver.h"

static DISPLAY *dp;
static const u8 *font;
static int scale, cols, rows, attr = 7, cx, cy, cursor_on = 1;
static u16 *cell;                       // character | color << 8
static u32 *shown;                      // what's drawn: the cell, | 1 << 16 if the cursor's on it
static int redraw_all;
static u64 last_draw;
static TEXT_MODE mode;
static TEXT_OUT out;

static const u32 colors[16] = {
    0x000000, 0x0000aa, 0x00aa00, 0x00aaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa,
    0x555555, 0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff,
};

static void draw_cell(int x, int y, u32 v) {
    SCREEN_MODE *m = &dp->mode[dp->now];
    u32 fg = colors[(v >> 16) ? attr & 15 : (v >> 8) & 15], bg = colors[(v >> 12) & 7];
    const u8 *g = font + (v & 0xff) * 16;
    u32 *row = (u32 *)m->fb + (u64)y * 16 * scale * m->pitch + (u64)x * 8 * scale;
    for (int r = 0; r < 16; r++) {
        u8 bits = (v >> 16) && r >= 14 ? 0xff : g[r];      // the cursor: a line at the bottom
        for (int sy = 0; sy < scale; sy++, row += m->pitch)
            for (int c = 0, px = 0; c < 8; c++)
                for (int sx = 0; sx < scale; sx++) row[px++] = (bits << c) & 0x80 ? fg : bg;
    }
}

void text_screen_draw(void) {
    if (!dp || !cell) return;
    int at = cursor_on ? cy * cols + cx : -1;
    for (int i = 0; i < cols * rows; i++) {
        u32 v = cell[i] | (i == at ? 1u << 16 : 0);
        if (v != shown[i] || redraw_all) { draw_cell(i % cols, i / cols, v); shown[i] = v; }
    }
    redraw_all = 0;
    last_draw = timer_us();
}

static void sync_mode(void) {
    mode.Attribute = attr; mode.CursorColumn = cx; mode.CursorRow = cy; mode.CursorVisible = (u8)cursor_on;
}

static void clear(void) {
    for (int i = 0; i < cols * rows; i++) cell[i] = (u16)(' ' | (attr & 0x7f) << 8);
    cx = cy = 0;
    redraw_all = 1;
    sync_mode();
}

// The screen changed size (a new mode): start over with a clear screen of the new size.
void text_screen_resize(void) {
    SCREEN_MODE *m = &dp->mode[dp->now];
    scale = m->width >= 2000 ? 2 : 1;
    int c = (int)m->width / (8 * scale), r = (int)m->height / (16 * scale);
    if (c != cols || r != rows || !cell) {
        mem_free(cell); mem_free(shown);
        cols = c; rows = r;
        cell = mem_alloc((u64)c * r * 2, 16);
        shown = mem_alloc((u64)c * r * 4, 16);
    }
    clear();
}

static void scroll(void) {
    memmove(cell, cell + cols, (u64)(rows - 1) * cols * 2);
    for (int i = 0; i < cols; i++) cell[(rows - 1) * cols + i] = (u16)(' ' | (attr & 0x7f) << 8);
    cy = rows - 1;
}

static EFI_STATUS put(TEXT_OUT *o, CHAR16 *s) {
    (void)o;
    for (; *s; s++) {
        CHAR16 c = *s;
        if (c == '\r') cx = 0;
        else if (c == '\n') { if (++cy >= rows) scroll(); }
        else if (c == '\b') { if (cx > 0) cx--; }
        else {
            if (c > 255) c = c == 0x2500 ? '-' : c == 0x2502 ? '|' : '?';
            cell[cy * cols + cx] = (u16)(c | (attr & 0x7f) << 8);
            if (++cx >= cols) { cx = 0; if (++cy >= rows) scroll(); }
        }
    }
    sync_mode();
    if (timer_us() - last_draw > 30000) text_screen_draw();
    return 0;
}
static EFI_STATUS query(TEXT_OUT *o, UINTN m, UINTN *c, UINTN *r) {
    (void)o;
    if (m != 0) return 0x8000000000000003ULL;               // unsupported
    *c = (UINTN)cols; *r = (UINTN)rows;
    return 0;
}
static EFI_STATUS set_mode(TEXT_OUT *o, UINTN m) { (void)o; if (m) return 0x8000000000000003ULL; clear(); return 0; }
static EFI_STATUS set_attr(TEXT_OUT *o, UINTN a) { (void)o; attr = (int)(a & 0x7f); sync_mode(); return 0; }
static EFI_STATUS clear_screen(TEXT_OUT *o) { (void)o; clear(); return 0; }
static EFI_STATUS set_cursor(TEXT_OUT *o, UINTN c, UINTN r) {
    (void)o;
    if (c >= (UINTN)cols || r >= (UINTN)rows) return 0x8000000000000003ULL;
    cx = (int)c; cy = (int)r;
    sync_mode();
    return 0;
}
static EFI_STATUS show_cursor(TEXT_OUT *o, u8 on) { (void)o; cursor_on = on; sync_mode(); return 0; }

TEXT_OUT *text_screen(DISPLAY *d, const u8 *f) {
    dp = d; font = f;
    text_screen_resize();
    mode.MaxMode = 1;
    out = (TEXT_OUT){ 0, put, 0, query, set_mode, set_attr, clear_screen, set_cursor, show_cursor, &mode };
    return &out;
}

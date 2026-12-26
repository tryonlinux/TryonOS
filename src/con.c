// A fast text console. The firmware's own (UEFI's ConOut) is slow on many real PCs: it may
// draw every character with a separate call and scroll by reading the screen back, and
// reading the screen's memory is very slow. This one keeps the text area's pixels in
// ordinary memory, draws characters there, scrolls there, and copies only the changed rows
// to the screen. It uses the firmware's own font (fetched once through its HII font
// protocol), the same columns and rows, and the same colours, so text looks the same.
// The OS installs it in place of the firmware's (ST->ConOut) at start, so programs use it
// too. Without the font protocol or the screen, the firmware's console stays.
#include "lib.h"

typedef struct { u16 Width, Height; u8 *Bitmap; } IMAGE_OUT;      // Bitmap: blue, green, red, 0
typedef struct HII_FONT {
    void *StringToImage, *StringIdToImage;
    EFI_STATUS (*GetGlyph)(struct HII_FONT *, CHAR16, void *info, IMAGE_OUT **blt, UINTN *baseline);
    void *GetFontInfo;
} HII_FONT;
static EFI_GUID HII_FONT_ID = { 0xe9ca4775, 0x8657, 0x47fc, { 0x97, 0xe7, 0x7e, 0xd6, 0x5a, 0x08, 0x43, 0x24 } };
static EFI_GUID SCREEN_ID = { 0x9042a9de, 0x23dc, 0x4a38, { 0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a } };
#define UNSUPPORTED 0x8000000000000003ull

// ---------------------------------------------------------------- the font
enum { GW_MAX = 16, GH_MAX = 32, OTHERS = 64 };
typedef struct { CHAR16 ch; u16 row[GH_MAX]; } GLYPH;          // row bit 15 = leftmost pixel
static GLYPH ascii[95], others[OTHERS];
static int nothers, gw, gh;                     // the character cell, in pixels
static HII_FONT *font;

static int fetch(CHAR16 c, GLYPH *g) {
    IMAGE_OUT *img = 0;
    if (ERR(font->GetGlyph(font, c, 0, &img, 0)) || !img || !img->Bitmap) return 0;
    g->ch = c;
    memset(g->row, 0, sizeof g->row);
    const u8 *bg = img->Bitmap;                 // the top-left pixel is background (glyphs have room)
    for (int y = 0; y < img->Height && y < GH_MAX; y++)
        for (int x = 0; x < img->Width && x < GW_MAX; x++) {
            const u8 *p = img->Bitmap + ((u64)y * img->Width + x) * 4;
            if (p[0] != bg[0] || p[1] != bg[1] || p[2] != bg[2]) g->row[y] |= (u16)(0x8000 >> x);
        }
    if (!gw) { gw = img->Width < GW_MAX ? img->Width : GW_MAX; gh = img->Height < GH_MAX ? img->Height : GH_MAX; }
    BS->FreePool(img->Bitmap);
    BS->FreePool(img);
    return 1;
}
// Lines, corners, blocks and the status-line arrows (U+E0B0-E0B3, which no firmware font
// has), drawn here to fit the cell, so they join up and look the same on every PC.
static void hline(GLYPH *g, int y, int x0, int x1) { if (y < 0 || y >= gh) return; for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < gw; x++) g->row[y] |= (u16)(0x8000 >> x); }
static void vline(GLYPH *g, int x, int y0, int y1) { if (x < 0 || x >= gw) return; for (int y = y0 < 0 ? 0 : y0; y <= y1 && y < gh; y++) g->row[y] |= (u16)(0x8000 >> x); }
static int shape(CHAR16 c, GLYPH *g) {
    // single lines: which arms (1 left, 2 right, 4 up, 8 down); 16: a rounded corner
    static const struct { u16 ch; u8 arms; } single[] = {
        { 0x2500, 3 }, { 0x2502, 12 }, { 0x250c, 10 }, { 0x2510, 9 }, { 0x2514, 6 }, { 0x2518, 5 },
        { 0x251c, 14 }, { 0x2524, 13 }, { 0x252c, 11 }, { 0x2534, 7 }, { 0x253c, 15 },
        { 0x256d, 26 }, { 0x256e, 25 }, { 0x256f, 21 }, { 0x2570, 22 } };
    int m = gh / 2, cx = gw / 2, o = gh >= 24 ? 2 : 1, e = gw - 1, b = gh - 1;
    memset(g->row, 0, sizeof g->row);
    g->ch = c;
    for (u32 i = 0; i < sizeof single / sizeof *single; i++) {
        if (single[i].ch != c) continue;
        int a = single[i].arms, r = a & 16;        // rounded: the arms stop short of the corner
        if (a & 1) hline(g, m, 0, r ? cx - 1 : cx);
        if (a & 2) hline(g, m, r ? cx + 1 : cx, e);
        if (a & 4) vline(g, cx, 0, r ? m - 1 : m);
        if (a & 8) vline(g, cx, r ? m + 1 : m, b);
        return 1;
    }
    switch (c) {
    case 0x2550: hline(g, m - o, 0, e); hline(g, m + o, 0, e); return 1;                 // ═
    case 0x2551: vline(g, cx - o, 0, b); vline(g, cx + o, 0, b); return 1;               // ║
    case 0x2554: hline(g, m - o, cx - o, e); hline(g, m + o, cx + o, e);                 // ╔
                 vline(g, cx - o, m - o, b); vline(g, cx + o, m + o, b); return 1;
    case 0x2557: hline(g, m - o, 0, cx + o); hline(g, m + o, 0, cx - o);                 // ╗
                 vline(g, cx + o, m - o, b); vline(g, cx - o, m + o, b); return 1;
    case 0x255a: hline(g, m + o, cx - o, e); hline(g, m - o, cx + o, e);                 // ╚
                 vline(g, cx - o, 0, m + o); vline(g, cx + o, 0, m - o); return 1;
    case 0x255d: hline(g, m + o, 0, cx + o); hline(g, m - o, 0, cx - o);                 // ╝
                 vline(g, cx + o, 0, m + o); vline(g, cx - o, 0, m - o); return 1;
    case 0x2588: for (int y = 0; y < gh; y++) hline(g, y, 0, e); return 1;               // █
    case 0x2580: for (int y = 0; y < m; y++) hline(g, y, 0, e); return 1;                // ▀
    case 0x2584: for (int y = m; y < gh; y++) hline(g, y, 0, e); return 1;               // ▄
    }
    // The status bar's icons (U+E010-E014, private use): 8x8, scaled to the cell's width and
    // centred in its height. Bit 7 is the leftmost pixel.
    static const u8 icons[][8] = {
        { 0x08, 0x18, 0xfa, 0xf9, 0xf9, 0xfa, 0x18, 0x08 },   // E010 the say voice: a speaker
        { 0x38, 0x38, 0x38, 0xba, 0x82, 0x7c, 0x10, 0x7c },   // E011 the microphones
        { 0x10, 0x50, 0x54, 0xd5, 0x54, 0x50, 0x10, 0x00 },   // E012 hey paddy listening: a sound wave
        { 0xfc, 0x86, 0xb2, 0x82, 0xba, 0x82, 0xba, 0xfe },   // E013 speech to text: a page
        { 0x7e, 0x81, 0xa5, 0x81, 0x7e, 0x20, 0x40, 0x00 },   // E014 the AI: a speech bubble
    };
    if (c >= 0xe010 && c < 0xe010 + sizeof icons / sizeof *icons) {
        const u8 *ic = icons[c - 0xe010];
        int y0 = (gh - gw) / 2;
        for (int y = 0; y < gw; y++)
            for (int x = 0; x < gw; x++)
                if (ic[y * 8 / gw] & (0x80 >> (x * 8 / gw))) hline(g, y0 + y, x, x);
        return 1;
    }
    if (c >= 0xe020 && c <= 0xe028) {             // a battery standing up, filled in eighths (U+E020-E028)
        int x0 = gw >= 8 ? 1 : 0, x1 = gw - 1 - x0, y0 = gh / 6, y1 = gh - 1 - gh / 8;
        hline(g, y0, x0 + 2, x1 - 2);                                     // the nub
        hline(g, y0 + 1, x0, x1); hline(g, y1, x0, x1); vline(g, x0, y0 + 1, y1); vline(g, x1, y0 + 1, y1);
        int inside = y1 - y0 - 3, full = (inside * (int)(c - 0xe020) + 4) / 8;
        for (int y = 0; y < full; y++) hline(g, y1 - 2 - y, x0 + 2, x1 - 2);
        return 1;
    }
    if (c == 0x00b0) {                            // °, drawn so every firmware has it
        int s = gw >= 12 ? 4 : 3;
        hline(g, 1, 1, s); hline(g, s, 1, s); vline(g, 1, 1, s); vline(g, s, 1, s);
        return 1;
    }
    if (c >= 0xe0b0 && c <= 0xe0b3) {             // ▶ ⟩ ◀ ⟨, as wide as the cell, as tall as it
        for (int y = 0; y < gh; y++) {
            int d = 2 * y + 1 - gh; if (d < 0) d = -d;                    // 0 mid-cell, gh at the edges
            int w = (gw * (gh - d) + gh / 2) / gh;                        // how far the point reaches
            if (w < 1) w = 1;
            if (c == 0xe0b0) hline(g, y, 0, w - 1);
            if (c == 0xe0b1) hline(g, y, w - 1, w - 1);
            if (c == 0xe0b2) hline(g, y, gw - w, e);
            if (c == 0xe0b3) hline(g, y, gw - w, gw - w);
        }
        return 1;
    }
    return 0;
}
static const GLYPH *glyph(CHAR16 c) {
    if (c >= 32 && c < 127) return &ascii[c - 32];
    for (int i = 0; i < nothers; i++) if (others[i].ch == c) return &others[i];
    GLYPH *g = &others[nothers < OTHERS ? nothers : OTHERS - 1];
    if (!shape(c, g) && !fetch(c, g)) return &ascii['?' - 32];
    if (nothers < OTHERS) nothers++;
    return g;
}

// ---------------------------------------------------------------- the screen
static GOP *screen;
static int direct;                              // write the screen's memory (else through Blt)
static int fw_cols, fw_rows;                    // the firmware's text mode
static int cols, rows, ox, oy, tw, th;          // the text grid; its top-left pixel; its size
static u32 *back;                               // the text area's pixels (tw x th), blue-green-red
static int top;                                 // back holds text rows as a ring: row r is slot (top+r)
static u64 present_us;                          // how long the last big update took
static UINTN back_pages;
static CHAR16 *cell_ch;                         // what's in each cell, to redraw it
static u8 *cell_at;
static int dirty0, dirty1;                      // pixel rows of the text area to copy out
static TEXT_OUT fast, *firmware;
static TEXT_MODE mode;
static int cursor_on;                           // the cursor is drawn
static u64 last_present;                        // when the screen was last updated (time_us)
static volatile int busy;                       // a call is changing the text: the timer waits
static u32 laid_mode;                           // the screen mode the grid was laid out for
static u32 boot_mode;                           // the mode the firmware chose: its text grid fits it
enum { THROTTLE_US = 40000 };                   // big updates at most this often (25 a second)
// The shell's status bar (con_bar): a row above the text area, so nothing scrolls over it.
static int bar_on;                              // wanted (the shell turns it on)
static int bar_row;                             // laid out: 1 if the row is there
static CHAR16 *bar_ch;                          // its cells, as for the text
static u8 *bar_at;
static u32 *bar_px;                             // its pixels (tw x gh)
// The terminals (src/tasks.c): each pane has a screen of its own here (con_vt, at the end). The
// variables above hold the one being written to, vt_sel; vt_vis says which are on the screen
// (bit n: screen n). A pane's screen is a part of the whole one (place: in cells of con_grid's
// grid; w 0 for all of it, the bar too).
enum { VTS = TERM_PANES };
static int vt_sel;
static u32 vt_vis = 1;
static struct { int x, y, w, h; } place[VTS];
static int seen(void) { return vt_vis >> vt_sel & 1; }

// The firmware console's colours (EDK2's GraphicsConsole), as 0x00RRGGBB
static const u32 standard[16] = {
    0x000000, 0x000098, 0x009800, 0x009898, 0x980000, 0x980098, 0x989800, 0x989898,
    0x303030, 0x0000ff, 0x00ff00, 0x00ffff, 0xff0000, 0xff00ff, 0xffff00, 0xffffff };
// The colours in use: standard[] unless a program sets its own (con_palette in lib.c finds
// this through a configuration table; run() puts the standard ones back when it ends).
static CON_COLOURS colours;
#define palette colours.rgb

static u32 *row_at(int r) { return back + (u64)((r + top) % rows) * gh * tw; }   // text row r's pixels
static void dirty(int y0, int y1) {
    if (y0 < dirty0) dirty0 = y0;
    if (y1 > dirty1) dirty1 = y1;
}
static void present(void) {
    if (dirty1 <= dirty0 || !seen()) return;    // (a terminal that isn't on the screen keeps it)
    u64 t0 = time_us();
    if (direct) {
        GOP_MODE *m = screen->Mode;
        u32 *fb = (u32 *)m->FrameBufferBase;
        int bgr = m->Info->PixelFormat == 1;
        for (int y = dirty0; y < dirty1; y++) {
            u32 *to = fb + (u64)(oy + y) * m->Info->PixelsPerScanLine + ox, *from = row_at(y / gh) + (u64)(y % gh) * tw;
            if (bgr) memcpy(to, from, (u64)tw * 4);
            else for (int x = 0; x < tw; x++) { u32 p = from[x]; to[x] = (p >> 16 & 0xff) | (p & 0xff00) | (p & 0xff) << 16; }
        }
    } else for (int y = dirty0; y < dirty1; ) {            // one text row at a time (the ring)
        int end = (y / gh + 1) * gh < dirty1 ? (y / gh + 1) * gh : dirty1;
        screen->Blt(screen, row_at(y / gh) + (u64)(y % gh) * tw, 2, 0, 0, ox, oy + y, tw, end - y, (UINTN)tw * 4);
        y = end;
    }
    if (dirty1 - dirty0 > 2 * gh) present_us = time_us() - t0;
    dirty0 = th; dirty1 = 0;
    last_present = time_us();
}
// Scrolling changes the whole text area, and copying all of it to the screen's memory (slow
// to write, and millions of pixels on a big screen) for every line made a full screen crawl.
// Small changes (typing, a line of text) go out now; big ones at most every THROTTLE_US,
// and the timer below sends what's left when the text stops.
static u64 held;                               // con_hold: when it began (0: not held)
enum { HOLD_MAX_US = 500000 };                  // (a program that forgets to let go)
static int holding(void) { return held && time_us() - held < HOLD_MAX_US; }
static void update(void) {
    if (holding()) return;
    // (and at most a quarter of the time on big updates, if the screen is that slow)
    u64 wait = present_us * 3 > THROTTLE_US ? present_us * 3 : THROTTLE_US;
    if (dirty1 - dirty0 <= 2 * gh || time_us() - last_present >= wait) present();
}
static void tick(void *event, void *context) {
    (void)event; (void)context;
    if (!busy && !holding() && dirty1 > dirty0 && screen->Mode->Mode == laid_mode) present();
}
// Pictures among the text (CON_PIXELS in lib.h)
static void px_cell(int *w, int *h) { *w = gw; *h = gh; }
static void px_hold(int on) {
    held = on ? time_us() | 1 : 0;
    if (!on && !busy && screen->Mode->Mode == laid_mode) present();
}
static void px_put(int x, int y, const u32 *px, int w, int h, int stride) {
    busy = 1;
    int x0 = x < 0 ? 0 : x, x1 = x + w > tw ? tw : x + w;
    for (int r = 0; r < h; r++) {
        int yy = y + r;
        if (yy < 0 || yy >= th || x1 <= x0) continue;
        u32 *to = row_at(yy / gh) + (u64)(yy % gh) * tw;
        memcpy(to + x0, px + (u64)r * stride + (x0 - x), (u64)(x1 - x0) * 4);
    }
    int a = y < 0 ? 0 : y, b = y + h > th ? th : y + h;
    if (b > a) dirty(a, b);
    if (!holding()) update();
    busy = 0;
}
static CON_PIXELS pixels = { CON_PIXELS_MAGIC, px_cell, px_put, px_hold };
static void draw(int c, int r) {
    const GLYPH *g = glyph(cell_ch[r * cols + c]);
    u8 at = cell_at[r * cols + c];
    u32 fg = palette[at & 15], bg = palette[at >> 4 & 15];
    u32 *p = row_at(r) + (u64)c * gw;
    for (int y = 0; y < gh; y++, p += tw) {
        u16 bits = g->row[y];
        for (int x = 0; x < gw; x++) p[x] = bits & (0x8000 >> x) ? fg : bg;
    }
    dirty(r * gh, r * gh + gh);
}
static void cursor(int show) {                  // an underline in the cell's colour
    int c = mode.CursorColumn, r = mode.CursorRow;
    if (c >= cols || r >= rows) return;
    if (!show) { if (cursor_on) draw(c, r); cursor_on = 0; return; }
    if (!mode.CursorVisible) return;
    u32 fg = palette[mode.Attribute & 15];
    for (int y = gh - 2; y < gh; y++) {
        u32 *p = row_at(r) + (u64)y * tw + (u64)c * gw;
        for (int x = 0; x < gw; x++) p[x] = fg;
    }
    dirty(r * gh + gh - 2, r * gh + gh);
    cursor_on = 1;
}
static void scroll(void) {
    top = (top + 1) % rows;                     // the old top row's slot becomes the bottom row
    memcpy(cell_ch, cell_ch + cols, (u64)(rows - 1) * cols * 2);
    memcpy(cell_at, cell_at + cols, (u64)(rows - 1) * cols);
    for (int c = 0; c < cols; c++) { cell_ch[(rows - 1) * cols + c] = ' '; cell_at[(rows - 1) * cols + c] = (u8)mode.Attribute; draw(c, rows - 1); }
    dirty(0, th);
}
static void newline(void) { if (mode.CursorRow == rows - 1) scroll(); else mode.CursorRow++; }

// The status bar's row: its cells drawn into bar_px, then out to the screen just above the text.
// A row of cells (n wide, in colours rgb) drawn into px, then px out to the screen at x, y
static void cells_px(u32 *px, const CHAR16 *ch, const u8 *at, int n, const u32 *rgb) {
    for (int c = 0; c < n; c++) {
        const GLYPH *g = glyph(ch[c]);
        u32 fg = rgb[at[c] & 15], bg = rgb[at[c] >> 4 & 15];
        u32 *p = px + (u64)c * gw;
        for (int y = 0; y < gh; y++, p += (u64)n * gw)
            for (int x = 0; x < gw; x++) p[x] = g->row[y] & (0x8000 >> x) ? fg : bg;
    }
}
static void px_out(const u32 *px, int x, int y, int w, int h) {
    if (direct) {
        GOP_MODE *m = screen->Mode;
        u32 *fb = (u32 *)m->FrameBufferBase;
        int bgr = m->Info->PixelFormat == 1;
        for (int r = 0; r < h; r++) {
            u32 *to = fb + (u64)(y + r) * m->Info->PixelsPerScanLine + x;
            const u32 *from = px + (u64)r * w;
            if (bgr) memcpy(to, from, (u64)w * 4);
            else for (int i = 0; i < w; i++) { u32 p = from[i]; to[i] = (p >> 16 & 0xff) | (p & 0xff00) | (p & 0xff) << 16; }
        }
    } else screen->Blt(screen, (u32 *)px, 2, 0, 0, x, y, w, h, (UINTN)w * 4);
}
static void bar_draw(void) {
    if (!bar_row || screen->Mode->Mode != laid_mode || !seen()) return;
    cells_px(bar_px, bar_ch, bar_at, cols, palette);
    px_out(bar_px, ox, oy - gh, tw, gh);
}
// The shell's calls (src/os.c): turn the bar on or off (the screen is cleared); how many cells
// it has; what's in them (ch and at, n cells from the left; the rest blank).
int con_bar(int on);
int con_bar_cols(void) { return bar_row ? cols : 0; }
void con_bar_set(const CHAR16 *ch, const u8 *at, int n) {
    if (!bar_row) return;
    busy = 1;
    for (int c = 0; c < cols; c++) { bar_ch[c] = c < n ? ch[c] : ' '; bar_at[c] = c < n ? at[c] : 0x07; }
    bar_draw();
    busy = 0;
}

// ---------------------------------------------------------------- what programs call
static EFI_STATUS output(TEXT_OUT *self, CHAR16 *s) {
    (void)self;
    busy = 1;
    cursor(0);
    for (; *s; s++) {
        CHAR16 ch = *s;
        if (ch == '\r') mode.CursorColumn = 0;
        else if (ch == '\n') newline();
        else if (ch == '\b') { if (mode.CursorColumn > 0) mode.CursorColumn--; }
        else {
            int i = mode.CursorRow * cols + mode.CursorColumn;
            cell_ch[i] = ch; cell_at[i] = (u8)mode.Attribute;
            draw(mode.CursorColumn, mode.CursorRow);
            if (++mode.CursorColumn >= cols) { mode.CursorColumn = 0; newline(); }
        }
    }
    cursor(1);
    update();
    busy = 0;
    return 0;
}
static EFI_STATUS clear(TEXT_OUT *self) {
    (void)self;
    busy = 1;
    for (int i = 0; i < cols * rows; i++) { cell_ch[i] = ' '; cell_at[i] = (u8)mode.Attribute; }
    u32 bg = palette[mode.Attribute >> 4 & 15];
    top = 0;
    for (u64 i = 0; i < (u64)tw * th; i++) back[i] = bg;
    // The whole screen too, not just the text area: a game leaves its picture around it.
    if (screen->Mode->Mode == laid_mode && seen() && !place[vt_sel].w)
        screen->Blt(screen, &bg, 0, 0, 0, 0, 0, screen->Mode->Info->Width, screen->Mode->Info->Height, 0);
    bar_draw();                                 // (that cleared the bar's row too)
    dirty(0, th);
    mode.CursorColumn = mode.CursorRow = 0;
    cursor_on = 0;
    cursor(1);
    present();
    busy = 0;
    return 0;
}
static EFI_STATUS query(TEXT_OUT *self, UINTN m, UINTN *c, UINTN *r) {
    (void)self;
    if (m) return UNSUPPORTED;
    *c = cols; *r = rows;
    return 0;
}
static EFI_STATUS attribute(TEXT_OUT *self, UINTN a) { (void)self; mode.Attribute = (i32)(a & 0xff); return 0; }   // 16 backgrounds, not UEFI's 8
static EFI_STATUS go(TEXT_OUT *self, UINTN c, UINTN r) {
    (void)self;
    if (c >= (UINTN)cols || r >= (UINTN)rows) return UNSUPPORTED;
    busy = 1;
    cursor(0);
    mode.CursorColumn = (i32)c; mode.CursorRow = (i32)r;
    cursor(1);
    update();
    busy = 0;
    return 0;
}
static EFI_STATUS show_cursor(TEXT_OUT *self, u8 on) {
    (void)self;
    busy = 1;
    cursor(0);
    mode.CursorVisible = on;
    cursor(1);
    update();
    busy = 0;
    return 0;
}
static EFI_STATUS test_string(TEXT_OUT *self, CHAR16 *s) { (void)self; (void)s; return 0; }
static EFI_STATUS reset(TEXT_OUT *self, u8 extended) { (void)extended; return clear(self); }

// Fits the grid to the screen as it is now (a game may have changed its resolution).
// The whole screen's grid of cells, and where it starts (panes are parts of it)
static void grid(int *c, int *r, int *x0, int *y0) {
    GOP_MODE_INFO *info = screen->Mode->Info;
    *c = fw_cols; *r = fw_rows;
    if (screen->Mode->Mode != boot_mode) { *c = info->Width / gw; *r = info->Height / gh; }   // screen size WxH
    if (*c * gw > (int)info->Width) *c = info->Width / gw;
    if (*r * gh > (int)info->Height) *r = info->Height / gh;
    *x0 = ((int)info->Width - *c * gw) / 2; *y0 = ((int)info->Height - *r * gh) / 2;
}
static int layout(void) {
    GOP_MODE_INFO *info = screen->Mode->Info;
    laid_mode = screen->Mode->Mode;
    int x0, y0;
    grid(&cols, &rows, &x0, &y0);
    if (place[vt_sel].w) {                      // a pane: its part of the grid, and no bar
        int x = place[vt_sel].x, y = place[vt_sel].y, w = place[vt_sel].w, h = place[vt_sel].h;
        if (x + w > cols) w = cols - x;
        if (y + h > rows) h = rows - y;
        if (w < 1 || h < 1) { x = y = 0; w = cols; h = rows; }   // (the screen got smaller than it)
        cols = w; rows = h;
        bar_row = 0;
        ox = x0 + x * gw; oy = y0 + y * gh;
    } else {
        bar_row = bar_on && rows > 4;
        if (bar_row) rows--;                    // (the bar's row: programs see one row fewer)
        ox = x0; oy = y0 + bar_row * gh;
    }
    tw = cols * gw; th = rows * gh;
    screen_fast();                              // writes in bursts: often 10x faster (lib.c)
    direct = (info->PixelFormat == 0 || info->PixelFormat == 1) && screen->Mode->FrameBufferBase;
    UINTN pages = ((u64)tw * th * 4 + 4095) / 4096;
    if (pages > back_pages) {
        if (back) BS->FreePages((u64)back, back_pages);
        u64 a = 0;
        if (ERR(BS->AllocatePages(0, 2, pages, &a))) { back = 0; back_pages = 0; return 0; }
        back = (u32 *)a; back_pages = pages;
    }
    free(cell_ch); free(cell_at);
    cell_ch = malloc((u64)cols * rows * 2);
    cell_at = malloc((u64)cols * rows);
    free(bar_ch); free(bar_at); free(bar_px);
    bar_ch = 0; bar_at = 0; bar_px = 0;
    if (bar_row) {
        bar_ch = malloc((u64)cols * 2); bar_at = malloc((u64)cols); bar_px = malloc((u64)tw * gh * 4);
        if (!bar_ch || !bar_at || !bar_px) bar_row = 0;
        else for (int c = 0; c < cols; c++) { bar_ch[c] = ' '; bar_at[c] = 0x07; }
    }
    dirty0 = th; dirty1 = 0;
    top = 0;
    return cell_ch && cell_at;
}
// The text stays where it is on the screen: with the bar off, its row becomes a blank text
// row 0 (the rest are one row further down the grid); back on, that row goes again, unless a
// program wrote there (cleared the screen, say), and then the text moves down a row instead.
int con_bar(int on) {
    if (ST->ConOut != &fast || on == bar_on) return bar_row;   // (the firmware's console: no bar)
    if (place[vt_sel].w) { bar_on = on; return 0; }   // (a pane: no bar of its own; when it's the whole screen again)
    busy = 1;
    cursor(0);
    int oc = cols, orow = rows, was = bar_row;
    u32 mode0 = laid_mode;
    CHAR16 *och = malloc((u64)oc * orow * 2);
    u8 *oat = malloc((u64)oc * orow);
    for (int i = 0; och && oat && i < oc * orow; i++) { och[i] = cell_ch[i]; oat[i] = cell_at[i]; }
    int otw = tw;                               // and the pixels (the logo, pictures), row by row
    u32 *opx = malloc((u64)tw * th * 4);
    for (int r = 0; opx && r < orow; r++) memcpy(opx + (u64)r * gh * tw, row_at(r), (u64)gh * tw * 4);
    bar_on = on;
    int ok = layout();
    if (!ok) { bar_on = 0; ok = layout(); }
    int shift = 0;                              // new row = old row + shift
    if (bar_row && !was) {
        int blank = 1;
        for (int c = 0; och && c < oc; c++) if (och[c] != ' ') blank = 0;
        shift = blank || mode.CursorRow >= rows ? -1 : 0;
    } else if (!bar_row && was) shift = 1;
    for (int i = 0; ok && i < cols * rows; i++) { cell_ch[i] = ' '; cell_at[i] = (u8)mode.Attribute; }
    int same = ok && och && oat && oc == cols && tw == otw && laid_mode == mode0;
    if (same)
        for (int r = 0; r < orow; r++)
            if (r + shift >= 0 && r + shift < rows)
                for (int c = 0; c < cols; c++) { cell_ch[(r + shift) * cols + c] = och[r * oc + c]; cell_at[(r + shift) * cols + c] = oat[r * oc + c]; }
    free(och); free(oat);
    mode.CursorRow += shift;
    if (mode.CursorRow < 0) mode.CursorRow = 0;
    if (mode.CursorRow >= rows) mode.CursorRow = rows - 1;
    if (mode.CursorColumn >= cols) mode.CursorColumn = cols - 1;
    if (ok && screen->Mode->Mode == laid_mode) {
        for (int r = 0; r < rows; r++)
            if (same && opx && r - shift >= 0 && r - shift < orow) memcpy(row_at(r), opx + (u64)(r - shift) * gh * tw, (u64)gh * tw * 4);
            else for (int c = 0; c < cols; c++) draw(c, r);
        dirty(0, th);
        bar_draw();
        cursor(1);
        present();
    }
    free(opx);
    busy = 0;
    return bar_row;
}
static EFI_STATUS set_mode(TEXT_OUT *self, UINTN m) {
    if (m) return UNSUPPORTED;
    busy = 1;
    int ok = layout();
    busy = 0;
    if (!ok) return UNSUPPORTED;
    return clear(self);
}
// Laid out again (a pane's new place, or the screen changed), keeping the text that fits:
// the rows down to the cursor's, the left of each, pixels too (pictures among it, the logo).
static void relayout(void) {
    cursor(0);
    int oc = cols, orow = rows, otw = tw;
    CHAR16 *och = cell_ch;
    u8 *oat = cell_at;
    u32 *opx = back ? malloc((u64)tw * th * 4) : 0;   // (in row order: the ring undone)
    for (int r = 0; opx && r < orow; r++) memcpy(opx + (u64)r * gh * tw, row_at(r), (u64)gh * tw * 4);
    cell_ch = 0; cell_at = 0;
    if (!layout()) {                            // (no memory for a new grid: the whole screen, tried once more)
        place[vt_sel].w = 0;
        if (!layout()) { free(och); free(oat); free(opx); return; }
    }
    int shift = mode.CursorRow - (rows - 1);
    if (shift < 0) shift = 0;
    for (int r = 0; r < rows; r++)
        for (int c = 0; c < cols; c++) {
            int from = r + shift < orow && c < oc && och && oat ? (r + shift) * oc + c : -1;
            cell_ch[r * cols + c] = from >= 0 ? och[from] : ' ';
            cell_at[r * cols + c] = from >= 0 ? oat[from] : (u8)mode.Attribute;
        }
    free(och); free(oat);
    mode.CursorRow -= shift;
    if (mode.CursorRow >= rows) mode.CursorRow = rows - 1;
    if (mode.CursorColumn >= cols) mode.CursorColumn = cols - 1;
    int keep = oc < cols ? oc : cols;           // cells with pixels to take: the old ones' pixels, as they were
    for (int r = 0; r < rows; r++) {
        int from = r + shift;
        if (opx && from < orow)
            for (int y = 0; y < gh; y++) memcpy(row_at(r) + (u64)y * tw, opx + ((u64)from * gh + y) * otw, (u64)keep * gw * 4);
        for (int c = opx && from < orow ? keep : 0; c < cols; c++) draw(c, r);
    }
    free(opx);
    dirty(0, th);
    bar_draw();
    cursor(1);
    present();
}

// ---------------------------------------------------------------- terminals
// Each terminal's screen (src/tasks.c): everything above that belongs to one screen, kept
// here while another is being written to. Switching is copying these back and forth.
#define VT_STATE X(cell_ch) X(cell_at) X(back) X(back_pages) X(top) X(mode) X(cursor_on) X(dirty0) \
    X(dirty1) X(held) X(bar_on) X(bar_row) X(bar_ch) X(bar_at) X(bar_px) X(cols) X(rows) X(tw) X(th) \
    X(ox) X(oy) X(laid_mode)
static struct {
#define X(v) __typeof__(v) v;
    VT_STATE
#undef X
    u32 rgb[16];                                // its colours (a program may set its own)
    int made;
} vt[VTS];
static void vt_save(int n) {
#define X(v) vt[n].v = v;
    VT_STATE
#undef X
    memcpy(vt[n].rgb, colours.rgb, sizeof colours.rgb);
}
static void vt_load(int n) {
#define X(v) v = vt[n].v;
    VT_STATE
#undef X
    memcpy(colours.rgb, vt[n].rgb, sizeof colours.rgb);
}
// What's written from now on goes to terminal n's screen (made the first time, blank).
void con_vt(int n) {
    if (ST->ConOut != &fast || n == vt_sel || n < 0 || n >= VTS) return;
    busy = 1;
    present();                                  // (the one on the screen: what's waiting goes out now)
    vt_save(vt_sel);
    vt[vt_sel].made = 1;
    vt_sel = n;
    if (!vt[n].made) {
        cell_ch = 0; cell_at = 0; back = 0; back_pages = 0; bar_ch = 0; bar_at = 0; bar_px = 0;
        bar_on = bar_row = 0; held = 0; cursor_on = 0; top = 0;
        mode = (TEXT_MODE){ .MaxMode = 1, .Attribute = 0x07, .CursorVisible = 1 };
        memcpy(colours.rgb, standard, sizeof standard);
        vt[n].made = 1;
        if (layout()) clear(&fast);
    } else {
        vt_load(n);
        if (laid_mode != screen->Mode->Mode) relayout();   // (the screen's size changed meanwhile)
    }
    busy = 0;
}
// Puts the screens in vis (bit n: screen n) on the screen, all drawn again.
void con_vt_show(u32 vis) {
    if (ST->ConOut != &fast) return;
    int was = vt_sel, filled = 0;
    vt_vis = vis;
    for (int n = 0; n < VTS; n++) {
        if (!(vis >> n & 1)) continue;
        con_vt(n);
        busy = 1;
        if (screen->Mode->Mode == laid_mode) {
            if (!filled) {                      // the rest of the screen: black around panes
                u32 bg = place[n].w ? 0 : palette[mode.Attribute >> 4 & 15];
                screen->Blt(screen, &bg, 0, 0, 0, 0, 0, screen->Mode->Info->Width, screen->Mode->Info->Height, 0);
                filled = 1;
            }
            dirty(0, th);
            present();
            bar_draw();
        }
        busy = 0;
    }
    con_vt(was);
}
// Screen n is that part of con_grid's grid from now on (w 0: all of it), its text kept as
// far as it fits. 1 if that's a change.
int con_vt_place(int n, int x, int y, int w, int h) {
    if (ST->ConOut != &fast || n < 0 || n >= VTS) return 0;
    if (place[n].x == x && place[n].y == y && place[n].w == w && place[n].h == h) return 0;
    place[n].x = x; place[n].y = y; place[n].w = w; place[n].h = h;
    if (!vt[n].made && n != vt_sel) return 1;   // (laid out there when it's made)
    int was = vt_sel;
    con_vt(n);
    busy = 1;
    relayout();
    busy = 0;
    con_vt(was);
    return 1;
}
// What's waiting to go out on each screen that's on the screen (src/tasks.c, before resting:
// the timer above sends only the one being written to).
void con_vt_flush(void) {
    if (ST->ConOut != &fast) return;
    int was = vt_sel;
    for (int n = 0; n < VTS; n++)
        if (vt_vis >> n & 1 && n != was && vt[n].made && vt[n].dirty1 > vt[n].dirty0) con_vt(n);   // (con_vt presents the one it leaves)
    con_vt(was);
    busy = 1;
    if (screen->Mode->Mode == laid_mode) present();
    busy = 0;
}
// The whole screen's grid, in cells (0 0 without this console)
void con_grid(int *c, int *r) {
    int x0, y0;
    if (ST->ConOut != &fast) { *c = *r = 0; return; }
    grid(c, r, &x0, &y0);
}
// n cells straight onto the screen at x, y of that grid, in the standard colours (the
// terminals' status bar, pane titles and borders: src/tasks.c)
void con_strip(int x, int y, int n, const CHAR16 *ch, const u8 *at) {
    if (ST->ConOut != &fast) return;
    int c, r, x0, y0;
    grid(&c, &r, &x0, &y0);
    if (y < 0 || y >= r || x < 0 || x >= c) return;
    if (x + n > c) n = c - x;
    if (n <= 0) return;
    u32 *px = malloc((u64)n * gw * gh * 4);
    if (!px) return;
    int b = busy;
    busy = 1;
    cells_px(px, ch, at, n, standard);
    px_out(px, x0 + x * gw, y0 + y * gh, n * gw, gh);
    busy = b;
    free(px);
}

// The boot logo: a T whose stem runs through an O, then "TryonOS" in the font made bigger.
// Drawn into the console's own pixels below the cursor, on lines left blank for it, so it
// scrolls up and away with the text like anything else. 0 (nothing drawn) without this console.
static void dot(int y0, int x, int y, u32 c) {
    if (x >= 0 && x < tw) { int p = y0 + y; row_at(p / gh)[(u64)(p % gh) * tw + x] = c; }
}
int con_logo(void) {
    if (ST->ConOut != &fast) return 0;
    int s = th >= 1400 ? 3 : th >= 560 ? 2 : 1, k = s + 1;  // the logo's scale; the name's
    int lines = (gh + 94 * s + gh + gh * k + gh / 2 + gh - 1) / gh;
    if (lines > rows - 4) return 0;
    for (int i = 0; i < lines; i++) output(&fast, (CHAR16 *)L"\r\n");  // blank lines (scrolling if needed)
    busy = 1;
    int y0 = (mode.CursorRow - lines) * gh, cx = tw / 2;
    const u32 blue = 0x68aaff;
    for (int y = 0; y < 94 * s; y++)                        // the T and the O
        for (int x = -32 * s; x < 32 * s; x++) {
            int dy = y - 53 * s, r = x * x + dy * dy;
            if (y < 11 * s || (x >= -7 * s && x < 7 * s) || (r <= 1024 * s * s && r >= 441 * s * s))
                dot(y0, cx + x, gh + y, blue);
        }
    const char *name = "TryonOS";
    int nx = cx - 7 * gw * k / 2, ny = gh + 94 * s + gh;
    for (int i = 0; name[i]; i++) {
        const GLYPH *g = glyph((CHAR16)name[i]);
        for (int y = 0; y < gh * k; y++)
            for (int x = 0; x < gw * k; x++)
                if (g->row[y / k] & (0x8000 >> (x / k))) dot(y0, nx + i * gw * k + x, ny + y, blue);
    }
    dirty(y0, y0 + lines * gh);
    present();
    busy = 0;
    return 1;
}

int con_fast_start(void) {
    firmware = ST->ConOut;
    if (ERR(BS->LocateProtocol(&SCREEN_ID, 0, (void **)&screen)) || !screen) return 0;
    if (ERR(BS->LocateProtocol(&HII_FONT_ID, 0, (void **)&font)) || !font) return 0;
    for (int c = 32; c < 127; c++) if (!fetch((CHAR16)c, &ascii[c - 32])) return 0;
    if (gw < 4 || gh < 8) return 0;
    UINTN c, r;
    if (ERR(firmware->QueryMode(firmware, firmware->Mode->Mode, &c, &r))) return 0;
    fw_cols = (int)c; fw_rows = (int)r;
#ifdef CON_TEST_BIG     // QEMU test: the biggest screen mode, and text filling it (like a 4K laptop)
    u32 best = screen->Mode->Mode; UINTN bw = 0;
    for (u32 m = 0; m < screen->Mode->MaxMode; m++) {
        UINTN size; GOP_MODE_INFO *info;
        if (!ERR(((EFI_STATUS (*)(GOP *, u32, UINTN *, GOP_MODE_INFO **))screen->QueryMode)(screen, m, &size, &info)) && info->Width > bw) { bw = info->Width; best = m; }
    }
    ((EFI_STATUS (*)(GOP *, u32))screen->SetMode)(screen, best);
    fw_cols = (int)(screen->Mode->Info->Width / gw); fw_rows = (int)(screen->Mode->Info->Height / gh);
#endif
    boot_mode = screen->Mode->Mode;
    colours.magic = CON_COLOURS_MAGIC;
    memcpy(colours.rgb, standard, sizeof standard);
    memcpy(colours.standard, standard, sizeof standard);
    if (!layout()) return 0;
    mode.MaxMode = 1; mode.Mode = 0;
    mode.Attribute = firmware->Mode->Attribute;
    mode.CursorVisible = 1;
    fast.Reset = (void *)reset;
    fast.OutputString = output;
    fast.TestString = (void *)test_string;
    fast.QueryMode = query;
    fast.SetMode = set_mode;
    fast.SetAttribute = attribute;
    fast.ClearScreen = clear;
    fast.SetCursorPosition = go;
    fast.EnableCursor = show_cursor;
    fast.Mode = &mode;
    clear(&fast);
    ST->ConOut = &fast;
    static EFI_GUID colours_id = CON_COLOURS_GUID;
    BS->InstallConfigurationTable(&colours_id, &colours);
    static EFI_GUID pixels_id = CON_PIXELS_GUID;
    BS->InstallConfigurationTable(&pixels_id, &pixels);
    EFI_EVENT ev;                               // timer, every 40 ms (in 100 ns units)
    if (!ERR(BS->CreateEvent(0x80000200, 8, (void *)tick, 0, &ev)))
        ((EFI_STATUS (*)(EFI_EVENT, u32, u64))BS->SetTimer)(ev, 1, THROTTLE_US * 10);
#ifdef CON_TEST_BIG     // time 400 lines of scrolling text
    u64 t0 = time_us();
    for (int i = 0; i < 400; i++) print("line %d of 400: the quick brown fox jumps over the lazy dog, scrolling the whole screen\n", i);
    u64 t1 = time_us();
    print("%dx%d screen, %d x %d text: 400 lines in %d ms\n", (int)screen->Mode->Info->Width, (int)screen->Mode->Info->Height, cols, rows, (int)((t1 - t0) / 1000));
    for (;;) BS->Stall(1000000);         // (the test stops here)
#endif
    return 1;
}

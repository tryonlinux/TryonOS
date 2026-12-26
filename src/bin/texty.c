// texty: a small full-screen text editor.  Usage: texty <file>  (edit is another name for it)
// Ctrl+S saves, Ctrl+X exits, Ctrl+K cuts a line, Ctrl+U pastes it. F5 saves and runs a
// C program (with tcc) or a BASIC program. Ctrl+D (or F4): say it, and it's typed in (dictation:
// the built-in mics and whisper, src/dictate.c). Ctrl+R (or F6) reads it aloud from the cursor,
// a sentence at a time, the cursor following; Space or Esc stops (src/readaloud.c).
#include "../lib.h"
#include "../dictate.h"
#include "../readaloud.h"

ABOUT("<file>", "edit a file (it is created when you save)")

#define MAXF (512 * 1024)
#define MAXW 256
#define MAXH 128
static char text[MAXF], cutbuf[4096];
static int tlen, cur, rowoff, coloff, dirty, cutlen;
static int W, H;
static char ename[256], emsg[120];
static CHAR16 shadow[MAXH][MAXW];    // what is on screen now, so we only redraw changed lines

static int line_start(int p) { while (p > 0 && text[p - 1] != '\n') p--; return p; }
static int line_end(int p) { while (p < tlen && text[p] != '\n') p++; return p; }

static void ins(const char *s, int n) {
    if (tlen + n >= MAXF) { scpy(emsg, "File is full (512 KB limit)"); return; }
    memmove(text + cur + n, text + cur, tlen - cur);
    memcpy(text + cur, s, n);
    tlen += n; cur += n; dirty = 1;
}
static void del_range(int a, int b) {
    memmove(text + a, text + b, tlen - b);
    tlen -= b - a; dirty = 1;
}
static void move_vert(int dir) {
    int ls = line_start(cur), col = cur - ls;
    if (dir < 0) {
        if (ls == 0) return;
        int pls = line_start(ls - 1);
        cur = pls + col < ls - 1 ? pls + col : ls - 1;
    } else {
        int le = line_end(cur);
        if (le == tlen) return;
        int nle = line_end(le + 1);
        cur = le + 1 + col < nle ? le + 1 + col : nle;
    }
}

static void draw_row(int r, int attr, const CHAR16 *line) {
    int w = W - 1;           // never write the last column: some firmware scrolls the screen if you do
    int same = 1;
    for (int i = 0; i < w; i++) if (shadow[r][i] != line[i]) { same = 0; break; }
    if (same) return;
    memcpy(shadow[r], line, w * sizeof(CHAR16));
    CHAR16 tmp[MAXW];
    memcpy(tmp, line, w * sizeof(CHAR16));
    tmp[w] = 0;
    con_attr(attr);
    con_goto(0, r);
    ST->ConOut->OutputString(ST->ConOut, tmp);
}
static int runnable(void);
static void fill(CHAR16 *line, const char *s) {
    int i = 0;
    for (; i < W - 1 && s[i]; i++) line[i] = (s[i] < 32 || s[i] > 126) ? '?' : (u8)s[i];
    for (; i < W - 1; i++) line[i] = ' ';
}

static void render(void) {
    int textrows = H - 3;
    int crow = 0;
    for (int i = 0; i < cur; i++) if (text[i] == '\n') crow++;
    int ccol = cur - line_start(cur);
    if (crow < rowoff) rowoff = crow;
    if (crow >= rowoff + textrows) rowoff = crow - textrows + 1;
    if (ccol < coloff) coloff = ccol;
    if (ccol >= coloff + W - 2) coloff = ccol - (W - 2) + 1;

    CHAR16 line[MAXW];
    char bar[MAXW];
    scpy(bar, "  texty   ");
    scat(bar, ename);
    if (dirty) scat(bar, "   [modified]");
    fill(line, bar);
    draw_row(0, 0x70, line);

    int p = 0, row = 0;
    while (row < rowoff && p < tlen) { if (text[p] == '\n') row++; p++; }
    int more = 1;
    for (int r = 0; r < textrows; r++) {
        int n = 0;
        if (more) {
            int le = line_end(p);
            for (int i = p + coloff; i < le && n < W - 1; i++, n++) {
                u8 c = (u8)text[i];
                line[n] = (c < 32 || c > 126) ? (c == '\t' ? ' ' : '?') : c;
            }
            if (le >= tlen) more = 0;
            p = le + 1;
        }
        for (; n < W - 1; n++) line[n] = ' ';
        draw_row(r + 1, 0x07, line);
    }

    fill(line, emsg);
    draw_row(H - 2, emsg[0] ? 0x70 : 0x07, line);
    fill(line, runnable() ? " ^S Save   ^X Exit   ^K Cut line   ^U Paste line   ^D Dictate   ^R Read aloud   F5 Run"
                          : " ^S Save   ^X Exit   ^K Cut line   ^U Paste line   ^D Dictate   ^R Read aloud   (F2 save, F10 exit)");
    draw_row(H - 1, 0x70, line);

    con_attr(0x07);
    con_goto(ccol - coloff, crow - rowoff + 1);
    con_cursor(1);
}

// F5 runs what's being edited: .c files with tcc, .bas files with BASIC, .lua files with Lua
static const char *runner(void) {
    int n = slen(ename);
    return n > 2 && sieq(ename + n - 2, ".c") ? "tcc" : n > 4 && sieq(ename + n - 4, ".bas") ? "basic" :
           n > 4 && sieq(ename + n - 4, ".lua") ? "lua" : 0;
}
static int runnable(void) { return runner() != 0; }
static int save_file(void);
static void run_it(void) {
    const char *prog = runner();
    if (!prog) { scpy(emsg, "F5 runs .c, .bas and .lua files"); return; }
    if (!save_file()) return;
    con_attr(0x07);
    con_clear();
    con_cursor(1);
    if (!run_program(prog, ename, 0, 0)) print("%s isn't on this stick\n", prog);
    con_attr(0x0b);
    print("\n-- press a key to go back to texty --");
    con_attr(0x07);
    flush();
    getkey();
    con_clear();
    for (int r = 0; r < MAXH; r++) for (int k = 0; k < MAXW; k++) shadow[r][k] = 0xffff;
    emsg[0] = 0;
}
static int save_file(void) {
    if (!write_file(ename, text, tlen)) {
        scpy(emsg, is_protected(ename) ? "Can't save: /EFI and /boot are protected (they make the USB stick boot)"
                                       : "Could not save! Is the USB stick full or write-protected?");
        return 0;
    }
    dirty = 0;
    scpy(emsg, "Saved.");
    return 1;
}

static void dictate_status(const char *s) { scpy(emsg, s); render(); }
static void dictate_restore(void) {
    for (int r = 0; r < MAXH; r++) for (int k = 0; k < MAXW; k++) shadow[r][k] = 0xffff;
    con_attr(0x07);
    con_clear();
}
static void dictate_here(void) {
    char t[2048];
    con_cursor(0);
    int n = dictate(t, sizeof t, dictate_status, dictate_restore);
    if (n < 0) { scpy(emsg, t); return; }
    emsg[0] = 0;
    if (!n) return;
    if (cur > 0 && text[cur - 1] != ' ' && text[cur - 1] != '\n' && text[cur - 1] != '\t') ins(" ", 1);
    ins(t, n);
}
// Reading aloud from the cursor: the cursor goes to each sentence as it's heard.
static int text_ch(int i) { return i >= 0 && i < tlen ? (u8)text[i] : -1; }
static int sentence_piece(int at, char *t, int max) { return read_sentence(text_ch, at, t, max); }
static void sentence_heard(int at) { cur = at < tlen ? at : tlen; render(); }
static void read_note(const char *s) { scpy(emsg, s); render(); }
static void read_here(void) {
    static const READER reader = { sentence_piece, sentence_heard, read_note };
    const char *why;
    if (!read_aloud(cur, &reader, &why)) { scpy(emsg, why); return; }
    emsg[0] = 0;
}

static void fit(void) {                         // the screen's size (again), all of it drawn afresh
    con_size(&W, &H);
    if (W > MAXW - 1) W = MAXW - 1;
    if (H > MAXH) H = MAXH;
    for (int r = 0; r < MAXH; r++) for (int c = 0; c < MAXW; c++) shadow[r][c] = 0xffff;
    con_attr(0x07);
    con_clear();
}
static void edit(const char *name) {
    int k = kind(name);
    if (k == 2) { print("%s is a directory\n", name); return; }
    tlen = cur = rowoff = coloff = dirty = 0;
    emsg[0] = 0;
    scpy(ename, name);
    if (k == 1) {
        UINTN n;
        char *data = read_file(name, &n);
        if (!data) { print("cannot open %s\n", name); return; }
        if (n >= MAXF) { print("%s is too big to edit (512 KB limit)\n", name); free(data); return; }
        for (UINTN j = 0; j < n; j++) if (data[j] != '\r') text[tlen++] = data[j];   // CRLF -> LF
        free(data);
    } else {
        scpy(emsg, "New file");
    }

    fit();
    for (;;) {
        render();
        int c = getkey();
        if (c == K_RESIZE) { fit(); continue; }  // (its pane changed size: src/tasks.c)
        emsg[0] = 0;
        if (c == CTRL('x') || c == K_F10 || c == K_ESC) {
            if (!dirty) break;
            scpy(emsg, "Save changes before leaving? (y = yes, n = no, any other key = keep editing)");
            render();
            int a = getkey();
            emsg[0] = 0;
            if (a == 'n' || a == 'N') break;
            if ((a == 'y' || a == 'Y') && save_file()) break;
        }
        else if (c == CTRL('s') || c == CTRL('o') || c == K_F2) save_file();
        else if (c == K_F5) run_it();
        else if (c == CTRL('d') || c == K_F4) dictate_here();
        else if (c == CTRL('r') || c == K_F6) read_here();
        else if (c == K_LEFT)  { if (cur > 0) cur--; }
        else if (c == K_RIGHT) { if (cur < tlen) cur++; }
        else if (c == K_UP)    move_vert(-1);
        else if (c == K_DOWN)  move_vert(1);
        else if (c == K_HOME)  cur = line_start(cur);
        else if (c == K_END)   cur = line_end(cur);
        else if (c == K_PGUP)  for (int i = 0; i < H - 4; i++) move_vert(-1);
        else if (c == K_PGDN)  for (int i = 0; i < H - 4; i++) move_vert(1);
        else if (c == '\b' || c == 127) { if (cur > 0) { cur--; del_range(cur, cur + 1); } }
        else if (c == K_DEL)   { if (cur < tlen) del_range(cur, cur + 1); }
        else if (c == '\r' || c == '\n') ins("\n", 1);
        else if (c == '\t')    ins("    ", 4);
        else if (c == CTRL('k')) {                       // cut the current line
            int a = line_start(cur), b = line_end(cur);
            if (b < tlen) b++;
            if (b > a) {
                cutlen = b - a < (int)sizeof cutbuf ? b - a : (int)sizeof cutbuf;
                memcpy(cutbuf, text + a, cutlen);
                del_range(a, b);
                cur = a;
            }
        }
        else if (c == CTRL('u')) { if (cutlen) { cur = line_start(cur); ins(cutbuf, cutlen); } }
        else if (c >= 32 && c <= 126) { char ch = (char)c; ins(&ch, 1); }
    }
    con_attr(0x07);
    con_clear();
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    con_resizes(1);
    if (!valid_path(args)) {
        print(args[0] ? "texty: bad name: %s\n" : "usage: texty <file>\n", args);
        return 1;
    }
    edit(args);
    return 0;
}

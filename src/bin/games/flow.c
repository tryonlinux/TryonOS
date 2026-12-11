// flow: lay copper pipes in a garden before the water comes.
//
// The pump starts after a countdown. Water runs out of it and through every pipe it finds;
// lay pieces from the queue on the left so it has somewhere to go. Each level needs the
// water to run through enough pipes before it spills. Sprouts in the garden bloom into
// flowers when the water passes over them; a cross piece filled both ways is a bonus.
//
//   arrows / WASD   move the trowel        Space or Enter   lay the next piece there
//   F               the water runs fast (and every pipe scores double)
//   p pause    m sound on/off    q quit
//
// Laying a piece over one the water hasn't reached yet swaps it (and costs 50).
#include "game.h"

ABOUT("", "lay pipes in a garden before the water comes (arrows, Space)")

enum { COLS = 10, ROWS = 7, QUEUE = 5 };
enum { N = 1, E = 2, S = 4, Wd = 8 };       // the openings of a piece
enum { EMPTY = 0, ROCK = 16, PUMP = 32 };   // board cells other than pipes
#define CROSS 15

typedef struct { int piece, sprout, filled, fill_from, fill_from2, bloom; } Cell;
static Cell grid[ROWS][COLS];
static int queue[QUEUE];
static int cur_x, cur_y, pump_x, pump_y, pump_dir;
static int level, score, best, count, need, wait, fill_frames, fast, frame_no;
static int flow_x, flow_y, flow_in, flow_t;  // the water's front: which cell, coming in from, how far
static int W, H, T, BX, BY, QX;              // tile size, board corner, queue column
static float SC;
static u32 *pic;

static const int pieces[7] = { E | Wd, N | S, N | E, E | S, S | Wd, Wd | N, CROSS };
static const int dx[16] = { [N] = 0, [E] = 1, [S] = 0, [Wd] = -1 };
static const int dy[16] = { [N] = -1, [E] = 0, [S] = 1, [Wd] = 0 };
static int opposite(int d) { return d == N ? S : d == S ? N : d == E ? Wd : E; }

static const short S_LAY[]   = { 600, 25, 900, 30, 0, 0 };
static const short S_SWAP[]  = { 200, 40, 140, 60, 0, 0 };
static const short S_NO[]    = { 110, 90, 0, 0 };
static const short S_BLOOM[] = { 1047, 60, 1319, 60, 1568, 60, 2093, 140, 0, 0 };
static const short S_SPILL[] = { 700, 80, 600, 80, 500, 80, 400, 80, 300, 120, 200, 300, 0, 0 };
static const short S_CLEAR[] = { 523, 110, 659, 110, 784, 110, 1047, 220, 784, 110, 1047, 400, 0, 0 };
static const short S_GO[]    = { 300, 60, 0, 40, 300, 60, 0, 40, 600, 200, 0, 0 };

static int next_piece(void) { return rnd(8) == 0 ? CROSS : pieces[rnd(6)]; }

// ---------------------------------------------------------------- a level
static void new_level(void) {
    memset(grid, 0, sizeof grid);
    need = 10 + 2 * level; if (need > 32) need = 32;
    fill_frames = 70 - level * 5; if (fill_frames < 22) fill_frames = 22;
    wait = 40 * (22 - level); if (wait < 40 * 9) wait = 40 * 9;
    fast = 0; count = 0;
    // The pump, not on the edge, facing a way with room in front of it.
    pump_x = 2 + rnd(COLS - 4); pump_y = 1 + rnd(ROWS - 2);
    static const int dirs[4] = { N, E, S, Wd };
    pump_dir = dirs[rnd(4)];
#ifdef FLOW_TEST
    pump_x = 3; pump_y = 3; pump_dir = E;
#endif
    grid[pump_y][pump_x].piece = PUMP;
    int rocks = level - 1 < 6 ? level - 1 : 6;
    for (int placed = 0, tries = 0; placed < rocks && tries < 200; tries++) {
        int x = rnd(COLS), y = rnd(ROWS);
        if (grid[y][x].piece || (x == pump_x + dx[pump_dir] && y == pump_y + dy[pump_dir])) continue;
        grid[y][x].piece = ROCK; placed++;
    }
    for (int placed = 0, tries = 0; placed < 3 && tries < 200; tries++) {
        int x = rnd(COLS), y = rnd(ROWS);
        if (grid[y][x].piece || grid[y][x].sprout) continue;
        grid[y][x].sprout = 1; placed++;
    }
    for (int i = 0; i < QUEUE; i++) queue[i] = next_piece();
    cur_x = COLS / 2; cur_y = ROWS / 2;
    flow_x = pump_x; flow_y = pump_y; flow_in = 0; flow_t = 0;
}

static void add(int n) { score += n; if (score > best) best = score; }

static void lay(void) {
    Cell *c = &grid[cur_y][cur_x];
    if (c->piece == ROCK || c->piece == PUMP || c->filled) { sound_play(S_NO); return; }
    if (c->piece) { add(-50); sound_play(S_SWAP); }
    else sound_play(S_LAY);
    c->piece = queue[0];
    for (int i = 0; i + 1 < QUEUE; i++) queue[i] = queue[i + 1];
    queue[QUEUE - 1] = next_piece();
}

// The water moves on. Returns 0 when it has nowhere to go: it spilled.
static int flow(void) {
    if (wait > 0) { if (--wait == 0) sound_play(S_GO); return 1; }
    int frames = fast ? 4 : fill_frames;
    if (++flow_t < frames) return 1;
    flow_t = 0;
    // Where does the water leave the cell it just filled?
    int out;
    Cell *c = &grid[flow_y][flow_x];
    if (c->piece == PUMP) out = pump_dir;
    else if (c->piece == CROSS) out = opposite(flow_in);
    else out = c->piece & ~flow_in;
    int nx = flow_x + dx[out], ny = flow_y + dy[out], in = opposite(out);
    if (nx < 0 || ny < 0 || nx >= COLS || ny >= ROWS) return 0;
    Cell *n = &grid[ny][nx];
    if (n->piece == ROCK || n->piece == PUMP || !n->piece || !(n->piece & in)) return 0;
    if (n->filled && (n->piece != CROSS || n->filled == 2 || ((n->fill_from | opposite(n->fill_from)) & in))) return 0;
    n->filled++;
    if (n->filled == 1) n->fill_from = in; else n->fill_from2 = in;
    flow_x = nx; flow_y = ny; flow_in = in;
    count++;
    add(fast ? 100 : 50);
    if (n->piece == CROSS && n->filled == 2) add(500);
    if (n->sprout && !n->bloom) { n->bloom = 1; add(500); sound_play(S_BLOOM); }
    else beep(scale_hz(count % 15), 40);
    return 1;
}

// ---------------------------------------------------------------- drawing
static int cx_of(int x) { return BX + x * T + T / 2; }
static int cy_of(int y) { return BY + y * T + T / 2; }

// The path water takes through a piece from one opening to another, as points: straight
// through the middle, or a quarter circle round the corner the two openings share.
static int path(int x, int y, int from, int to, float *px, float *py) {
    float ox = (float)cx_of(x), oy = (float)cy_of(y), h = T / 2.0f;
    int n = 0;
    if (from == opposite(to)) {
        px[n] = ox + dx[from] * h; py[n++] = oy + dy[from] * h;
        px[n] = ox + dx[to] * h;   py[n++] = oy + dy[to] * h;
        return n;
    }
    float kx = ox + (dx[from] + dx[to]) * h, ky = oy + (dy[from] + dy[to]) * h;   // the corner
    float a0 = (float)m_atan2(oy + dy[from] * h - ky, ox + dx[from] * h - kx);
    float a1 = (float)m_atan2(oy + dy[to] * h - ky, ox + dx[to] * h - kx);
    float d = a1 - a0;
    while (d > 3.14159f) d -= 6.28318f;
    while (d < -3.14159f) d += 6.28318f;
    for (int i = 0; i <= 8; i++) {
        float a = a0 + d * i / 8;
        px[n] = kx + h * (float)m_cos(a); py[n++] = ky + h * (float)m_sin(a);
    }
    return n;
}
// Draws a path, or the first part (0..1) of it.
static void draw_path(const float *px, const float *py, int n, float part, int width, u32 c) {
    float total = 0, len[16];
    for (int i = 0; i + 1 < n; i++) {
        float ex = px[i + 1] - px[i], ey = py[i + 1] - py[i];
        len[i] = (float)m_sqrt(ex * ex + ey * ey); total += len[i];
    }
    float left = total * part;
    for (int i = 0; i + 1 < n && left > 0; i++) {
        float f = left >= len[i] ? 1 : left / len[i];
        gfx_thick_line(px[i], py[i], px[i] + (px[i + 1] - px[i]) * f, py[i] + (py[i + 1] - py[i]) * f, width, c);
        left -= len[i];
    }
}
static void pipe_body(int x, int y, int from, int to) {
    float px[16], py[16];
    int n = path(x, y, from, to, px, py);
    draw_path(px, py, n, 1, T * 2 / 5, 0x6a3418);           // dark edge
    draw_path(px, py, n, 1, T * 2 / 5 - 4, 0xc87533);       // copper
    draw_path(px, py, n, 1, T / 10, 0xe8a060);              // shine
}
static void water(int x, int y, int from, int to, float part) {
    float px[16], py[16];
    int n = path(x, y, from, to, px, py);
    draw_path(px, py, n, part, T / 4, 0x2a8cff);
    draw_path(px, py, n, part, T / 10, 0x9ad4ff);
}
// The two ends of a piece: a cross is drawn as its two straight pipes.
static void ends(int piece, int *a, int *b) {
    int k = 0, d[4];
    for (int i = 0; i < 4; i++) if (piece & (1 << i)) d[k++] = 1 << i;
    *a = d[0]; *b = k > 1 ? d[1] : d[0];
}
static void draw_piece(int x, int y, int piece) {
    if (piece == CROSS) { pipe_body(x, y, N, S); pipe_body(x, y, Wd, E); return; }
    int a, b;
    ends(piece, &a, &b);
    pipe_body(x, y, a, b);
}

static void draw_flower(int cx, int cy, int r, u32 petal) {
    for (int i = 0; i < 5; i++) {
        float a = i * 1.2566f;
        gfx_oval(cx + (int)(r * 0.7f * m_cos(a)), cy + (int)(r * 0.7f * m_sin(a)), r / 2, r / 2, petal);
    }
    gfx_oval(cx, cy, r / 3, r / 3, 0xffd23a);
}

static void draw(void) {
    gfx_clear(0x2a6a2a);
    for (int y = 0; y < H; y += 6) gfx_rect(0, y, W, 3, 0x2e722e);     // stripes in the lawn
    char s[40], n[12];
    int ts = H >= 700 ? 3 : 2;
    // The garden bed.
    gfx_rect(BX - 8, BY - 8, COLS * T + 16, ROWS * T + 16, 0x5a3a1c);
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++) {
            int px = BX + x * T, py = BY + y * T;
            gfx_rect(px, py, T, T, (x + y) % 2 ? 0x7a5230 : 0x845a36);
            Cell *c = &grid[y][x];
            if (c->sprout && !c->bloom) {               // a little sprout
                gfx_rect(px + T / 2 - 1, py + T * 3 / 5, 3, T / 4, 0x2e8a2e);
                gfx_oval(px + T / 2 - T / 10, py + T * 3 / 5, T / 9, T / 14, 0x4ac04a);
                gfx_oval(px + T / 2 + T / 10, py + T * 11 / 20, T / 9, T / 14, 0x4ac04a);
            }
            if (c->piece == ROCK) {
                gfx_oval(px + T / 2, py + T / 2 + T / 10, T * 2 / 5, T / 3, 0x6a6a70);
                gfx_oval(px + T / 2 - T / 10, py + T / 2, T / 4, T / 6, 0x9a9aa4);
            }
        }
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++) {
            Cell *c = &grid[y][x];
            if (c->piece && c->piece < ROCK) draw_piece(x, y, c->piece);
        }
    // Water in every filled pipe; the cell at the front fills bit by bit.
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++) {
            Cell *c = &grid[y][x];
            if (!c->filled || c->piece >= ROCK) continue;
            for (int k = 0; k < c->filled; k++) {
                int from = k ? c->fill_from2 : c->fill_from;
                int to = c->piece == CROSS ? opposite(from) : c->piece & ~from;
                float part = (x == flow_x && y == flow_y && k == c->filled - 1) ? (float)flow_t / (fast ? 4 : fill_frames) : 1;
                water(x, y, from, to, wait > 0 ? 0 : part);
            }
        }
    // Flowers on top.
    for (int y = 0; y < ROWS; y++)
        for (int x = 0; x < COLS; x++)
            if (grid[y][x].bloom) draw_flower(cx_of(x) + T / 4, cy_of(y) - T / 4, T / 4, gfx_bright[(x * 3 + y) % 8]);
    // The pump: a green box with a spout, filling as the water starts.
    {
        int px = BX + pump_x * T, py = BY + pump_y * T;
        int ox = cx_of(pump_x), oy = cy_of(pump_y);         // the outlet
        gfx_thick_line((float)ox, (float)oy, (float)(ox + dx[pump_dir] * T / 2), (float)(oy + dy[pump_dir] * T / 2), T * 2 / 5, 0x6a3418);
        gfx_thick_line((float)ox, (float)oy, (float)(ox + dx[pump_dir] * T / 2), (float)(oy + dy[pump_dir] * T / 2), T * 2 / 5 - 4, 0xc87533);
        gfx_rect(px + T / 6, py + T / 6, T * 2 / 3, T * 2 / 3, 0x1c5c8c);
        gfx_rect(px + T / 6 + 3, py + T / 6 + 3, T * 2 / 3 - 6, T * 2 / 3 - 6, 0x2a8cd0);
        if (flow_x == pump_x && flow_y == pump_y && wait == 0) {
            int h = (T * 2 / 3 - 6) * flow_t / (fast ? 4 : fill_frames);
            gfx_rect(px + T / 6 + 3, py + T * 5 / 6 - 3 - h, T * 2 / 3 - 6, h, 0x9ad4ff);
        }
        gfx_text_center(px + T / 2, py + T / 2 - 7, 2, 0xffffff, "GO");
    }
    // The trowel: a bright frame round the cell it points at.
    {
        int px = BX + cur_x * T, py = BY + cur_y * T, b = 3;
        u32 c = (frame_no / 10) % 2 ? 0xffffff : 0xffe040;
        gfx_rect(px, py, T, b, c); gfx_rect(px, py + T - b, T, b, c);
        gfx_rect(px, py, b, T, c); gfx_rect(px + T - b, py, b, T, c);
    }
    // The queue: next piece at the bottom, in a bright box.
    gfx_text_center(QX + T / 2, BY - 30, 2, 0xffffff, "NEXT");
    for (int i = 0; i < QUEUE; i++) {
        int qy = BY + i * T;
        gfx_rect(QX - 4, qy - 4, T + 8, T + 8, i == 0 ? 0xffe040 : 0x3a2410);
        gfx_rect(QX, qy, T, T, 0x845a36);
        // draw_piece uses board cells; shift the board corner so cell (0, 0) lands here.
        int ox = BX, oy = BY;
        BX = QX; BY = qy;
        draw_piece(0, 0, queue[i]);
        BX = ox; BY = oy;
    }
    // Score, level, and how many pipes the water still needs.
    int rx = BX + COLS * T + 30;
    scpy(s, "LEVEL "); scat(s, num(n, level)); gfx_text_shadow(rx, BY, ts, 0xffffff, s);
    gfx_text_shadow(rx, BY + 14 * ts, ts, 0xffe040, num(n, score));
    scpy(s, "BEST "); scat(s, num(n, best)); gfx_text_shadow(rx, BY + 26 * ts, 2, 0xd0e8d0, s);
    int left = need - count;
    if (left > 0) { scpy(s, "PIPES TO GO "); scat(s, num(n, left)); }
    else scpy(s, "ENOUGH!");
    gfx_text_shadow(rx, BY + 40 * ts, 2, left > 0 ? 0xffffff : 0x80ff80, s);
    if (wait > 0) {                         // the countdown, as a bar of water draining away
        int full = 40 * (22 - level) < 40 * 9 ? 40 * 9 : 40 * (22 - level), bw = (int)(160 * SC);
        gfx_text_shadow(rx, BY + 52 * ts, 2, 0xffffff, "WATER IN");
        gfx_rect(rx, BY + 52 * ts + 22, bw, 14, 0x1c3c5c);
        gfx_rect(rx, BY + 52 * ts + 22, bw * wait / full, 14, 0x2a8cff);
    }
    int hy = BY + ROWS * T - 5 * 22;
    gfx_text_shadow(rx, hy, 2, 0xc0dcc0, "ARROWS   MOVE");
    gfx_text_shadow(rx, hy + 22, 2, 0xc0dcc0, "SPACE    LAY A PIPE");
    gfx_text_shadow(rx, hy + 44, 2, 0xc0dcc0, "F        FAST WATER");
    gfx_text_shadow(rx, hy + 66, 2, 0xc0dcc0, "P PAUSE  M SOUND");
    gfx_text_shadow(rx, hy + 88, 2, 0xc0dcc0, "Q QUIT");
}

// ---------------------------------------------------------------- the game
static int play(void) {
    score = 0; level = 1;
    for (;;) {
        new_level();
        draw();
        char s[60], n[12];
        scpy(s, "THE WATER MUST RUN THROUGH "); scat(s, num(n, need)); scat(s, " PIPES");
        scpy(s + slen(s), "");
        gfx_text_center(BX + COLS * T / 2, BY + ROWS * T / 2 + 70, 2, 0xffffff, s);
        scpy(s, "LEVEL "); scat(s, num(n, level));
        if (!ask(s, 0xffe040, "SPACE: START    Q: QUIT")) return 0;
        int going = 1;
        while (going) {
            int k;
            while ((k = pollkey()) >= 0) {
                if (is_quit(k)) return 0;
                if (k == 'p' || k == 'P') { draw(); if (!ask("PAUSED", 0xffff60, "SPACE: GO ON    Q: QUIT")) return 0; }
                if (k == 'm' || k == 'M') { sound_muted = !sound_muted; sound_stop(); }
                if ((k == K_LEFT || k == 'a' || k == 'A') && cur_x > 0) cur_x--;
                if ((k == K_RIGHT || k == 'd' || k == 'D') && cur_x < COLS - 1) cur_x++;
                if ((k == K_UP || k == 'w' || k == 'W') && cur_y > 0) cur_y--;
                if ((k == K_DOWN || k == 's' || k == 'S') && cur_y < ROWS - 1) cur_y++;
                if (k == ' ' || k == '\r') lay();
                if (k == 'f' || k == 'F') { fast = 1; if (wait > 1) wait = 1; }
            }
            frame_no++;
            if (!flow()) going = 0;
            draw();
            gfx_show();
            wait_frame(25);
        }
        // The water spilled: was it far enough?
        if (count >= need) {
            int extra = (count - need) * 100;
            add(extra + 1000);
            sound_play(S_CLEAR);
            draw();
            char s[60], n[12];
            scpy(s, "BONUS "); scat(s, num(n, extra + 1000));
            gfx_text_center(BX + COLS * T / 2, BY + ROWS * T / 2 + 70, 3, 0xffffff, s);
            level++;
            if (!ask("WELL DONE!", 0x80ff80, "SPACE: NEXT LEVEL    Q: QUIT")) return 0;
        } else {
            sound_play(S_SPILL);
            save_best("flow", best);
            draw();
            return ask("SPLASH!", 0x40a0ff, "NOT ENOUGH PIPES.   SPACE: PLAY AGAIN    Q: QUIT");
        }
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!(pic = gfx_start(&W, &H))) { print("flow: this screen has no pixel graphics\n"); return 1; }
    SC = H / 800.0f;
    // The board fills most of the screen, with room for the queue on the left and the
    // score on the right.
    int tw = (W - (int)(560 * SC)) / COLS, th = (H - (int)(140 * SC)) / ROWS;
    T = tw < th ? tw : th;
    QX = (int)(40 * SC);
    BX = QX + T + (int)(50 * SC);
    BY = (H - ROWS * T) / 2 + (int)(10 * SC);
    best = load_best("flow");
    while (play());
    sound_stop();
    save_best("flow", best);
    gfx_end();
    print("flow: best score %d\n", best);
    return 0;
}

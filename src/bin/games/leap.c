// leap: a side-scrolling jump-and-run. Pip the penguin runs and jumps through three lands
// (a meadow, the cliffs and the ice caves), stomping blobs, dodging spikies and bonking
// boxes for coins, to reach the flag at the end of each one. Drawn in pixels.
//
//   right/left (D/A)   run while held (firmware fallback: latched direction)
//   up, W or Space     jump
//   F, X or Z          throw a snowball (after catching an ice crystal)
//   m sound on/off     p pause            q quit
//
// With direct input, releasing the direction stops running. Firmware fallback keeps the
// last direction until the other way or down is pressed.
//
// It snows in every land, and the PC speaker beeps for jumps, coins and stomps.
//
// The world is a grid of tiles, 15 high. Positions and speeds are in tiles (and tiles per
// frame, at 40 frames a second); only the drawing turns them into pixels.
#include "game.h"
#include "pip.h"

ABOUT("", "a penguin jump-and-run: run, jump, stomp, grab coins, reach the flag (arrows, Space, p, q)")

enum { ROWS = 15, MAXW = 320, MAXE = 64, MAXBITS = 96, HILLS = 2048 };

#define GRAVITY 0.03f                       // added to the falling speed every frame
#define JUMP    0.52f                       // the upward speed of a jump: a bit over 4 tiles high,
                                            // enough to land on top of a box
#define RUN     0.14f                       // top running speed: 5.6 tiles a second
#define PW      0.7f                        // Pip's size, for bumping into things
#define SMALL_H 0.9f                        // Pip's height, small and big
#define BIG_H   1.5f
#define ES      0.8f                        // an enemy's size

// ---------------------------------------------------------------- the levels
// Each level is a map, one string per row. What the characters mean:
//   #  ground       B  brick (breaks when you hit it from below)    =  stone ledge
//   ?  coin box (gives a coin when hit from below; then it is used up, u)
//   *  power-up box: a fish if Pip is small, an ice crystal if Pip is big
//   o  coin         F  the flag at the end           P  where Pip starts
//   E  blob: walks, falls off edges, and can be stomped
//   K  spiky: walks, turns at edges, and must not be touched
typedef struct {
    const char *name;
    u32 sky_top, sky_bottom, hills, grass, dirt, speck;
    float grip;                             // how quickly Pip speeds up and slows down: ice is low
    const char *map[ROWS];
} Level;

static const Level levels[] = {
    { "MEADOW", 0x4aa8ff, 0xc8ecff, 0x7cc46a, 0x3fb34a, 0x9a6234, 0x7a4a24, 0.02f, {
        "",
        "",
        "",
        "",
        "                                                                                                                 ooo",
        "                                                                   ooo                                                                             oooo                             oooo                                             ooo",
        "",
        "                                                                                         ooo ooo                   #                                                                                  ooo                                                                    #",
        "                                           ooooo                                                                  ##                    oooooo                                                        ===                                                                   ##",
        "        oooo B?B*B      ooo         ##     =====                  ?B?B?        ooo                     ???       ###         ?*?                   BBBB          ooo                B?BB         ooo          ?B?B?                   *          ooo                       ###",
        "                                   ####           ooo                                   #   #   #               ####                                                                             ===                        ##                                            ####",
        "                                  ######                                                #   #   #              #####                                                      ##                                                ##                                           #####",
        "  P                E          E  ########     E           E   E E       K               # E # E #    K        ######              E E         K         E  E              ##    K       E E                       E E E     ##    K                       E    K  E     ######          F",
        "########################   #######################   ##########################   ###############################################################################   ###########################           #######################################   ##############################################",
        "########################   #######################   ##########################   ###############################################################################   ###########################           #######################################   ##############################################",
    } },
    { "CLIFFS", 0xff9a5a, 0xffe0a8, 0xb07a5a, 0x6aa040, 0xa0664a, 0x7a4a34, 0.02f, {
        "",
        "",
        "",
        "",
        "",
        "",
        "                                                                ?B?                                                                                                                                oooooo            ooo",
        "                                                                                  oooooo               ooo                                                    ?*?                                                    ===                                                           #",
        "                      ooo                                                                              ===                   oooo       #                                                                       ooo       oo                                      oooooo          ##",
        "                      ===     B*B         oo                     E   E                            ooo       ooo    BB?BB     ====      ##                              oo          BB?BB            E   E       ===       ==      ?B*B?                                          ###",
        "                 ooo                      ==                 ###############          K           ===       ===                       ###                  E           ==                      ###############                                          #   #                   ####",
        "                 ===                                         ###############    ################                                     ####             ################                         ###############                                          #   #                  #####",
        "  P       E                       K                 E     E  ###############    ################                    E E E           #####             ################          K     E  E     ###############                        E E E     K       # K #         E E     ######            F",
        "################           ##############    ###############################    ################                ######################################################     ###################################               ###############################################################################",
        "################           ##############    ###############################    ################                ######################################################     ###################################               ###############################################################################",
    } },
    { "ICE CAVES", 0x1a2a5a, 0x6a8ac8, 0x3a4a7a, 0xf0f8ff, 0x8ab8e0, 0x6a98c8, 0.005f, {
        "",
        "",
        "",
        "",
        "",
        "",
        "",
        "                                                                                                                                     #                                                                                                                                             #",
        "                          ooooo              oo                                                                                     ##                                                            ooooo                  ooo                                oooooo                ##",
        "          ?B*B?                                                                     ???     oo              B?B?B?B                ###                        ?*?                o                         B?B      ooo  ===                    ?*?B?                            ###",
        "                                                        ooo     #     #     #               ==                                    ####                                           =       ##                         ===                                                         ####",
        "                                             ##                 #     #     #                                                    #####                                                   ##                                                                                    #####",
        "  P           E       E                 K    ##   K             #  E  #  E  #   K                   E  E  E              K      ######           K    E  E           K                   ##   E     K   E                           E E     K       K           E E   K       ######            F",
        "###############################   ######################   ################################    #################################################################################   ################################           ##############################################################################",
        "###############################   ######################   ################################    #################################################################################   ################################           ##############################################################################",
    } },
};
enum { NLEVELS = sizeof levels / sizeof levels[0] };

// ---------------------------------------------------------------- sounds
// Little tunes for the PC speaker: {pitch in Hz, length in ms} pairs, ending in 0, 0.
static const short S_JUMP[]  = { 520, 25, 700, 25, 900, 25, 0, 0 };
static const short S_COIN[]  = { 1320, 40, 1760, 90, 0, 0 };
static const short S_STOMP[] = { 330, 30, 220, 30, 140, 40, 0, 0 };
static const short S_BREAK[] = { 180, 25, 0, 10, 120, 25, 0, 10, 90, 40, 0, 0 };
static const short S_BUMP[]  = { 140, 40, 0, 0 };
static const short S_LIFE[]  = { 784, 70, 988, 70, 1175, 70, 1568, 140, 0, 0 };
static const short S_DIE[]   = { 784, 90, 660, 90, 523, 90, 392, 120, 262, 260, 0, 0 };
static const short S_START[] = { 659, 80, 784, 80, 1047, 150, 0, 0 };
static const short S_CLEAR[] = { 523, 110, 659, 110, 784, 110, 1047, 180, 0, 60, 784, 90, 1047, 320, 0, 0 };
static const short S_SPROUT[] = { 300, 40, 400, 40, 500, 40, 600, 40, 700, 40, 0, 0 };
static const short S_POWER[] = { 523, 50, 659, 50, 784, 50, 1047, 50, 1319, 50, 1568, 100, 0, 0 };
static const short S_SHRINK[] = { 900, 50, 700, 50, 500, 50, 350, 90, 0, 0 };
static const short S_THROW[] = { 1400, 15, 1000, 15, 700, 20, 0, 0 };
static const short S_OVER[]  = { 392, 220, 330, 220, 262, 220, 196, 500, 0, 0 };

// ---------------------------------------------------------------- the game's state
static int W, H, T, YOFF;                   // screen size, tile size in pixels, top of the grid
static u32 *pic, *sky;                      // the picture we draw into, and the sky behind it
static short hill[HILLS];                   // the height of the far hills, across the screen

static const Level *lv;
static int level_no, map_w, flag_x;
static char map[ROWS][MAXW];                // this level's tiles, changed as boxes are hit
static float cam;                           // the tile column at the left edge of the screen
static int frame_no;

static float px, py, vx, vy;                // Pip: top-left corner and speed
static int want, face, on_ground, coyote, jump_buf, dying;
static float stride;                        // how far Pip has run, for the leg animation
static int coins, score, best, lives;
static float ph = SMALL_H;                  // Pip's height now
static int power;                           // 0 small, 1 big (ate a fish), 2 big and throws snowballs
static int safe;                            // frames left of blinking after a hit, when nothing hurts

// Power-ups coming out of boxes: 'f' a fish (makes Pip big), 'c' an ice crystal (snowballs).
typedef struct { float x, y, vx, vy; int kind, alive, rise; } Item;
enum { MAXI = 8, MAXS = 2 };
static Item item[MAXI];
typedef struct { float x, y, vx, vy; int life; } Shot;      // snowballs
static Shot shot[MAXS];

typedef struct { float x, y, vx, vy; int kind, alive, squash; } Enemy;
static Enemy enemy[MAXE];
static int enemies;

typedef struct { float x, y, vx, vy; int life, coin; u32 color; } Bit;   // flying bits and coins
static Bit bits[MAXBITS];

// Snowflakes, in screen pixels. Near ones are bigger and faster, and slide by more when the
// camera moves, so the snow looks deep.
enum { FLAKES = 160 };
typedef struct { float x, y, fall, sway; int size, near; } Flake;
static Flake flake[FLAKES];
static float last_cam;

static int fl(float v) { int i = (int)v; return v < i ? i - 1 : i; }     // floor
static float fabs_(float v) { return v < 0 ? -v : v; }

// ---------------------------------------------------------------- the map
static char tile(int c, int r) { return c < 0 || c >= map_w || r < 0 || r >= ROWS ? ' ' : map[r][c]; }
static int solid(int c, int r) {
    if (c < 0 || c >= map_w) return 1;      // the ends of the level are walls
    char t = tile(c, r);
    return t == '#' || t == 'B' || t == '?' || t == '*' || t == 'u' || t == '=';
}
// Is any tile under this box solid?
static int hits(float x, float y, float w, float h) {
    for (int r = fl(y); r <= fl(y + h - 0.001f); r++)
        for (int c = fl(x); c <= fl(x + w - 0.001f); c++)
            if (solid(c, r)) return 1;
    return 0;
}

static void add_bit(float x, float y, float bvx, float bvy, int life, int coin, u32 color) {
    for (int i = 0; i < MAXBITS; i++)
        if (bits[i].life <= 0) { bits[i] = (Bit){ x, y, bvx, bvy, life, coin, color }; return; }
}
static void get_coin(void) {
    coins++; score += 10;
    sound_play(S_COIN);
    if (coins == 100) { coins = 0; lives++; sound_play(S_LIFE); }
}

static void load_level(int n) {
    lv = &levels[n];
    memset(map, ' ', sizeof map);
    map_w = 0; enemies = 0; flag_x = MAXW;
    for (int r = 0; r < ROWS; r++)
        for (int c = 0; lv->map[r][c] && c < MAXW; c++) {
            char t = lv->map[r][c];
            if (t == 'P') { px = c + 0.15f; py = r + 1 - ph - 0.001f; t = ' '; }
            if ((t == 'E' || t == 'K') && enemies < MAXE) {
                enemy[enemies++] = (Enemy){ c + 0.1f, r + 0.2f, -0.035f, 0, t, 1, 0 };
                t = ' ';
            }
            if (t == 'F') flag_x = c;
            map[r][c] = t;
            if (c + 1 > map_w) map_w = c + 1;
        }
    vx = vy = 0; want = 0; face = 1; dying = 0; on_ground = 0; jump_buf = 0; safe = 0;
    memset(bits, 0, sizeof bits);
    memset(item, 0, sizeof item);
    memset(shot, 0, sizeof shot);
    last_cam = -1;
    sound_play(S_START);
    // The sky: a smooth blend from the top color to the bottom one, drawn once.
    for (int y = 0; y < H; y++) {
        int t = y * 256 / H;
        u32 a = lv->sky_top, b = lv->sky_bottom, c = 0;
        for (int sh = 0; sh < 24; sh += 8)
            c |= (u32)((((a >> sh) & 255) * (256 - t) + ((b >> sh) & 255) * t) >> 8) << sh;
        for (int x = 0; x < W; x++) sky[(u64)y * W + x] = c;
    }
}

// ---------------------------------------------------------------- Pip
static void die(void) { if (!dying) { dying = 1; vy = -0.5f; vx = 0; sound_play(S_DIE); } }

// Something hurt Pip: a powered-up Pip loses one step of power and blinks for a moment;
// a small Pip loses a life.
static void hurt(void) {
    if (safe || dying) return;
    if (!power) { die(); return; }
    if (--power == 0) { py += BIG_H - SMALL_H; ph = SMALL_H; }
    safe = 90;
    sound_play(S_SHRINK);
}
static void power_up(int kind) {
    if (!power) { py -= BIG_H - SMALL_H; ph = BIG_H; }       // grow upward
    if (kind == 'c') power = 2; else if (!power) power = 1;
    score += 1000;
    sound_play(S_POWER);
}

// Pip's head hit tile (c, r) from below.
static void bonk(int c, int r) {
    char t = tile(c, r);
    if (t != '?' && t != 'B' && t != '*') { sound_play(S_BUMP); return; }
    if (t == '*') {                         // a power-up rises out of the box
        map[r][c] = 'u';
        for (int i = 0; i < MAXI; i++)
            if (!item[i].alive) { item[i] = (Item){ c + 0.1f, r + 0.1f, 0.06f, 0, power ? 'c' : 'f', 1, 25 }; break; }
        sound_play(S_SPROUT);
    } else if (t == '?') {
        map[r][c] = 'u';
        get_coin();
        score += 90;
        add_bit(c + 0.5f, r - 0.5f, 0, -0.3f, 22, 1, 0);
    } else {
        map[r][c] = ' ';
        score += 50;
        sound_play(S_BREAK);
        for (int i = 0; i < 4; i++)
            add_bit(c + 0.25f + (i & 1) * 0.5f, r + 0.25f + (i >> 1) * 0.5f,
                    (i & 1 ? 0.06f : -0.06f), (i >> 1 ? -0.2f : -0.35f), 60, 0, 0xb5562c);
    }
    for (int i = 0; i < enemies; i++) {     // an enemy standing on it gets knocked out
        Enemy *e = &enemy[i];
        if (e->alive && fl(e->x + ES / 2) == c && fabs_(e->y + ES - r) < 0.2f) {
            e->alive = 0; score += 100;
            add_bit(e->x + 0.4f, e->y, 0, -0.4f, 40, 0, e->kind == 'E' ? 0x8a4fd0 : 0xd03030);
        }
    }
}

static void move_pip(void) {
    // Run: speed up (or slow down) toward the speed you want. On ice this takes a while.
    float target = want * RUN, a = on_ground ? lv->grip : 0.01f;
    if (vx < target) { vx += a; if (vx > target) vx = target; }
    if (vx > target) { vx -= a; if (vx < target) vx = target; }
    stride += fabs_(vx);

    // Jump. A jump pressed just before landing still counts (jump_buf), and so does one
    // pressed just after running off an edge (coyote): it makes the controls feel fair.
    if (jump_buf && (on_ground || coyote)) {
        vy = -JUMP; jump_buf = 0; coyote = 0; on_ground = 0; sound_play(S_JUMP);
#ifdef KEYBOARD_QEMU_TEST
        print("JUMP fired\n");
#endif
    }
    if (jump_buf) jump_buf--;
    coyote = on_ground ? 5 : coyote ? coyote - 1 : 0;

    // Move sideways, then up or down, each time backing out of any wall we went into.
    px += vx;
    if (hits(px, py, PW, ph)) {
        px = vx > 0 ? fl(px + PW - 0.001f) - PW : fl(px) + 1;
        vx = 0;
    }
    vy += GRAVITY;
    if (vy > 0.5f) vy = 0.5f;
    py += vy;
    on_ground = 0;
    if (hits(px, py, PW, ph)) {
        if (vy > 0) { py = fl(py + ph - 0.001f) - ph; on_ground = 1; }
        else {
            int r = fl(py);
            py = r + 1;
            int c = fl(px + PW / 2);        // which box did the head hit? the middle one first
            if (!solid(c, r)) c = solid(fl(px), r) ? fl(px) : fl(px + PW - 0.001f);
            bonk(c, r);
        }
        vy = 0;
    }

    // Coins, in the tiles Pip is touching.
    for (int r = fl(py); r <= fl(py + ph - 0.001f); r++)
        for (int c = fl(px); c <= fl(px + PW - 0.001f); c++) {
            if (tile(c, r) == 'o') { map[r][c] = ' '; get_coin(); }
        }
    if (py > ROWS) { dying = 1; vy = 0; sound_play(S_DIE); }    // fell into a pit
}

// ---------------------------------------------------------------- enemies
static void move_enemies(void) {
    float right_edge = cam + (float)W / T + 2;
    for (int i = 0; i < enemies; i++) {
        Enemy *e = &enemy[i];
        if (!e->alive) { if (e->squash) e->squash--; continue; }
        if (e->x > right_edge) continue;    // asleep until it comes on screen
        e->x += e->vx;
        if (hits(e->x, e->y, ES, ES)) { e->x -= e->vx; e->vx = -e->vx; }
        else if (e->kind == 'K' && e->vy == 0) {     // spikies turn back at edges
            int front = e->vx > 0 ? fl(e->x + ES + 0.05f) : fl(e->x - 0.05f), below = fl(e->y + ES + 0.05f);
            if (!solid(front, below)) e->vx = -e->vx;
        }
        e->vy += GRAVITY;
        if (e->vy > 0.5f) e->vy = 0.5f;
        e->y += e->vy;
        if (hits(e->x, e->y, ES, ES)) {
            e->y = e->vy > 0 ? fl(e->y + ES - 0.001f) - ES : fl(e->y) + 1;
            e->vy = 0;
        }
        if (e->y > ROWS + 1) { e->alive = 0; continue; }

        // Touching Pip? Landing on top of a blob squashes it; anything else hurts.
        if (dying || px + PW < e->x || px > e->x + ES || py + ph < e->y || py > e->y + ES) continue;
        if (e->kind == 'E' && vy > 0 && py + ph - e->y < 0.5f) {
            e->alive = 0; e->squash = 25;
            vy = -0.35f;                    // bounce off it
            score += 100;
            sound_play(S_STOMP);
        } else hurt();
    }
}

// Power-ups: rise out of the box, then a fish slides along and a crystal hops along, both
// turning at walls, so they come down off the box to where Pip can reach. Touching one
// picks it up.
static void move_items(void) {
    for (int i = 0; i < MAXI; i++) {
        Item *it = &item[i];
        if (!it->alive) continue;
        if (it->rise) { it->y -= 1.0f / 25; it->rise--; continue; }
        it->x += it->vx;
        if (hits(it->x, it->y, ES, ES)) { it->x -= it->vx; it->vx = -it->vx; }
        it->vy += GRAVITY;
        if (it->vy > 0.5f) it->vy = 0.5f;
        it->y += it->vy;
        if (hits(it->x, it->y, ES, ES)) {
            int landed = it->vy > 0;
            it->y = landed ? fl(it->y + ES - 0.001f) - ES : fl(it->y) + 1;
            it->vy = landed && it->kind == 'c' ? -0.3f : 0;     // the crystal bounces
        }
        if (it->y > ROWS) { it->alive = 0; continue; }
        if (!dying && px + PW > it->x && px < it->x + ES && py + ph > it->y && py < it->y + ES) {
            it->alive = 0;
            power_up(it->kind);
        }
    }
}

// Snowballs fly forward, bounce along the ground, and knock out any enemy they hit.
static void throw_snowball(void) {
    if (power < 2 || dying) return;
    for (int i = 0; i < MAXS; i++)
        if (shot[i].life <= 0) {
            shot[i] = (Shot){ px + PW / 2 + face * 0.4f, py + 0.4f, face * 0.28f, 0.05f, 90 };
            sound_play(S_THROW);
            return;
        }
}
static void move_shots(void) {
    for (int i = 0; i < MAXS; i++) {
        Shot *s = &shot[i];
        if (s->life <= 0) continue;
        s->life--;
        s->x += s->vx;
        if (hits(s->x - 0.15f, s->y - 0.15f, 0.3f, 0.3f)) {          // hit a wall: puff
            s->life = 0;
            for (int k = 0; k < 3; k++) add_bit(s->x, s->y, (k - 1) * 0.05f, -0.2f, 20, 0, 0xffffff);
            continue;
        }
        s->vy += GRAVITY;
        s->y += s->vy;
        if (hits(s->x - 0.15f, s->y - 0.15f, 0.3f, 0.3f)) { s->y -= s->vy; s->vy = s->vy > 0 ? -0.22f : 0; }
        if (s->y > ROWS) s->life = 0;
        for (int e = 0; e < enemies && s->life > 0; e++) {
            Enemy *en = &enemy[e];
            if (!en->alive || s->x < en->x || s->x > en->x + ES || s->y < en->y || s->y > en->y + ES) continue;
            en->alive = 0;
            score += 100;
            add_bit(en->x + 0.4f, en->y, s->vx * 0.3f, -0.4f, 40, 0, en->kind == 'E' ? 0x8a4fd0 : 0xd03030);
            sound_play(S_STOMP);
            s->life = 0;
        }
    }
}

static void move_bits(void) {
    for (int i = 0; i < MAXBITS; i++) {
        Bit *b = &bits[i];
        if (b->life <= 0) continue;
        b->x += b->vx; b->y += b->vy;
        b->vy += b->coin ? 0.02f : GRAVITY;
        b->life--;
    }
}

// ---------------------------------------------------------------- snow
static void level_snow_start(void) {
    for (int i = 0; i < FLAKES; i++) {
        Flake *f = &flake[i];
        f->near = i % 3 == 0;
        f->x = (float)rnd(W); f->y = (float)rnd(H);
        f->fall = T * (f->near ? 0.05f : 0.025f) * (0.7f + rnd(60) / 100.0f);
        f->sway = rnd(628) / 100.0f;
        f->size = f->near ? T / 13 : T / 22;
        if (f->size < 2) f->size = 2;
    }
}
static void level_snow_move(void) {
    float moved = last_cam < 0 ? 0 : (cam - last_cam) * T;
    last_cam = cam;
    for (int i = 0; i < FLAKES; i++) {
        Flake *f = &flake[i];
        f->sway += 0.04f;
        f->x += (float)m_sin(f->sway) * 0.5f - moved * (f->near ? 1.0f : 0.5f);
        f->y += f->fall;
        if (f->y > H) { f->y = -f->size; f->x = (float)rnd(W); }
        if (f->x < 0) f->x += W;
        if (f->x >= W) f->x -= W;
    }
}
static void level_snow_draw(int near) {
    for (int i = 0; i < FLAKES; i++)
        if (flake[i].near == near) gfx_rect((int)flake[i].x, (int)flake[i].y, flake[i].size, flake[i].size, 0xffffff);
}

// ---------------------------------------------------------------- drawing
static int sx(float x) { return (int)(x * T) - (int)(cam * T); }  // tiles to screen pixels
static int sy(float y) { return YOFF + (int)(y * T); }

static void spike(int x, int bottom, int w, int h, u32 c) {         // a triangle pointing up
    for (int i = 0; i < h; i++) {
        int hw = w * (i + 1) / (2 * h);
        gfx_rect(x + w / 2 - hw, bottom - h + i, hw * 2, 1, c);
    }
}

static void draw_coin(int cx, int cy, float turn) {
    int rx = (int)(T * 0.28f * fabs_((float)m_cos(turn))) + 1, ry = (int)(T * 0.32f);
    gfx_oval(cx, cy, rx, ry, 0xb07800);
    gfx_oval(cx, cy, rx * 3 / 4, ry * 3 / 4, 0xffd23a);
}

static void draw_tile(int c, int r) {
    char t = map[r][c];
    int x = c * T - (int)(cam * T), y = YOFF + r * T, q = T / 8;
    switch (t) {
    case '#':
        gfx_rect(x, y, T, T, lv->dirt);
        gfx_rect(x + (c * 7 + r * 3) % 5 * q + q, y + (c * 3 + r * 5) % 4 * q + 3 * q, q, q, lv->speck);
        gfx_rect(x + (c * 5 + r * 7) % 6 * q + q, y + (c + r * 2) % 3 * q + q, q, q, lv->speck);
        if (tile(c, r - 1) != '#') {        // grass on top
            gfx_rect(x, y, T, T / 4, lv->grass);
            for (int i = 0; i < 4; i++) gfx_rect(x + i * 2 * q + (c & 1) * q, y + T / 4, q, q, lv->grass);
        }
        break;
    case 'B':
        gfx_rect(x, y, T, T, 0x6a2a14);
        for (int row = 0; row < 4; row++)
            for (int k = -1; k < 2; k++) {
                int bx = x + k * T / 2 + (row & 1) * T / 4, w = T / 2 - 2;
                int l = bx < x ? x : bx, rr = bx + w > x + T ? x + T : bx + w;
                if (rr > l) gfx_rect(l + 1, y + row * T / 4 + 1, rr - l - 1, T / 4 - 2, 0xc0602e);
            }
        break;
    case '?': case '*': case 'u': {
        u32 edge = t == 'u' ? 0x5a4030 : 0xa86a08, face_ = t == 'u' ? 0x8a6a50 : 0xf0b828;
        gfx_rect(x, y, T, T, edge);
        gfx_rect(x + 2, y + 2, T - 4, T - 4, face_);
        gfx_rect(x + q, y + q, q / 2 + 1, q / 2 + 1, edge);             // rivets
        gfx_rect(x + T - q - q / 2, y + q, q / 2 + 1, q / 2 + 1, edge);
        gfx_rect(x + q, y + T - q - q / 2, q / 2 + 1, q / 2 + 1, edge);
        gfx_rect(x + T - q - q / 2, y + T - q - q / 2, q / 2 + 1, q / 2 + 1, edge);
        if (t == '?') {                     // a twinkling star: something is inside
            u32 s = (frame_no / 8) % 4 ? 0xffffff : 0xfff0a0;
            gfx_rect(x + T / 2 - q / 2, y + 2 * q, q, T - 4 * q, s);
            gfx_rect(x + 2 * q, y + T / 2 - q / 2, T - 4 * q, q, s);
        }
        if (t == '*') {                     // a blue gem: a power-up is inside
            u32 g = (frame_no / 8) % 4 ? 0x3a9af0 : 0xa8e0ff;
            for (int i = -2 * q; i <= 2 * q; i++) {
                int w = 2 * q - (i < 0 ? -i : i);
                gfx_rect(x + T / 2 - w, y + T / 2 + i, w * 2 + 1, 1, g);
            }
        }
        break;
    }
    case '=':
        gfx_rect(x, y, T, T, 0x5a5a6a);
        gfx_rect(x + 2, y + 2, T - 4, T - 4, 0x9a9aaa);
        gfx_rect(x + 2, y + 2, T - 4, q, 0xc8c8d4);
        break;
    case 'o': draw_coin(x + T / 2, y + T / 2, frame_no * 0.1f + c * 0.7f); break;
    case 'F': {
        int top = y - 7 * T;
        gfx_rect(x + T / 2 - q / 2, top, q, 8 * T, 0xe8e8e8);
        gfx_oval(x + T / 2, top, q, q, 0xffd23a);
        int wave = (frame_no / 6) % 2;      // the flag flaps
        gfx_rect(x + T / 2 + q / 2, top + q, T * 3 / 2, T - wave * q, 0xe03a3a);
        gfx_rect(x + T / 2 + q / 2, top + q + T / 3, T * 3 / 2, T / 4, 0xffffff);
        break;
    }
    }
}

// Snow lying on top of a block that has open sky above it, with a few lumps hanging down.
static void snow_cap(int c, int r) {
    int x = c * T - (int)(cam * T), y = YOFF + r * T, q = T / 8;
    gfx_rect(x, y, T, q + 1, 0xf4f8ff);
    for (int i = 0; i < 3; i++)
        gfx_rect(x + ((c * 5 + i * 3) % 7) * q, y + q, q + q / 2, q / 2 + 1, 0xf4f8ff);
}

// Pip the penguin (pip.h), with a red scarf, blue when Pip can throw snowballs.
static void draw_pip(void) {
    int moving = on_ground && fabs_(vx) > 0.01f;
    Penguin p;
    p.unit = T * (power ? 1.6f : 1.0f) / 15.0f;     // big Pip is drawn bigger
    p.x = sx(px + PW / 2) - (int)(8 * p.unit);
    p.y = sy(py + ph) - (int)(16 * p.unit);
    p.face = face; p.flip = p.eyes_shut = dying != 0;
    p.flipper_up = !on_ground;
    p.waddle = moving && (int)(stride * 3) % 2;
    p.flap = (moving || !on_ground) ? (frame_no / 4) % 2 * 0.8f : 0;
    p.scarf = power == 2 ? 0x2c8ce0 : 0xe02c3c;
    p.scarf_dark = power == 2 ? 0x1c5ca0 : 0xa01c2c;
    draw_penguin(&p);
}

static void draw_enemy(const Enemy *e) {
    int cx = sx(e->x + ES / 2), bottom = sy(e->y + ES), r = (int)(T * 0.42f);
    if (!e->alive) {                        // a squashed blob, for a moment
        if (e->squash) gfx_oval(cx, bottom - T / 10, r, T / 10, 0x6a3aa8);
        return;
    }
    int cy = bottom - r, look = e->vx > 0 ? T / 14 : -T / 14, step = (frame_no / 8) % 2 ? T / 12 : -T / 12;
    u32 body = e->kind == 'E' ? 0x8a4fd0 : 0xd03030, shade = e->kind == 'E' ? 0x6a3aa8 : 0x902020;
    gfx_oval(cx - r / 2 + step, bottom - T / 16, T / 7, T / 14, shade);            // feet
    gfx_oval(cx + r / 2 - step, bottom - T / 16, T / 7, T / 14, shade);
    gfx_oval(cx, cy, r, r * 9 / 10, body);
    if (e->kind == 'K')                     // the spikes on its back
        for (int k = -2; k <= 2; k++) spike(cx + k * r / 3 - T / 12, cy - r * 7 / 10 + (k * k) * T / 40, T / 6, T / 5, 0xe0e0e8);
    gfx_oval(cx - r / 3, cy - r / 6, T / 11, T / 8, 0xffffff);                     // eyes
    gfx_oval(cx + r / 3, cy - r / 6, T / 11, T / 8, 0xffffff);
    gfx_rect(cx - r / 3 + look - T / 32, cy - r / 6 - T / 32, T / 16 + 1, T / 12 + 1, 0x101010);
    gfx_rect(cx + r / 3 + look - T / 32, cy - r / 6 - T / 32, T / 16 + 1, T / 12 + 1, 0x101010);
    if (e->kind == 'K') {                   // angry brows
        gfx_line(cx - r / 2, cy - r / 2, cx - r / 8, cy - r / 3, 0x101010);
        gfx_line(cx + r / 2, cy - r / 2, cx + r / 8, cy - r / 3, 0x101010);
    }
}

// A fish (silver-blue, swimming the way it moves) or an ice crystal (a twinkling gem).
static void draw_item(const Item *it) {
    int cx = sx(it->x + ES / 2), cy = sy(it->y + ES / 2), d = it->vx > 0 ? 1 : -1;
    if (it->kind == 'f') {
        gfx_oval(cx - d * T / 3, cy, T / 9, T / 5, 0x2a70b0);                  // tail
        gfx_oval(cx, cy, T * 3 / 8, T / 5, 0x4aa0e0);                          // body
        gfx_oval(cx, cy + T / 12, T / 4, T / 10, 0xc8e8ff);                    // belly
        gfx_oval(cx + d * T / 5, cy - T / 20, T / 18 + 1, T / 18 + 1, 0x101010);   // eye
    } else {
        int h = T * 2 / 5;
        for (int i = -h; i <= h; i++) {
            int w = (h - (i < 0 ? -i : i)) * 3 / 5;
            gfx_rect(cx - w, cy + i, w * 2 + 1, 1, 0x58c0f8);
            if (w > 3) gfx_rect(cx - w / 2, cy + i, w / 2, 1, 0xd8f4ff);       // shine on its left side
        }
        if ((frame_no / 6) % 3 == 0) { gfx_rect(cx + T / 4, cy - T / 3, 3, 3, 0xffffff); gfx_rect(cx - T / 4, cy + T / 5, 3, 3, 0xffffff); }
    }
}

static void draw(void) {
    // Sky, then far hills and clouds that move slower than the ground, so they look far away.
    memcpy(pic, sky, (u64)W * H * 4);
    int far = (int)(cam * T * 0.3f), mid = (int)(cam * T * 0.5f);
    static short top[4096];                 // where the hills start in each column
    int highest = H;
    for (int x = 0; x < W && x < 4096; x++) {
        top[x] = hill[(x + far) & (HILLS - 1)];
        if (top[x] < highest) highest = top[x];
    }
    for (int y = highest; y < H; y++) {     // row by row: memory is laid out in rows, so it's fast
        u32 *row = pic + (u64)y * W;
        for (int x = 0; x < W && x < 4096; x++) if (y >= top[x]) row[x] = lv->hills;
    }
    for (int i = 0; i < 6; i++) {
        int cx = ((i * 467 + 120 - mid) % 2800 + 2800) % 2800 - 200, cy = H / 10 + (i * 97) % (H / 4);
        u32 c = level_no == 2 ? 0x8a9ad8 : 0xffffff;
        gfx_oval(cx, cy, T, T / 2, c); gfx_oval(cx + T, cy + T / 6, T * 3 / 4, T * 2 / 5, c);
        gfx_oval(cx - T, cy + T / 6, T * 3 / 4, T * 2 / 5, c);
    }
    level_snow_draw(0);
    for (int i = 0; i < MAXI; i++) if (item[i].alive) draw_item(&item[i]);     // behind the boxes they rise from
    // The tiles on screen (one more column to the left, for the flag).
    int c0 = fl(cam) - 2, c1 = fl(cam) + W / T + 2;
    for (int r = 0; r < ROWS; r++)
        for (int c = c0 < 0 ? 0 : c0; c <= c1 && c < map_w; c++)
            if (map[r][c] != ' ') {
                draw_tile(c, r);
                if (solid(c, r) && !solid(c, r - 1)) snow_cap(c, r);
            }
    for (int i = 0; i < enemies; i++) draw_enemy(&enemy[i]);
    for (int i = 0; i < MAXBITS; i++)
        if (bits[i].life > 0) {
            if (bits[i].coin) draw_coin(sx(bits[i].x), sy(bits[i].y), frame_no * 0.4f);
            else gfx_rect(sx(bits[i].x) - T / 10, sy(bits[i].y) - T / 10, T / 5, T / 5, bits[i].color);
        }
    for (int i = 0; i < MAXS; i++)
        if (shot[i].life > 0) {
            gfx_oval(sx(shot[i].x), sy(shot[i].y), T / 5, T / 5, 0xb8d8f0);
            gfx_oval(sx(shot[i].x) - T / 30, sy(shot[i].y) - T / 30, T / 7, T / 7, 0xffffff);
        }
    if ((dying < 40 || (dying / 4) % 2) && (safe / 4) % 2 == 0) draw_pip();
    level_snow_draw(1);

    // The numbers along the top.
    char s[40], n[12];
    int sc = H >= 700 ? 3 : 2, ty = 14;
    draw_coin(24, ty + 3 * sc, 0);
    scpy(s, "X "); scat(s, num(n, coins)); gfx_text_shadow(44, ty, sc, 0xffffff, s);
    scpy(s, "LIVES "); scat(s, num(n, lives)); gfx_text_shadow(44 + 30 * sc * 2, ty, sc, 0xffffff, s);
    scpy(s, num(n, level_no + 1)); scat(s, " "); scat(s, lv->name); gfx_text_center(W / 2, ty, sc, 0xffffff, s);
    scpy(s, num(n, score)); gfx_text_shadow(W - 20 - gfx_text_width(s, sc), ty, sc, 0xffffff, s);
}

// ---------------------------------------------------------------- the game
// Shows a message over the scene and waits; returns 1 for Space or Enter, 0 for q.

static int play(void) {
    score = 0; coins = 0; lives = 5; level_no = 0; power = 0; ph = SMALL_H;
    load_level(0);
    int intro = 90;                         // frames to show the level's name
    for (;;) {
        int k;
        while ((k = pollkey()) >= 0) {
            if (is_quit(k)) return 0;
            if (k == 'm' || k == 'M') { sound_muted = !sound_muted; sound_stop(); }
            if (k == 'p' || k == 'P') {
                if (!ask("PAUSED", 0xffff60, "SPACE: GO ON    Q: QUIT")) return 0;
                continue;
            }
            if (k == K_RIGHT || k == 'd' || k == 'D') want = want < 0 ? 0 : 1;
            if (k == K_LEFT || k == 'a' || k == 'A') want = want > 0 ? 0 : -1;
            if (k == K_DOWN || k == 's' || k == 'S') want = 0;
            if (k == K_UP || k == 'w' || k == 'W' || k == ' ') jump_buf = 6;
            if (k == 'f' || k == 'F' || k == 'x' || k == 'X' || k == 'z' || k == 'Z') throw_snowball();
        }
        if (keys_direct()) want = game_axis(K_LEFT, K_RIGHT, 'a', 'd');
#ifdef KEYBOARD_QEMU_TEST
        static int old_want = 99;
        if (old_want != want || jump_buf) {
            print("INPUT want=%d jump=%d ground=%d backend=%s\n", want, jump_buf, on_ground, keys_backend());
            old_want = want;
        }
#endif
        if (want) face = want;
        frame_no++;

        if (!dying) move_pip();
        else {                              // the dying hop: up, then down off the screen
            vy += GRAVITY; py += vy;
            if (++dying > 90) {
                if (--lives == 0) break;
                power = 0; ph = SMALL_H;        // back to a small Pip
                load_level(level_no);
                intro = 60;
                continue;
            }
        }
        if (safe) safe--;
        move_enemies();
        move_items();
        move_shots();
        move_bits();

        // The camera keeps Pip a little left of the middle.
        float view = (float)W / T;
        cam = px - view * 0.4f;
        if (cam > map_w - view) cam = map_w - view;
        if (cam < 0) cam = 0;
        level_snow_move();

        draw();
        if (intro) {
            intro--;
            char s[40], n[12];
            scpy(s, "LEVEL "); scat(s, num(n, level_no + 1));
            gfx_text_center(W / 2, H / 3 - 40, 4, 0xffffff, s);
            gfx_text_center(W / 2, H / 3 + 10, 6, 0xffe040, lv->name);
        }
        if (!dying && px + PW > flag_x + 0.3f) {     // reached the flag
            score += 1000;
            if (score > best) best = score;
            draw();
            gfx_text_center(W / 2, H / 3, 6, 0xffe040, "LEVEL CLEAR!");
            gfx_show();
            sound_play(S_CLEAR);
            sound_wait();
            sleep_ms(800);
            while (pollkey() >= 0);
            if (++level_no == NLEVELS) {
                save_best("leap", best);
                return ask("YOU WIN!", 0x60ff60, "SPACE: PLAY AGAIN    Q: QUIT");
            }
            load_level(level_no);
            intro = 90;
            next_frame_ = 0;
            continue;
        }
        if (score > best) best = score;
        gfx_show();
        wait_frame(25);
    }
    save_best("leap", best);
    draw();
    sound_play(S_OVER);
    return ask("GAME OVER", 0xff4040, "SPACE: PLAY AGAIN    Q: QUIT");
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!(pic = gfx_start(&W, &H))) { print("leap: this screen has no pixel graphics\n"); return 1; }
    sky = alloc_big((u64)W * H * 4);
    if (!sky) { gfx_end(); print("leap: not enough memory\n"); return 1; }
    T = H / ROWS;
    YOFF = H - ROWS * T;
    for (int i = 0; i < HILLS; i++)         // two waves added together make rolling hills
        hill[i] = (short)(H * 0.6f - H * 0.08f * (float)m_sin(i * 6.2832 * 3 / HILLS)
                                    - H * 0.04f * (float)m_sin(i * 6.2832 * 7 / HILLS + 1));
    level_snow_start();
    best = load_best("leap");
    while (play());
    sound_stop();
    save_best("leap", best);
    gfx_end();
    print("leap: best score %d\n", best);
    return 0;
}

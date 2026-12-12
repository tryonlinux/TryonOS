// spacecap: Space Capital. Grandma left you her old freighter, the Second Wind, and her debt
// to the Corvane Trust. Haul cargo between eight stations, buying low and selling high, while
// pirates, patrols, storms and Captain Vex get in the way. Pay off the Trust before its
// deadline, earn a Core license, and raise the capital to buy Docking Ring 7.
//
//   docked:  arrows/Enter or the letter keys in the menu    q / Esc back
//   flying:  left/right turn   up thrust   down brake   Space fire   x missile
//            j jump away (charges, then you're gone)   p pause   m sound
//
// Ten save slots (/home/.spacecap-1 to -10): a run saves to its slot every time you dock. The best runs are kept in
// /home/.spacecap. Drawn in pixels; sizes are for a 600-pixel-high screen, times S.
#include "game.h"

ABOUT("", "space trading: haul cargo, fight pirates, pay the Trust, buy Ring 7 (arrows, Enter, Space)")

// ================================================================ the sector
enum { NG = 8, NS = 22, NL = 43, NEV = 10 };
enum { RING7, KESSA, DORN, HALO, CORVANE, VELA, BRINK, BLACKMOOR, FROSTHOLM, TESSEL, VERDANT, CINDER,
       POLARIS, AURUM, SPINDLE, MERCY, DEEPWELL, LANTERN, RUSTBELT, NADIR, SOLACE, KESTREL };
enum { WATER, RATIONS, PARTS, MEDKITS, ORE, ANTIMATTER, RELICS, AICORES };

typedef struct { const char *name; int base, life, illegal; } Good;
static const Good goods[NG] = {
    { "Ice Water", 18, 0, 0 },      { "Ration Packs", 44, 14, 0 }, { "Machine Parts", 130, 0, 0 },
    { "Medical Kits", 320, 0, 0 },  { "Rare Ore", 700, 0, 0 },     { "Antimatter", 1500, 10, 0 },
    { "Alien Relics", 2600, 0, 1 }, { "AI Cores", 4200, 0, 1 },
};

// mod: each good's price there, in percent of its base (0: not traded there). core: needs the
// Core license. yard: which shipyard (0 none). lawless: no patrols, contraband sells without heat.
typedef struct { const char *name, *kind; float x, y; int core, yard, lawless, fuel; u32 color; short mod[NG]; } Station;
static const Station st_[NS] = {
    { "Ring 7",        "trade hub",          .47f, .50f, 0, 1, 0, 40, 0x60a0ff, { 100, 100, 95, 105, 100, 100, 0, 0 } },
    { "Kessa",         "farm world",         .24f, .62f, 0, 0, 0, 38, 0x50d060, { 70, 50, 140, 150, 110, 120, 0, 0 } },
    { "Dorn Mine",     "mining colony",      .22f, .22f, 0, 0, 0, 30, 0xc08040, { 170, 160, 170, 120, 45, 110, 0, 0 } },
    { "Halo Lab",      "research outpost",   .47f, .10f, 0, 0, 0, 45, 0x40e0e0, { 130, 120, 110, 60, 130, 80, 165, 150 } },
    { "Corvane Prime", "the Trust's capital", .74f, .22f, 1, 0, 0, 42, 0xf0d040, { 110, 120, 60, 90, 150, 140, 0, 0 } },
    { "Vela Yards",    "shipyards",          .78f, .58f, 1, 2, 0, 36, 0xe0e0e0, { 120, 110, 150, 110, 140, 55, 0, 0 } },
    { "Brink",         "frontier depot",     .56f, .86f, 0, 0, 0, 55, 0xff8060, { 150, 140, 130, 140, 90, 130, 120, 130 } },
    { "Blackmoor",     "pirate haven",       .06f, .94f, 0, 3, 1, 60, 0xb060ff, { 140, 150, 140, 170, 120, 160, 55, 60 } },
    { "Frostholm",     "ice moon",           .03f, .08f, 0, 0, 0, 34, 0xa0e0ff, { 35, 140, 150, 140, 120, 130, 0, 0 } },
    { "Tessel Rock",   "asteroid miners",    .06f, .44f, 0, 0, 0, 44, 0x908070, { 160, 170, 150, 130, 55, 120, 0, 0 } },
    { "Verdant",       "garden station",     .30f, .40f, 0, 0, 0, 40, 0x80ff80, { 80, 60, 140, 120, 130, 130, 0, 0 } },
    { "Cinder",        "antimatter refinery", .28f, .82f, 0, 0, 0, 32, 0xff6030, { 150, 130, 110, 140, 80, 50, 0, 0 } },
    { "Polaris",       "deep-sky observatory", .70f, .00f, 0, 0, 0, 46, 0xc0c0ff, { 140, 130, 120, 110, 140, 100, 0, 165 } },
    { "Aurum",         "banking station",    .96f, .04f, 1, 0, 0, 48, 0xffd700, { 140, 150, 80, 100, 170, 160, 0, 0 } },
    { "Spindle",       "factory ring",       .62f, .36f, 0, 1, 0, 38, 0xa0a0b0, { 120, 110, 50, 130, 160, 120, 0, 0 } },
    { "Mercy",         "hospital station",   .94f, .36f, 0, 0, 0, 42, 0xff9090, { 110, 100, 120, 185, 100, 130, 0, 0 } },
    { "Deepwell",      "gas giant fuel depot", .96f, .80f, 0, 0, 0, 20, 0x60c0a0, { 120, 140, 140, 130, 120, 60, 0, 0 } },
    { "Lantern",       "waystation",         .38f, .72f, 0, 0, 0, 36, 0xffe080, { 100, 105, 110, 110, 110, 105, 0, 0 } },
    { "Rustbelt",      "scrapyard",          .76f, .94f, 0, 3, 1, 50, 0xc07040, { 130, 140, 45, 150, 120, 140, 90, 100 } },
    { "Nadir",         "deep-space outpost", .97f, .58f, 0, 0, 0, 52, 0x8080c0, { 150, 150, 140, 150, 130, 140, 170, 140 } },
    { "Solace",        "retirement colony",  .64f, .70f, 0, 0, 0, 40, 0xf0a0d0, { 110, 140, 130, 160, 110, 120, 0, 0 } },
    { "Kestrel Post",  "border fort",        .04f, .70f, 0, 0, 0, 44, 0x80a060, { 110, 150, 160, 130, 110, 120, 0, 0 } },
};
typedef struct { int a, b, days, danger; } Lane;
static const Lane lanes[NL] = {
    { RING7, KESSA, 2, 1 },     { RING7, HALO, 2, 1 },      { RING7, BRINK, 2, 2 },
    { RING7, VELA, 3, 1 },      { RING7, VERDANT, 1, 1 },   { RING7, SPINDLE, 1, 1 },   { RING7, LANTERN, 1, 1 },
    { RING7, SOLACE, 2, 1 },
    { KESSA, VERDANT, 1, 1 },   { KESSA, KESTREL, 1, 2 },   { KESSA, CINDER, 2, 2 },    { KESSA, LANTERN, 1, 1 },
    { KESSA, TESSEL, 2, 2 },
    { DORN, FROSTHOLM, 2, 2 },  { DORN, VERDANT, 2, 1 },    { DORN, HALO, 2, 2 },       { DORN, TESSEL, 2, 2 },
    { HALO, POLARIS, 2, 1 },    { HALO, CORVANE, 2, 1 },    { HALO, SPINDLE, 2, 1 },
    { CORVANE, AURUM, 1, 1 },   { CORVANE, POLARIS, 1, 1 }, { CORVANE, SPINDLE, 1, 1 }, { CORVANE, MERCY, 2, 1 },
    { CORVANE, VELA, 2, 1 },
    { VELA, MERCY, 2, 1 },      { VELA, NADIR, 1, 2 },      { VELA, SOLACE, 1, 1 },     { VELA, DEEPWELL, 2, 2 },
    { BRINK, LANTERN, 1, 2 },   { BRINK, SOLACE, 1, 2 },    { BRINK, CINDER, 2, 2 },    { BRINK, RUSTBELT, 2, 3 },
    { BRINK, BLACKMOOR, 3, 3 },
    { BLACKMOOR, KESTREL, 2, 3 }, { BLACKMOOR, CINDER, 2, 3 },
    { FROSTHOLM, TESSEL, 2, 2 }, { TESSEL, KESTREL, 2, 2 }, { AURUM, MERCY, 2, 1 },     { MERCY, NADIR, 2, 2 },
    { DEEPWELL, NADIR, 2, 2 },  { DEEPWELL, RUSTBELT, 2, 3 }, { RUSTBELT, SOLACE, 2, 2 },
};
typedef struct { const char *name; int bays, hull, speed, price; } Class;
static const Class classes[3] = {
    { "Hauler", 20, 100, 100, 20000 }, { "Freighter", 50, 170, 85, 45000 }, { "Blockade Runner", 35, 130, 130, 70000 },
};

// ================================================================ a run (saved as it is)
enum { SAVE_VERSION = 4 };
typedef struct { int st, good, start, end, pct, fake; } Event;
typedef struct { int active, dest, crates, due, reward; } Contract;
typedef struct {
    u32 version;
    int length, diff, day, at, goal, deadline;      // goal: 0 pay the Trust, 1 the license, 2 buy Ring 7
    i64 credits, debt, ring_price;
    int cargo[NG], age[NG];
    int ship, bays_up, tank_up, armor_up, shield, gun, missiles, engine, hidden;
    int hull, fuel, heat, rep, delivered, vex_met, vex_beaten, kills, smuggled;
    float drift[NS][NG];
    Event ev[NEV];
    Contract job[2], offer[2];
    int offer_at, offer_day, ended;
} Game;
static Game g;

static int W, H, sc, LH;                    // the picture; text scale and line height
static float S;
static int dist[NS][NS];                    // the fewest days between stations

static const char *const LENGTH_NAME[3] = { "Short (30 days)", "Standard (60 days)", "Long (90 days)" };
static const char *const DIFF_NAME[3] = { "Easy", "Normal", "Hard" };
static const int LENGTH_DAYS[3] = { 30, 60, 90 };

// ---------------------------------------------------------------- sounds
static const short S_BUY[]   = { 880, 40, 1320, 60, 0, 0 };
static const short S_SELL[]  = { 1047, 50, 1319, 50, 1568, 90, 0, 0 };
static const short S_NO[]    = { 200, 120, 150, 160, 0, 0 };
static const short S_ALARM[] = { 900, 120, 600, 120, 900, 120, 600, 120, 0, 0 };
static const short S_GOAL[]  = { 523, 120, 659, 120, 784, 120, 1047, 160, 784, 100, 1047, 300, 0, 0 };
static const short S_JUMP[]  = { 300, 30, 450, 30, 650, 30, 900, 30, 1300, 60, 0, 0 };
static const short S_DOCK[]  = { 660, 80, 880, 120, 0, 0 };

// ================================================================ text
static void put_num(char **o, i64 v, int commas) {
    char r[24]; int k = 0, n = 0;
    if (v < 0) { *(*o)++ = '-'; v = -v; }
    do { if (commas && n && n % 3 == 0) r[k++] = ','; r[k++] = (char)('0' + v % 10); v /= 10; n++; } while (v);
    while (k) *(*o)++ = r[--k];
}
// sf(buf, "%s has %m", name, money): %d an int, %n an int with commas, %m money (i64), %s text
static char *sf(char *out, const char *f, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, f);
    char *o = out;
    for (; *f; f++) {
        if (*f != '%') { *o++ = *f; continue; }
        f++;
        if (*f == 'd') put_num(&o, __builtin_va_arg(ap, int), 0);
        else if (*f == 'n') put_num(&o, __builtin_va_arg(ap, int), 1);
        else if (*f == 'm') { *o++ = '$'; put_num(&o, __builtin_va_arg(ap, i64), 1); }
        else if (*f == 's') { const char *s = __builtin_va_arg(ap, const char *); while (*s) *o++ = *s++; }
        else *o++ = *f;
    }
    *o = 0;
    __builtin_va_end(ap);
    return out;
}
static void T(int x, int y, u32 c, const char *s) { gfx_text_shadow(x, y, sc, c, s); }
static void TC(int cx, int y, u32 c, const char *s) { gfx_text_center(cx, y, sc, c, s); }
static void TR(int right, int y, u32 c, const char *s) { T(right - gfx_text_width(s, sc), y, c, s); }
static int CW(void) { return 6 * sc; }

// Writes s in lines of at most `chars` characters (breaking at spaces and at \n) from (x, y);
// returns the y under the last line. With draw 0 it only measures.
static int wrap(int x, int y, int chars, u32 c, const char *s, int draw) {
    char line[160];
    while (*s) {
        int n = 0, cut = -1;
        while (s[n] && s[n] != '\n' && n < chars) { if (s[n] == ' ') cut = n; n++; }
        if (s[n] && s[n] != '\n' && cut > 0) n = cut;
        if (n > 159) n = 159;
        memcpy(line, s, (u64)n); line[n] = 0;
        if (draw) T(x, y, c, line);
        y += LH;
        s += n;
        if (*s == '\n') { s++; if (*s == '\n') { y += LH / 2; s++; } }
        while (*s == ' ') s++;
    }
    return y;
}

// ================================================================ the backdrop
enum { NSTAR = 260 };
static float sx_[NSTAR], sy_[NSTAR]; static u8 sb_[NSTAR];
static int frame_no;
static void stars_make(void) {
    for (int i = 0; i < NSTAR; i++) { sx_[i] = (float)rnd(W); sy_[i] = (float)rnd(H); sb_[i] = (u8)(60 + rnd(196)); }
}
static void backdrop(void) {
    gfx_clear(0x05060c);
    for (int i = 0; i < NSTAR; i++) {
        int b = sb_[i];
        if (i % 7 == frame_no / 6 % 7) b = b * 3 / 4;          // a little twinkle
        gfx_pixel((int)sx_[i], (int)sy_[i], (u32)(b << 16 | b << 8 | (b + 30 > 255 ? 255 : b + 30)));
    }
}
static void panel(int x, int y, int w, int h, u32 edge) {
    gfx_rect(x, y, w, h, 0x0c1424);
    gfx_rect(x, y, w, 2, edge); gfx_rect(x, y + h - 2, w, 2, edge);
    gfx_rect(x, y, 2, h, edge); gfx_rect(x + w - 2, y, 2, h, edge);
}
static void bar(int x, int y, int w, int h, int v, int max, u32 c) {
    gfx_rect(x, y, w, h, 0x202838);
    if (max > 0 && v > 0) gfx_rect(x, y, (int)((i64)w * (v > max ? max : v) / max), h, c);
}

// ================================================================ the ship and market numbers
static int max_bays(void) { return classes[g.ship].bays + 10 * g.bays_up; }
static int max_fuel(void) { return 8 + 4 * g.tank_up; }
static int max_hull(void) { return classes[g.ship].hull + 25 * g.armor_up; }
static int crates(void) { return (g.job[0].active ? g.job[0].crates : 0) + (g.job[1].active ? g.job[1].crates : 0); }
static int held(void) { int n = 0; for (int i = 0; i < NG; i++) n += g.cargo[i]; return n; }
static int free_bays(void) { return max_bays() - held() - crates(); }
static int contraband(void) { return g.cargo[RELICS] + g.cargo[AICORES]; }
static int core_ok(int s) { return !st_[s].core || g.goal >= 2; }
static int docks_closed(int s) { return st_[s].core && g.heat >= 60; }
static int patrolled(int s) { return !st_[s].lawless; }

static int event_pct(int s, int gd) {
    int p = 100;
    for (int i = 0; i < NEV; i++) {
        Event *e = &g.ev[i];
        if (e->pct && !e->fake && e->st == s && e->good == gd && g.day >= e->start && g.day <= e->end) p = p * e->pct / 100;
    }
    return p;
}
static int price(int s, int gd) {
    int m = st_[s].mod[gd];
    if (!m) return 0;
    float p = goods[gd].base * m / 100.0f * g.drift[s][gd] * event_pct(s, gd) / 100.0f;
    return p < 1 ? 1 : (int)p;
}
static int fuel_price(int s) { return st_[s].fuel * (g.diff + 3) / 4; }
static i64 cargo_value(void) {
    i64 v = 0;
    for (int i = 0; i < NG; i++) v += (i64)g.cargo[i] * goods[i].base;
    return v;
}
static i64 ship_value(void) {
    return classes[g.ship].price / 2 + 1500LL * (g.bays_up + g.tank_up + g.armor_up) + 3000LL * (g.shield + g.engine)
         + (g.gun == 1 ? 3500 : g.gun == 2 ? 9000 : 0) + (g.hidden ? 4500 : 0);
}
static i64 net_worth(void) { return g.credits + cargo_value() + ship_value() - g.debt; }
static int flee_chance(int danger) {
    int c = 35 + 12 * g.engine + (g.ship == 2 ? 15 : 0) - 8 * danger;
    return c < 10 ? 10 : c > 85 ? 85 : c;
}

// Waits for a key while the sound plays on (getkey would leave a note stuck on until a key).
static int wait_key(void) {
    for (;;) {
        int k = pollkey();
        if (k >= 0) return k;
        sound_tick();
        keys_poll();
        sleep_ms(5);
    }
}

// ================================================================ dialogs
// A box with a title, some text and choices; up/down and Enter, or the choice's number.
// Returns the choice. Esc picks `esc` (or nothing, if esc < 0).
static int dialog(const char *title, u32 tc, const char *body, const char *const *opt, int n, int esc) {
    int bw = W * 3 / 4, chars = (bw - 4 * CW()) / CW();
    if (chars > 150) chars = 150;
    int texth = wrap(0, 0, chars, 0, body, 0);
    int bh = texth + (n + 4) * LH + LH / 2, bx = (W - bw) / 2, by = (H - bh) / 2;
    int sel = 0;
    sound_tick();
    for (;;) {
        frame_no++;
        backdrop();
        panel(bx, by, bw, bh, tc);
        TC(W / 2, by + LH / 2, tc, title);
        int y = wrap(bx + 2 * CW(), by + 2 * LH, chars, 0xd8dce8, body, 1) + LH / 2;
        for (int i = 0; i < n; i++, y += LH) {
            char t[120];
            sf(t, n > 1 ? "%d. %s" : "%s", i + 1, opt[i]);
            if (n == 1) sf(t, "%s", opt[i]);
            if (i == sel) gfx_rect(bx + CW(), y - sc * 2, bw - 2 * CW(), LH - sc, 0x24406c);
            T(bx + 2 * CW(), y, i == sel ? 0xffffff : 0xa8b0c4, t);
        }
        gfx_show();
        int k = wait_key();
        if (k == K_UP) sel = (sel + n - 1) % n;
        else if (k == K_DOWN) sel = (sel + 1) % n;
        else if (k == '\r' || k == '\n' || (k == ' ' && n == 1)) return sel;
        else if (k >= '1' && k < '1' + n) return k - '1';
        else if (k == 'm' || k == 'M') is_mute(k);
        else if ((k == K_ESC || k == 'q' || k == 'Q') && (esc >= 0 || n == 1)) return esc >= 0 ? esc : 0;
    }
}
static void say_box(const char *title, u32 tc, const char *body) {
    static const char *const ok[1] = { "OK" };
    dialog(title, tc, body, ok, 1, 0);
}
// How many, from 0 to max: left/right by 1, up/down by 10, Home/End. Returns -1 if cancelled.
static int how_many(const char *what, int start, int max, int step, int unit_price) {
    int v = start;
    for (;;) {
        frame_no++;
        backdrop();
        int bw = W * 2 / 3, bh = 8 * LH, bx = (W - bw) / 2, by = (H - bh) / 2;
        panel(bx, by, bw, bh, 0x60a0ff);
        TC(W / 2, by + LH, 0xffe080, what);
        char t[80];
        sf(t, "<  %n  >", v);
        gfx_text_center(W / 2, by + 3 * LH, sc * 2, 0xffffff, t);
        if (unit_price) { sf(t, "%m in all", (i64)v * unit_price); TC(W / 2, by + 5 * LH, 0xa8c8ff, t); }
        sf(t, "most %n.  left/right %n, up/down %n, Enter OK, Esc cancel", max, step, step * 10);
        TC(W / 2, by + 6 * LH + LH / 2, 0x8890a8, t);
        gfx_show();
        int k = wait_key();
        if (k == K_LEFT) v -= step;
        else if (k == K_RIGHT) v += step;
        else if (k == K_DOWN) v -= step * 10;
        else if (k == K_UP) v += step * 10;
        else if (k == K_HOME) v = 0;
        else if (k == K_END) v = max;
        else if (k == '\r' || k == '\n' || k == ' ') return v;
        else if (k == K_ESC || k == 'q' || k == 'Q') return -1;
        if (v < 0) v = 0;
        if (v > max) v = max;
    }
}

// ================================================================ a day passes
static char logbuf[1400];                   // what happened on the way, shown when you dock
static void log_add(const char *s) {
    if (slen(logbuf) + slen(s) + 2 >= (int)sizeof logbuf) return;
    if (logbuf[0]) scat(logbuf, "\n");
    scat(logbuf, s);
}
static void new_event(void) {
    int slot = -1;
    for (int i = 0; i < NEV; i++) if (!g.ev[i].pct) { slot = i; break; }
    if (slot < 0) return;
    int s = rnd(NS), gd = rnd(NG);
    if (!st_[s].mod[gd]) return;
    Event *e = &g.ev[slot];
    e->st = s; e->good = gd;
    e->start = g.day + 1 + rnd(4);
    e->end = e->start + 2 + rnd(4);
    e->pct = rnd(3) ? 220 + rnd(260) : 30 + rnd(20);
    e->fake = rnd(100) < 22;
}
static void day_passes(void) {
    char t[160];
    g.day++;
    if (g.debt > 0) { static const int rate[3] = { 5, 9, 14 }; g.debt += g.debt * rate[g.diff] / 1000 + 1; }
    if (g.heat > 0) g.heat -= 2;
    if (g.heat < 0) g.heat = 0;
    for (int i = 0; i < NG; i++) {
        if (!goods[i].life || !g.cargo[i]) continue;
        if (++g.age[i] > goods[i].life) {
            int lost = (g.cargo[i] + 1) / 2;
            g.cargo[i] -= lost;
            g.age[i] = goods[i].life - 3;
            log_add(sf(t, i == RATIONS ? "%d ration packs spoiled in the hold." : "%d antimatter cells lost containment and were vented.", lost));
        }
    }
    for (int s = 0; s < NS; s++)
        for (int i = 0; i < NG; i++) {
            float d = g.drift[s][i];
            d += (1 - d) * 0.12f + (rnd(161) - 80) / 1000.0f;
            g.drift[s][i] = d < 0.55f ? 0.55f : d > 1.6f ? 1.6f : d;
        }
    for (int i = 0; i < NEV; i++) if (g.ev[i].pct && g.ev[i].end < g.day) g.ev[i].pct = 0;
    if (rnd(100) < 45) new_event();
    for (int j = 0; j < 2; j++)
        if (g.job[j].active && g.day > g.job[j].due) {
            g.job[j].active = 0;
            if (g.rep > 0) g.rep--;
            log_add(sf(t, "Contract failed: the crates for %s are overdue. The client took them back.", st_[g.job[j].dest].name));
        }
}

// ================================================================ the endings
typedef struct { i64 score; char title[32]; int length, diff; } Best;
enum { NBEST = 8 };
static Best best[NBEST];
static void best_load(void) {
    memset(best, 0, sizeof best);
    UINTN n;
    char *t = read_file("/home/.spacecap", &n);
    if (!t) return;
    if (n == sizeof best) memcpy(best, t, sizeof best);
    free(t);
}
static int best_add(i64 score, const char *title) {
    best_load();
    int at = NBEST;
    for (int i = 0; i < NBEST; i++) if (!best[i].title[0] || score > best[i].score) { at = i; break; }
    if (at == NBEST) return -1;
    for (int i = NBEST - 1; i > at; i--) best[i] = best[i - 1];
    best[at].score = score; scpy(best[at].title, title); best[at].length = g.length; best[at].diff = g.diff;
    write_file("/home/.spacecap", best, sizeof best);
    return at;
}
// ---------------------------------------------------------------- save slots
enum { NSLOT = 10 };
static int slot = 1;                        // the run's slot, 1..10
static char *slot_path(char *p, int n) { return sf(p, "/home/.spacecap-%d", n); }
static void save_game(void) { char p[40]; if (!g.ended) write_file(slot_path(p, slot), &g, sizeof g); }
static void forget_slot(int n) { char p[40]; u32 none = 0; write_file(slot_path(p, n), &none, sizeof none); }
static void forget_save(void) { forget_slot(slot); }
// Reads slot n into *out; 0 if it's empty (or from an older version, or a finished run).
static int read_slot(int n, Game *out) {
    char p[40];
    UINTN len;
    char *t = read_file(slot_path(p, n), &len);
    int ok = t && len == sizeof(Game) && ((Game *)t)->version == SAVE_VERSION && !((Game *)t)->ended;
    if (ok) memcpy(out, t, sizeof(Game));
    if (t) free(t);
    return ok;
}

enum { END_TIME, END_RING, END_DESTROYED, END_REPO, END_STRANDED, END_RETIRED };
static void ending(int how) {
    char body[900], t[200];
    const char *title = "Free Trader";
    u32 tc = 0x60e080;
    i64 worth = net_worth() + (how == END_RING ? g.ring_price : 0);
    if (how == END_DESTROYED) {
        title = "Lost in the Void"; tc = 0xff5040;
        scpy(body, "The Second Wind breaks apart in a bloom of fire. Somewhere out in the dark, Captain Vex will tell the story his way.");
        worth = worth / 4;
    } else if (how == END_REPO) {
        title = "Grounded"; tc = 0xff8040;
        sf(body, "Day %d. The Trust's tugs lock onto the Second Wind and tow her away to Corvane Prime. Grandma's ship is gone, and so is your chance at Ring 7.", g.day);
        worth = worth / 3;
    } else if (how == END_STRANDED) {
        title = "Adrift"; tc = 0xff8040;
        scpy(body, "No fuel, no credits, no cargo to sell. You sell the Second Wind for scrap and a ticket home.");
        worth = worth / 3;
    } else if (how == END_RING) {
        title = g.vex_beaten ? "Sector Legend" : "Station Owner"; tc = 0xffe060;
        sf(body, "The deed to Docking Ring 7 is yours. On day %d you stand on the busy concourse where Grandma started out, and every trader who docks here pays you the berth fee now.%s",
           g.day, g.vex_beaten ? "\n\nAnd with Captain Vex gone, the lanes are safe again. They'll be telling your story in every station from Kessa to Vela." : "");
    } else {
        if (g.debt > 0) { title = "Still in Debt"; tc = 0xff8040; }
        else if (g.smuggled >= 60) title = "Smuggler King";
        else if (g.kills >= 20) title = "Pirate Hunter";
        else if (g.vex_beaten) title = "Vex Slayer";
        else if (g.delivered >= 6) title = "Honest Trader";
        sf(body, how == END_RETIRED ? "You retire on day %d and hang up your flight jacket." :
                 "Day %d. Your time is up. You park the Second Wind at Ring 7 and add up what you made.", g.day);
        if (g.debt > 0) scat(body, " The Trust still holds your debt, and it takes its share first.");
        else if (g.goal < 3) scat(body, " Ring 7 went to someone else this time, but the Second Wind is yours, free and clear.");
    }
    if (worth < 0) worth = 0;
    sf(t, "\n\nNet worth %m.   Contracts %d.   Pirates downed %d.", worth, g.delivered, g.kills);
    scat(body, t);
    int at = best_add(worth, title);
    if (at >= 0) scat(body, sf(t, "\nA new best run: number %d on the board!", at + 1));
    g.ended = 1;
    forget_save();
    sound_play(how == END_RING ? S_GOAL : S_DOCK);
    say_box(sf(t, "%s", title), tc, body);
}

// ================================================================ fights
typedef struct { float x, y, vx, vy, a; float hp; int maxhp, kind, cool, alive, burst, called; } Ship;
typedef struct { float x, y, vx, vy; int life, enemy, homing; float dmg; } Shot;
enum { RAIDER, GUNSHIP, CUTTER, VEX };
typedef struct { int hp; float speed, turn; int dmg, cool, range, pref, size; u32 color; const char *name; } Kind;
static const Kind kinds[4] = {
    { 18, 3.4f, .08f, 4, 55, 380, 180, 9, 0xff5050, "raider" },
    { 60, 2.0f, .04f, 5, 70, 420, 260, 16, 0xff9030, "gunship" },
    { 32, 3.0f, .06f, 6, 55, 420, 220, 11, 0x80c0ff, "patrol cutter" },
    { 260, 2.8f, .06f, 7, 52, 460, 250, 24, 0xd050ff, "Captain Vex" },
};
enum { MAXE = 10, MAXSHOT = 160 };
static Ship me, en[MAXE];
static Shot shot[MAXSHOT];
static int nen;
static float shield, shield_max;

static float wrapf(float v, float max) { return v < 0 ? v + max : v >= max ? v - max : v; }
static float angle_diff(float a, float b) {
    float d = a - b;
    while (d > 3.14159f) d -= 6.28318f;
    while (d < -3.14159f) d += 6.28318f;
    return d;
}
static void fire(float x, float y, float a, float speed, float dmg, int enemy, int homing, float spread) {
    for (int i = 0; i < MAXSHOT; i++)
        if (!shot[i].life) {
            float aa = a + spread;
            shot[i] = (Shot){ x + (float)m_cos(aa) * 10 * S, y + (float)m_sin(aa) * 10 * S, (float)m_cos(aa) * speed * S,
                              (float)m_sin(aa) * speed * S, homing ? 150 : 70, enemy, homing, dmg };
            return;
        }
}
// A ship shape: an arrowhead pointing along a, made of two triangles.
static void arrow(float x, float y, float a, float r, u32 c, u32 c2) {
    float ca = (float)m_cos(a), sa = (float)m_sin(a);
#define PX(u, v) (x + (u) * ca * r - (v) * sa * r)
#define PY(u, v) (y + (u) * sa * r + (v) * ca * r)
    gfx_triangle(PX(1, 0), PY(1, 0), PX(-.8f, .7f), PY(-.8f, .7f), PX(-.4f, 0), PY(-.4f, 0), c);
    gfx_triangle(PX(1, 0), PY(1, 0), PX(-.4f, 0), PY(-.4f, 0), PX(-.8f, -.7f), PY(-.8f, -.7f), c2);
#undef PX
#undef PY
}
static void draw_enemy(Ship *e) {
    const Kind *k = &kinds[e->kind];
    float r = k->size * S;
    if (e->kind == GUNSHIP || e->kind == VEX) {
        float xs[6], ys[6];
        for (int i = 0; i < 6; i++) {
            float a = e->a + i * 1.0472f;
            float rr = r * (e->kind == VEX && i % 2 ? 0.7f : 0.85f);
            xs[i] = e->x + (float)m_cos(a) * rr; ys[i] = e->y + (float)m_sin(a) * rr;
        }
        gfx_poly(xs, ys, 6, e->kind == VEX ? 0x401060 : 0x603010);
        arrow(e->x, e->y, e->a, r, k->color, (k->color >> 1) & 0x7f7f7f);
        if (e->kind == VEX) gfx_star((int)e->x, (int)e->y, (int)(r * 0.35f), e->a, 0xff3060);
    } else arrow(e->x, e->y, e->a, r, k->color, (k->color >> 1) & 0x7f7f7f);
    int w = (int)(r * 2);
    bar((int)(e->x - r), (int)(e->y - r - 8 * S), w, (int)(3 * S) + 1, (int)e->hp, e->maxhp, 0xff6060);
}
static void hurt_me(float d) {
    if (shield > 0) { float a = d < shield ? d : shield; shield -= a; d -= a; }
    me.hp -= d;
    if (d > 0) sound_noise(80, 200, 60);
}
static void add_enemy(int kind) {
    if (nen >= MAXE) return;
    Ship *e = &en[nen++];
    float hpm = g.diff == 0 ? 0.8f : g.diff == 2 ? 1.25f : 1;
    int side = rnd(3);
    *e = (Ship){ 0 };
    e->kind = kind; e->alive = 1;
    e->x = side == 0 ? W * 0.85f : W * (0.5f + rnd(40) / 100.0f);
    e->y = side == 1 ? H * 0.12f : side == 2 ? H * 0.88f : H * (0.2f + rnd(60) / 100.0f);
    e->maxhp = (int)(kinds[kind].hp * hpm); e->hp = (float)e->maxhp;
    e->a = 3.14159f;
    e->cool = 40 + rnd(40);
}

enum { WON, FLED, LOST, QUIT_FIGHT };
// A real-time fight. who: 0 pirates, 1 a patrol, 2 Vex. Returns WON, FLED or LOST.
static int fight(int who, int danger) {
    nen = 0;
    memset(shot, 0, sizeof shot);
    sparks_clear();
    if (who == 0) {                         // mostly a gunship and one raider; a big pack is rare
        int r = rnd(100), pack = danger >= 2 && r < 4 + 4 * danger;            // 12% on yellow lanes, 16% on red
        if (pack) { add_enemy(GUNSHIP); for (int i = 0; i < 3; i++) add_enemy(RAIDER); }
        else if (r < 80) { add_enemy(GUNSHIP); add_enemy(RAIDER); }
        else if (danger == 1) { add_enemy(RAIDER); add_enemy(RAIDER); }
        else { add_enemy(GUNSHIP); add_enemy(RAIDER); add_enemy(RAIDER); }
    } else if (who == 1) {
        int n = 2 + (g.heat > 50);
        for (int i = 0; i < n; i++) add_enemy(CUTTER);
    } else { add_enemy(VEX); add_enemy(RAIDER); add_enemy(RAIDER); }
    me = (Ship){ 0 };
    me.x = W * 0.2f; me.y = H * 0.5f; me.a = 0; me.alive = 1;
    me.hp = (float)g.hull; me.maxhp = max_hull();
    shield_max = 25.0f * g.shield; shield = shield_max;
    float speed = (3.2f + 0.45f * g.engine) * classes[g.ship].speed / 100.0f, turn = 0.07f + 0.01f * g.engine;
    int charge = 0, charge_need = 200 - 30 * g.engine - (g.ship == 2 ? 30 : 0), result = -1, end_timer = 0, kills = 0;
    static const int gun_cool[3] = { 9, 8, 11 };
    static const float gun_dmg[3] = { 5, 5, 13 }, gun_speed[3] = { 9, 9, 15 };
    sound_play(S_ALARM);
    next_frame_ = 0;
    while (result < 0 || end_timer > 0) {
        frame_no++;
        int k;
        while ((k = pollkey()) >= 0) {
            if (is_mute(k)) continue;
            if (k == 'p' || k == 'P' || k == K_ESC || k == 'q' || k == 'Q') {
                static const char *const o[2] = { "Back to the fight", "Quick resolve (skip the rest)" };
                if (dialog("PAUSED", 0xffff60, "The fight is waiting.", o, 2, 0) == 1) return QUIT_FIGHT;
                next_frame_ = 0;
            }
            if ((k == 'x' || k == 'X') && g.missiles > 0 && me.alive && result < 0) {
                g.missiles--;
                fire(me.x, me.y, me.a, 6, 30, 0, 1, 0);
                sound_slide(300, 900, 120);
            }
            if ((k == 'j' || k == 'J') && !charge && me.alive && result < 0) { charge = 1; sound_slide(200, 600, 300); }
        }
        // you
        if (me.alive && result < 0) {
            me.a += game_axis(K_LEFT, K_RIGHT, 'a', 'd') * turn;
            if (key_held(K_UP) || key_held('w')) {
                me.vx += (float)m_cos(me.a) * 0.18f * S; me.vy += (float)m_sin(me.a) * 0.18f * S;
                if (frame_no % 2) sparks_add(me.x - (float)m_cos(me.a) * 9 * S, me.y - (float)m_sin(me.a) * 9 * S, 1, 1.2f, 0xff9020);
            }
            if (key_held(K_DOWN) || key_held('s')) { me.vx *= 0.93f; me.vy *= 0.93f; }
            if (me.cool > 0) me.cool--;
            if ((key_held(' ') || key_held('k')) && !me.cool) {
                me.cool = gun_cool[g.gun];
                if (g.gun == 1) { fire(me.x, me.y, me.a, gun_speed[1], gun_dmg[1], 0, 0, .06f); fire(me.x, me.y, me.a, gun_speed[1], gun_dmg[1], 0, 0, -.06f); }
                else fire(me.x, me.y, me.a, gun_speed[g.gun], gun_dmg[g.gun], 0, 0, 0);
                sound_slide(g.gun == 2 ? 2400 : 1600, g.gun == 2 ? 1200 : 700, 40);
            }
            float sp = (float)m_sqrt(me.vx * me.vx + me.vy * me.vy), top = speed * S;
            if (sp > top) { me.vx *= top / sp; me.vy *= top / sp; }
            me.vx *= 0.995f; me.vy *= 0.995f;
            me.x = wrapf(me.x + me.vx, (float)W); me.y = wrapf(me.y + me.vy, (float)H);
            if (shield < shield_max) shield += 0.025f * g.shield;
            if (charge && ++charge >= charge_need) { result = FLED; end_timer = 30; sound_play(S_JUMP); }
        }
        // them
        int alive = 0;
        for (int i = 0; i < nen; i++) {
            Ship *e = &en[i];
            if (!e->alive) continue;
            alive++;
            const Kind *kd = &kinds[e->kind];
            float dx = me.x - e->x, dy = me.y - e->y;
            if (dx > W / 2) dx -= W; if (dx < -W / 2) dx += W;
            if (dy > H / 2) dy -= H; if (dy < -H / 2) dy += H;
            float d = (float)m_sqrt(dx * dx + dy * dy), want = (float)m_atan2(dy, dx), diff = angle_diff(want, e->a);
            if (!me.alive || result >= 0) diff = angle_diff(want + 3.14159f, e->a);    // after: they leave
            e->a += diff > kd->turn ? kd->turn : diff < -kd->turn ? -kd->turn : diff;
            float acc = 0.12f * S;
            if (d > kd->pref * S || result >= 0) { e->vx += (float)m_cos(e->a) * acc; e->vy += (float)m_sin(e->a) * acc; }
            else if (d < kd->pref * S * 0.6f) { e->vx -= (float)m_cos(e->a) * acc * 0.6f; e->vy -= (float)m_sin(e->a) * acc * 0.6f; }
            else { e->vx += (float)m_cos(e->a + 1.57f) * acc * 0.5f; e->vy += (float)m_sin(e->a + 1.57f) * acc * 0.5f; }   // circle
            float sp = (float)m_sqrt(e->vx * e->vx + e->vy * e->vy), top = kd->speed * S;
            if (sp > top) { e->vx *= top / sp; e->vy *= top / sp; }
            e->x = wrapf(e->x + e->vx, (float)W); e->y = wrapf(e->y + e->vy, (float)H);
            float dm = kd->dmg * (g.diff == 0 ? 0.8f : g.diff == 2 ? 1.25f : 1);
            if (e->cool > 0) e->cool--;
            else if (me.alive && result < 0 && d < kd->range * S && diff < 0.3f && diff > -0.3f) {
                if (e->kind == GUNSHIP) { for (int s = -1; s <= 1; s++) fire(e->x, e->y, e->a, 6, dm, 1, 0, s * 0.18f); e->cool = kd->cool; }
                else if (e->kind == VEX) { fire(e->x, e->y, e->a, 8, dm, 1, 0, 0); e->cool = ++e->burst % 4 ? 7 : kd->cool; }
                else { fire(e->x, e->y, e->a, 7, dm, 1, 0, (rnd(25) - 12) / 100.0f); e->cool = kd->cool + rnd(30); }
            }
            if (e->kind == VEX && !e->called && e->hp < e->maxhp / 2) { e->called = 1; add_enemy(RAIDER); add_enemy(RAIDER); }
        }
        if (!alive && result < 0) { result = WON; end_timer = 45; sound_play(S_GOAL); }
        // shots
        for (int i = 0; i < MAXSHOT; i++) {
            Shot *s = &shot[i];
            if (!s->life) continue;
            s->life--;
            if (s->homing) {
                float bd = 1e9f; Ship *t = 0;
                for (int j = 0; j < nen; j++) if (en[j].alive) {
                    float dx = en[j].x - s->x, dy = en[j].y - s->y, d = dx * dx + dy * dy;
                    if (d < bd) { bd = d; t = &en[j]; }
                }
                if (t) {
                    float a = (float)m_atan2(s->vy, s->vx), w = (float)m_atan2(t->y - s->y, t->x - s->x), df = angle_diff(w, a);
                    a += df > 0.08f ? 0.08f : df < -0.08f ? -0.08f : df;
                    s->vx = (float)m_cos(a) * 6 * S; s->vy = (float)m_sin(a) * 6 * S;
                }
                if (frame_no % 2) sparks_add(s->x, s->y, 1, 0.5f, 0xffd060);
            }
            s->x += s->vx; s->y += s->vy;
            if (s->x < 0 || s->y < 0 || s->x >= W || s->y >= H) { s->life = 0; continue; }
            if (s->enemy) {
                float dx = s->x - me.x, dy = s->y - me.y, r = 9 * S;
                if (me.alive && dx * dx + dy * dy < r * r) { hurt_me(s->dmg); s->life = 0; sparks_add(s->x, s->y, 6, 2, 0x80c0ff); }
            } else
                for (int j = 0; j < nen; j++) {
                    Ship *e = &en[j];
                    float dx = s->x - e->x, dy = s->y - e->y, r = kinds[e->kind].size * S;
                    if (!e->alive || dx * dx + dy * dy > r * r) continue;
                    e->hp -= s->dmg; s->life = 0;
                    sparks_add(s->x, s->y, 5, 2, 0xffe080);
                    if (e->hp <= 0) {
                        e->alive = 0; kills++;
                        sparks_add(e->x, e->y, e->kind == VEX ? 90 : 35, e->kind == VEX ? 5 : 3.5f, 0);
                        sound_noise(40, 160, e->kind == VEX ? 600 : 250);
                    }
                    break;
                }
        }
        if (me.alive && me.hp <= 0) {
            me.alive = 0; me.hp = 0;
            sparks_add(me.x, me.y, 80, 4, 0);
            sound_noise(30, 140, 900);
            result = LOST; end_timer = 70;
        }
        if (result >= 0) end_timer--;
        sparks_step(0);
        // draw
        backdrop();
        for (int i = 0; i < MAXSHOT; i++) {
            Shot *s = &shot[i];
            if (!s->life) continue;
            int r = (int)((s->homing ? 3 : 2) * S) + 1;
            gfx_rect((int)s->x - r / 2, (int)s->y - r / 2, r, r, s->enemy ? 0xff6050 : s->homing ? 0xffd060 : g.gun == 2 ? 0x80ffff : 0xa0ff80);
        }
        for (int i = 0; i < nen; i++) if (en[i].alive) draw_enemy(&en[i]);
        if (me.alive && !(result == FLED && end_timer < 25)) {
            arrow(me.x, me.y, me.a, 11 * S, 0x40e0e0, 0x208890);
            if (shield > 1) gfx_line((int)(me.x - 13 * S), (int)(me.y + 15 * S), (int)(me.x - 13 * S + 26 * S * shield / (shield_max > 0 ? shield_max : 1)), (int)(me.y + 15 * S), 0x60a0ff);
            if (charge) {
                int rr = (int)(14 * S + 12 * S * charge / charge_need);
                for (int q = 0; q < 24; q++) {
                    float a = q * 0.2618f + frame_no * 0.1f;
                    gfx_rect((int)(me.x + m_cos(a) * rr), (int)(me.y + m_sin(a) * rr), 2, 2, 0xa0c0ff);
                }
            }
        }
        sparks_draw((int)(2 * S) + 1);
        // the panel along the top
        char t[80];
        int x = CW();
        T(x, LH / 2, 0xffffff, "HULL"); bar(x + 5 * CW(), LH / 2, 16 * CW(), sc * 6, (int)me.hp, me.maxhp, me.hp < me.maxhp / 4 ? 0xff4040 : 0x40e060);
        x += 23 * CW();
        if (shield_max > 0) { T(x, LH / 2, 0xffffff, "SHIELD"); bar(x + 7 * CW(), LH / 2, 12 * CW(), sc * 6, (int)shield, (int)shield_max, 0x60a0ff); x += 21 * CW(); }
        T(x, LH / 2, 0xffe080, sf(t, "MISSILES %d", g.missiles)); x += 13 * CW();
        if (charge) { T(x, LH / 2, 0xa0c0ff, "JUMP"); bar(x + 5 * CW(), LH / 2, 10 * CW(), sc * 6, charge, charge_need, 0xa0c0ff); }
        int left = 0;
        for (int i = 0; i < nen; i++) left += en[i].alive;
        TR(W - CW(), LH / 2, 0xff8080, sf(t, "ENEMIES %d", left));
        TC(W / 2, H - LH * 3 / 2, 0x8890a8, "ARROWS FLY   SPACE FIRE   X MISSILE   J JUMP AWAY   P PAUSE");
        if (result == WON) gfx_text_center(W / 2, H / 3, sc * 3, 0xffe060, "VICTORY!");
        if (result == LOST) gfx_text_center(W / 2, H / 3, sc * 3, 0xff4040, "SHIP DESTROYED");
        if (result == FLED) gfx_text_center(W / 2, H / 3, sc * 3, 0xa0c0ff, "JUMPED CLEAR");
        gfx_show();
        wait_frame(22);
    }
    g.hull = me.hp > 0 ? (int)(me.hp + 0.99f) : 0;
    g.kills += kills;
    return result;
}

// Quick resolve: the same fight, worked out from your ship and theirs. It never destroys you:
// at worst you limp away (and pirates take some cargo).
static int quick_fight(int who, int danger, char *what) {
    int their = who == 2 ? 300 : who == 1 ? 70 + 30 * (g.heat > 50) : 55 + 15 * danger;
    int ours = 40 + 30 * g.gun + 15 * g.shield + 8 * g.engine + 3 * g.missiles + max_hull() / 4;
    int roll = ours * (60 + rnd(80)) / 100;
    int dmg = their * (40 + rnd(60)) / 100 / (1 + g.shield);
    if (dmg >= g.hull) dmg = g.hull - 1;
    g.hull -= dmg;
    if (g.missiles > 0 && rnd(2)) g.missiles--;
    if (roll > their) {
        g.kills += who == 2 ? 3 : 1 + danger;
        sf(what, "You won, and took %d hull damage.", dmg);
        return WON;
    }
    sf(what, "They were too strong. You got away with %d hull damage.", dmg);
    return FLED;
}

// ================================================================ travel encounters
static void lose_cargo(int pct, char *t) {
    int n = 0;
    for (int i = 0; i < NG; i++) { int k = g.cargo[i] * pct / 100; g.cargo[i] -= k; n += k; }
    sf(t, "They took %d units of cargo.", n);
}
static void pirate_loot(int danger) {
    char t[200];
    int cr = (300 + rnd(700)) * (1 + danger), gd = rnd(6), n = 2 + rnd(6);
    if (n > free_bays()) n = free_bays();
    g.credits += cr;
    if (n > 0) { g.cargo[gd] += n; if (goods[gd].life) g.age[gd] = 0; }
    say_box("SALVAGE", 0x60e080, n > 0 ? sf(t, "You pick through the wreckage: %m in credit chips and %d %s.", (i64)cr, n, goods[gd].name)
                                       : sf(t, "You pick through the wreckage: %m in credit chips. (No room in the hold for the cargo floating out there.)", (i64)cr));
}
// Returns 0 normally, 1 if the run ended (destroyed).
static int do_fight(int who, int danger, int quick) {
    char t[200];
    int r;
    if (quick) { r = quick_fight(who, danger, t); say_box(r == WON ? "THE FIGHT IS WON" : "YOU GOT AWAY", r == WON ? 0x60e080 : 0xffa040, t); }
    else {
        r = fight(who, danger);
        if (r == QUIT_FIGHT) { r = quick_fight(who, danger, t); say_box(r == WON ? "THE FIGHT IS WON" : "YOU GOT AWAY", r == WON ? 0x60e080 : 0xffa040, t); }
    }
    if (r == LOST) { ending(END_DESTROYED); return 1; }
    if (who == 1) g.heat += r == WON ? 30 : 10;
    if (r == WON && who == 0) pirate_loot(danger);
    if (r == WON && who == 1) { int cr = 200 + rnd(400); g.credits += cr; say_box("PATROL DOWN", 0xffa040, sf(t, "The cutters limp away. You find %m in fines they'd collected. The Guild will remember this: your heat is up.", (i64)cr)); }
    if (r == WON && who == 2) {
        i64 bounty = 25000 + 5000 * g.diff;
        g.vex_beaten = 1; g.credits += bounty;
        sound_play(S_GOAL);
        say_box("CAPTAIN VEX IS DOWN", 0xffe060, sf(t, "Vex's warship breaks apart, red paint and all. The Guild pays the bounty on the spot: %m.\n\nGrandma would be proud. The lanes are a little safer tonight.", bounty));
    }
    if (r == FLED && who == 0 && quick) { lose_cargo(30, t); say_box("PIRATES", 0xff8040, t); }
    if (r == FLED && who == 2 && quick) { lose_cargo(50, t); i64 c = g.credits / 5; g.credits -= c; scat(t, sf(t + slen(t), " Vex also helped himself to %m.", c)); say_box("CAPTAIN VEX", 0xd050ff, t); }
    return 0;
}

static int pirates(int danger) {
    char body[300];
    i64 toll = g.credits / 10 < 300 ? 300 : g.credits / 10;
    sf(body, "A pack of pirate raiders drops out of the dark, guns hot. Their leader hails you: \"Cargo or credits, trader. %m buys you a safe trip.\"", toll);
    char o2[60], o3[60];
    sf(o2, "Run for it (%d%% chance)", flee_chance(danger));
    sf(o3, "Pay the toll (%m)", toll);
    const char *opt[5] = { "Fight!", "Fight (quick resolve)", o2, o3, "Dump all cargo and let them have it" };
    int c = dialog("PIRATES!", 0xff5040, body, opt, 5, -1);
    if (c == 2) {
        if (rnd(100) < flee_chance(danger)) { say_box("CLEAN GETAWAY", 0x60e080, "You punch the engines and leave them in your exhaust."); return 0; }
        say_box("THEY'RE FASTER", 0xff5040, "They cut you off. No choice but to fight.");
        c = 0;
    }
    if (c == 3) {
        if (g.credits >= toll) { g.credits -= toll; say_box("PAID", 0xffa040, "They take the credits and wave you through. Next time, maybe bigger guns."); return 0; }
        say_box("NOT ENOUGH", 0xff5040, "\"You can't even pay?\" They open fire."); c = 0;
    }
    if (c == 4) { for (int i = 0; i < NG; i++) g.cargo[i] = 0; say_box("CARGO DUMPED", 0xffa040, "The raiders scoop up your cargo and leave you be. Your hold echoes."); return 0; }
    return do_fight(0, danger, c == 1);
}

static int patrol(void) {
    char body[300], t[240];
    int hide = g.hidden ? 10 : 0, cb = contraband(), bribe = 500 + g.heat * 60;
    sf(body, "A Guild patrol hails you: \"Cut your engines and prepare for inspection.\"%s", cb ? " You have contraband aboard." : "");
    char o2[60], o3[60];
    sf(o2, "Offer a \"processing fee\" (%m)", (i64)bribe);
    sf(o3, "Run for it (%d%% chance)", flee_chance(1));
    const char *opt[5] = { "Submit to the inspection", o2, o3, "Fight them", "Fight them (quick resolve)" };
    int c = dialog("GUILD PATROL", 0x80c0ff, body, opt, 5, -1);
    if (c == 1 && g.credits < bribe) { say_box("NO DEAL", 0xff5040, "You can't afford it. They search you anyway."); c = 0; }
    if (c == 0) {
        if (!cb) { say_box("ALL CLEAR", 0x60e080, "The inspectors find nothing out of order and wave you on."); return 0; }
        int found = cb - hide;
        if (found <= 0) { say_box("ALL CLEAR", 0x60e080, "They walk right past the smuggling compartment. Not a thing out of order."); return 0; }
        int fine = 0;
        for (int i = RELICS; i <= AICORES && found > 0; i++) {
            int k = g.cargo[i] < found ? g.cargo[i] : found;
            g.cargo[i] -= k; found -= k; fine += k * goods[i].base / 4;
        }
        i64 f = fine < g.credits ? fine : g.credits;
        g.credits -= f; g.heat += 15;
        say_box("CONTRABAND SEIZED", 0xff5040, sf(t, "They confiscate your contraband and fine you %m. Your name goes on a list.", f));
        return 0;
    }
    if (c == 1) {
        g.credits -= bribe;
        if (rnd(100) < 75 - g.heat / 2) { say_box("A PLEASURE", 0xffa040, "The officer pockets the fee. \"Everything seems to be in order.\""); return 0; }
        g.heat += 10;
        say_box("WRONG OFFICER", 0xff5040, "This one is honest. They keep the credits as evidence and mark your file.");
        return 0;
    }
    if (c == 2) {
        g.heat += 10;
        if (rnd(100) < flee_chance(1)) { say_box("CLEAN GETAWAY", 0x60e080, "You outrun the cutters. They have your ID now, though."); return 0; }
        say_box("CUT OFF", 0xff5040, "The cutters box you in and open fire.");
        c = 3;
    }
    return do_fight(1, 1, c == 4);
}

static int vex(void) {
    if (!g.vex_met) {
        g.vex_met = 1;
        say_box("CAPTAIN VEX", 0xd050ff, "A black-hulled warship drops out of the dark. Painted on its side, under red slashes, is the logo of Grandma's old cargo line.\n\nCaptain Vex, the pirate who ran her out of business, opens a channel: \"So the old woman's grandkid wants to play trader. Let's see what you're made of.\"");
    }
    char o1[60];
    sf(o1, "Run for it (%d%% chance)", flee_chance(3) / 2);
    const char *opt[3] = { "Fight Vex!", "Fight (quick resolve)", o1 };
    int c = dialog("CAPTAIN VEX", 0xd050ff, "Vex's warship and two raiders close in. Vex can't be bought off.", opt, 3, -1);
    if (c == 2) {
        if (rnd(100) < flee_chance(3) / 2) { say_box("ESCAPED", 0x60e080, "You dive into a dust cloud and lose them. Vex's laughter crackles over the radio until the signal fades."); return 0; }
        say_box("NO ESCAPE", 0xd050ff, "\"Running? Just like your grandmother.\" Vex opens fire.");
        c = 0;
    }
    return do_fight(2, 3, c == 1);
}

static int distress(void) {
    static const char *const opt[2] = { "Answer the call", "Keep flying" };
    if (dialog("DISTRESS BEACON", 0xffe080, "A distress beacon pings from a crippled freighter drifting off the lane.", opt, 2, 1)) return 0;
    char t[200];
    int r = rnd(100);
    if (r < 55) {
        i64 cr = 500 + rnd(2500);
        g.credits += cr; g.rep++;
        say_box("GRATEFUL CREW", 0x60e080, sf(t, "You patch their reactor and tow them back to the lane. The captain insists you take %m for the trouble.", cr));
    } else if (r < 80) {
        int f = 2 + rnd(3);
        g.fuel = g.fuel + f > max_fuel() ? max_fuel() : g.fuel + f;
        say_box("A FAIR TRADE", 0x60e080, sf(t, "They're out of everything but fuel. They top up your tanks: %d more days of fuel.", f));
    } else {
        say_box("IT'S A TRAP!", 0xff5040, "The \"crippled\" freighter powers up its guns. Pirates!");
        return pirates(2);
    }
    return 0;
}
static void derelict(void) {
    static const char *const opt[2] = { "Send a salvage drone", "Leave it alone" };
    if (dialog("DERELICT", 0xc0c0c0, "A dead ship tumbles slowly past, its hold doors open.", opt, 2, 1)) return;
    char t[200];
    int r = rnd(100);
    if (r < 60) {
        int gd = rnd(8), n = 1 + rnd(gd >= RELICS ? 3 : 8);
        if (n > free_bays()) n = free_bays();
        if (n <= 0) { say_box("SALVAGE", 0xc0c0c0, "There's cargo in there, but your hold is full."); return; }
        g.cargo[gd] += n;
        if (goods[gd].life) g.age[gd] = 0;
        say_box("SALVAGE", 0x60e080, sf(t, "The drone brings back %d %s.", n, goods[gd].name));
    } else if (r < 85) {
        int f = 1 + rnd(3);
        g.fuel = g.fuel + f > max_fuel() ? max_fuel() : g.fuel + f;
        say_box("SALVAGE", 0x60e080, sf(t, "Its fuel cells still hold a charge: %d more days of fuel.", f));
    } else {
        int d = 8 + rnd(12);
        g.hull = g.hull > d ? g.hull - d : 1;
        say_box("BOOBY TRAP", 0xff5040, sf(t, "The derelict's reactor blows as the drone docks. The blast costs you %d hull.", d));
    }
}
static void storm(void) {
    static const char *const opt[2] = { "Push through", "Wait it out (one more day)" };
    char t[200];
    if (dialog("SOLAR STORM", 0xffa040, "A solar storm is sweeping across the lane ahead.", opt, 2, 1) == 0) {
        int d = 6 + rnd(14) - 2 * g.shield;
        if (d < 2) d = 2;
        g.hull = g.hull > d ? g.hull - d : 1;
        say_box("ROUGH RIDE", 0xffa040, sf(t, "The storm batters the hull: %d damage.", d));
    } else { day_passes(); say_box("SAFE AND SOUND", 0x60e080, "You wait a day for the storm to pass."); }
}

// ================================================================ the map and travelling
static int SX(int s) { return (int)(W * (0.05f + 0.6f * st_[s].x)); }
static int SY(int s) { return (int)(LH * 3 + (H - LH * 7) * st_[s].y); }
static u32 danger_color(int d) { return d == 1 ? 0x3c7a5a : d == 2 ? 0xa08a30 : 0xa03838; }
static void draw_map(int sel_lane) {
    for (int i = 0; i < NL; i++) {
        const Lane *l = &lanes[i];
        u32 c = danger_color(l->danger);
        if (i == sel_lane) gfx_thick_line((float)SX(l->a), (float)SY(l->a), (float)SX(l->b), (float)SY(l->b), (int)(3 * S) + 1, 0xffffff);
        else gfx_line(SX(l->a), SY(l->a), SX(l->b), SY(l->b), c);
    }
    for (int s = 0; s < NS; s++) {
        int x = SX(s), y = SY(s), r = (int)(9 * S);
        int job = (g.job[0].active && g.job[0].dest == s) || (g.job[1].active && g.job[1].dest == s);
        if (job) gfx_circle(x, y, r + (int)(5 * S), 0xffe060);
        gfx_circle(x, y, r + 2, 0x000000);
        gfx_circle(x, y, r, core_ok(s) ? st_[s].color : 0x505868);
        if (s == g.at) gfx_circle(x, y, r / 2, 0xffffff);
        TC(x, y + r + sc * 3, core_ok(s) ? 0xd8dce8 : 0x707888, st_[s].name);
    }
}
// Flies along a lane, a day at a time, with whatever happens on the way. Returns 1 if the
// run ended on the way.
static int travel(const Lane *l, int to) {
    int from = g.at, days = l->days;
    sound_play(S_JUMP);
    logbuf[0] = 0;
    int asked_shortcut = 0;
    for (int d = 0; d < days; d++) {
        for (int f = 0; f <= 40; f++) {
            frame_no++;
            float p = (d + f / 40.0f) / days;
            backdrop();
            draw_map(-1);
            float x = SX(from) + (SX(to) - SX(from)) * p, y = SY(from) + (SY(to) - SY(from)) * p;
            float a = (float)m_atan2(SY(to) - SY(from), SX(to) - SX(from));
            arrow(x, y, a, 9 * S, 0x40e0e0, 0x208890);
            sparks_add(x - (float)m_cos(a) * 8 * S, y - (float)m_sin(a) * 8 * S, 1, 0.6f, 0xff9020);
            sparks_step(0); sparks_draw((int)(2 * S) + 1);
            char t[80];
            T(CW(), LH, 0xffffff, sf(t, "DAY %d OF %d   EN ROUTE TO %s", g.day + 1, LENGTH_DAYS[g.length], st_[to].name));
            gfx_show();
            wait_frame(25);
            int k;
            while ((k = pollkey()) >= 0) is_mute(k);
        }
        sparks_clear();
        g.fuel--;
        day_passes();
        if (g.goal == 0 && g.debt > 0 && g.day > g.deadline) { ending(END_REPO); return 1; }
        // what happens today (at most one thing)
        int r = rnd(100), danger = l->danger, pir = danger * 9 + (int)(cargo_value() / 4000), pat = (st_[from].core || st_[to].core ? 10 : 3) + g.heat / 5;
        if (pir > 40) pir = 40;
        if (g.vex_beaten == 0 && g.day > LENGTH_DAYS[g.length] / 3 && danger >= 2 && rnd(100) < 7) { if (vex()) return 1; }
        else if (r < pir) { if (pirates(danger)) return 1; }
        else if ((r -= pir) < pat && patrolled(to) && patrolled(from)) { if (patrol()) return 1; }
        else if ((r -= pat) < 5) { if (distress()) return 1; }
        else if ((r -= 5) < 5) derelict();
        else if ((r -= 5) < 5) storm();
        else if (!asked_shortcut && days - d >= 2 && r < 12) {
            asked_shortcut = 1;
            static const char *const opt[2] = { "Take the shortcut", "Stay on the lane" };
            if (dialog("SHORTCUT", 0x40e0e0, "Your nav computer finds a shortcut through the Tessel asteroid drift. It would save a day, if you can thread the rocks.", opt, 2, 1) == 0) {
                char t[120];
                days--;
                if (rnd(2)) { int dm = 5 + rnd(11); g.hull = g.hull > dm ? g.hull - dm : 1; say_box("A FEW SCRAPES", 0xffa040, sf(t, "You make it through, with %d hull damage.", dm)); }
                else say_box("NOT A SCRATCH", 0x60e080, "You thread the rocks like a pro and save a day.");
            }
        }
        if (g.ended) return 1;
    }
    g.at = to;
    return 0;
}

// Picks a lane from here. Returns 1 if the ship left (and arrived, or the run ended).
static int map_screen(void) {
    int near[NL], nn = 0, sel = 0;
    for (int i = 0; i < NL; i++) if (lanes[i].a == g.at || lanes[i].b == g.at) near[nn++] = i;
    for (;;) {
        frame_no++;
        backdrop();
        const Lane *l = &lanes[near[sel]];
        int to = l->a == g.at ? l->b : l->a;
        draw_map(near[sel]);
        char t[120];
        T(CW(), LH, 0xffe080, "SECTOR MAP");
        T(CW() * 14, LH, 0x8890a8, sf(t, "DAY %d OF %d   FUEL %d/%d   HULL %d/%d", g.day, LENGTH_DAYS[g.length], g.fuel, max_fuel(), g.hull, max_hull()));
        int px = (int)(W * 0.7f), pw = W - px - CW(), y = LH * 3;
        panel(px, y, pw, H - y - LH * 3, 0x3060a0);
        y += LH;
        T(px + CW(), y, 0xffffff, "LANES FROM HERE"); y += LH * 3 / 2;
        for (int i = 0; i < nn; i++, y += LH) {
            const Lane *li = &lanes[near[i]];
            int ti = li->a == g.at ? li->b : li->a;
            if (i == sel) gfx_rect(px + CW() / 2, y - sc * 2, pw - CW(), LH - sc, 0x24406c);
            T(px + CW(), y, i == sel ? 0xffffff : core_ok(ti) ? 0xa8b0c4 : 0x606878, st_[ti].name);
        }
        y += LH;
        static const char *const dz[4] = { "", "LOW", "MEDIUM", "HIGH" };
        T(px + CW(), y, 0xd8dce8, sf(t, "%d DAYS, %d FUEL", l->days, l->days)); y += LH;
        T(px + CW(), y, danger_color(l->danger) | 0x404040, sf(t, "DANGER: %s", dz[l->danger])); y += LH;
        T(px + CW(), y, 0x8890a8, st_[to].kind); y += LH * 3 / 2;
        if (!core_ok(to)) { T(px + CW(), y, 0xff8060, "CORE LICENSE NEEDED"); y += LH; }
        else if (docks_closed(to)) { T(px + CW(), y, 0xff8060, "DOCKS CLOSED TO YOU"); y += LH; T(px + CW(), y, 0x8890a8, "(HEAT TOO HIGH)"); y += LH; }
        if (g.fuel < l->days) { T(px + CW(), y, 0xff8060, "NOT ENOUGH FUEL"); y += LH; }
        for (int j = 0; j < 2; j++) if (g.job[j].active && g.job[j].dest == to) { T(px + CW(), y, 0xffe060, sf(t, "CONTRACT: DUE DAY %d", g.job[j].due)); y += LH; }
        TC(W / 2, H - LH * 3 / 2, 0x8890a8, "UP/DOWN CHOOSE   ENTER JUMP   ESC BACK TO THE DOCK");
        gfx_show();
        int k = wait_key();
        if (k == K_UP || k == K_LEFT) sel = (sel + nn - 1) % nn;
        else if (k == K_DOWN || k == K_RIGHT) sel = (sel + 1) % nn;
        else if (is_mute(k)) {}
        else if (k == K_ESC || k == 'q' || k == 'Q') return 0;
        else if (k == '\r' || k == '\n' || k == ' ') {
            if (!core_ok(to)) { sound_play(S_NO); say_box("NO CLEARANCE", 0xff8060, "Corvane Prime, Vela Yards and Aurum are Core stations. You need a Core license to dock there.\n\nPay off the Trust, then see the license office on Ring 7."); continue; }
            if (docks_closed(to)) { sound_play(S_NO); say_box("DOCKS CLOSED", 0xff8060, "The Core stations have flagged your ship. Lay low for a while (your heat drops every day) before you try their docks again."); continue; }
            if (g.fuel < l->days) { sound_play(S_NO); say_box("NOT ENOUGH FUEL", 0xff8060, "Refuel at the dock first."); continue; }
            return travel(l, to) ? 1 : 2;
        }
    }
}

// ================================================================ docked
static void draw_header(const char *where) {
    char t[160];
    gfx_rect(0, 0, W, LH * 2 + sc * 2, 0x0c1424);
    gfx_rect(0, LH * 2 + sc * 2, W, 2, st_[g.at].color);
    T(CW(), sc * 3, st_[g.at].color, sf(t, "%s", st_[g.at].name));
    T(CW() + gfx_text_width(st_[g.at].name, sc) + CW() * 2, sc * 3, 0x8890a8, where);
    TR(W - CW(), sc * 3, 0xffffff, sf(t, "DAY %d OF %d", g.day, LENGTH_DAYS[g.length]));
    int x = CW(), y = sc * 3 + LH;
    T(x, y, 0x60e080, sf(t, "CREDITS %m", g.credits)); x += 20 * CW();
    if (g.debt > 0) { T(x, y, 0xff8060, sf(t, "DEBT %m", g.debt)); x += 17 * CW(); }
    T(x, y, 0xd8dce8, sf(t, "HOLD %d/%d", held() + crates(), max_bays())); x += 12 * CW();
    T(x, y, 0xd8dce8, sf(t, "FUEL %d/%d", g.fuel, max_fuel())); x += 11 * CW();
    T(x, y, g.hull < max_hull() / 3 ? 0xff6060 : 0xd8dce8, sf(t, "HULL %d/%d", g.hull, max_hull())); x += 14 * CW();
    if (g.heat >= 20) T(x, y, g.heat >= 60 ? 0xff5040 : 0xffa040, sf(t, "HEAT %d", g.heat));
}
static const char *goal_text(char *t) {
    if (g.goal == 0) {
        int left = g.deadline - g.day;
        return sf(t, "GOAL: PAY OFF THE TRUST (%m) - %d DAYS LEFT", g.debt, left < 0 ? 0 : left);
    }
    if (g.goal == 1) return sf(t, "GOAL: A CORE LICENSE - %d/2 CONTRACTS DELIVERED, THEN RING 7'S LICENSE OFFICE", g.delivered < 2 ? g.delivered : 2);
    return sf(t, "GOAL: RAISE %m AND BUY RING 7", g.ring_price);
}
static void station_art(int cx, int cy, int r) {
    u32 c = st_[g.at].color;
    gfx_circle(cx, cy + r * 2, r * 2, (c >> 2) & 0x3f3f3f);                    // the planet below
    gfx_circle(cx, cy + r * 2, r * 2 - (int)(4 * S), (c >> 3) & 0x1f1f1f);
    for (int i = 0; i < 12; i++) {
        float a = i * 0.5236f + frame_no * 0.004f;
        gfx_thick_line((float)cx, (float)cy, cx + (float)m_cos(a) * r, cy + (float)m_sin(a) * r * 0.45f, 2, 0x606878);
    }
    for (int i = 0; i < 64; i++) {
        float a = i * 0.0982f + frame_no * 0.004f;
        gfx_rect((int)(cx + m_cos(a) * r), (int)(cy + m_sin(a) * r * 0.45f), (int)(3 * S) + 1, (int)(3 * S) + 1, c);
    }
    gfx_circle(cx, cy, (int)(8 * S), 0xd8dce8);
}

// ---------------------------------------------------------------- the market
static void market(void) {
    int sel = 0;
    char t[160];
    for (;;) {
        frame_no++;
        backdrop();
        draw_header("MARKET");
        int x0 = CW() * 2, y = LH * 4;
        T(x0, y, 0x8890a8, "GOOD");
        TR(x0 + 30 * CW(), y, 0x8890a8, "PRICE");
        TR(x0 + 40 * CW(), y, 0x8890a8, "IN HOLD");
        T(x0 + 44 * CW(), y, 0x8890a8, "NOTES");
        y += LH * 3 / 2;
        for (int i = 0; i < NG; i++, y += LH) {
            int p = price(g.at, i), ep = event_pct(g.at, i);
            if (i == sel) gfx_rect(x0 - CW() / 2, y - sc * 2, W - x0 * 2, LH - sc, 0x24406c);
            u32 c = p ? (i == sel ? 0xffffff : 0xd8dce8) : 0x606878;
            T(x0, y, c, goods[i].name);
            TR(x0 + 30 * CW(), y, ep > 100 ? 0x60ff80 : ep < 100 ? 0xff8060 : c, p ? sf(t, "%m", (i64)p) : "--");
            TR(x0 + 40 * CW(), y, c, g.cargo[i] ? sf(t, "%d", g.cargo[i]) : "");
            t[0] = 0;
            if (goods[i].illegal) scat(t, "CONTRABAND  ");
            if (goods[i].life) scat(t, g.cargo[i] ? sf(t + slen(t), "SPOILS: %d DAYS LEFT  ", goods[i].life - g.age[i] > 0 ? goods[i].life - g.age[i] : 0) : "SPOILS  ");
            if (ep > 100) scat(t, "SHORTAGE!");
            if (ep < 100) scat(t, "GLUT");
            T(x0 + 44 * CW(), y, goods[i].illegal ? 0xff8060 : 0xa8b0c4, t);
        }
        y += LH;
        T(x0, y, 0x8890a8, sf(t, "FREE BAYS %d", free_bays()));
        if (crates()) T(x0 + 16 * CW(), y, 0xffe060, sf(t, "(%d BAYS OF CONTRACT CRATES)", crates()));
        TC(W / 2, H - LH * 3 / 2, 0x8890a8, "UP/DOWN CHOOSE   B BUY   S SELL   A SELL ALL   ESC BACK");
        gfx_show();
        int k = wait_key(), p = price(g.at, sel);
        if (k == K_UP) sel = (sel + NG - 1) % NG;
        else if (k == K_DOWN) sel = (sel + 1) % NG;
        else if (is_mute(k)) {}
        else if (k == K_ESC || k == 'q' || k == 'Q') return;
        else if ((k == 'b' || k == 'B' || k == K_RIGHT || k == '\r') && p) {
            int can = (int)(g.credits / p);
            if (can > free_bays()) can = free_bays();
            if (can <= 0) { sound_play(S_NO); continue; }
            int n = how_many(sf(t, "BUY %s AT %m", goods[sel].name, (i64)p), can, can, 1, p);
            if (n > 0) {
                if (goods[sel].life) g.age[sel] = g.cargo[sel] ? g.age[sel] * g.cargo[sel] / (g.cargo[sel] + n) : 0;
                g.cargo[sel] += n; g.credits -= (i64)n * p;
                float d = g.drift[g.at][sel] * (1 + 0.004f * n);
                g.drift[g.at][sel] = d > 1.8f ? 1.8f : d;
                sound_play(S_BUY);
            }
        } else if ((k == 's' || k == 'S' || k == K_LEFT || k == 'a' || k == 'A') && p && g.cargo[sel]) {
            int n = (k == 'a' || k == 'A') ? g.cargo[sel] : how_many(sf(t, "SELL %s AT %m", goods[sel].name, (i64)p), g.cargo[sel], g.cargo[sel], 1, p);
            if (n > 0) {
                g.cargo[sel] -= n; g.credits += (i64)n * p;
                if (goods[sel].illegal) { g.smuggled += n; if (patrolled(g.at)) g.heat += n / 4; }
                float d = g.drift[g.at][sel] * (1 - 0.004f * n);
                g.drift[g.at][sel] = d < 0.45f ? 0.45f : d;
                sound_play(S_SELL);
            }
        } else if ((k == 's' || k == 'S' || k == 'a' || k == 'A' || k == K_LEFT) && g.cargo[sel] && !p) {
            sound_play(S_NO);
            say_box("NO BUYERS", 0xff8060, sf(t, "Nobody on %s will touch %s.", st_[g.at].name, goods[sel].name));
        }
    }
}

// ---------------------------------------------------------------- the shipyard
enum { U_BAYS, U_TANK, U_ARMOR, U_SHIELD, U_TWIN, U_RAIL, U_MISSILES, U_ENGINE, U_HIDDEN, U_FREIGHTER, U_RUNNER, NU };
// Which yards have it (bit 1 Ring 7, bit 2 Vela, bit 3 Blackmoor), its price now, or -1 if done.
static i64 upgrade_price(int u, int *yards, char *name) {
    switch (u) {
    case U_BAYS: *yards = 7; scpy(name, "Cargo bays +10"); return g.bays_up < 6 ? 3000LL * (g.bays_up + 1) : -1;
    case U_TANK: *yards = 3; scpy(name, "Fuel tank +4 days"); return g.tank_up < 4 ? 2000LL * (g.tank_up + 1) : -1;
    case U_ARMOR: *yards = 7; scpy(name, "Armor plating +25 hull"); return g.armor_up < 6 ? 2500LL * (g.armor_up + 1) : -1;
    case U_SHIELD: *yards = g.shield < 2 ? 3 : 2; scpy(name, "Deflector shield +1"); return g.shield < 4 ? 6000LL * (g.shield + 1) : -1;
    case U_TWIN: *yards = 6; scpy(name, "Twin blasters"); return g.gun < 1 ? 7000 : -1;
    case U_RAIL: *yards = 2; scpy(name, "Rail gun"); return g.gun < 2 ? 18000 : -1;
    case U_MISSILES: *yards = 7; scpy(name, "Missiles x4"); return g.missiles <= 8 ? 1200 : -1;
    case U_ENGINE: *yards = 6; scpy(name, "Engine tune-up +1"); return g.engine < 4 ? 5000LL * (g.engine + 1) : -1;
    case U_HIDDEN: *yards = 4; scpy(name, "Smuggling compartment (hides 10)"); return g.hidden ? -1 : 9000;
    case U_FREIGHTER: *yards = 3; scpy(name, "New ship: Freighter (50 bays)"); return g.ship == 1 ? -1 : classes[1].price - classes[g.ship].price / 2;
    case U_RUNNER: *yards = 2; scpy(name, "New ship: Blockade Runner (fast)"); return g.ship == 2 ? -1 : classes[2].price - classes[g.ship].price / 2;
    }
    return -1;
}
static void shipyard(void) {
    int sel = 0, bit = 1 << (st_[g.at].yard - 1);
    char t[160], name[60];
    for (;;) {
        int list[NU], n = 0;
        for (int u = 0; u < NU; u++) { int yards; upgrade_price(u, &yards, name); if (yards & bit) list[n++] = u; }
        frame_no++;
        backdrop();
        draw_header("SHIPYARD");
        int x0 = CW() * 2, y = LH * 4;
        T(x0, y, 0x8890a8, sf(t, "YOUR SHIP: %s.  GUNS: %s.  SHIELD %d.  ENGINES %d.  MISSILES %d.%s", classes[g.ship].name,
                             g.gun == 2 ? "RAIL GUN" : g.gun ? "TWIN BLASTERS" : "BLASTER", g.shield, g.engine, g.missiles, g.hidden ? "  SMUGGLING COMPARTMENT." : ""));
        y += LH * 2;
        for (int i = 0; i < n; i++, y += LH) {
            int yards;
            i64 p = upgrade_price(list[i], &yards, name);
            if (i == sel) gfx_rect(x0 - CW() / 2, y - sc * 2, W - x0 * 2, LH - sc, 0x24406c);
            u32 c = p < 0 ? 0x606878 : i == sel ? 0xffffff : 0xd8dce8;
            T(x0, y, c, name);
            TR(x0 + 52 * CW(), y, p < 0 ? 0x606878 : p > g.credits ? 0xff8060 : 0x60e080, p < 0 ? "SOLD OUT" : sf(t, "%m", p));
        }
        y += LH;
        if (st_[g.at].yard != 1) T(x0, y, 0x8890a8, "Different yards sell different things. Vela Yards has the most.");
        TC(W / 2, H - LH * 3 / 2, 0x8890a8, "UP/DOWN CHOOSE   ENTER BUY   ESC BACK");
        gfx_show();
        int k = wait_key();
        if (k == K_UP) sel = (sel + n - 1) % n;
        else if (k == K_DOWN) sel = (sel + 1) % n;
        else if (is_mute(k)) {}
        else if (k == K_ESC || k == 'q' || k == 'Q') return;
        else if (k == '\r' || k == '\n' || k == ' ') {
            int yards, u = list[sel];
            i64 p = upgrade_price(u, &yards, name);
            if (p < 0 || p > g.credits) { sound_play(S_NO); continue; }
            if ((u == U_FREIGHTER || u == U_RUNNER) && held() + crates() > classes[u == U_FREIGHTER ? 1 : 2].bays + 10 * g.bays_up) {
                say_box("TOO MUCH CARGO", 0xff8060, "Sell some cargo first: it won't fit in the new ship."); continue;
            }
            static const char *const yn[2] = { "Buy it", "Not now" };
            if (dialog(name, 0xffe080, sf(t, "That's %m. Buy it?%s", p, u == U_FREIGHTER || u == U_RUNNER ? " (Your old ship is traded in; your upgrades move over.)" : ""), yn, 2, 1)) continue;
            g.credits -= p;
            switch (u) {
            case U_BAYS: g.bays_up++; break;
            case U_TANK: g.tank_up++; g.fuel += 4; break;
            case U_ARMOR: g.armor_up++; g.hull += 25; break;
            case U_SHIELD: g.shield++; break;
            case U_TWIN: g.gun = 1; break;
            case U_RAIL: g.gun = 2; break;
            case U_MISSILES: g.missiles += 4; break;
            case U_ENGINE: g.engine++; break;
            case U_HIDDEN: g.hidden = 1; break;
            case U_FREIGHTER: case U_RUNNER: g.ship = u == U_FREIGHTER ? 1 : 2; g.hull = max_hull(); break;
            }
            sound_play(S_SELL);
        }
    }
}

// ---------------------------------------------------------------- the Comms Deck
static void make_offers(void) {
    if (g.offer_at == g.at && g.offer_day == g.day) return;
    g.offer_at = g.at; g.offer_day = g.day;
    for (int i = 0; i < 2; i++) {
        Contract *c = &g.offer[i];
        c->active = 0;
        if (rnd(100) < 25) continue;
        int dest = rnd(NS);
        if (dest == g.at || !core_ok(dest)) continue;
        c->active = 1; c->dest = dest;
        c->crates = 3 + rnd(8);
        c->due = g.day + dist[g.at][dest] + 2 + rnd(4);
        c->reward = (c->crates * (35 + rnd(20)) + 150) * dist[g.at][dest] + rnd(200);     // a side job, not a fortune
    }
}
static const char *const tips[] = {
    "A dockhand mutters: \"Pirates love the Blackmoor lanes. So do bargain hunters.\"",
    "A pilot at the next console: \"Halo Lab pays a fortune for alien relics. Don't ask where they come from.\"",
    "A mechanic wipes her hands: \"Shields soak up hits and storms. Worth every credit.\"",
    "A courier: \"The Core stations close their docks if your heat gets too high. Lay low a few days.\"",
    "A trader grumbles: \"Ration packs spoil in two weeks. Antimatter's worse. Don't hoard them.\"",
    "Old spacer: \"Your grandmother? Best pilot I ever flew with. Vex never forgave her for that.\"",
    "A cargo boss: \"Dorn Mine digs up rare ore by the ton. Everyone else pays top price for it.\"",
    "A navigator: \"Vela Yards has the best ships in the sector. Rail guns, too.\"",
    "A news drone: \"Prices drift every day. A glut never lasts, and neither does a shortage.\"",
    "A smuggler winks: \"Blackmoor fits smuggling compartments. The patrols never look behind the bulkhead.\"",
    "A tanker pilot: \"Fuel's dirt cheap at Deepwell. They skim it right out of the gas giant.\"",
    "An ice cutter: \"Frostholm practically gives water away. Tessel Rock and Dorn Mine pay triple for it.\"",
    "A nurse on shore leave: \"Mercy never has enough medical kits.\"",
    "A refinery hand: \"Cinder makes antimatter. Get it somewhere quick, before the cells go bad.\"",
    "A scrapper: \"Rustbelt sells machine parts for nothing. No patrols out there, either.\"",
    "An astronomer: \"Polaris pays well for AI cores. Their computers are always hungry.\"",
    "A banker: \"Aurum's vaults are full of credits, and its people pay a fortune for rare ore.\"",
};
static void comms(void) {
    make_offers();
    int sel = 0;
    char t[200];
    int tip = (g.day * 7 + g.at * 3) % (int)(sizeof tips / sizeof *tips);
    for (;;) {
        frame_no++;
        backdrop();
        draw_header("COMMS DECK");
        int x0 = CW() * 2, y = LH * 4, chars = (W - x0 * 2) / CW();
        T(x0, y, 0xffe080, "SECTOR NEWS"); y += LH * 3 / 2;
        int any = 0;
        for (int i = 0; i < NEV; i++) {
            Event *e = &g.ev[i];
            if (!e->pct || e->fake || g.day < e->start) continue;
            any = 1;
            if (e->pct > 100) y = wrap(x0, y, chars, 0x60ff80, e->good == MEDKITS ? sf(t, "Fever outbreak on %s: medical kits sell for %d times the usual price.", st_[e->st].name, e->pct / 100)
                                                                 : sf(t, "%s shortage on %s! Prices are soaring.", goods[e->good].name, st_[e->st].name), 1);
            else y = wrap(x0, y, chars, 0xff9070, sf(t, "%s glut on %s: prices have crashed.", goods[e->good].name, st_[e->st].name), 1);
        }
        if (!any) y = wrap(x0, y, chars, 0x8890a8, "Quiet day. Nothing unusual in the markets.", 1);
        y += LH / 2;
        T(x0, y, 0xffe080, "RUMOURS"); y += LH * 3 / 2;
        any = 0;
        for (int i = 0; i < NEV; i++) {
            Event *e = &g.ev[i];
            if (!e->pct || g.day >= e->start || (i + g.at) % 3 == 0) continue;            // not everyone hears everything
            any = 1;
            y = wrap(x0, y, chars, 0xa8b0c4, e->pct > 100 ? sf(t, "Word is %s will be scarce on %s soon.", goods[e->good].name, st_[e->st].name)
                                                          : sf(t, "Word is %s will flood the market on %s soon.", goods[e->good].name, st_[e->st].name), 1);
        }
        if (!any) y = wrap(x0, y, chars, 0x8890a8, "Nobody's talking today.", 1);
        y = wrap(x0, y + LH / 2, chars, 0x8890a8, tips[tip], 1) + LH / 2;
        T(x0, y, 0xffe080, "CONTRACTS (DELIVER SEALED CRATES)"); y += LH * 3 / 2;
        for (int j = 0; j < 2; j++)
            if (g.job[j].active) { T(x0, y, 0x60e080, sf(t, "ACCEPTED: %d crates to %s by day %d for %m", g.job[j].crates, st_[g.job[j].dest].name, g.job[j].due, (i64)g.job[j].reward)); y += LH; }
        int n = 0;
        for (int i = 0; i < 2; i++) {
            Contract *c = &g.offer[i];
            if (!c->active) continue;
            if (n == sel) gfx_rect(x0 - CW() / 2, y - sc * 2, W - x0 * 2, LH - sc, 0x24406c);
            T(x0, y, n == sel ? 0xffffff : 0xd8dce8, sf(t, "OFFER: %d crates to %s by day %d for %m", c->crates, st_[c->dest].name, c->due, (i64)c->reward));
            y += LH; n++;
        }
        if (!n) { T(x0, y, 0x8890a8, "No contracts on offer here today."); y += LH; }
        TC(W / 2, H - LH * 3 / 2, 0x8890a8, n ? "UP/DOWN CHOOSE   ENTER ACCEPT   ESC BACK" : "ESC BACK");
        gfx_show();
        int k = wait_key();
        if (k == K_UP && n) sel = (sel + n - 1) % n;
        else if (k == K_DOWN && n) sel = (sel + 1) % n;
        else if (is_mute(k)) {}
        else if (k == K_ESC || k == 'q' || k == 'Q') return;
        else if ((k == '\r' || k == '\n' || k == ' ') && n) {
            int idx = -1;
            for (int i = 0, m = 0; i < 2; i++) if (g.offer[i].active && m++ == sel) idx = i;
            Contract *c = &g.offer[idx];
            int slot = !g.job[0].active ? 0 : !g.job[1].active ? 1 : -1;
            if (slot < 0) { sound_play(S_NO); say_box("TOO BUSY", 0xff8060, "You can carry two contracts at a time."); continue; }
            if (c->crates > free_bays()) { sound_play(S_NO); say_box("NO ROOM", 0xff8060, "The crates won't fit in your hold."); continue; }
            g.job[slot] = *c; c->active = 0; sel = 0;
            sound_play(S_BUY);
        }
    }
}

// ---------------------------------------------------------------- arriving and the dock menu
static void story_goal_done(void) {
    char t[400];
    sound_play(S_GOAL);
    if (g.goal == 1) say_box("PAID IN FULL", 0xffe060, "The Trust's clerk stamps your file PAID IN FULL. The Second Wind is yours, free and clear.\n\nNext step: a Core license, so you can trade at Corvane Prime, Vela Yards and Aurum. The license office on Ring 7 wants two delivered contracts and $8,000.");
    if (g.goal == 2) say_box("CORE LICENSE", 0xffe060, sf(t, "The license comes through: the Core stations are open to you now, with the richest markets and the best shipyard in the sector.\n\nAnd Ring 7's owners have named their price: %m. Grandma's dream is within reach.", g.ring_price));
}
static void arrive(void) {
    char t[300];
    sound_play(S_DOCK);
    for (int j = 0; j < 2; j++)
        if (g.job[j].active && g.job[j].dest == g.at) {
            g.job[j].active = 0;
            g.credits += g.job[j].reward; g.delivered++; g.rep++;
            log_add(sf(t, "Contract delivered: %d crates. %m paid.", g.job[j].crates, (i64)g.job[j].reward));
        }
    if (g.debt > 0 && g.day > g.deadline / 2 && rnd(100) < 20 && g.credits > 1000) {
        i64 c = g.credits / 10;
        g.credits -= c; g.debt -= c;
        if (g.debt < 0) { g.credits -= g.debt; g.debt = 0; }
        log_add(sf(t, "Trust collectors were waiting at the dock. They took %m toward your debt.", c));
    }
    if (logbuf[0]) say_box("SHIP'S LOG", 0x60a0ff, logbuf);
    logbuf[0] = 0;
    if (g.debt == 0 && g.goal == 0) { g.goal = 1; story_goal_done(); }
}
static void pay_trust(void) {
    char t[160];
    if (g.debt <= 0) { say_box("THE TRUST", 0x60e080, "You owe the Trust nothing. It feels good."); return; }
    i64 most = g.credits < g.debt ? g.credits : g.debt;
    if (most <= 0) { sound_play(S_NO); say_box("THE TRUST", 0xff8060, "You have nothing to pay with."); return; }
    int n = how_many(sf(t, "PAY THE TRUST (YOU OWE %m)", g.debt), (int)most, (int)most, 100, 1);
    if (n <= 0) return;
    g.credits -= n; g.debt -= n;
    sound_play(S_SELL);
    if (g.debt <= 0) { g.debt = 0; if (g.goal == 0) { g.goal = 1; story_goal_done(); } }
}
// The dock. Returns 0 when the run is over (or the player quit to the title).
static int dock(void) {
    arrive();
    save_game();
    int sel = 0;
    char t[200];
    for (;;) {
        if (g.ended) return 0;
        const char *items[10]; int ids[10], n = 0;
        enum { M_MARKET, M_FUEL, M_REPAIR, M_YARD, M_COMMS, M_TRUST, M_LICENSE, M_BUYRING, M_LAUNCH, M_QUIT };
        ids[n] = M_MARKET; items[n++] = "Market";
        ids[n] = M_FUEL; items[n++] = "Refuel";
        ids[n] = M_REPAIR; items[n++] = "Repair the hull";
        if (st_[g.at].yard) { ids[n] = M_YARD; items[n++] = "Shipyard"; }
        ids[n] = M_COMMS; items[n++] = "Comms Deck: news, rumours, contracts";
        if (g.debt > 0) { ids[n] = M_TRUST; items[n++] = "Trust office: pay your debt"; }
        if (g.at == RING7 && g.goal == 1) { ids[n] = M_LICENSE; items[n++] = "License office"; }
        if (g.at == RING7 && g.goal == 2) { ids[n] = M_BUYRING; items[n++] = "Buy Ring 7"; }
        ids[n] = M_LAUNCH; items[n++] = "Launch: the sector map";
        ids[n] = M_QUIT; items[n++] = "Save and quit";
        if (sel >= n) sel = n - 1;
        frame_no++;
        backdrop();
        draw_header(st_[g.at].kind);
        station_art(W * 3 / 4, H / 2 - LH * 2, (int)(110 * S));
        int x0 = CW() * 2, y = LH * 4;
        T(x0, y, 0xffe080, goal_text(t)); y += LH;
        if (g.goal == 0 && g.deadline - g.day <= 5) { T(x0, y, (frame_no / 10) % 2 ? 0xff4040 : 0xffa040, "THE TRUST WANTS ITS MONEY SOON!"); }
        y += LH * 3 / 2;
        for (int i = 0; i < n; i++, y += LH * 3 / 2) {
            if (i == sel) gfx_rect(x0 - CW() / 2, y - sc * 3, 40 * CW(), LH + sc, 0x24406c);
            T(x0, y, i == sel ? 0xffffff : 0xa8b0c4, items[i]);
        }
        y += LH;
        if (g.job[0].active || g.job[1].active) {
            for (int j = 0; j < 2; j++) if (g.job[j].active) { T(x0, y, 0xffe060, sf(t, "Contract: %d crates to %s by day %d", g.job[j].crates, st_[g.job[j].dest].name, g.job[j].due)); y += LH; }
        }
        TC(W / 2, H - LH * 3 / 2, 0x8890a8, "UP/DOWN CHOOSE   ENTER GO   M SOUND");
        gfx_show();
        int k = pollkey();
        if (k < 0) { wait_frame(40); continue; }
        if (k == K_UP) { sel = (sel + n - 1) % n; continue; }
        if (k == K_DOWN) { sel = (sel + 1) % n; continue; }
        if (is_mute(k)) continue;
        if (k == K_ESC || k == 'q' || k == 'Q') { sel = n - 1; continue; }
        if (k != '\r' && k != '\n' && k != ' ') continue;
        switch (ids[sel]) {
        case M_MARKET: market(); break;
        case M_FUEL: {
            int p = fuel_price(g.at), need = max_fuel() - g.fuel, can = (int)(g.credits / p);
            if (!need) { say_box("REFUEL", 0x60a0ff, "The tanks are already full."); break; }
            if (can <= 0) { sound_play(S_NO); say_box("REFUEL", 0xff8060, "You can't afford any fuel."); break; }
            int v = how_many(sf(t, "BUY FUEL AT %m A DAY", (i64)p), need < can ? need : can, need < can ? need : can, 1, p);
            if (v > 0) { g.fuel += v; g.credits -= (i64)v * p; sound_play(S_BUY); }
            break;
        }
        case M_REPAIR: {
            int need = max_hull() - g.hull, p = 25;
            if (!need) { say_box("REPAIRS", 0x60a0ff, "The hull is in perfect shape."); break; }
            int can = (int)(g.credits / p);
            if (can <= 0) { sound_play(S_NO); say_box("REPAIRS", 0xff8060, "You can't afford repairs."); break; }
            int v = how_many("REPAIR HOW MUCH HULL? ($25 A POINT)", need < can ? need : can, need < can ? need : can, 1, p);
            if (v > 0) { g.hull += v; g.credits -= (i64)v * p; sound_play(S_BUY); }
            break;
        }
        case M_YARD: shipyard(); break;
        case M_COMMS: comms(); break;
        case M_TRUST: pay_trust(); break;
        case M_LICENSE: {
            if (g.delivered < 2) { say_box("LICENSE OFFICE", 0xffe080, sf(t, "\"Two delivered contracts first, pilot. We need to know you're reliable.\" You have %d.", g.delivered)); break; }
            static const char *const yn[2] = { "Pay $8,000", "Not now" };
            if (dialog("LICENSE OFFICE", 0xffe080, "\"Your record checks out. The Core license fee is $8,000.\"", yn, 2, 1)) break;
            if (g.credits < 8000) { sound_play(S_NO); say_box("LICENSE OFFICE", 0xff8060, "\"Come back when you can pay.\""); break; }
            g.credits -= 8000; g.goal = 2;
            story_goal_done();
            break;
        }
        case M_BUYRING: {
            if (g.credits < g.ring_price) { say_box("RING 7", 0xffe080, sf(t, "The owners want %m. You have %m. Keep hauling!", g.ring_price, g.credits)); break; }
            static const char *const yn[2] = { "Buy Ring 7!", "Not yet" };
            if (dialog("RING 7", 0xffe060, sf(t, "The owners slide the deed across the table. %m and Docking Ring 7 is yours.", g.ring_price), yn, 2, 1)) break;
            g.credits -= g.ring_price; g.goal = 3;
            ending(END_RING);
            return 0;
        }
        case M_LAUNCH: {
            int near_fuel = 99;
            for (int i = 0; i < NL; i++) if ((lanes[i].a == g.at || lanes[i].b == g.at) && lanes[i].days < near_fuel) near_fuel = lanes[i].days;
            if (g.fuel < near_fuel && g.credits < fuel_price(g.at) * (near_fuel - g.fuel) && !held()) { ending(END_STRANDED); return 0; }
            int r = map_screen();
            if (!r) break;
            if (g.ended) return 0;
            if (g.day >= LENGTH_DAYS[g.length]) { ending(END_TIME); return 0; }
            return 1;
        }
        case M_QUIT: {
            static const char *const o[3] = { "Save and quit to the title", "Retire now (end this run)", "Back to the dock" };
            int c = dialog("LEAVING?", 0xffe080, sf(t, "Your run is saved in slot %d every time you dock.", slot), o, 3, 2);
            if (c == 0) { save_game(); return 0; }
            if (c == 1) { ending(END_RETIRED); return 0; }
            break;
        }
        }
    }
}

// ================================================================ a new run, and the title
static void new_game(int length, int diff) {
    memset(&g, 0, sizeof g);
    g.version = SAVE_VERSION;
    g.length = length; g.diff = diff;
    g.day = 1; g.at = RING7;
    static const int debt[3] = { 6000, 10000, 18000 }, ring[3] = { 90000, 150000, 220000 };
    g.credits = 2500; g.debt = debt[diff];
    g.deadline = LENGTH_DAYS[length] / 2;
    g.ring_price = (i64)ring[diff] * LENGTH_DAYS[length] / 60;
    g.hull = max_hull(); g.fuel = max_fuel(); g.missiles = 2;
    for (int s = 0; s < NS; s++) for (int i = 0; i < NG; i++) g.drift[s][i] = 0.8f + rnd(41) / 100.0f;
    for (int i = 0; i < 3; i++) new_event();
}
static void play(void) {
    while (dock() == 1);
}

// The ten slots. new_run: pick one for a new run (asking before writing over a run);
// otherwise pick a run to carry on (Delete or d deletes one). Returns the slot, or 0.
static Game slots[NSLOT + 1];
static int pick_slot(int new_run) {
    int used[NSLOT + 1], sel = 1;
    for (int i = 1; i <= NSLOT; i++) used[i] = read_slot(i, &slots[i]);
    if (new_run) { while (sel < NSLOT && used[sel]) sel++; if (used[sel]) sel = 1; }
    else { while (sel < NSLOT && !used[sel]) sel++; }
    char t[200];
    for (;;) {
        frame_no++;
        backdrop();
        gfx_text_center(W / 2, LH * 2, sc * 2, 0xffe060, new_run ? "CHOOSE A SLOT FOR THE NEW RUN" : "LOAD A RUN");
        int x0 = W / 10, w = W - 2 * x0, y = LH * 5;
        for (int i = 1; i <= NSLOT; i++, y += LH * 5 / 2) {
            Game *s = &slots[i];
            if (i == sel) gfx_rect(x0 - CW(), y - sc * 3, w + 2 * CW(), LH * 2 + sc, 0x24406c);
            T(x0, y, i == sel ? 0xffffff : 0xa8b0c4, sf(t, "%d.", i));
            if (!used[i]) { T(x0 + 4 * CW(), y, 0x606878, "EMPTY"); continue; }
            T(x0 + 4 * CW(), y, i == sel ? 0xffffff : 0xd8dce8,
              sf(t, "DAY %d OF %d   %m   AT %s", s->day, LENGTH_DAYS[s->length % 3], s->credits, st_[s->at % NS].name));
            TR(x0 + w, y, 0x8890a8, sf(t, "%s, %s", DIFF_NAME[s->diff % 3], s->length == 0 ? "SHORT" : s->length == 1 ? "STANDARD" : "LONG"));
            T(x0 + 4 * CW(), y + LH, 0x8890a8, s->goal == 0 ? sf(t, "PAYING OFF THE TRUST: %m LEFT", s->debt) :
                                                  s->goal == 1 ? "WORKING ON A CORE LICENSE" : sf(t, "SAVING UP FOR RING 7 (%m)", s->ring_price));
        }
        TC(W / 2, H - LH * 3 / 2, 0x8890a8, new_run ? "UP/DOWN CHOOSE   ENTER USE THIS SLOT   ESC BACK"
                                                    : "UP/DOWN CHOOSE   ENTER LOAD   D DELETE   ESC BACK");
        gfx_show();
        int k = wait_key();
        if (k == K_UP) sel = sel == 1 ? NSLOT : sel - 1;
        else if (k == K_DOWN) sel = sel == NSLOT ? 1 : sel + 1;
        else if (k >= '1' && k <= '9') sel = k - '0';
        else if (k == '0') sel = 10;
        else if (is_mute(k)) {}
        else if (k == K_ESC || k == 'q' || k == 'Q') return 0;
        else if ((k == K_DEL || k == 'd' || k == 'D') && !new_run && used[sel]) {
            static const char *const yn[2] = { "Keep it", "Delete it" };
            if (dialog("DELETE THIS RUN?", 0xff8060, sf(t, "Slot %d will be empty again. This can't be undone.", sel), yn, 2, 0) == 1) { forget_slot(sel); used[sel] = 0; }
        } else if (k == '\r' || k == '\n' || k == ' ') {
            if (new_run && used[sel]) {
                static const char *const yn[2] = { "Keep that run", "Write over it" };
                if (dialog("SLOT IN USE", 0xffa040, sf(t, "Slot %d has a run on day %d. Start the new run there anyway?", sel, slots[sel].day), yn, 2, 0) != 1) continue;
            }
            if (!new_run && !used[sel]) { sound_play(S_NO); continue; }
            if (!new_run) g = slots[sel];
            slot = sel;
            return sel;
        }
    }
}
static int setup(void) {
    int row = 0, length = 1, diff = 1;
    for (;;) {
        frame_no++;
        backdrop();
        gfx_text_center(W / 2, H / 6, sc * 3, 0xffe060, "NEW RUN");
        char t[80];
        int y = H / 6 + LH * 4;
        static const char *const lab[2] = { "LENGTH", "DIFFICULTY" };
        for (int r = 0; r < 2; r++, y += LH * 2) {
            const char *v = r == 0 ? LENGTH_NAME[length] : DIFF_NAME[diff];
            TC(W / 2, y, r == row ? 0xffffff : 0x8890a8, sf(t, r == row ? "%s:  < %s >" : "%s:    %s  ", lab[r], v));
        }
        y += LH;
        static const char *const dd[3] = { "Small debt, slow interest, softer pirates.", "The way it's meant to be played.", "Big debt, fast interest, tough pirates, pricey Ring 7." };
        TC(W / 2, y, 0xa8b0c4, dd[diff]);
        TC(W / 2, y + LH * 3, 0x8890a8, "UP/DOWN CHOOSE   LEFT/RIGHT CHANGE   ENTER START   ESC BACK");
        gfx_show();
        int k = wait_key();
        if (k == K_UP || k == K_DOWN) row ^= 1;
        else if (k == K_LEFT || k == K_RIGHT) {
            int d = k == K_LEFT ? 2 : 1;
            if (row == 0) length = (length + d) % 3; else diff = (diff + d) % 3;
        } else if (k == '\r' || k == '\n' || k == ' ') break;
        else if (k == K_ESC || k == 'q' || k == 'Q') return 0;
    }
    new_game(length, diff);
    char body[900];
    sf(body, "Your grandmother ran the best little cargo line in the sector. When she passed, she left you two things: her old freighter, the Second Wind, and her debt to the Corvane Trust.\n\n"
             "The Trust wants %m within %d days, and the debt grows every day you don't pay. Miss the deadline and they take the ship.\n\n"
             "But Grandma always had a bigger dream. Docking Ring 7, the busy little station where she started out, is up for sale. Raise the capital, %m, and it's yours.\n\n"
             "Buy low. Sell high. Watch out for pirates... especially Captain Vex.",
       g.debt, g.deadline, g.ring_price);
    say_box("SPACECAP", 0xffe060, body);
    return 1;
}
static void scores(void) {
    best_load();
    for (;;) {
        frame_no++;
        backdrop();
        gfx_text_center(W / 2, H / 8, sc * 3, 0xffe060, "BEST RUNS");
        int y = H / 8 + LH * 4;
        char t[120];
        if (!best[0].title[0]) TC(W / 2, y, 0x8890a8, "No runs yet. Go make some money!");
        for (int i = 0; i < NBEST && best[i].title[0]; i++, y += LH * 3 / 2)
            TC(W / 2, y, i ? 0xd8dce8 : 0xffffff, sf(t, "%d. %m   %s   (%s, %s)", i + 1, best[i].score, best[i].title,
                                                     LENGTH_NAME[best[i].length % 3], DIFF_NAME[best[i].diff % 3]));
        TC(W / 2, H - LH * 2, 0x8890a8, "ANY KEY BACK");
        gfx_show();
        int k = pollkey();
        if (k >= 0 && !is_mute(k)) return;
        wait_frame(40);
    }
}
static int title(void) {
    int saved = -1;
    for (;;) {
        if (saved < 0) { saved = 0; for (int i = 1; i <= NSLOT; i++) saved |= read_slot(i, &slots[i]); }
        frame_no++;
        backdrop();
        int y = H / 5;
        gfx_text_center(W / 2, y, sc * 5, 0xffe060, "SPACECAP");
        TC(W / 2, y + sc * 45, 0xa8c8ff, "SPACE CAPITAL: A TRADING GAME");
        arrow(W / 2.0f + (float)m_sin(frame_no * 0.03f) * W / 4, y + sc * 70.0f, 0, 14 * S, 0x40e0e0, 0x208890);
        y += sc * 95;
        TC(W / 2, y, 0xffffff, "N  NEW RUN"); y += LH * 3 / 2;
        TC(W / 2, y, saved ? 0xffffff : 0x505868, "L  LOAD A RUN"); y += LH * 3 / 2;
        TC(W / 2, y, 0xffffff, "B  BEST RUNS"); y += LH * 3 / 2;
        TC(W / 2, y, 0xffffff, "Q  QUIT");
        gfx_show();
        int k = pollkey();
        if (k < 0) { wait_frame(30); continue; }
        if (k == 'n' || k == 'N' || ((k == '\r' || k == ' ') && !saved)) { if (pick_slot(1) && setup()) play(); saved = -1; }
        else if ((k == 'l' || k == 'L' || k == 'c' || k == 'C' || k == '\r' || k == ' ') && saved) { if (pick_slot(0)) play(); saved = -1; }
        else if (k == 'b' || k == 'B') scores();
#ifdef SPACECAP_TEST
        else if (k == 'f' || k == 'v') { new_game(1, 1); g.missiles = 4; g.shield = 1; fight(k == 'v' ? 2 : 0, 3); }   // (make TEST=-DSPACECAP_TEST)
#endif
        else if (is_mute(k)) {}
        else if (is_quit(k)) return 0;
    }
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!gfx_start(&W, &H)) { print("spacecap: this screen has no pixel graphics\n"); return 1; }
    S = H / 600.0f;
    sc = H >= 760 ? 3 : 2;
    if (W < 132 * 6 * sc) sc = 2;                // a narrow screen: smaller text
    LH = 10 * sc;
    for (int a = 0; a < NS; a++) for (int b = 0; b < NS; b++) dist[a][b] = a == b ? 0 : 999;
    for (int i = 0; i < NL; i++) dist[lanes[i].a][lanes[i].b] = dist[lanes[i].b][lanes[i].a] = lanes[i].days;
    for (int k = 0; k < NS; k++) for (int a = 0; a < NS; a++) for (int b = 0; b < NS; b++)
        if (dist[a][k] + dist[k][b] < dist[a][b]) dist[a][b] = dist[a][k] + dist[k][b];
    stars_make();
    title();
    sound_stop();
    gfx_end();
    return 0;
}

// calc: a calculator with the modes of a modern desktop one.
//
//   Standard      + - × ÷ in the order they're typed, %, 1/x, x², √x, memory, history
//   Scientific    the usual order (× before +), brackets, powers and roots, logs, n!, trig in
//                 degrees, radians or gradians (with inverse and hyperbolic), F-E, exp, mod
//   Graphing      up to five y = ... curves; move around, zoom, trace along a curve
//   Programmer    whole numbers in HEX, DEC, OCT and BIN at once; QWORD to BYTE; AND OR XOR
//                 NOT NAND NOR, shifts (arithmetic, logical, rotate); a keypad of the 64 bits
//   Date          the time between two dates, or a date plus or minus years, months and days
//   Converters    volume, length, weight, temperature, energy, area, speed, time, power, data,
//                 pressure, angle (no currency: TryonOS has no network)
//
// Tab opens the list of modes (Alt+1 to Alt+5 go straight to the first five), F1 shows the
// keys for this mode. The arrows and Space press the buttons on the screen; the keys are the
// same as the well-known desktop calculator's (Esc C, Del CE, F9 ±, r 1/x, q x², @ √x ...).
// Esc on a clear calculator, or Ctrl+C, quits. The mode is remembered in /home/.calc.
#include "../games/game.h"

ABOUT("", "a calculator: standard, scientific, programmer, graphing, dates, unit converters (Tab: modes)")

#define PI 3.14159265358979323846
#define LN10 2.30258509299404568402

static u32 *pic;
static int W, H;
static float S;
static int sc(float v) { return (int)(v * S + 0.5f); }
static int quit, esc_ready;                    // esc_ready: Esc again quits

// ---------------------------------------------------------------- colours
#define C_BG    0x202020
#define C_PANEL 0x282828
#define C_NUM   0x3b3b3b
#define C_FN    0x2f2f2f
#define C_ACC   0x4cc2ff
#define C_TEXT  0xffffff
#define C_DIM   0x9d9d9d
#define C_OFF   0x5c5c5c
#define C_LINE  0x3a3a3a
static const u32 curve_col[5] = { 0x4cc2ff, 0xff6b6b, 0x6bdc6b, 0xffc84a, 0xc78bff };

// ---------------------------------------------------------------- text: the 5x7 font, and a few signs of our own
// (×, ÷, √, π, small raised 2 3 x y and -1, ...: bytes 0x80 and up in strings)
static const char *const xsrc[] = {               // 7 rows of 5, top to bottom
    "..... #...# .#.#. ..#.. .#.#. #...# .....",   // 80 ×
    "..... ..#.. ..... ##### ..... ..#.. .....",   // 81 ÷
    ".##.. #..#. ..#.. .#... ####. ..... .....",   // 82 ²
    "###.. ...#. .##.. ...#. ###.. ..... .....",   // 83 ³
    "..### ..#.. ..#.. ..#.. #.#.. .##.. ..#..",   // 84 √
    "..... ##### .#.#. .#.#. .#.#. .#..# .....",   // 85 π
    "#.#.. #.#.. .##.. ..#.. ##... ..... .....",   // 86 ʸ
    "..... #.#.. .#... #.#.. ..... ..... .....",   // 87 ˣ
    "...#. ..##. ##.#. ...#. ...#. ..... .....",   // 88 ⁻¹
    "..... ..... ..... #.#.. .##.. ..#.. ##...",   // 89 ᵧ
    "..... ..#.. .#... ##### .#... ..#.. .....",   // 8a ←
    "..#.. ..#.. ##### ..#.. ..#.. ..... #####",   // 8b ±
    "#.... #.... #.... #.... #.... ###.. .....",   // 8c ⌊
    "....# ....# ....# ....# ....# ..### .....",   // 8d ⌋
    "###.. #.... #.... #.... #.... #.... .....",   // 8e ⌈
    "..### ....# ....# ....# ....# ....# .....",   // 8f ⌉
    ".##.. #..#. #..#. .##.. ..... ..... .....",   // 90 °
    "..... ..#.. ...#. ##### ...#. ..#.. .....",   // 91 →
    "..... ..... ##### .###. ..#.. ..... .....",   // 92 ▾
    "#.... ##... ###.. ####. ###.. ##... #....",   // 93 ▸
    "....# ...## ..### .#### ..### ...## ....#",   // 94 ◂
    "..... .#..# #.##. ..... .#..# #.##. .....",   // 95 ≈
    "..... ##### ..... ##### ..... ##### .....",   // 96 ≡
};
#define NX (int)(sizeof xsrc / sizeof xsrc[0])
static u8 xglyph[NX][7];
static void glyph_init(void) {
    for (int i = 0; i < NX; i++)
        for (int r = 0; r < 7; r++) {
            u8 b = 0;
            for (int k = 0; k < 5; k++) if (xsrc[i][r * 6 + k] == '#') b |= (u8)(16 >> k);
            xglyph[i][r] = b;
        }
}
static const u8 *glyph(int c) {
    c &= 255;
    if (c >= 0x80 && c < 0x80 + NX) return xglyph[c - 0x80];
    return gfx_glyph(c);
}
static int tw(const char *s, int z) { int n = slen(s); return n ? (n * 6 - 1) * z : 0; }
static void text(int x, int y, int z, u32 col, const char *s) {
    for (; *s; s++, x += 6 * z) {
        const u8 *g = glyph((u8)*s);
        if (!g) continue;
        for (int r = 0; r < 7; r++)
            for (int k = 0; k < 5; k++)
                if (g[r] & (16 >> k)) gfx_rect(x + k * z, y + r * z, z, z, col);
    }
}
static void text_r(int xr, int y, int z, u32 col, const char *s) { text(xr - tw(s, z), y, z, col, s); }
static void text_c(int cx, int y, int z, u32 col, const char *s) { text(cx - tw(s, z) / 2, y, z, col, s); }
// Right-aligned in at most maxw pixels: the start is cut off ("..") if it doesn't fit.
static void text_rfit(int xr, int y, int z, u32 col, const char *s, int maxw) {
    int n = slen(s), fit = (maxw + z) / (6 * z);
    if (n <= fit) { text_r(xr, y, z, col, s); return; }
    char t[300];
    scpy(t, "..");
    if (fit > 2) scat(t, s + n - (fit - 2));
    text_r(xr, y, z, col, t);
}
static void rrect(int x, int y, int w, int h, int r, u32 c) {     // a box with round corners
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    gfx_rect(x + r, y, w - 2 * r, h, c);
    gfx_rect(x, y + r, w, h - 2 * r, c);
    gfx_circle(x + r, y + r, r, c); gfx_circle(x + w - 1 - r, y + r, r, c);
    gfx_circle(x + r, y + h - 1 - r, r, c); gfx_circle(x + w - 1 - r, y + h - 1 - r, r, c);
}
static void frame(int x, int y, int w, int h, int t, u32 c) {
    gfx_rect(x, y, w, t, c); gfx_rect(x, y + h - t, w, t, c);
    gfx_rect(x, y, t, h, c); gfx_rect(x + w - t, y, t, h, c);
}

// ---------------------------------------------------------------- numbers to text
static double p10(int k) {                     // 10^k, exact up to 10^22
    static const double t[23] = { 1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12,
        1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22 };
    if (k < 0) return 1 / p10(-k);
    double r = 1;
    while (k > 22) { r *= 1e22; k -= 22; }
    return r * t[k];
}
static void utoa_g(u64 n, char *o, int group) {          // 1234567 -> "1,234,567"
    char t[32]; int k = 0, d = 0;
    do { if (group && d && d % 3 == 0) t[k++] = ','; t[k++] = (char)('0' + n % 10); n /= 10; d++; } while (n);
    while (k) *o++ = t[--k];
    *o = 0;
}
static void itoa_s(i64 v, char *o) { if (v < 0) { *o++ = '-'; v = -v; } utoa_g((u64)v, o, 0); }
// A number to show: sig significant digits (rounding hides the last binary bits: 0.1 + 0.2 is
// 0.3), grouped with commas, in e notation when it's very big or small, or always if fe.
static void fmt_g(double v, char *out, int sig, int group, int fe) {
    char *o = out;
    if (v != v) { scpy(out, "Invalid input"); return; }
    if (v > 1.7976931348623157e308 || v < -1.7976931348623157e308) { scpy(out, "Overflow"); return; }
    if (v == 0) { scpy(out, fe ? "0.e+0" : "0"); return; }
    if (v < 0) { *o++ = '-'; v = -v; }
    if (!fe && sig >= 15 && v < 1e16 && v == m_floor(v)) { utoa_g((u64)v, o, group); return; }
    int e = (int)m_floor(m_log(v) / LN10);
    double lo = p10(sig - 1), hi = p10(sig);
    u64 m = 0;
    for (int tries = 0; tries < 6; tries++) {
        double s = sig - 1 - e >= 0 ? v * p10(sig - 1 - e) : v / p10(e - (sig - 1));
        double r = m_floor(s + 0.5);
        if (r >= hi) { e++; continue; }
        if (r < lo) { e--; continue; }
        m = (u64)r;
        break;
    }
    char d[24];
    int nd = sig;
    for (int i = sig - 1; i >= 0; i--) { d[i] = (char)('0' + m % 10); m /= 10; }
    while (nd > 1 && d[nd - 1] == '0') nd--;
    int small = sig >= 15 ? 17 : sig + 4;
    if (fe || e >= (sig >= 15 ? 16 : sig + 3) || (e < 0 && -e + nd > small)) {
        *o++ = d[0];
        *o++ = '.';
        for (int i = 1; i < nd; i++) *o++ = d[i];
        if (nd == 1 && !fe) o--;
        *o++ = 'e';
        *o++ = e < 0 ? '-' : '+';
        itoa_s(e < 0 ? -e : e, o);
        return;
    }
    if (e >= 0) {
        for (int i = 0; i <= e; i++) {
            if (group && i && (e + 1 - i) % 3 == 0) *o++ = ',';
            *o++ = i < nd ? d[i] : '0';
        }
        if (nd > e + 1) { *o++ = '.'; for (int i = e + 1; i < nd; i++) *o++ = d[i]; }
    } else {
        *o++ = '0'; *o++ = '.';
        for (int i = 0; i < -e - 1; i++) *o++ = '0';
        for (int i = 0; i < nd; i++) *o++ = d[i];
    }
    *o = 0;
}
static void fmt(double v, char *out) { fmt_g(v, out, 15, 1, 0); }

// ---------------------------------------------------------------- maths (more digits than lib's, for a calculator)
static void sincos_(double x, double *s, double *c) {
    double k = m_floor(x / (PI / 2) + 0.5);
    double r = x - k * 1.57079632673412561417 - k * 6.07710050650619224932e-11;
    double r2 = r * r, ts = r, ss = r, tc = 1, cc = 1;
    for (int i = 1; i < 14; i++) {
        ts *= -r2 / ((2 * i) * (2 * i + 1)); ss += ts;
        tc *= -r2 / ((2 * i - 1) * (2 * i)); cc += tc;
    }
    int q = (int)(k - 4 * m_floor(k / 4));
    if (q == 0) { *s = ss; *c = cc; }
    else if (q == 1) { *s = cc; *c = -ss; }
    else if (q == 2) { *s = -ss; *c = -cc; }
    else { *s = -cc; *c = ss; }
}
static double c_atan(double x) {
    int neg = x < 0, inv;
    if (neg) x = -x;
    inv = x > 1;
    if (inv) x = 1 / x;
    x = x / (1 + m_sqrt(1 + x * x));
    x = x / (1 + m_sqrt(1 + x * x));
    double x2 = x * x, t = x, s = 0;
    for (int k = 1; k < 44; k += 2) { s += t / k; t *= -x2; }
    s *= 4;
    if (inv) s = PI / 2 - s;
    return neg ? -s : s;
}
static double c_asin(double x) {
    if (x >= 1) return PI / 2;
    if (x <= -1) return -PI / 2;
    return c_atan(x / m_sqrt(1 - x * x));
}
static double c_acos(double x) { if (x <= -1) return PI; return 2 * c_atan(m_sqrt((1 - x) / (1 + x))); }
static double c_pow_int(double a, u64 n) { double r = 1; while (n) { if (n & 1) r *= a; a *= a; n >>= 1; } return r; }
static double c_sinh(double x) {
    double ax = x < 0 ? -x : x;
    if (ax < 0.5) { double t = x, s = x, x2 = x * x; for (int i = 1; i < 12; i++) { t *= x2 / ((2 * i) * (2 * i + 1)); s += t; } return s; }
    double e = m_exp(x);
    return (e - 1 / e) / 2;
}
static double c_cosh(double x) { double e = m_exp(x); return (e + 1 / e) / 2; }
static double c_tanh(double x) { if (x > 20) return 1; if (x < -20) return -1; return c_sinh(x) / c_cosh(x); }
static double c_log10(double x) {
    double r = m_log(x) / LN10, k = m_floor(r + 0.5);
    if (r - k < 1e-12 && k - r < 1e-12 && k >= -300 && k <= 300 && p10((int)k) == x) return k;
    return r;
}
static double c_gamma(double z) {
    static const double g[9] = { 0.99999999999980993, 676.5203681218851, -1259.1392167224028, 771.32342877765313,
        -176.61502916214059, 12.507343278686905, -0.13857109526572012, 9.9843695780195716e-6, 1.5056327351493116e-7 };
    if (z < 0.5) { double s, c; sincos_(PI * z, &s, &c); return PI / (s * c_gamma(1 - z)); }
    z -= 1;
    double x = g[0];
    for (int i = 1; i < 9; i++) x += g[i] / (z + i);
    double t = z + 7.5;
    return m_sqrt(2 * PI) * m_exp((z + 0.5) * m_log(t) - t) * x;
}

// ---------------------------------------------------------------- the calculator's state
enum { M_STD, M_SCI, M_GRAPH, M_PROG, M_DATE, M_CONV };
static int mode, cat;                          // cat: the converter's category
typedef struct { double d; i64 i; } N;         // d in standard and scientific, i in programmer

static char entry[48];                         // the number being typed ("-12.5e+3"; prog: digits)
static int typing;
static N cur;                                  // the number shown (the operand, or a result so far)
static int have_cur;                           // an operand was given since the last operator
static char cur_txt[300];                      // its text, when a function was used on it: sqr(5)
static int cur_shown;
static char base_txt[600];                     // the expression line before the operand
static N vst[48]; static int vn;               // values and operators waiting (brackets, and × before +)
static int ost[48]; static int on;
static int pst[48]; static int depth;          // where each open bracket starts in base_txt
static int after_eq, pend_op, last_op;
static N last_arg;
static int err; static const char *err_msg;
static int second, hyp, angle, fe;             // angle: 0 degrees, 1 radians, 2 gradians
static int pbase = 10, bits = 64, shiftmode, bitpad, bitcur;
static u64 rng = 0x9e3779b97f4a7c15ull;

typedef struct { char e[300]; char r[64]; N v; } Hist;
static Hist hist[40]; static int nhist;
static N mem[30]; static int nmem;
static int hist_focus, hist_sel;

enum { OP_NONE, OP_ADD, OP_SUB, OP_MUL, OP_DIV, OP_MOD, OP_POW, OP_ROOT, OP_LOGY,
       OP_AND, OP_OR, OP_XOR, OP_NAND, OP_NOR, OP_LSH, OP_RSH, OP_LP };
static const char *const op_sym[] = { "", "+", "-", "\x80", "\x81", "mod", "^", "yroot", "log base",
       "AND", "OR", "XOR", "NAND", "NOR", "Lsh", "Rsh", "(" };

static void seterr(const char *m) { if (!err) { err = 1; err_msg = m; } }
static i64 norm(i64 v) { if (bits == 64) return v; int s = 64 - bits; return (i64)((u64)v << s) >> s; }
static u64 umask(void) { return bits == 64 ? ~0ull : (1ull << bits) - 1; }
static double check(double r) {
    if (r != r) seterr("Invalid input");
    else if (r > 1.7976931348623157e308 || r < -1.7976931348623157e308) seterr("Overflow");
    return r;
}
static int prec(int op) {
    if (mode == M_STD) return 1;
    if (mode == M_PROG) {
        switch (op) { case OP_OR: return 1; case OP_XOR: return 2; case OP_AND: case OP_NAND: case OP_NOR: return 3;
                      case OP_LSH: case OP_RSH: return 4; case OP_ADD: case OP_SUB: return 5; default: return 6; }
    }
    switch (op) { case OP_ADD: case OP_SUB: return 1; case OP_MUL: case OP_DIV: case OP_MOD: return 2; default: return 3; }
}
static double c_pow(double a, double b) {
    if (b == 0) return 1;
    if (b == m_floor(b) && b >= -4096 && b <= 4096) {
        double r = c_pow_int(a, (u64)(b < 0 ? -b : b));
        return b < 0 ? 1 / r : r;
    }
    if (a < 0) { seterr("Invalid input"); return 0; }
    if (a == 0) return b > 0 ? 0 : 1 / a;
    return m_exp(b * m_log(a));
}
static double c_root(double a, double n) {                // the n-th root of a
    if (n == 0) { seterr("Invalid input"); return 0; }
    int odd = n == m_floor(n) && ((i64)n & 1);
    if (a < 0 && !odd) { seterr("Invalid input"); return 0; }
    double r = a < 0 ? -c_pow(-a, 1 / n) : c_pow(a, 1 / n);
    if (n == m_floor(n) && n > 0 && n < 100) {                // a whole root: 27 -> 3 exactly
        double k = m_floor(r + 0.5);
        if (c_pow_int(k, (u64)n) * (n < 0 ? -1 : 1) == a || (a < 0 && -c_pow_int(-k, (u64)n) == a)) return k;
    }
    return r;
}
static N apply(int op, N a, N b) {
    N r = { 0, 0 };
    if (mode == M_PROG) {
        u64 x = (u64)a.i, y = (u64)b.i, m = umask();
        switch (op) {
        case OP_ADD: r.i = (i64)(x + y); break;
        case OP_SUB: r.i = (i64)(x - y); break;
        case OP_MUL: r.i = (i64)(x * y); break;
        case OP_DIV: case OP_MOD:
            if (!b.i) { seterr("Cannot divide by zero"); break; }
            if (b.i == -1) r.i = op == OP_DIV ? (i64)(0 - x) : 0;
            else r.i = op == OP_DIV ? a.i / b.i : a.i % b.i;
            break;
        case OP_AND: r.i = (i64)(x & y); break;
        case OP_OR: r.i = (i64)(x | y); break;
        case OP_XOR: r.i = (i64)(x ^ y); break;
        case OP_NAND: r.i = (i64)~(x & y); break;
        case OP_NOR: r.i = (i64)~(x | y); break;
        case OP_LSH: case OP_RSH: {
            u64 n = y, ux = x & m;
            if (shiftmode == 2) {                        // rotate within the word
                n %= (u64)bits;
                if (!n) { r.i = a.i; break; }
                if (op == OP_LSH) r.i = (i64)(((ux << n) | (ux >> (bits - n))) & m);
                else r.i = (i64)(((ux >> n) | (ux << (bits - n))) & m);
            } else if (op == OP_LSH) r.i = n >= 64 ? 0 : (i64)(x << n);
            else if (shiftmode == 1) r.i = n >= 64 ? 0 : (i64)(ux >> n);   // logical: zeros come in
            else r.i = n >= 64 ? (a.i < 0 ? -1 : 0) : a.i >> n;           // arithmetic: the sign comes in
            break;
        }
        }
        r.i = norm(r.i);
        r.d = (double)r.i;
        return r;
    }
    double x = a.d, y = b.d, v = 0;
    switch (op) {
    case OP_ADD: v = x + y; break;
    case OP_SUB: v = x - y; break;
    case OP_MUL: v = x * y; break;
    case OP_DIV:
        if (y == 0) { seterr(x == 0 ? "Result is undefined" : "Cannot divide by zero"); break; }
        v = x / y; break;
    case OP_MOD:
        if (y == 0) { seterr("Cannot divide by zero"); break; }
        v = x - y * (double)(i64)(x / y);
        if (x / y > 9e15 || x / y < -9e15) v = 0;
        break;
    case OP_POW: v = c_pow(x, y); break;
    case OP_ROOT: v = c_root(x, y); break;
    case OP_LOGY:
        if (x <= 0 || y <= 0 || y == 1) { seterr("Invalid input"); break; }
        v = m_log(x) / m_log(y); { double k = m_floor(v + 0.5); if (v - k < 1e-13 && k - v < 1e-13 && c_pow(y, k) == x) v = k; }
        break;
    }
    r.d = check(v);
    r.i = (i64)r.d;
    return r;
}

// ---------------------------------------------------------------- typing numbers
static int digit_count(void) { int n = 0; for (char *p = entry; *p && *p != 'e'; p++) if (*p >= '0' && *p <= '9') n++; return n; }
static N parse_entry(void) {
    N r = { 0, 0 };
    if (mode == M_PROG) {
        u64 v = 0;
        for (char *p = entry; *p; p++) { int d = *p <= '9' ? *p - '0' : *p - 'A' + 10; v = v * (u64)pbase + (u64)d; }
        r.i = norm((i64)v); r.d = (double)r.i;
        return r;
    }
    const char *p = entry;
    int neg = 0, nd = 0, dot = 0, ex = 0;
    u64 m = 0;
    if (*p == '-') { neg = 1; p++; }
    for (; *p && *p != 'e'; p++) {
        if (*p == '.') { dot = 1; continue; }
        if (nd < 18) { m = m * 10 + (u64)(*p - '0'); if (m) nd++; if (dot) ex--; }
        else if (!dot) ex++;
    }
    if (*p == 'e') {
        p++;
        int en = 0, x = 0;
        if (*p == '-') { en = 1; p++; } else if (*p == '+') p++;
        for (; *p >= '0' && *p <= '9'; p++) if (x < 100000) x = x * 10 + (*p - '0');
        ex += en ? -x : x;
    }
    double v = (double)m;
    v = ex >= 0 ? v * p10(ex) : v / p10(-ex);
    if (neg) v = -v;
    r.d = check(v);
    r.i = (i64)r.d;
    return r;
}
static void group_entry(const char *in, char *out) {     // "1234567.5" -> "1,234,567.5"
    const char *p = in;
    if (*p == '-') *out++ = *p++;
    int n = 0;
    while (p[n] >= '0' && p[n] <= '9') n++;
    for (int i = 0; i < n; i++) { if (i && (n - i) % 3 == 0) *out++ = ','; *out++ = p[i]; }
    scpy(out, p + n);
}
static void fmt_int(i64 v, int b, char *out, int group) {   // the programmer's number in base b
    if (b == 10) {
        if (v < 0) { *out++ = '-'; utoa_g((u64)0 - (u64)v, out, group); }
        else utoa_g((u64)v, out, group);
        return;
    }
    u64 u = (u64)v & umask();
    char t[100]; int k = 0, d = 0, g = b == 8 ? 3 : 4;
    do { if (group && d && d % g == 0) t[k++] = ' '; t[k++] = "0123456789ABCDEF"[u % (u64)b]; u /= (u64)b; d++; } while (u);
    while (k) *out++ = t[--k];
    *out = 0;
}
static void num_text(N v, char *out) {
    if (mode == M_PROG) fmt_int(v.i, pbase, out, 0);
    else fmt_g(v.d, out, 15, 0, fe);
}
static N shown(void) { return typing ? parse_entry() : cur; }

// ---------------------------------------------------------------- the keys' work
static void clear_all(void) {
    entry[0] = 0; typing = 0; cur.d = 0; cur.i = 0; have_cur = 0; cur_shown = 0; cur_txt[0] = 0;
    base_txt[0] = 0; vn = on = depth = 0; after_eq = 0; pend_op = 0; err = 0;
}
static int is_clear(void) {
    return !err && !typing && !vn && !on && !base_txt[0] && cur.d == 0 && cur.i == 0 && !cur_shown;
}
static void fresh_if_done(void) { if (after_eq || err) clear_all(); }
static void reduce_top(void) {
    int op = ost[--on];
    N b = vst[--vn], a = vst[--vn];
    vst[vn++] = apply(op, a, b);
}
static void commit_operand(void) {
    N v = shown();
    char t[300];
    if (cur_shown) scpy(t, cur_txt); else num_text(v, t);
    if (slen(base_txt) + slen(t) < (int)sizeof base_txt - 20) scat(base_txt, t);
    if (vn < 46) vst[vn++] = v;
    cur = v; typing = 0;
}
static void press_digit(int d) {
    if (err || after_eq) clear_all();
    if (mode == M_PROG && d >= pbase) return;
    if (!typing) { entry[0] = 0; typing = 1; cur_shown = 0; }
    have_cur = 1;
    if (mode == M_PROG) {
        u64 v = 0;
        for (char *p = entry; *p; p++) v = v * (u64)pbase + (u64)(*p <= '9' ? *p - '0' : *p - 'A' + 10);
        if (v > (umask() - (u64)d) / (u64)pbase) return;              // too big for the word
        if (seq(entry, "0")) entry[0] = 0;
        int n = slen(entry);
        entry[n] = "0123456789ABCDEF"[d]; entry[n + 1] = 0;
        return;
    }
    char *e = entry;
    for (char *p = entry; *p; p++) if (*p == 'e') e = p;
    if (*e == 'e') {                                             // the exponent's digits
        int nd = 0;
        for (char *p = e + 1; *p; p++) if (*p >= '0' && *p <= '9') nd++;
        if (nd >= 4) return;
        if (nd == 1 && e[slen(e) - 1] == '0') e[slen(e) - 1] = 0;
    } else {
        if (digit_count() >= 16) return;
        if (seq(entry, "0")) entry[0] = 0;
        else if (seq(entry, "-0")) entry[1] = 0;
    }
    int n = slen(entry);
    entry[n] = (char)('0' + d); entry[n + 1] = 0;
}
static void press_dot(void) {
    if (mode == M_PROG) return;
    if (err || after_eq) clear_all();
    if (!typing) { scpy(entry, "0"); typing = 1; cur_shown = 0; }
    have_cur = 1;
    for (char *p = entry; *p; p++) if (*p == '.' || *p == 'e') return;
    scat(entry, ".");
}
static void press_exp(void) {                                    // 1.5 exp 3 = 1.5e+3
    if (mode == M_PROG || err) return;
    if (after_eq) clear_all();
    if (!typing) { scpy(entry, "0"); typing = 1; cur_shown = 0; have_cur = 1; }
    for (char *p = entry; *p; p++) if (*p == 'e') return;
    scat(entry, "e+0");
}
static void press_op(int op) {
    if (err) return;
    if (after_eq) { N r = cur; clear_all(); cur = r; have_cur = 1; }
    if (!have_cur && on && ost[on - 1] != OP_LP && !typing) {     // a second operator: it replaces the first
        ost[on - 1] = op;
        int n = slen(base_txt);
        while (n > 0 && base_txt[n - 1] == ' ') n--;
        while (n > 0 && base_txt[n - 1] != ' ') n--;
        base_txt[n] = 0;
        scat(base_txt, op_sym[op]); scat(base_txt, " ");
        pend_op = op;
        return;
    }
    commit_operand();
    int p = prec(op), right = op == OP_POW;
    while (on && ost[on - 1] != OP_LP && (prec(ost[on - 1]) > p || (prec(ost[on - 1]) == p && !right))) reduce_top();
    scat(base_txt, " "); scat(base_txt, op_sym[op]); scat(base_txt, " ");
    ost[on++] = op;
    pend_op = op;
    cur = vst[vn - 1];
    have_cur = 0; cur_shown = 0; typing = 0;
}
static void press_lp(void) {
    if (err || after_eq) clear_all();
    if (on >= 44) return;
    if (typing || cur_shown) press_op(OP_MUL);
    pst[depth++] = slen(base_txt);
    scat(base_txt, "(");
    ost[on++] = OP_LP;
    have_cur = 0; typing = 0; cur_shown = 0;
}
static void press_rp(void) {
    if (err || !depth) return;
    commit_operand();
    while (on && ost[on - 1] != OP_LP) reduce_top();
    if (on) on--;
    depth--;
    N r = vst[--vn];
    char t[300];
    scpy(t, base_txt + pst[depth]);
    scat(t, ")");
    base_txt[pst[depth]] = 0;
    scpy(cur_txt, t);
    cur = r; cur_shown = 1; have_cur = 1; typing = 0;
}
static void add_hist(void) {
    if (err) return;
    if (nhist == 40) nhist--;
    for (int i = nhist; i > 0; i--) hist[i] = hist[i - 1];
    scpy(hist[0].e, base_txt);
    num_text(cur, hist[0].r);
    if (mode != M_PROG) fmt(cur.d, hist[0].r);
    hist[0].v = cur;
    nhist++;
}
static void press_eq(void) {
    if (err) { clear_all(); return; }
    char t[100], u[100];
    if (after_eq) {                                              // = again: the last operation again
        if (!last_op) return;
        num_text(cur, t); num_text(last_arg, u);
        scpy(base_txt, t); scat(base_txt, " "); scat(base_txt, op_sym[last_op]); scat(base_txt, " ");
        scat(base_txt, u); scat(base_txt, " =");
        cur = apply(last_op, cur, last_arg);
        add_hist();
        return;
    }
    commit_operand();
    while (depth) {
        while (on && ost[on - 1] != OP_LP) reduce_top();
        if (on) on--;
        depth--;
        scat(base_txt, ")");
    }
    last_op = pend_op; last_arg = vst[vn - 1];
    if (!on) last_op = 0;
    while (on) reduce_top();
    cur = vst[0]; vn = 0;
    scat(base_txt, " =");
    add_hist();
    after_eq = 1; have_cur = 1; cur_shown = 0; typing = 0;
}
static void press_bs(void) {
    if (err) { clear_all(); return; }
    if (after_eq) { base_txt[0] = 0; return; }
    if (!typing) return;
    int n = slen(entry);
    if (n) entry[--n] = 0;
    if (n && entry[n - 1] == 'e') entry[--n] = 0;               // the whole "e+" goes at once
    if (n >= 2 && entry[n - 1] == '+' && entry[n - 2] == 'e') { entry[n - 2] = 0; n -= 2; }
    if (!n || seq(entry, "-")) scpy(entry, "0");
}
static void press_ce(void) {
    if (after_eq || err) { clear_all(); return; }
    typing = 0; cur.d = 0; cur.i = 0; cur_shown = 0; have_cur = 1;
}

// unary functions (the operand becomes f(operand))
enum { U_SQR, U_CUBE, U_SQRT, U_CBRT, U_INV, U_ABS, U_FACT, U_10X, U_2X, U_EX, U_LOG, U_LN, U_NEG, U_FLOOR,
       U_CEIL, U_DMS, U_DEG, U_PCT, U_NOT, U_PI, U_E, U_RAND, U_SIN };      // U_SIN .. U_SIN + 23: trig
static const char *const u_name[] = { "sqr", "cube", "\x84", "cuberoot", "1/", "abs", "fact", "10^", "2^", "e^",
       "log", "ln", "negate", "floor", "ceil", "dms", "degrees", "", "NOT" };
static const char *const trig_name[6] = { "sin", "cos", "tan", "sec", "csc", "cot" };
static double to_unit(double r) { return angle == 0 ? r * (180 / PI) : angle == 2 ? r * (200 / PI) : r; }
static double trig_basic(int f, double x) {                       // sin cos tan of x, in the angle unit
    double s, c;
    if (angle != 1) {
        double full = angle == 0 ? 360 : 400, q = full / 4, m = x - m_floor(x / full) * full;
        if (m == m_floor(m) && m_floor(m / q) * q == m) {             // a whole quarter turn: exact
            int k = (int)(m / q) & 3;
            s = k == 1 ? 1 : k == 3 ? -1 : 0;
            c = k == 0 ? 1 : k == 2 ? -1 : 0;
        } else sincos_(m * (2 * PI / full), &s, &c);
    } else sincos_(x, &s, &c);
    if (f == 0) return s;
    if (f == 1) return c;
    if (f == 2) { if (c == 0) { seterr("Invalid input"); return 0; } return s / c; }
    if (f == 3) { if (c == 0) { seterr("Invalid input"); return 0; } return 1 / c; }
    if (f == 4) { if (s == 0) { seterr("Invalid input"); return 0; } return 1 / s; }
    if (s == 0) { seterr("Invalid input"); return 0; }
    return c / s;
}
static double trig(int idx, double x) {
    int b = idx % 6, inv = idx / 6 & 1, hy = idx >= 12;
    if (!hy && !inv) return trig_basic(b, x);
    if (!hy) {
        double y = b >= 3 ? (x == 0 ? 0 : 1 / x) : x;
        if (b >= 3 && x == 0 && b != 5) { seterr("Invalid input"); return 0; }
        if ((b % 3) < 2 && (y > 1 || y < -1)) { seterr("Invalid input"); return 0; }
        double r = (b % 3) == 0 ? c_asin(y) : (b % 3) == 1 ? c_acos(y) : (b == 5 && x == 0 ? PI / 2 : c_atan(y));
        return to_unit(r);
    }
    if (!inv) {
        double v = b % 3 == 0 ? c_sinh(x) : b % 3 == 1 ? c_cosh(x) : c_tanh(x);
        if (b >= 3) { if (v == 0) { seterr("Invalid input"); return 0; } v = 1 / v; }
        return v;
    }
    double y = x;
    if (b >= 3) { if (x == 0) { seterr("Invalid input"); return 0; } y = 1 / x; }
    if (b % 3 == 0) {                                            // asinh
        double a = y < 0 ? -y : y, r = a < 1e-3 ? a - a * a * a / 6 : m_log(a + m_sqrt(a * a + 1));
        return y < 0 ? -r : r;
    }
    if (b % 3 == 1) { if (y < 1) { seterr("Invalid input"); return 0; } return m_log(y + m_sqrt(y * y - 1)); }
    if (y >= 1 || y <= -1) { seterr("Invalid input"); return 0; }
    if (y < 1e-3 && y > -1e-3) return y + y * y * y / 3;
    return 0.5 * m_log((1 + y) / (1 - y));
}
static void trig_text(int idx, char *out) {
    scpy(out, trig_name[idx % 6]);
    if (idx >= 12) scat(out, "h");
    if (idx / 6 & 1) scat(out, "\x88");
}
static double unary_d(int u, double x) {
    switch (u) {
    case U_SQR: return x * x;
    case U_CUBE: return x * x * x;
    case U_SQRT: if (x < 0) { seterr("Invalid input"); return 0; } return m_sqrt(x);
    case U_CBRT: return c_root(x, 3);
    case U_INV: if (x == 0) { seterr("Cannot divide by zero"); return 0; } return 1 / x;
    case U_ABS: return x < 0 ? -x : x;
    case U_FACT:
        if (x == m_floor(x)) {
            if (x < 0) { seterr("Invalid input"); return 0; }
            if (x > 170) { seterr("Overflow"); return 0; }
            double r = 1; for (int i = 2; i <= (int)x; i++) r *= i; return r;
        }
        return c_gamma(x + 1);
    case U_10X: return c_pow(10, x);
    case U_2X: return c_pow(2, x);
    case U_EX: return x == 1 ? 2.718281828459045 : m_exp(x);
    case U_LOG: if (x <= 0) { seterr("Invalid input"); return 0; } return c_log10(x);
    case U_LN: if (x <= 0) { seterr("Invalid input"); return 0; } return m_log(x);
    case U_NEG: return -x;
    case U_FLOOR: return m_floor(x);
    case U_CEIL: return -m_floor(-x);
    case U_DMS: {                                       // 1.5 degrees -> 1.30 (1° 30')
        double a = x < 0 ? -x : x, d = m_floor(a), mf = (a - d) * 60, m = m_floor(mf + 1e-9), s = (mf - m) * 60;
        if (s < 0) s = 0;
        double r = d + m / 100 + s / 10000;
        return x < 0 ? -r : r;
    }
    case U_DEG: {                                       // 1.30 (1° 30') -> 1.5
        double a = x < 0 ? -x : x, d = m_floor(a), f = (a - d) * 100, m = m_floor(f + 1e-9), s = (f - m) * 100;
        double r = d + m / 60 + s / 3600;
        return x < 0 ? -r : r;
    }
    }
    if (u >= U_SIN) return trig(u - U_SIN, x);
    return x;
}
static void press_unary(int u) {
    if (err) return;
    if (u == U_PI || u == U_E || u == U_RAND) {                  // a number of its own
        if (after_eq) clear_all();
        if (u == U_RAND) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; cur.d = (double)(rng >> 11) * 0x1p-53; }
        else cur.d = u == U_PI ? PI : 2.718281828459045;
        cur.i = (i64)cur.d;
        typing = 0; cur_shown = 0; have_cur = 1;
        return;
    }
    if (u == U_NEG && typing && mode != M_PROG) {                // ± while typing: the sign (or the exponent's)
        char *e = 0;
        for (char *p = entry; *p; p++) if (*p == 'e') e = p;
        if (e) e[1] = e[1] == '-' ? '+' : '-';
        else if (entry[0] == '-') memmove(entry, entry + 1, slen(entry));
        else if (!seq(entry, "0")) { memmove(entry + 1, entry, slen(entry) + 1); entry[0] = '-'; }
        return;
    }
    N v = shown();
    char t[300], name[16];
    if (after_eq) { N r = cur; clear_all(); cur = r; v = r; }
    if (cur_shown && !typing) scpy(t, cur_txt); else num_text(v, t);
    N r = v;
    if (mode == M_PROG) {
        if (u == U_NEG) r.i = norm((i64)(0 - (u64)v.i));
        else if (u == U_NOT) r.i = norm(~v.i);
        else return;
        r.d = (double)r.i;
    } else if (u == U_PCT) {                                     // a + b% = a + a·b/100; a × b% = a × b/100
        int op = on ? ost[on - 1] : 0;
        double a = vn ? vst[vn - 1].d : 0;
        r.d = op == OP_ADD || op == OP_SUB ? a * v.d / 100 : op == OP_MUL || op == OP_DIV ? v.d / 100 : 0;
        r.i = (i64)r.d;
        cur = r; typing = 0; have_cur = 1;
        fmt_g(r.d, cur_txt, 15, 0, fe); cur_shown = 1;
        return;
    } else {
        r.d = check(unary_d(u, v.d));
        r.i = (i64)r.d;
    }
    if (u >= U_SIN) trig_text(u - U_SIN, name); else scpy(name, u_name[u]);
    char nt[300];
    scpy(nt, name); scat(nt, "(");
    if (slen(nt) + slen(t) < 290) scat(nt, t);
    scat(nt, ")");
    scpy(cur_txt, nt);
    cur = r; cur_shown = 1; have_cur = 1; typing = 0;
}
static N mem_value(void) { return shown(); }
static void mem_store(void) { if (err) return; if (nmem == 30) nmem--; for (int i = nmem; i > 0; i--) mem[i] = mem[i - 1]; mem[0] = mem_value(); nmem++; typing = 0; cur = mem[0]; }
static void mem_add(int sign) {
    if (err) return;
    if (!nmem) { mem_store(); if (sign < 0) { mem[0].d = -mem[0].d; mem[0].i = norm(-mem[0].i); } return; }
    N v = mem_value();
    mem[0].d += sign * v.d;
    mem[0].i = norm((i64)((u64)mem[0].i + (u64)(sign * v.i)));
    typing = 0; cur = v;
}
static void mem_recall(void) {
    if (!nmem) return;
    if (after_eq || err) clear_all();
    cur = mem[0]; typing = 0; cur_shown = 0; have_cur = 1;
}

// ---------------------------------------------------------------- the buttons
enum { A_DOT = 16, A_ADD, A_SUB, A_MUL, A_DIV, A_EQ, A_PCT, A_INV, A_SQR, A_SQRT, A_NEG, A_CE, A_C, A_BS,
       A_MC, A_MR, A_MP, A_MM, A_MS, A_2ND, A_PI, A_E, A_ABS, A_EXP, A_MOD, A_LP, A_RP, A_FACT, A_POW, A_10X,
       A_LOG, A_LN, A_SIN, A_COS, A_TAN, A_SEC, A_CSC, A_COT, A_HYP, A_FLOOR, A_CEIL, A_RAND, A_DMS, A_DEGF,
       A_ANGLE, A_FE, A_AND, A_OR, A_XOR, A_NOT, A_NAND, A_NOR, A_LSH, A_RSH, A_HEX, A_DECB, A_OCT, A_BIN,
       A_WORD, A_SHIFT, A_BITS, A_U = 1000 };            // A_U + u: a unary function straight from a key
typedef struct { int n; int a[6]; } Row;
static const Row std_rows[] = {
    { 5, { A_MC, A_MR, A_MP, A_MM, A_MS } },
    { 4, { A_PCT, A_CE, A_C, A_BS } }, { 4, { A_INV, A_SQR, A_SQRT, A_DIV } }, { 4, { 7, 8, 9, A_MUL } },
    { 4, { 4, 5, 6, A_SUB } }, { 4, { 1, 2, 3, A_ADD } }, { 4, { A_NEG, 0, A_DOT, A_EQ } } };
static const Row sci_rows[] = {
    { 5, { A_MC, A_MR, A_MP, A_MM, A_MS } },
    { 5, { A_ANGLE, A_FE, A_HYP, A_FLOOR, A_CEIL } }, { 5, { A_SIN, A_COS, A_TAN, A_RAND, A_DMS } },
    { 5, { A_SEC, A_CSC, A_COT, A_PCT, A_DEGF } },
    { 5, { A_2ND, A_PI, A_E, A_C, A_BS } }, { 5, { A_SQR, A_INV, A_ABS, A_EXP, A_MOD } },
    { 5, { A_SQRT, A_LP, A_RP, A_FACT, A_DIV } }, { 5, { A_POW, 7, 8, 9, A_MUL } }, { 5, { A_10X, 4, 5, 6, A_SUB } },
    { 5, { A_LOG, 1, 2, 3, A_ADD } }, { 5, { A_LN, A_NEG, 0, A_DOT, A_EQ } } };
static const Row prog_rows[] = {
    { 5, { A_MC, A_MR, A_MP, A_MM, A_MS } },
    { 4, { A_HEX, A_DECB, A_OCT, A_BIN } }, { 3, { A_WORD, A_SHIFT, A_BITS } },
    { 6, { A_AND, A_OR, A_XOR, A_NOT, A_NAND, A_NOR } },
    { 5, { 10, A_LSH, A_RSH, A_C, A_BS } }, { 5, { 11, A_LP, A_RP, A_MOD, A_DIV } }, { 5, { 12, 7, 8, 9, A_MUL } },
    { 5, { 13, 4, 5, 6, A_SUB } }, { 5, { 14, 1, 2, 3, A_ADD } }, { 5, { 15, A_NEG, 0, A_DOT, A_EQ } } };
static const Row *rows(int *n) {
    if (mode == M_SCI) { *n = sizeof sci_rows / sizeof sci_rows[0]; return sci_rows; }
    if (mode == M_PROG) { *n = bitpad ? 4 : (int)(sizeof prog_rows / sizeof prog_rows[0]); return prog_rows; }
    *n = sizeof std_rows / sizeof std_rows[0]; return std_rows;
}
static int sel_r = -1, sel_c, flash_act = -1;
static u64 flash_until;

static const char *label(int a, char *b) {
    static const char *const words[] = { [A_DOT] = ".", [A_ADD] = "+", [A_SUB] = "-", [A_MUL] = "\x80", [A_DIV] = "\x81",
        [A_EQ] = "=", [A_PCT] = "%", [A_INV] = "1/x", [A_NEG] = "+/-", [A_CE] = "CE", [A_C] = "C", [A_BS] = "\x8a",
        [A_MC] = "MC", [A_MR] = "MR", [A_MP] = "M+", [A_MM] = "M-", [A_MS] = "MS", [A_2ND] = "2nd", [A_PI] = "\x85",
        [A_E] = "e", [A_ABS] = "|x|", [A_EXP] = "exp", [A_MOD] = "mod", [A_LP] = "(", [A_RP] = ")", [A_FACT] = "n!",
        [A_HYP] = "hyp", [A_FLOOR] = "\x8cx\x8d", [A_CEIL] = "\x8ex\x8f", [A_RAND] = "rand", [A_DMS] = "\x91" "dms",
        [A_DEGF] = "\x91" "deg", [A_FE] = "F-E", [A_AND] = "AND", [A_OR] = "OR", [A_XOR] = "XOR", [A_NOT] = "NOT",
        [A_NAND] = "NAND", [A_NOR] = "NOR", [A_LSH] = "<<", [A_RSH] = ">>", [A_HEX] = "HEX", [A_DECB] = "DEC",
        [A_OCT] = "OCT", [A_BIN] = "BIN", [A_BITS] = "Bit keypad" };
    if (a < 16) { b[0] = "0123456789ABCDEF"[a]; b[1] = 0; return b; }
    switch (a) {
    case A_SQR: return second && mode == M_SCI ? "x\x83" : "x\x82";
    case A_SQRT: return second && mode == M_SCI ? "\x83\x84x" : "\x84x";
    case A_POW: return second ? "\x86\x84x" : "x\x86";
    case A_10X: return second ? "2\x87" : "10\x87";
    case A_LOG: return second ? "log\x89x" : "log";
    case A_LN: return second ? "e\x87" : "ln";
    case A_C: return (mode != M_STD && typing) ? "CE" : "C";
    case A_ANGLE: return angle == 0 ? "DEG" : angle == 1 ? "RAD" : "GRAD";
    case A_WORD: return bits == 64 ? "QWORD" : bits == 32 ? "DWORD" : bits == 16 ? "WORD" : "BYTE";
    case A_SHIFT: return shiftmode == 0 ? "Arithmetic shift" : shiftmode == 1 ? "Logical shift" : "Rotate shift";
    case A_SIN: case A_COS: case A_TAN: case A_SEC: case A_CSC: case A_COT:
        trig_text(a - A_SIN + (second ? 6 : 0) + (hyp ? 12 : 0), b);
        return b;
    }
    return a < (int)(sizeof words / sizeof words[0]) && words[a] ? words[a] : "?";
}
static const char *key_name(int a) {
    if (a < 10) return "";
    switch (a) {
    case A_DOT: return ". key"; case A_ADD: return "+"; case A_SUB: return "-"; case A_MUL: return "*"; case A_DIV: return "/";
    case A_EQ: return "Enter or ="; case A_PCT: return "%"; case A_INV: return "r"; case A_SQR: return second && mode == M_SCI ? "#" : "q";
    case A_SQRT: return second && mode == M_SCI ? "Ctrl+B" : "@"; case A_NEG: return "F9"; case A_CE: return "Del";
    case A_C: return "Esc"; case A_BS: return "Backspace"; case A_MC: return "Ctrl+L"; case A_MR: return "Ctrl+R";
    case A_MP: return "Ctrl+P"; case A_MM: return "Ctrl+Q"; case A_MS: return "Ctrl+M"; case A_2ND: return "i";
    case A_PI: return "p"; case A_E: return "e"; case A_ABS: return "|"; case A_EXP: return "x"; case A_MOD: return mode == M_PROG ? "%" : "d";
    case A_LP: return "("; case A_RP: return ")"; case A_FACT: return "!"; case A_POW: return second ? "Ctrl+Y" : "y or ^";
    case A_10X: return second ? "" : "Ctrl+G"; case A_LOG: return second ? "" : "l"; case A_LN: return second ? "Ctrl+N" : "n";
    case A_SIN: return hyp ? "Ctrl+S" : second ? "S" : "s"; case A_COS: return hyp ? "Ctrl+O" : second ? "O" : "o";
    case A_TAN: return hyp ? "Ctrl+T" : second ? "T" : "t"; case A_HYP: return "h"; case A_DMS: return "m";
    case A_ANGLE: return "F3 F4 F5"; case A_FE: return "v"; case A_AND: return "&"; case A_OR: return "|";
    case A_XOR: return "^"; case A_NOT: return "~"; case A_LSH: return "<"; case A_RSH: return ">";
    case A_HEX: return "F5"; case A_DECB: return "F6"; case A_OCT: return "F7"; case A_BIN: return "F8";
    case A_WORD: return "w (F2 F3 F4)"; case A_SHIFT: return "j"; case A_BITS: return "k";
    }
    return "";
}
static int disabled(int a) {
    if (mode == M_PROG) return (a < 16 && a >= pbase) || a == A_DOT;
    return (a == A_MC || a == A_MR) && !nmem;
}
static void set_base(int b) { if (typing) { cur = parse_entry(); typing = 0; } pbase = b; }
static void set_bits(int b) {
    if (typing) { cur = parse_entry(); typing = 0; }
    bits = b;
    cur.i = norm(cur.i);
    for (int i = 0; i < vn; i++) vst[i].i = norm(vst[i].i);
}
static void act(int a) {
    if (a >= A_U) { press_unary(a - A_U); return; }
    if (a < 16) { press_digit(a); return; }
    switch (a) {
    case A_DOT: press_dot(); break;
    case A_ADD: press_op(OP_ADD); break;
    case A_SUB: press_op(OP_SUB); break;
    case A_MUL: press_op(OP_MUL); break;
    case A_DIV: press_op(OP_DIV); break;
    case A_MOD: press_op(OP_MOD); break;
    case A_EQ: press_eq(); break;
    case A_PCT: press_unary(U_PCT); break;
    case A_INV: press_unary(U_INV); break;
    case A_SQR: press_unary(second && mode == M_SCI ? U_CUBE : U_SQR); break;
    case A_SQRT: press_unary(second && mode == M_SCI ? U_CBRT : U_SQRT); break;
    case A_NEG: press_unary(U_NEG); break;
    case A_CE: press_ce(); break;
    case A_C: if (mode != M_STD && typing) press_ce(); else clear_all(); break;
    case A_BS: press_bs(); break;
    case A_MC: nmem = 0; break;
    case A_MR: mem_recall(); break;
    case A_MP: mem_add(1); break;
    case A_MM: mem_add(-1); break;
    case A_MS: mem_store(); break;
    case A_2ND: second = !second; break;
    case A_HYP: hyp = !hyp; break;
    case A_PI: press_unary(U_PI); break;
    case A_E: press_unary(U_E); break;
    case A_RAND: press_unary(U_RAND); break;
    case A_ABS: press_unary(U_ABS); break;
    case A_EXP: press_exp(); break;
    case A_LP: press_lp(); break;
    case A_RP: press_rp(); break;
    case A_FACT: press_unary(U_FACT); break;
    case A_POW: press_op(second ? OP_ROOT : OP_POW); break;
    case A_10X: press_unary(second ? U_2X : U_10X); break;
    case A_LOG: if (second) press_op(OP_LOGY); else press_unary(U_LOG); break;
    case A_LN: press_unary(second ? U_EX : U_LN); break;
    case A_SIN: case A_COS: case A_TAN: case A_SEC: case A_CSC: case A_COT:
        press_unary(U_SIN + (a - A_SIN) + (second ? 6 : 0) + (hyp ? 12 : 0)); break;
    case A_FLOOR: press_unary(U_FLOOR); break;
    case A_CEIL: press_unary(U_CEIL); break;
    case A_DMS: press_unary(U_DMS); break;
    case A_DEGF: press_unary(U_DEG); break;
    case A_ANGLE: angle = (angle + 1) % 3; break;
    case A_FE: fe = !fe; break;
    case A_AND: press_op(OP_AND); break;
    case A_OR: press_op(OP_OR); break;
    case A_XOR: press_op(OP_XOR); break;
    case A_NAND: press_op(OP_NAND); break;
    case A_NOR: press_op(OP_NOR); break;
    case A_NOT: press_unary(U_NOT); break;
    case A_LSH: press_op(OP_LSH); break;
    case A_RSH: press_op(OP_RSH); break;
    case A_HEX: set_base(16); break;
    case A_DECB: set_base(10); break;
    case A_OCT: set_base(8); break;
    case A_BIN: set_base(2); break;
    case A_WORD: set_bits(bits == 64 ? 32 : bits == 32 ? 16 : bits == 16 ? 8 : 64); break;
    case A_SHIFT: shiftmode = (shiftmode + 1) % 3; break;
    case A_BITS: bitpad = !bitpad; if (sel_r >= 4) sel_r = -1; break;
    }
}

// ---------------------------------------------------------------- graphing
#define NF 5
enum { G_NUM, G_X, G_ADD, G_SUB, G_MUL, G_DIV, G_POW, G_NEG, G_FN };
typedef struct { u8 op, fn; double v; } Ins;
static char fx[NF][80] = { "x^2", "sin(x)", "", "", "" };
static Ins code[NF][160]; static int ncode[NF], fok[NF];
static int fsel, fedit, fcur;
static double gx = 0, gy = 0, gs = 0;          // the middle of the view, and units per pixel
static int trace; static double tx;
static const char *gp; static Ins *gc; static int gn, gbad;
static const char *const gfn[] = { "sinh", "cosh", "tanh", "asin", "acos", "atan", "sqrt", "cbrt", "floor", "ceil",
    "round", "sign", "sin", "cos", "tan", "sec", "csc", "cot", "abs", "exp", "log", "ln", 0 };
static void emit(int op, int fn, double v) { if (gn < 159) { gc[gn].op = (u8)op; gc[gn].fn = (u8)fn; gc[gn].v = v; gn++; } else gbad = 1; }
static void gskip(void) { while (*gp == ' ') gp++; }
static int alpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int isdig(int c) { return c >= '0' && c <= '9'; }
static void g_expr(void);
static void g_unary(void);
static void g_power(void);
static void g_atom(void) {
    gskip();
    char c = *gp;
    if (isdig(c) || c == '.') {
        double v = 0, f = 0.1; int any = 0;
        while (isdig(*gp)) { v = v * 10 + (*gp++ - '0'); any = 1; }
        if (*gp == '.') { gp++; while (isdig(*gp)) { v += (*gp++ - '0') * f; f /= 10; any = 1; } }
        if (!any) gbad = 1;
        emit(G_NUM, 0, v);
    } else if (c == '(') {
        gp++; g_expr(); gskip();
        if (*gp == ')') gp++; else gbad = 1;
    } else if (c == '|') {
        gp++; g_expr(); gskip();
        if (*gp == '|') gp++; else gbad = 1;
        emit(G_FN, 18, 0);
    } else if (alpha(c)) {
        for (int i = 0; gfn[i]; i++) {
            int n = slen(gfn[i]), ok = 1;
            for (int k = 0; k < n; k++) if ((gp[k] | 32) != gfn[i][k]) { ok = 0; break; }
            if (ok) { gp += n; g_power(); emit(G_FN, i, 0); return; }
        }
        if ((gp[0] | 32) == 'p' && (gp[1] | 32) == 'i') { gp += 2; emit(G_NUM, 0, PI); }
        else if ((c | 32) == 'x') { gp++; emit(G_X, 0, 0); }
        else if ((c | 32) == 'e') { gp++; emit(G_NUM, 0, 2.718281828459045); }
        else { gbad = 1; gp++; }
    } else { gbad = 1; if (*gp) gp++; }
}
static void g_power(void) { g_atom(); gskip(); if (*gp == '^') { gp++; g_unary(); emit(G_POW, 0, 0); } }
static void g_unary(void) {
    gskip();
    if (*gp == '-') { gp++; g_unary(); emit(G_NEG, 0, 0); }
    else if (*gp == '+') { gp++; g_unary(); }
    else g_power();
}
static void g_term(void) {
    g_unary();
    while (!gbad) {
        gskip();
        char c = *gp;
        if (c == '*' || c == '/') { gp++; g_unary(); emit(c == '*' ? G_MUL : G_DIV, 0, 0); }
        else if (c && (isdig(c) || c == '.' || alpha(c) || c == '(')) { g_power(); emit(G_MUL, 0, 0); }
        else break;
    }
}
static void g_expr(void) {
    g_term();
    while (!gbad) {
        gskip();
        if (*gp == '+' || *gp == '-') { char c = *gp++; g_term(); emit(c == '+' ? G_ADD : G_SUB, 0, 0); }
        else break;
    }
}
static void compile(int i) {
    const char *s = fx[i];
    while (*s == ' ') s++;
    if ((s[0] | 32) == 'y' && s[1] == '=') s += 2;
    else if ((s[0] | 32) == 'f' && s[1] == '(' && (s[2] | 32) == 'x' && s[3] == ')' && s[4] == '=') s += 5;
    gp = s; gc = code[i]; gn = 0; gbad = 0;
    gskip();
    if (!*gp) { ncode[i] = 0; fok[i] = 0; return; }
    g_expr(); gskip();
    if (*gp) gbad = 1;
    ncode[i] = gn;
    fok[i] = gbad ? -1 : 1;
}
static double geval(int i, double x) {
    double st[64]; int n = 0;
    for (int k = 0; k < ncode[i]; k++) {
        Ins *c = &code[i][k];
        switch (c->op) {
        case G_NUM: if (n < 64) st[n++] = c->v; break;
        case G_X: if (n < 64) st[n++] = x; break;
        case G_NEG: if (n) st[n - 1] = -st[n - 1]; break;
        case G_FN: if (n) {
            double a = st[n - 1], r = 0, s, co;
            switch (c->fn) {
            case 0: r = c_sinh(a); break; case 1: r = c_cosh(a); break; case 2: r = c_tanh(a); break;
            case 3: r = a > 1 || a < -1 ? 0.0 / 0.0 : c_asin(a); break;
            case 4: r = a > 1 || a < -1 ? 0.0 / 0.0 : c_acos(a); break;
            case 5: r = c_atan(a); break;
            case 6: r = a < 0 ? 0.0 / 0.0 : m_sqrt(a); break;
            case 7: r = a < 0 ? -m_exp(m_log(-a) / 3) : a == 0 ? 0 : m_exp(m_log(a) / 3); break;
            case 8: r = m_floor(a); break; case 9: r = -m_floor(-a); break; case 10: r = m_floor(a + 0.5); break;
            case 11: r = a > 0 ? 1 : a < 0 ? -1 : 0; break;
            case 12: case 13: case 14: case 15: case 16: case 17:
                sincos_(a, &s, &co);
                r = c->fn == 12 ? s : c->fn == 13 ? co : c->fn == 14 ? s / co : c->fn == 15 ? 1 / co : c->fn == 16 ? 1 / s : co / s;
                break;
            case 18: r = a < 0 ? -a : a; break;
            case 19: r = a > 700 ? 1e308 * 10 : m_exp(a); break;
            case 20: r = a <= 0 ? 0.0 / 0.0 : m_log(a) / LN10; break;
            case 21: r = a <= 0 ? 0.0 / 0.0 : m_log(a); break;
            }
            st[n - 1] = r;
        } break;
        default:
            if (n < 2) return 0.0 / 0.0;
            { double b = st[--n], a = st[n - 1], r;
              if (c->op == G_ADD) r = a + b; else if (c->op == G_SUB) r = a - b; else if (c->op == G_MUL) r = a * b;
              else if (c->op == G_DIV) r = a / b;
              else {
                  if (b == m_floor(b) && b >= -64 && b <= 64) { r = c_pow_int(a, (u64)(b < 0 ? -b : b)); if (b < 0) r = 1 / r; }
                  else if (a < 0) {                       // x^(1/3) of a negative x: an odd root
                      double inv = 1 / b, k = m_floor(inv + 0.5);
                      r = (inv - k < 1e-9 && k - inv < 1e-9 && ((i64)k & 1)) ? -m_exp(m_log(-a) * b) : 0.0 / 0.0;
                  } else r = a == 0 ? (b > 0 ? 0 : 1e308 * 10) : m_exp(b * m_log(a));
              }
              st[n - 1] = r; }
        }
    }
    return n == 1 ? st[0] : 0.0 / 0.0;
}
static int finite(double v) { return v == v && v < 1e300 && v > -1e300; }

// ---------------------------------------------------------------- dates
static i64 dnum(int y, int m, int d) {                     // days since 1970-01-01
    y -= m <= 2;
    i64 era = (y >= 0 ? y : y - 399) / 400;
    int yoe = (int)(y - era * 400), doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
static void civil(i64 z, int *y, int *m, int *d) {
    z += 719468;
    i64 era = (z >= 0 ? z : z - 146096) / 146097;
    int doe = (int)(z - era * 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp + (mp < 10 ? 3 : -9);
    *y = (int)(yoe + era * 400) + (*m <= 2);
}
static int leap(int y) { return (y % 4 == 0 && y % 100) || y % 400 == 0; }
static int mdays(int y, int m) { static const int n[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 }; return m == 2 && leap(y) ? 29 : n[m - 1]; }
static const char *const month_name[12] = { "January", "February", "March", "April", "May", "June", "July",
    "August", "September", "October", "November", "December" };
static const char *const day_name[7] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };
static int dsub, drow, dpart;                               // difference or add; the row; year/month/day
static int dt[2][3];                                       // the two dates: year, month, day
static int dadd = 1, dn[3];                                 // add or subtract; years, months, days
static int dtyped, dtv;                                     // digits typed into the field so far; their value
static void date_fix(int *v) { if (v[0] < 1) v[0] = 1; if (v[0] > 9999) v[0] = 9999; if (v[1] < 1) v[1] = 1; if (v[1] > 12) v[1] = 12; if (v[2] < 1) v[2] = 1; if (v[2] > mdays(v[0], v[1])) v[2] = mdays(v[0], v[1]); }
static void date_text(const int *v, char *o) {
    char t[12];
    scpy(o, day_name[((dnum(v[0], v[1], v[2]) + 4) % 7 + 7) % 7]); scat(o, ", ");
    scat(o, month_name[v[1] - 1]); scat(o, " ");
    itoa_s(v[2], t); scat(o, t); scat(o, ", ");
    itoa_s(v[0], t); scat(o, t);
}

// ---------------------------------------------------------------- converters
typedef struct { const char *name; double f, off; } Unit;   // base = value * f + off
typedef struct { const char *name; const Unit *u; int n, from, to; } Cat;
static const Unit u_vol[] = { { "Milliliters", 1e-3, 0 }, { "Cubic centimeters", 1e-3, 0 }, { "Liters", 1, 0 },
    { "Cubic meters", 1000, 0 }, { "Teaspoons (US)", 0.00492892159375, 0 }, { "Tablespoons (US)", 0.01478676478125, 0 },
    { "Fluid ounces (US)", 0.0295735295625, 0 }, { "Cups (US)", 0.2365882365, 0 }, { "Pints (US)", 0.473176473, 0 },
    { "Quarts (US)", 0.946352946, 0 }, { "Gallons (US)", 3.785411784, 0 }, { "Cubic inches", 0.016387064, 0 },
    { "Cubic feet", 28.316846592, 0 }, { "Cubic yards", 764.554857984, 0 }, { "Teaspoons (UK)", 0.00591938802083333, 0 },
    { "Tablespoons (UK)", 0.0177581640625, 0 }, { "Fluid ounces (UK)", 0.0284130625, 0 }, { "Pints (UK)", 0.56826125, 0 },
    { "Quarts (UK)", 1.1365225, 0 }, { "Gallons (UK)", 4.54609, 0 } };
static const Unit u_len[] = { { "Nanometers", 1e-9, 0 }, { "Microns", 1e-6, 0 }, { "Millimeters", 1e-3, 0 },
    { "Centimeters", 1e-2, 0 }, { "Meters", 1, 0 }, { "Kilometers", 1000, 0 }, { "Inches", 0.0254, 0 }, { "Feet", 0.3048, 0 },
    { "Yards", 0.9144, 0 }, { "Miles", 1609.344, 0 }, { "Nautical miles", 1852, 0 } };
static const Unit u_wt[] = { { "Carats", 0.0002, 0 }, { "Milligrams", 1e-6, 0 }, { "Centigrams", 1e-5, 0 },
    { "Decigrams", 1e-4, 0 }, { "Grams", 1e-3, 0 }, { "Dekagrams", 1e-2, 0 }, { "Hectograms", 0.1, 0 },
    { "Kilograms", 1, 0 }, { "Metric tonnes", 1000, 0 }, { "Ounces", 0.028349523125, 0 }, { "Pounds", 0.45359237, 0 },
    { "Stone", 6.35029318, 0 }, { "Short tons (US)", 907.18474, 0 }, { "Long tons (UK)", 1016.0469088, 0 } };
static const Unit u_temp[] = { { "Celsius", 1, 0 }, { "Fahrenheit", 5.0 / 9, -32.0 * 5 / 9 }, { "Kelvin", 1, -273.15 } };
static const Unit u_en[] = { { "Electron volts", 1.602176634e-19, 0 }, { "Joules", 1, 0 }, { "Kilojoules", 1000, 0 },
    { "Thermal calories", 4.184, 0 }, { "Food calories", 4184, 0 }, { "Foot-pounds", 1.3558179483314004, 0 },
    { "British thermal units", 1055.05585262, 0 }, { "Kilowatt-hours", 3.6e6, 0 } };
static const Unit u_area[] = { { "Square millimeters", 1e-6, 0 }, { "Square centimeters", 1e-4, 0 },
    { "Square meters", 1, 0 }, { "Hectares", 1e4, 0 }, { "Square kilometers", 1e6, 0 }, { "Square inches", 0.00064516, 0 },
    { "Square feet", 0.09290304, 0 }, { "Square yards", 0.83612736, 0 }, { "Acres", 4046.8564224, 0 },
    { "Square miles", 2589988.110336, 0 } };
static const Unit u_speed[] = { { "Centimeters per second", 0.01, 0 }, { "Meters per second", 1, 0 },
    { "Kilometers per hour", 1 / 3.6, 0 }, { "Feet per second", 0.3048, 0 }, { "Miles per hour", 0.44704, 0 },
    { "Knots", 1852.0 / 3600, 0 }, { "Mach", 340.3, 0 } };
static const Unit u_time[] = { { "Microseconds", 1e-6, 0 }, { "Milliseconds", 1e-3, 0 }, { "Seconds", 1, 0 },
    { "Minutes", 60, 0 }, { "Hours", 3600, 0 }, { "Days", 86400, 0 }, { "Weeks", 604800, 0 }, { "Years", 31536000, 0 } };
static const Unit u_pow[] = { { "Watts", 1, 0 }, { "Kilowatts", 1000, 0 }, { "Horsepower (US)", 745.69987158227022, 0 },
    { "Foot-pounds/minute", 0.0225969658055233, 0 }, { "BTUs/minute", 17.5842642103, 0 } };
static const Unit u_data[] = { { "Bits", 1, 0 }, { "Nibbles", 4, 0 }, { "Bytes", 8, 0 }, { "Kilobits", 1e3, 0 },
    { "Kibibits", 1024, 0 }, { "Kilobytes", 8e3, 0 }, { "Kibibytes", 8192, 0 }, { "Megabits", 1e6, 0 },
    { "Mebibits", 1048576, 0 }, { "Megabytes", 8e6, 0 }, { "Mebibytes", 8388608, 0 }, { "Gigabits", 1e9, 0 },
    { "Gibibits", 1073741824.0, 0 }, { "Gigabytes", 8e9, 0 }, { "Gibibytes", 8589934592.0, 0 }, { "Terabits", 1e12, 0 },
    { "Tebibits", 1099511627776.0, 0 }, { "Terabytes", 8e12, 0 }, { "Tebibytes", 8796093022208.0, 0 },
    { "Petabytes", 8e15, 0 }, { "Pebibytes", 9007199254740992.0, 0 } };
static const Unit u_pres[] = { { "Atmospheres", 101325, 0 }, { "Bars", 100000, 0 }, { "Kilopascals", 1000, 0 },
    { "Millimeters of mercury", 133.322387415, 0 }, { "Pascals", 1, 0 }, { "Pounds per square inch", 6894.757293168, 0 } };
static const Unit u_ang[] = { { "Degrees", 1, 0 }, { "Radians", 180 / PI, 0 }, { "Gradians", 0.9, 0 } };
#define CAT(n, u, a, b) { n, u, (int)(sizeof u / sizeof u[0]), a, b }
static Cat cats[] = { CAT("Volume", u_vol, 10, 2), CAT("Length", u_len, 3, 6), CAT("Weight and mass", u_wt, 7, 10),
    CAT("Temperature", u_temp, 0, 1), CAT("Energy", u_en, 1, 4), CAT("Area", u_area, 2, 6), CAT("Speed", u_speed, 2, 4),
    CAT("Time", u_time, 4, 3), CAT("Power", u_pow, 1, 2), CAT("Data", u_data, 9, 10), CAT("Pressure", u_pres, 0, 1),
    CAT("Angle", u_ang, 0, 1) };
#define NCAT (int)(sizeof cats / sizeof cats[0])
static char centry[40] = "0";
static int cfocus;
static double conv(double v, const Unit *a, const Unit *b) { return ((v * a->f + a->off) - b->off) / b->f; }

// ---------------------------------------------------------------- the list of modes
static const char *const menu_items[] = { "\x01" "Calculator", "Standard", "Scientific", "Graphing", "Programmer",
    "Date calculation", "\x01" "Converter", "Volume", "Length", "Weight and mass", "Temperature", "Energy", "Area",
    "Speed", "Time", "Power", "Data", "Pressure", "Angle", "\x01" "", "Quit" };
#define NMENU (int)(sizeof menu_items / sizeof menu_items[0])
static int menu_on, menu_sel, help_on;
static const char *mode_title(void) {
    static const char *const t[] = { "Standard", "Scientific", "Graphing", "Programmer", "Date calculation" };
    return mode == M_CONV ? cats[cat].name : t[mode];
}
static int menu_index(void) { return mode == M_CONV ? 7 + cat : 1 + mode; }
static void set_mode(int m, int c) {
    N keep = shown();
    int was_prog = mode == M_PROG;
    if (m == M_CONV && (mode != M_CONV || cat != c)) { scpy(centry, "0"); cfocus = 0; }
    mode = m; cat = c;
    if (m <= M_PROG && m != M_GRAPH) {
        clear_all();
        if (was_prog && m != M_PROG) { keep.d = (double)keep.i; }
        if (!was_prog && m == M_PROG) {
            double d = keep.d;
            keep.i = d >= 9.2e18 || d <= -9.2e18 || d != d ? 0 : (i64)d;
            keep.i = norm(keep.i);
        }
        cur = keep;
        if (cur.d != 0 || cur.i != 0) have_cur = 1;
    }
    sel_r = -1; trace = 0; fedit = 0; hist_focus = 0;
}

// ---------------------------------------------------------------- drawing
static int TX, TS;                       // text sizes: small and big
static void draw_title(void) {
    char t[80];
    scpy(t, "\x96  "); scat(t, mode_title());
    text(sc(18), sc(16), TS, C_TEXT, t);
    text_r(W - sc(16), sc(20), TX, C_DIM, "Tab modes   F1 keys");
}
static void draw_hint(const char *s) { text(sc(18), H - sc(24), TX, C_DIM, esc_ready ? "Esc again to quit calc" : s); }
static void draw_side(int x0) {                     // history and memory, on the right
    gfx_rect(x0, sc(56), 1 > sc(1) ? 1 : sc(1), H - sc(90), C_LINE);
    int x = x0 + sc(18), xr = W - sc(18), w = xr - x, y = sc(60);
    char t[300];
    text(x, y, TX, hist_focus ? C_ACC : C_TEXT, mode == M_PROG ? "History (not kept here)" : "History");
    y += sc(30);
    int mid = (H - sc(40)) * 11 / 20, per = sc(56);
    if (!nhist || mode == M_PROG) text(x, y, TX, C_DIM, "There's no history yet");
    for (int i = 0; i < nhist && mode != M_PROG && y + per <= mid; i++) {
        if (hist_focus && i == hist_sel) rrect(x - sc(6), y - sc(4), w + sc(12), per - sc(4), sc(4), 0x343434);
        text_rfit(xr, y, TX, C_DIM, hist[i].e, w);
        text_rfit(xr, y + sc(22), TX, C_TEXT, hist[i].r, w);
        y += per;
    }
    y = mid + sc(10);
    gfx_rect(x, y - sc(8), w, 1, C_LINE);
    text(x, y, TX, C_TEXT, "Memory");
    y += sc(30);
    if (!nmem) text(x, y, TX, C_DIM, "There's nothing saved in memory");
    for (int i = 0; i < nmem && y + sc(30) <= H - sc(40); i++) {
        if (mode == M_PROG) fmt_int(mem[i].i, pbase, t, 1); else fmt(mem[i].d, t);
        text_rfit(xr, y, TX, C_TEXT, t, w);
        y += sc(30);
    }
}
static void draw_calc(void) {
    int mw = W * 64 / 100, xr = mw - sc(20), xl = sc(18);
    draw_title();
    // the expression line and the number
    char t[400], g[400];
    scpy(t, base_txt);
    if (cur_shown && !after_eq) scat(t, cur_txt);
    text_rfit(xr, sc(62), TX, C_DIM, t, xr - xl);
    if (err) scpy(g, err_msg);
    else if (typing) { if (mode == M_PROG) { N v = parse_entry(); fmt_int(v.i, pbase, g, 1); } else group_entry(entry, g); }
    else if (mode == M_PROG) fmt_int(cur.i, pbase, g, 1);
    else fmt_g(cur.d, g, 15, 1, fe);
    int z = sc(8);
    if (err) z = sc(5);
    while (z > 2 && tw(g, z) > xr - xl) z--;
    text_r(xr, sc(84) + (sc(8) - z) * 7, z, C_TEXT, g);
    int gy0 = sc(150);
    if (mode == M_PROG) {                                    // the number in each base
        static const int bases[4] = { 16, 10, 8, 2 };
        static const char *const bn[4] = { "HEX", "DEC", "OCT", "BIN" };
        N v = shown();
        for (int i = 0; i < 4; i++) {
            int y = sc(146) + i * sc(24);
            if (bases[i] == pbase) gfx_rect(xl, y - sc(3), sc(4), sc(20), C_ACC);
            text(xl + sc(12), y, TX, bases[i] == pbase ? C_TEXT : C_DIM, bn[i]);
            fmt_int(err ? 0 : v.i, bases[i], g, 1);
            int zz = TX;
            if (tw(g, zz) > xr - xl - sc(80)) zz = 1;
            text(xl + sc(80), y + (TX - zz) * 3, zz, bases[i] == pbase ? C_TEXT : C_DIM, g);
        }
        gy0 = sc(246);
    }
    // the buttons
    int nr; const Row *rw = rows(&nr);
    int gb = H - sc(36), gap = sc(4);
    int fullrows = nr + (bitpad && mode == M_PROG ? 6 : 0);
    int rh = (gb - gy0) / fullrows;
    for (int r = 0; r < nr; r++) {
        int n = rw[r].n, bw = (mw - 2 * xl - (n - 1) * gap) / n, y = gy0 + r * rh, h = rh - gap;
        if (r == 0) h = rh * 3 / 4;
        for (int c = 0; c < n; c++) {
            int a = rw[r].a[c], x = xl + c * (bw + gap);
            char b[24];
            const char *l = label(a, b);
            int numkey = a < 16 || a == A_DOT || a == A_NEG;
            u32 bg = r == 0 ? C_BG : a == A_EQ ? C_ACC : numkey ? C_NUM : C_FN;
            if (a == flash_act && time_us() < flash_until) bg = a == A_EQ ? 0x80d8ff : bg + 0x202020;
            u32 fg = a == A_EQ ? 0x000000 : C_TEXT;
            int on_ = (a == A_2ND && second) || (a == A_HYP && hyp) || (a == A_FE && fe) || (a == A_BITS && bitpad) ||
                      (a == A_HEX && pbase == 16) || (a == A_DECB && pbase == 10) || (a == A_OCT && pbase == 8) || (a == A_BIN && pbase == 2);
            if (on_) fg = C_ACC;
            if (disabled(a)) fg = C_OFF;
            rrect(x, y, bw, h, sc(5), bg);
            int lz = a < 16 ? TS : TX;
            if (tw(l, lz) > bw - sc(8)) lz = lz > 1 ? lz - 1 : 1;
            text_c(x + bw / 2, y + (h - 7 * lz) / 2, lz, fg, l);
            if (r == sel_r && c == sel_c) frame(x, y, bw, h, sc(2) > 1 ? sc(2) : 1, C_TEXT);
        }
    }
    if (mode == M_PROG && bitpad) {                         // the 64 bits, four rows of 16
        N v = shown();
        u64 u = (u64)(err ? 0 : v.i) & umask();
        int y0 = gy0 + nr * rh + sc(6), cw = (mw - 2 * xl) / 16, ch = (gb - y0) / 4;
        for (int i = 0; i < 64; i++) {
            int bit = 63 - i, row = i / 16, col = i % 16, x = xl + col * cw + (col / 4) * 0, y = y0 + row * ch;
            int live = bit < bits;
            char b[2] = { (char)('0' + (int)(u >> bit & 1)), 0 };
            if (bit == bitcur) rrect(x + sc(2), y + sc(2), cw - sc(4), ch - sc(4), sc(4), 0x3a4a5a);
            text_c(x + cw / 2, y + sc(6), TS, live ? C_TEXT : C_OFF, b);
            if (bit % 4 == 0) { char nb[4]; itoa_s(bit, nb); text_c(x + cw / 2, y + sc(6) + 7 * TS + sc(4), 1, C_DIM, nb); }
        }
    }
    // what the selected button is
    if (sel_r >= 0 && sel_r < nr) {
        char b[24], h[160];
        int a = rw[sel_r].a[sel_c];
        scpy(h, "Space presses "); scat(h, label(a, b));
        const char *k = key_name(a);
        if (*k) { scat(h, "   key: "); scat(h, k); }
        draw_hint(h);
    } else if (mode == M_PROG && bitpad) draw_hint("arrows choose a bit, Space flips it   k: the number keys again");
    else if (hist_focus) draw_hint("up/down choose, Enter brings it back, Del removes it, Ctrl+D clears it all, Esc goes back");
    else if (esc_ready) draw_hint("Esc again to quit calc");
    else draw_hint("arrows choose a button, Space presses it   Esc C   Del CE   F2 history");
    draw_side(mw);
}
static void draw_graph(void) {
    int lw = W * 30 / 100, px0 = lw, py0 = sc(52), px1 = W, py1 = H - sc(34), pw = px1 - px0, ph = py1 - py0;
    if (gs == 0) gs = 20.0 / pw;
    draw_title();
    // the list of curves
    int y = sc(66);
    char t[120];
    for (int i = 0; i < NF; i++) {
        int sel = i == fsel;
        if (sel) rrect(sc(10), y - sc(8), lw - sc(20), sc(44), sc(5), fedit ? 0x2c3a46 : 0x333333);
        gfx_rect(sc(18), y + sc(2), sc(6), sc(24), curve_col[i]);
        scpy(t, "y = "); scat(t, fx[i]);
        int z = TX;
        text(sc(32), y + sc(6), z, fok[i] < 0 ? 0xff7070 : C_TEXT, t);
        if (sel && fedit) {
            int cx = sc(32) + (4 + fcur) * 6 * z;
            gfx_rect(cx - z, y + sc(2), z, 9 * z, C_ACC);
        }
        if (fok[i] < 0) text(sc(32), y + sc(28), 1, 0xff7070, "can't read this");
        y += sc(52);
    }
    y += sc(10);
    static const char *const help_[] = { "PgUp/PgDn choose a curve", "Enter changes it, Del empties it",
        "arrows move,  + - zoom", "Home: the middle again", "t traces along a curve", "",
        "Write curves with x:", "  2x^2 - 3x + 1", "  sin(x)/x    |x|    sqrt(x)", "  ln(x)  log(x)  e^x  pi",
        "  asin acos atan sinh cosh", "  tanh floor ceil round" };
    for (int i = 0; i < (int)(sizeof help_ / sizeof help_[0]); i++) { text(sc(18), y, 1 + (S >= 1.5f), C_DIM, help_[i]); y += sc(16); }
    // the grid and axes
    gfx_rect(px0, py0, pw, ph, 0x1a1a1a);
    double cxp = px0 + pw / 2.0, cyp = py0 + ph / 2.0;
    double raw = 90 * gs, mag = p10((int)m_floor(m_log(raw) / LN10)), step = mag;
    if (step < raw) step = 2 * mag;
    if (step < raw) step = 5 * mag;
    if (step < raw) step = 10 * mag;
    double xa = gx - (cxp - px0) * gs, xb = gx + (px1 - cxp) * gs, ya = gy - (py1 - cyp) * gs, yb = gy + (cyp - py0) * gs;
    int axis_x = (int)(cxp - gx / gs), axis_y = (int)(cyp + gy / gs);
    int lx = axis_x < px0 + sc(4) ? px0 + sc(4) : axis_x > px1 - sc(40) ? px1 - sc(40) : axis_x;
    int ly = axis_y < py0 + sc(4) ? py0 + sc(4) : axis_y > py1 - sc(16) ? py1 - sc(16) : axis_y;
    for (double v = m_floor(xa / step) * step; v <= xb; v += step) {
        int sx = (int)(cxp + (v - gx) / gs);
        if (sx < px0 || sx >= px1) continue;
        gfx_rect(sx, py0, 1, ph, 0x2e2e2e);
        if (v > -step / 2 && v < step / 2) continue;
        fmt_g(v, t, 6, 0, 0); text(sx + sc(3), ly + sc(4), 1 + (S >= 1.5f), C_DIM, t);
    }
    for (double v = m_floor(ya / step) * step; v <= yb; v += step) {
        int sy = (int)(cyp - (v - gy) / gs);
        if (sy < py0 || sy >= py1) continue;
        gfx_rect(px0, sy, pw, 1, 0x2e2e2e);
        if (v > -step / 2 && v < step / 2) continue;
        fmt_g(v, t, 6, 0, 0); text(lx + sc(4), sy + sc(3), 1 + (S >= 1.5f), C_DIM, t);
    }
    if (axis_x >= px0 && axis_x < px1) gfx_rect(axis_x, py0, sc(2) > 1 ? sc(2) : 1, ph, 0x8a8a8a);
    if (axis_y >= py0 && axis_y < py1) gfx_rect(px0, axis_y, pw, sc(2) > 1 ? sc(2) : 1, 0x8a8a8a);
    // the curves: each column joined to the one before
    int th = sc(2) > 1 ? sc(2) : 1;
    for (int i = 0; i < NF; i++) {
        if (fok[i] <= 0) continue;
        int have = 0; double psy = 0;
        for (int sx = px0; sx < px1; sx++) {
            double x = gx + (sx - cxp) * gs, v = geval(i, x);
            if (!finite(v)) { have = 0; continue; }
            double sy = cyp - (v - gy) / gs;
            if (sy < -1e6) sy = -1e6;
            if (sy > 1e6) sy = 1e6;
            double a = sy, b = sy;
            if (have && (psy - sy < ph && sy - psy < ph)) { if (psy < a) a = psy; if (psy > b) b = psy; }
            if (b >= py0 && a < py1) {
                int ya_ = a < py0 ? py0 : (int)a, yb_ = b >= py1 ? py1 - 1 : (int)b;
                gfx_rect(sx, ya_ - th / 2, th, yb_ - ya_ + th, curve_col[i]);
            }
            psy = sy; have = 1;
        }
    }
    if (trace && fok[fsel] > 0) {
        double v = geval(fsel, tx);
        int sx = (int)(cxp + (tx - gx) / gs);
        gfx_rect(sx, py0, 1, ph, 0x606060);
        char a[40], b[40];
        fmt_g(tx, a, 6, 0, 0);
        if (finite(v)) {
            int sy = (int)(cyp - (v - gy) / gs);
            if (sy >= py0 && sy < py1) { gfx_circle(sx, sy, sc(6), C_TEXT); gfx_circle(sx, sy, sc(4), curve_col[fsel]); }
            fmt_g(v, b, 8, 0, 0);
        } else scpy(b, "none");
        scpy(t, "x = "); scat(t, a); scat(t, "   y = "); scat(t, b);
        int bx = px0 + sc(10), by = py0 + sc(10);
        rrect(bx, by, tw(t, TX) + sc(20), sc(30), sc(5), 0x303030);
        text(bx + sc(10), by + sc(8), TX, C_TEXT, t);
    }
    draw_hint(fedit ? "typing changes the curve; Enter or Esc: done" : trace ? "left/right move along it, up/down another curve, t stops tracing" :
              "PgUp/PgDn curve   Enter change it   arrows move   + - zoom   t trace   Esc quit");
}
static void draw_date(void) {
    draw_title();
    int x = sc(40), y = sc(80), z = TS;
    char t[120], v[40];
    const char *mode_line = dsub ? "Add or subtract days" : "Difference between dates";
    int nrows = dsub ? 6 : 3;
    for (int r = 0; r < nrows; r++) {
        int sel = r == drow;
        u32 c = sel ? C_TEXT : C_DIM;
        int yy = y + r * sc(70);
        if (sel) rrect(x - sc(14), yy - sc(10), W - 2 * x + sc(28), sc(58), sc(6), 0x2e2e2e);
        if (r == 0) { text(x, yy, TX, C_DIM, "Calculation"); scpy(t, "\x94 "); scat(t, mode_line); scat(t, " \x93"); text(x + sc(200), yy, z, c, t); continue; }
        if (r == 1 || (!dsub && r == 2)) {
            int *d = dt[r - 1];
            text(x, yy, TX, C_DIM, r == 1 ? "From" : "To");
            int xx = x + sc(200);
            for (int p = 0; p < 3; p++) {
                int pv = sel && p == dpart && dtyped ? dtv : d[p];
                if (p == 0) itoa_s(pv, v); else { v[0] = (char)('0' + pv / 10 % 10); v[1] = (char)('0' + pv % 10); v[2] = 0; }
                if (sel && p == dpart) rrect(xx - sc(4), yy - sc(4), tw(v, z) + sc(8), 7 * z + sc(8), sc(4), 0x3a5a78);
                text(xx, yy, z, c, v);
                xx += tw(v, z) + sc(4);
                if (p < 2) { text(xx, yy, z, C_DIM, "-"); xx += tw("-", z) + sc(4); }
            }
            date_text(d, t);
            text(xx + sc(30), yy + sc(4), TX, C_DIM, t);
            continue;
        }
        if (r == 2) { text(x, yy, TX, C_DIM, "Operation"); text(x + sc(200), yy, z, c, dadd ? "\x94 Add \x93" : "\x94 Subtract \x93"); continue; }
        static const char *const nn[3] = { "Years", "Months", "Days" };
        text(x, yy, TX, C_DIM, nn[r - 3]);
        itoa_s(dn[r - 3], v);
        text(x + sc(200), yy, z, c, v);
    }
    int ry = y + nrows * sc(70) + sc(20);
    if (!dsub) {
        int *a = dt[0], *b = dt[1];
        i64 na = dnum(a[0], a[1], a[2]), nb = dnum(b[0], b[1], b[2]);
        if (na > nb) { int *s = a; a = b; b = s; i64 k = na; na = nb; nb = k; }
        text(x, ry, TX, C_DIM, "Difference");
        if (na == nb) text(x, ry + sc(30), sc(4), C_TEXT, "Same dates");
        else {
            int yy = b[0] - a[0], mm = b[1] - a[1], dd = b[2] - a[2];
            if (dd < 0) { mm--; int pm = b[1] == 1 ? 12 : b[1] - 1, py = b[1] == 1 ? b[0] - 1 : b[0]; dd += mdays(py, pm); }
            if (mm < 0) { yy--; mm += 12; }
            int ww = dd / 7; dd %= 7;
            t[0] = 0;
            int parts[4] = { yy, mm, ww, dd };
            static const char *const pn[4] = { "year", "month", "week", "day" };
            for (int i = 0; i < 4; i++) {
                if (!parts[i]) continue;
                if (t[0]) scat(t, ", ");
                itoa_s(parts[i], v); scat(t, v); scat(t, " "); scat(t, pn[i]);
                if (parts[i] != 1) scat(t, "s");
            }
            int zz = sc(4);
            while (zz > 1 && tw(t, zz) > W - 2 * x) zz--;
            text(x, ry + sc(30), zz, C_TEXT, t);
            itoa_s(nb - na, v); scpy(t, v); scat(t, nb - na == 1 ? " day" : " days");
            text(x, ry + sc(30) + 7 * zz + sc(14), TS, C_DIM, t);
        }
    } else {
        int r[3];
        int sg = dadd ? 1 : -1;
        int y0 = dt[0][0] + sg * dn[0], m0 = dt[0][1] + sg * dn[1];
        while (m0 > 12) { m0 -= 12; y0++; }
        while (m0 < 1) { m0 += 12; y0--; }
        text(x, ry, TX, C_DIM, "Date");
        if (y0 < 1 || y0 > 9999) text(x, ry + sc(30), sc(4), C_TEXT, "Outside the calendar");
        else {
            int d0 = dt[0][2] > mdays(y0, m0) ? mdays(y0, m0) : dt[0][2];
            i64 z0 = dnum(y0, m0, d0) + sg * dn[2];
            civil(z0, &r[0], &r[1], &r[2]);
            if (r[0] < 1 || r[0] > 9999) text(x, ry + sc(30), sc(4), C_TEXT, "Outside the calendar");
            else { date_text(r, t); int zz = sc(4); while (zz > 1 && tw(t, zz) > W - 2 * x) zz--; text(x, ry + sc(30), zz, C_TEXT, t); }
        }
    }
    draw_hint("up/down a line   left/right a part   type digits, or + - to change it   t today   Esc quit");
}
static void draw_conv(void) {
    draw_title();
    Cat *c = &cats[cat];
    int x = sc(40), y = sc(80);
    char t[80], g[100];
    double v = 0;
    { // the typed number
        const char *p = centry; int neg = 0; double f = 0.1; int dot = 0;
        if (*p == '-') { neg = 1; p++; }
        for (; *p; p++) { if (*p == '.') { dot = 1; continue; } if (!dot) v = v * 10 + (*p - '0'); else { v += (*p - '0') * f; f /= 10; } }
        if (neg) v = -v;
    }
    double r = conv(v, &c->u[c->from], &c->u[c->to]);
    group_entry(centry, g);
    int z = sc(8);
    while (z > 2 && tw(g, z) > W - 2 * x) z--;
    text(x, y, z, C_TEXT, g);
    scpy(t, "\x94 "); scat(t, c->u[c->from].name); scat(t, " \x93");
    if (cfocus == 0) rrect(x - sc(8), y + sc(64), tw(t, TS) + sc(16), sc(34), sc(5), 0x333333);
    text(x, y + sc(72), TS, cfocus == 0 ? C_TEXT : C_DIM, t);
    y += sc(130);
    fmt(r, g);
    z = sc(8);
    while (z > 2 && tw(g, z) > W - 2 * x) z--;
    text(x, y, z, C_TEXT, g);
    scpy(t, "\x94 "); scat(t, c->u[c->to].name); scat(t, " \x93");
    if (cfocus == 1) rrect(x - sc(8), y + sc(64), tw(t, TS) + sc(16), sc(34), sc(5), 0x333333);
    text(x, y + sc(72), TS, cfocus == 1 ? C_TEXT : C_DIM, t);
    y += sc(130);
    text(x, y, TX, C_DIM, "\x95 In every unit");
    y += sc(30);
    int cols = 2, colw = (W - 2 * x) / cols, per = (c->n + cols - 1) / cols;
    for (int i = 0; i < c->n; i++) {
        int cx = x + (i / per) * colw, cy = y + (i % per) * sc(24);
        if (cy > H - sc(50)) continue;
        fmt_g(conv(v, &c->u[c->from], &c->u[i]), g, 10, 1, 0);
        scat(g, "  "); scat(g, c->u[i].name);
        text(cx, cy, TX, i == c->to ? C_TEXT : C_DIM, g);
    }
    draw_hint("type a number   up/down: the from or to unit   left/right change it   Space swaps   Esc clear / quit");
}
static void draw_menu(void) {
    int w = sc(320), y = sc(52);
    gfx_rect(0, 0, w, H, 0x2b2b2b);
    gfx_rect(w, 0, sc(2), H, 0x111111);
    for (int i = 0; i < NMENU; i++) {
        const char *s = menu_items[i];
        if (s[0] == 1) { y += sc(8); text(sc(20), y, TX, C_DIM, s + 1); y += sc(26); continue; }
        int sel = i == menu_sel, here = i == menu_index();
        if (sel) rrect(sc(10), y - sc(6), w - sc(20), sc(28), sc(5), 0x3d3d3d);
        if (here) gfx_rect(sc(12), y - sc(2), sc(4), sc(20), C_ACC);
        text(sc(28), y, TX, sel ? C_TEXT : 0xd0d0d0, s);
        y += sc(29);
    }
}
static void draw_help(void) {
    static const char *const std_keys[] = { "0-9 .     numbers         + - * /   operators       Enter or =   equals",
        "Esc   C (and quits when it's clear)    Del   CE    Backspace   one digit", "F9  +/-     r  1/x     q  x\x82     @  \x84x     %  percent",
        "Ctrl+M  MS    Ctrl+R  MR    Ctrl+P  M+    Ctrl+Q  M-    Ctrl+L  MC", "F2  choose from the history   Ctrl+D  clear it",
        "arrows + Space  press the buttons on the screen", "Tab  modes    Alt+1..5  Standard Scientific Graphing Programmer Date", 0 };
    static const char *const sci_keys[] = { "( )  brackets    y or ^  x\x86    Ctrl+Y  \x86\x84x    #  x\x83    Ctrl+B  \x83\x84x",
        "!  n!    l  log    n  ln    Ctrl+N  e\x87    Ctrl+G  10\x87    |  |x|    d  mod", "s o t  sin cos tan    S O T  inverse    Ctrl+S Ctrl+O Ctrl+T  hyperbolic",
        "i  2nd    h  hyp    p  \x85    e  e    x  exp    v  F-E    m  \x91" "dms", "F3  degrees    F4  radians    F5  gradians", 0 };
    static const char *const prog_keys[] = { "A-F  hex digits    F5 HEX   F6 DEC   F7 OCT   F8 BIN", "w  QWORD DWORD WORD BYTE  (F2 F3 F4: DWORD WORD BYTE)",
        "&  AND    |  OR    ^  XOR    ~  NOT    <  Lsh    >  Rsh    %  mod", "j  shift kind (arithmetic, logical, rotate)    k  the bit keypad", 0 };
    int x = sc(40), y = sc(60);
    gfx_rect(sc(20), sc(40), W - sc(40), H - sc(80), 0x2b2b2b);
    frame(sc(20), sc(40), W - sc(40), H - sc(80), 1, C_LINE);
    text(x, y, TS, C_TEXT, "Keys"); y += sc(40);
    if (mode <= M_PROG && mode != M_GRAPH) {
        for (int i = 0; std_keys[i]; i++) { text(x, y, TX, 0xdddddd, std_keys[i]); y += sc(28); }
        y += sc(10);
        const char *const *k = mode == M_SCI ? sci_keys : mode == M_PROG ? prog_keys : 0;
        for (int i = 0; k && k[i]; i++) { text(x, y, TX, 0xdddddd, k[i]); y += sc(28); }
    } else {
        static const char *const other[] = { "Tab  modes      Alt+1..5  Standard Scientific Graphing Programmer Date",
            "Esc  quits (in Converter: clears the number first)    Ctrl+C  quits", 0 };
        for (int i = 0; other[i]; i++) { text(x, y, TX, 0xdddddd, other[i]); y += sc(28); }
        y += sc(10);
        text(x, y, TX, C_DIM, "The line at the bottom of the screen says what the keys do here.");
    }
    text(x, H - sc(80), TX, C_DIM, "any key to go back");
}
static void draw(void) {
    gfx_clear(C_BG);
    if (mode == M_GRAPH) draw_graph();
    else if (mode == M_DATE) draw_date();
    else if (mode == M_CONV) draw_conv();
    else draw_calc();
    if (menu_on) draw_menu();
    if (help_on) draw_help();
    gfx_show();
}

// ---------------------------------------------------------------- keys
static int ctrl_held(void) { return key_held(K_LCTRL) || key_held(K_RCTRL); }
static int alt_held(void) { return key_held(K_LALT) || key_held(K_RALT); }
static int calc_key(int k, int ctrl) {                     // the action for a key, or -1
    if (ctrl) {
        switch (k) {
        case '\r': case '\n': return A_MS;
        case CTRL('r'): return A_MR;
        case CTRL('p'): return A_MP;
        case CTRL('q'): return A_MM;
        case CTRL('l'): return A_MC;
        }
        if (mode == M_SCI) switch (k) {
            case CTRL('s'): return A_U + U_SIN + 12; case CTRL('o'): return A_U + U_SIN + 13; case CTRL('t'): return A_U + U_SIN + 14;
            case CTRL('g'): return A_U + U_10X; case CTRL('n'): return A_U + U_EX; case CTRL('b'): return A_U + U_CBRT;
        }
    }
    if (mode == M_SCI && k == CTRL('y')) return -2;               // y√x (an operator)
    if (k >= '0' && k <= '9') return k - '0';
    if (mode == M_PROG && pbase == 16) { if (k >= 'a' && k <= 'f') return k - 'a' + 10; if (k >= 'A' && k <= 'F') return k - 'A' + 10; }
    switch (k) {
    case '.': case ',': return A_DOT;
    case '+': return A_ADD; case '-': return A_SUB; case '*': return A_MUL; case '/': return A_DIV;
    case '=': case '\r': case '\n': return A_EQ;
    case '\b': case 127: return A_BS;
    case K_DEL: return A_CE;
    case K_F9: return A_NEG;
    case '(': return mode == M_STD ? -1 : A_LP;
    case ')': return mode == M_STD ? -1 : A_RP;
    }
    if (mode == M_PROG) switch (k) {
        case '%': return A_MOD; case '&': return A_AND; case '|': return A_OR; case '^': return A_XOR; case '~': return A_NOT;
        case '<': return A_LSH; case '>': return A_RSH; case K_F5: return A_HEX; case K_F6: return A_DECB; case K_F7: return A_OCT;
        case K_F8: return A_BIN; case 'w': case 'W': return A_WORD; case 'j': case 'J': return A_SHIFT; case 'k': case 'K': return A_BITS;
        case K_F2: return -3; case K_F3: return -4; case K_F4: return -5;
    }
    switch (k) { case 'r': case 'R': return A_INV; case '@': return A_U + U_SQRT; case 'q': case 'Q': return A_U + U_SQR; case '%': return A_PCT; }
    if (mode == M_SCI) switch (k) {
        case '^': case 'y': case 'Y': return -6;
        case '#': return A_U + U_CUBE; case '!': return A_FACT; case 's': return A_U + U_SIN; case 'o': return A_U + U_SIN + 1;
        case 't': return A_U + U_SIN + 2; case 'S': return A_U + U_SIN + 6; case 'O': return A_U + U_SIN + 7; case 'T': return A_U + U_SIN + 8;
        case 'l': case 'L': return A_U + U_LOG; case 'n': case 'N': return A_U + U_LN; case 'p': case 'P': return A_PI;
        case 'e': case 'E': return A_E; case 'x': case 'X': return A_EXP; case 'd': case 'D': return A_MOD; case 'v': case 'V': return A_FE;
        case 'm': case 'M': return A_DMS; case 'h': case 'H': return A_HYP; case 'i': case 'I': return A_2ND; case '|': return A_ABS;
        case K_F3: return -7; case K_F4: return -8; case K_F5: return -9;
    }
    return -1;
}
static void flash(int a) { flash_act = a; flash_until = time_us() + 150000; }
static void key_calc(int k) {
    int ctrl = ctrl_held();
    if (hist_focus) {
        if (k == K_UP && hist_sel > 0) hist_sel--;
        else if (k == K_DOWN && hist_sel < nhist - 1) hist_sel++;
        else if ((k == '\r' || k == '\n') && nhist) {
            clear_all(); scpy(base_txt, hist[hist_sel].e); cur = hist[hist_sel].v; after_eq = 1; have_cur = 1; hist_focus = 0;
        } else if (k == K_DEL && nhist) {
            for (int i = hist_sel; i < nhist - 1; i++) hist[i] = hist[i + 1];
            nhist--;
            if (hist_sel >= nhist) hist_sel = nhist - 1;
            if (!nhist) hist_focus = 0;
        } else if (k == CTRL('d')) { nhist = 0; hist_focus = 0; }
        else if (k == K_ESC || k == K_F2 || (k == '\b' && ctrl)) hist_focus = 0;
        return;
    }
    if (k == CTRL('d')) { nhist = 0; return; }
    if ((k == K_F2 && mode != M_PROG) || (k == '\b' && ctrl)) { if (nhist && mode != M_PROG) { hist_focus = 1; hist_sel = 0; } return; }
    if (k == K_ESC) {
        if (!is_clear()) { clear_all(); flash(A_C); esc_ready = 0; }
        else if (esc_ready) quit = 1;
        else esc_ready = 1;                                      // one more Esc quits
        return;
    }
    esc_ready = 0;
    if (mode == M_PROG && bitpad && (k == K_LEFT || k == K_RIGHT || k == K_UP || k == K_DOWN || k == ' ')) {
        if (k == K_LEFT && bitcur < 63) bitcur++;
        if (k == K_RIGHT && bitcur > 0) bitcur--;
        if (k == K_UP && bitcur < 48) bitcur += 16;
        if (k == K_DOWN && bitcur >= 16) bitcur -= 16;
        if (k == ' ' && bitcur < bits && !err) {
            if (after_eq) { N r = cur; clear_all(); cur = r; }
            N v = shown();
            v.i = norm((i64)((u64)v.i ^ (1ull << bitcur)));
            cur = v; typing = 0; cur_shown = 0; have_cur = 1;
        }
        return;
    }
    int nr; const Row *rw = rows(&nr);
    if (k == K_UP || k == K_DOWN || k == K_LEFT || k == K_RIGHT) {
        if (sel_r < 0) { sel_r = nr - 1; sel_c = rw[sel_r].n / 2; return; }
        int n = rw[sel_r].n;
        if (k == K_LEFT) sel_c = (sel_c + n - 1) % n;
        if (k == K_RIGHT) sel_c = (sel_c + 1) % n;
        if (k == K_UP || k == K_DOWN) {
            int nr2 = (sel_r + (k == K_UP ? nr - 1 : 1)) % nr, n2 = rw[nr2].n;
            sel_c = ((sel_c * 2 + 1) * n2 / n) / 2;
            if (sel_c >= n2) sel_c = n2 - 1;
            sel_r = nr2;
        }
        return;
    }
    if (k == ' ' && sel_r >= 0 && sel_r < nr) {
        int a = rw[sel_r].a[sel_c];
        if (!disabled(a)) { act(a); flash(a); }
        return;
    }
    int a = calc_key(k, ctrl);
    switch (a) {
    case -2: case -6: press_op(a == -2 ? OP_ROOT : OP_POW); flash(A_POW); return;
    case -3: set_bits(32); return;
    case -4: set_bits(16); return;
    case -5: set_bits(8); return;
    case -7: angle = 0; return;
    case -8: angle = 1; return;
    case -9: angle = 2; return;
    }
    if (a < 0 || disabled(a)) return;
    act(a);
    flash(a >= A_U ? (a == A_U + U_SQR ? A_SQR : a == A_U + U_SQRT ? A_SQRT : -1) : a);
}
static void esc_quit(void) { if (esc_ready) quit = 1; else esc_ready = 1; }
static void key_graph(int k) {
    double pw = W * 70 / 100.0;
    if (gs == 0) gs = 20.0 / pw;
    if (fedit) {
        char *s = fx[fsel];
        int n = slen(s);
        if (k == '\r' || k == '\n' || k == K_ESC) fedit = 0;
        else if (k == K_LEFT) { if (fcur > 0) fcur--; }
        else if (k == K_RIGHT) { if (fcur < n) fcur++; }
        else if (k == K_HOME) fcur = 0;
        else if (k == K_END) fcur = n;
        else if ((k == '\b' || k == 127) && fcur > 0) { memmove(s + fcur - 1, s + fcur, (UINTN)(n - fcur + 1)); fcur--; }
        else if (k == K_DEL && fcur < n) memmove(s + fcur, s + fcur + 1, (UINTN)(n - fcur));
        else if (k >= 32 && k < 127 && n < 60) { memmove(s + fcur + 1, s + fcur, (UINTN)(n - fcur + 1)); s[fcur++] = (char)k; }
        compile(fsel);
        return;
    }
    if (trace) {
        if (k == K_LEFT) tx -= 4 * gs;
        else if (k == K_RIGHT) tx += 4 * gs;
        else if (k == K_UP || k == K_DOWN) { for (int i = 1; i <= NF; i++) { int j = (fsel + (k == K_UP ? NF - i : i)) % NF; if (fok[j] > 0) { fsel = j; break; } } }
        else if (k == 't' || k == 'T' || k == K_ESC) trace = 0;
        double half = pw / 2 * gs;
        if (tx < gx - half * 0.9) gx = tx + half * 0.9;
        if (tx > gx + half * 0.9) gx = tx - half * 0.9;
        return;
    }
    if (k == K_ESC) { esc_quit(); return; }
    if (k == K_PGUP) fsel = (fsel + NF - 1) % NF;
    else if (k == K_PGDN) fsel = (fsel + 1) % NF;
    else if (k == '\r' || k == '\n') { fedit = 1; fcur = slen(fx[fsel]); }
    else if (k == K_DEL) { fx[fsel][0] = 0; compile(fsel); }
    else if (k == K_LEFT) gx -= pw / 10 * gs;
    else if (k == K_RIGHT) gx += pw / 10 * gs;
    else if (k == K_UP) gy += pw / 10 * gs;
    else if (k == K_DOWN) gy -= pw / 10 * gs;
    else if (k == '+' || k == '=') gs /= 1.5;
    else if (k == '-') gs *= 1.5;
    else if (k == K_HOME) { gx = gy = 0; gs = 20.0 / pw; }
    else if ((k == 't' || k == 'T') && fok[fsel] > 0) { trace = 1; tx = gx; }
    else if (k >= 32 && k < 127 && k != ' ') {               // typing starts changing the curve
        fedit = 1; fx[fsel][0] = (char)k; fx[fsel][1] = 0; fcur = 1; compile(fsel);
    }
}
static void key_date(int k) {
    int nrows = dsub ? 6 : 3;
    if (k == K_ESC) { esc_quit(); return; }
    if ((k == K_UP || k == K_DOWN) && dtyped && (drow == 1 || (!dsub && drow == 2))) { dt[drow - 1][dpart] = dtv; date_fix(dt[drow - 1]); }
    if (k == K_UP) { drow = (drow + nrows - 1) % nrows; dtyped = 0; dpart = 0; return; }
    if (k == K_DOWN) { drow = (drow + 1) % nrows; dtyped = 0; dpart = 0; return; }
    int is_date = drow == 1 || (!dsub && drow == 2);
    if (drow == 0) { if (k == K_LEFT || k == K_RIGHT || k == ' ' || k == '\r') { dsub = !dsub; drow = 0; } return; }
    if (dsub && drow == 2) { if (k == K_LEFT || k == K_RIGHT || k == ' ' || k == '\r' || k == '+' || k == '-') dadd = !dadd; return; }
    if (is_date) {
        int *d = dt[drow - 1];
        if ((k == K_LEFT || k == K_RIGHT) && dtyped) { d[dpart] = dtv; dtyped = 0; }
        if (k == K_LEFT) { if (dpart > 0) dpart--; }
        else if (k == K_RIGHT) { if (dpart < 2) dpart++; }
        else if (k == 't' || k == 'T') { EFI_TIME t; if (get_time(&t)) { d[0] = t.Year; d[1] = t.Month; d[2] = t.Day; } }
        else if (k == '+' || k == '=' || k == K_PGUP || k == '-' || k == K_PGDN) {
            int s = (k == '+' || k == '=' || k == K_PGUP) ? 1 : -1;
            if (dpart == 2) civil(dnum(d[0], d[1], d[2]) + s, &d[0], &d[1], &d[2]);
            else if (dpart == 1) { d[1] += s; if (d[1] > 12) { d[1] = 1; d[0]++; } if (d[1] < 1) { d[1] = 12; d[0]--; } }
            else d[0] += s;
            dtyped = 0;
        } else if (k >= '0' && k <= '9') {                  // typed: kept aside until the part is whole
            int max = dpart == 0 ? 4 : 2;
            if (dtyped >= max) dtyped = 0;
            dtv = dtyped ? dtv * 10 + (k - '0') : k - '0';
            if (++dtyped == max) {
                d[dpart] = dtv;
                dtyped = 0;
                if (dpart < 2) dpart++;
            }
        } else if (k == '\b' && dtyped) { dtv /= 10; dtyped--; }
        date_fix(d);
        return;
    }
    int *v = &dn[drow - 3];
    if (k >= '0' && k <= '9') { if (*v < 100000) *v = *v * 10 + (k - '0'); }
    else if (k == '\b') *v /= 10;
    else if (k == '+' || k == '=' || k == K_RIGHT || k == K_PGUP) (*v)++;
    else if ((k == '-' || k == K_LEFT || k == K_PGDN) && *v > 0) (*v)--;
    else if (k == K_DEL) *v = 0;
}
static void key_conv(int k) {
    Cat *c = &cats[cat];
    int n = slen(centry);
    if (k == K_ESC) { if (seq(centry, "0")) esc_quit(); else scpy(centry, "0"); return; }
    if (k == K_DEL) { scpy(centry, "0"); return; }
    if (k >= '0' && k <= '9') {
        int nd = 0; for (char *p = centry; *p; p++) if (*p >= '0' && *p <= '9') nd++;
        if (nd >= 16) return;
        if (seq(centry, "0")) n = 0; else if (seq(centry, "-0")) n = 1;
        centry[n] = (char)k; centry[n + 1] = 0;
    } else if (k == '.' || k == ',') { for (char *p = centry; *p; p++) if (*p == '.') return; scat(centry, "."); }
    else if (k == '\b' || k == 127) { if (n) centry[--n] = 0; if (!n || seq(centry, "-")) scpy(centry, "0"); }
    else if (k == '-' || k == K_F9) { if (centry[0] == '-') memmove(centry, centry + 1, (UINTN)n); else { memmove(centry + 1, centry, (UINTN)n + 1); centry[0] = '-'; } }
    else if (k == K_UP || k == K_DOWN) cfocus = !cfocus;
    else if (k == K_LEFT || k == K_RIGHT || k == '[' || k == ']') {
        int *u = cfocus ? &c->to : &c->from, d = (k == K_LEFT || k == '[') ? c->n - 1 : 1;
        *u = (*u + d) % c->n;
    } else if (k == ' ') { int t = c->from; c->from = c->to; c->to = t; }
}
static void key(int k) {
    if (k == CTRL('c')) { quit = 1; return; }
    if (k != K_ESC && mode != M_STD && mode != M_SCI && mode != M_PROG) esc_ready = 0;
    if (help_on) { help_on = 0; return; }
    if (menu_on) {
        if (k == K_UP || k == K_DOWN) {
            int d = k == K_UP ? NMENU - 1 : 1;
            do menu_sel = (menu_sel + d) % NMENU; while (menu_items[menu_sel][0] == 1);
        } else if (k == '\r' || k == '\n' || k == ' ') {
            int i = menu_sel;
            menu_on = 0;
            if (i == NMENU - 1) quit = 1;
            else if (i >= 7) set_mode(M_CONV, i - 7);
            else set_mode(i - 1, 0);
        } else if (k == '\t' || k == K_ESC) menu_on = 0;
        return;
    }
    if (k == '\t') { menu_on = 1; menu_sel = menu_index(); return; }
    if (k == K_F1) { help_on = 1; return; }
    if (k >= '1' && k <= '5' && alt_held()) { static const int m[5] = { M_STD, M_SCI, M_GRAPH, M_PROG, M_DATE }; set_mode(m[k - '1'], 0); return; }
    if (mode == M_GRAPH) key_graph(k);
    else if (mode == M_DATE) key_date(k);
    else if (mode == M_CONV) key_conv(k);
    else key_calc(k);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!(pic = gfx_start(&W, &H))) { print("calc: this screen has no pixel graphics\n"); return 1; }
    S = H / 800.0f;
    TX = S >= 1.5f ? 3 : 2;
    TS = S >= 1.5f ? 4 : 3;
    glyph_init();
    rng ^= time_us() * 0x2545f4914f6cdd1dull;
    for (int i = 0; i < NF; i++) compile(i);
    EFI_TIME t;
    int ty = 2026, tm = 1, td = 1;
    if (get_time(&t)) { ty = t.Year; tm = t.Month; td = t.Day; }
    dt[0][0] = dt[1][0] = ty; dt[0][1] = dt[1][1] = tm; dt[0][2] = dt[1][2] = td;
    char v[16];
    if (conf_get("/home/.calc", "mode", v, sizeof v)) { int m = v[0] - '0'; if (m >= 0 && m <= M_CONV) mode = m; }
    if (conf_get("/home/.calc", "convert", v, sizeof v)) { int c = (v[0] - '0') * 10 + (v[1] ? v[1] - '0' : 0); if (!v[1]) c = v[0] - '0'; if (c >= 0 && c < NCAT) cat = c; }
    if (conf_get("/home/.calc", "angle", v, sizeof v)) { if (v[0] >= '0' && v[0] <= '2') angle = v[0] - '0'; }
    draw();
    while (!quit) {
        int k, any = 0;
        while (!quit && (k = pollkey()) >= 0) { key(k); any = 1; }
        if (any || (flash_act >= 0 && time_us() >= flash_until)) {
            if (!any) flash_act = -1;
            draw();
        }
        sleep_ms(8);
    }
    char b[4];
    b[0] = (char)('0' + mode); b[1] = 0; conf_set("/home/.calc", "mode", b);
    itoa_s(cat, b); conf_set("/home/.calc", "convert", b);
    b[0] = (char)('0' + angle); b[1] = 0; conf_set("/home/.calc", "angle", b);
    gfx_end();
    return 0;
}

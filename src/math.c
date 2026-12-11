// math.c: the few math functions TryonOS programs need. There is no C library,
// so these are written out: each is a short series that is accurate to double precision.
#include "lib.h"

int _fltused;          // the linker expects this symbol whenever floating point is used

#define PI  3.14159265358979323846
#define LN2 0.69314718055994530942

double m_floor(double x) {
    if (x != x || x >= 4.5e15 || x <= -4.5e15) return x;     // NaN, or already whole
    double d = (double)(i64)x;
    return d > x ? d - 1 : d;
}

double m_sqrt(double x) { return __builtin_sqrt(x); }       // one CPU instruction

double m_ldexp(double x, int k) {                          // x * 2^k, by building 2^k directly
    while (k > 1000) { x *= 0x1p1000; k -= 1000; }
    while (k < -1000) { x *= 0x1p-1000; k += 1000; }
    union { double d; u64 u; } s = { .u = (u64)(k + 1023) << 52 };
    return x * s.d;
}

// e^x = 2^k * e^r, with r small enough that the series 1 + r + r^2/2! + ... converges fast.
double m_exp(double x) {
    if (x > 709) return 1e308 * 10;                         // infinity
    if (x < -745) return 0;
    int k = (int)m_floor(x / LN2 + 0.5);
    double r = x - k * LN2, t = 1, s = 1;
    for (int i = 1; i < 25; i++) { t *= r / i; s += t; }
    return m_ldexp(s, k);
}

// log(x) = log(m) + e*log(2) where x = m * 2^e; log(m) from the atanh series.
double m_log(double x) {
    union { double d; u64 u; } v = { .d = x };
    int e = (int)((v.u >> 52) & 0x7ff) - 1023;
    if (e == -1023) { v.d = x * 0x1p54; e = (int)((v.u >> 52) & 0x7ff) - 1023 - 54; }
    v.u = (v.u & 0x000fffffffffffffULL) | 0x3ff0000000000000ULL;
    double m = v.d;
    if (m > 1.41421356237) { m /= 2; e++; }
    double z = (m - 1) / (m + 1), z2 = z * z, t = z, s = 0;
    for (int i = 1; i < 60; i += 2) { s += t / i; t *= z2; }
    return 2 * s + e * LN2;
}

double m_sin(double x) {                                    // bring x into -pi..pi, then the series
    x -= m_floor(x / (2 * PI) + 0.5) * (2 * PI);
    double t = x, s = x, x2 = x * x;
    for (int i = 1; i < 25; i++) { t *= -x2 / ((2 * i) * (2 * i + 1)); s += t; }
    return s;
}
double m_cos(double x) { return m_sin(x + PI / 2); }
double m_pow(double x, double y) { return m_exp(y * m_log(x)); }

// atan for |x| <= tan(pi/8): the series x - x^3/3 + x^5/5 ... is close after a few terms.
static double atan_small(double x) {
    double x2 = x * x, t = x, s = 0;
    for (int k = 1; k < 24; k += 2) { s += t / k; t *= -x2; }
    return s;
}
// The angle from the +x axis to the point (x, y), in -pi..pi. Big ratios are turned into
// small ones: atan(r) = pi/2 - atan(1/r), and atan(r) = pi/4 + atan((r-1)/(r+1)).
double m_atan2(double y, double x) {
    if (x == 0 && y == 0) return 0;
    double ax = x < 0 ? -x : x, ay = y < 0 ? -y : y, r = ay <= ax ? ay / ax : ax / ay, a;
    if (r > 0.41421356) a = PI / 4 + atan_small((r - 1) / (r + 1));
    else a = atan_small(r);
    if (ay > ax) a = PI / 2 - a;
    if (x < 0) a = PI - a;
    return y < 0 ? -a : a;
}

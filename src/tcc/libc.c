// The C library for TinyCC on TryonOS: printf, files, strings, maths, malloc ... the standard C
// functions, built on TryonOS's own library (lib.c). TinyCC itself uses it (built by clang), and
// so do the programs it compiles: they call these same functions (main.c lists them for TinyCC).
// The headers are in src/tcc/include. Files are on the USB stick, with paths like the shell's.
//
// Built with lib.c's malloc and free renamed lib_malloc and lib_free (see the Makefile), so the
// C names are ours: memory here can hold code (TinyCC puts compiled programs in it), knows its
// size (for realloc), and is all given back when tcc ends.
#include "../lib.h"
#undef malloc
#undef free
#include <stdarg.h>

typedef unsigned long long size_t;
void *lib_malloc(UINTN n);
void lib_free(void *p);

// conversions TinyCC's code calls (unsigned 64-bit <-> floating point): before anything uses them
unsigned long long __fixunsdfdi(double d) { return d >= 9223372036854775808.0 ? (unsigned long long)(long long)(d - 9223372036854775808.0) + 0x8000000000000000ULL : (unsigned long long)(long long)d; }
unsigned long long __fixunssfdi(float f) { return __fixunsdfdi(f); }
double __floatundidf(unsigned long long u) { return (double)(long long)(u >> 1) * 2 + (double)(long long)(u & 1); }   // only signed conversions in here: under tcc an unsigned one would call this again
float __floatundisf(unsigned long long u) { return (float)__floatundidf(u); }

#ifdef __TINYC__
// what lib.h's __builtin_sqrt is under tcc: x comes and goes in xmm0; sqrtsd %xmm0, %xmm0
__asm__(".globl tcc_sqrt\ntcc_sqrt:\n  .byte 0xf2, 0x0f, 0x51, 0xc0\n  ret\n");
#endif

static int err_no;
int *tryonos_errno(void) { return &err_no; }

// ---------------------------------------------------------------- memory
// Each block starts with a header that links it into a list, so exit can free them all.
typedef struct Block { struct Block *prev, *next; size_t size, pad; } Block;
static Block *blocks;

void *malloc(size_t n) {
    Block *b;
    if (ERR(BS->AllocatePool(1 /* EfiLoaderCode: may hold code */, sizeof(Block) + (n ? n : 1), (void **)&b))) {
        err_no = 12;
        return 0;
    }
    b->size = n;
    b->prev = 0;
    b->next = blocks;
    if (blocks) blocks->prev = b;
    blocks = b;
    return b + 1;
}
void free(void *p) {
    if (!p) return;
    Block *b = (Block *)p - 1;
    if (b->prev) b->prev->next = b->next; else blocks = b->next;
    if (b->next) b->next->prev = b->prev;
    BS->FreePool(b);
}
void *calloc(size_t count, size_t n) {
    void *p = malloc(count * n);
    if (p) memset(p, 0, count * n);
    return p;
}
void *realloc(void *p, size_t n) {
    if (!p) return malloc(n);
    if (!n) { free(p); return 0; }
    size_t old = ((Block *)p - 1)->size;
    if (n <= old) { ((Block *)p - 1)->size = n; return p; }
    void *q = malloc(n);
    if (!q) return 0;
    memcpy(q, p, old);
    free(p);
    return q;
}
void libc_free_all(void) { while (blocks) free(blocks + 1); }

// ---------------------------------------------------------------- strings
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
size_t strnlen(const char *s, size_t m) { size_t n = 0; while (n < m && s[n]) n++; return n; }
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (size_t i = 0; i < n; i++) if (x[i] != y[i]) return x[i] - y[i];
    return 0;
}
void *memchr(const void *s, int c, size_t n) {
    const unsigned char *p = s;
    for (size_t i = 0; i < n; i++) if (p[i] == (unsigned char)c) return (void *)(p + i);
    return 0;
}
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) continue; return r; }
char *strncpy(char *d, const char *s, size_t n) {
    size_t i = 0;
    for (; i < n && s[i]; i++) d[i] = s[i];
    for (; i < n; i++) d[i] = 0;
    return d;
}
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
char *strncat(char *d, const char *s, size_t n) {
    char *e = d + strlen(d);
    while (n-- && *s) *e++ = *s++;
    *e = 0;
    return d;
}
int strcmp(const char *a, const char *b) {
    while (*a && *a == *b) a++, b++;
    return (unsigned char)*a - (unsigned char)*b;
}
int strncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) {
        if (*a != *b) return (unsigned char)*a - (unsigned char)*b;
        if (!*a) return 0;
    }
    return 0;
}
int tolower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int toupper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
int strncasecmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) {
        int x = tolower((unsigned char)*a), y = tolower((unsigned char)*b);
        if (x != y) return x - y;
        if (!x) return 0;
    }
    return 0;
}
int strcasecmp(const char *a, const char *b) { return strncasecmp(a, b, (size_t)-1); }
int stricmp(const char *a, const char *b) { return strcasecmp(a, b); }
int strnicmp(const char *a, const char *b, size_t n) { return strncasecmp(a, b, n); }
int strcoll(const char *a, const char *b) { return strcmp(a, b); }
char *strchr(const char *s, int c) {
    for (;; s++) {
        if (*s == (char)c) return (char *)s;
        if (!*s) return 0;
    }
}
char *strrchr(const char *s, int c) {
    const char *r = 0;
    for (;; s++) {
        if (*s == (char)c) r = s;
        if (!*s) return (char *)r;
    }
}
char *strstr(const char *h, const char *n) {
    size_t k = strlen(n);
    for (; *h; h++) if (!strncmp(h, n, k)) return (char *)h;
    return k ? 0 : (char *)h;
}
size_t strspn(const char *s, const char *a) { size_t n = 0; while (s[n] && strchr(a, s[n])) n++; return n; }
size_t strcspn(const char *s, const char *r) { size_t n = 0; while (s[n] && !strchr(r, s[n])) n++; return n; }
char *strpbrk(const char *s, const char *a) { s += strcspn(s, a); return *s ? (char *)s : 0; }
char *strtok(char *s, const char *d) {
    static char *next;
    if (!s) s = next;
    if (!s) return 0;
    s += strspn(s, d);
    if (!*s) return next = 0;
    char *e = s + strcspn(s, d);
    if (*e) *e++ = 0; else e = 0;
    next = e;
    return s;
}
char *strdup(const char *s) {
    char *d = malloc(strlen(s) + 1);
    return d ? strcpy(d, s) : 0;
}
char *strndup(const char *s, size_t n) {
    n = strnlen(s, n);
    char *d = malloc(n + 1);
    if (d) { memcpy(d, s, n); d[n] = 0; }
    return d;
}
char *strerror(int e) {
    switch (e) {
    case 0: return "no error";
    case 2: return "no such file";
    case 5: return "input/output error";
    case 9: return "bad file number";
    case 12: return "out of memory";
    case 13: return "not allowed";
    case 17: return "it already exists";
    case 22: return "invalid argument";
    case 28: return "the stick is full";
    case 33: return "out of the function's domain";
    case 34: return "out of range";
    }
    return "error";
}

// ---------------------------------------------------------------- characters
int isdigit(int c) { return c >= '0' && c <= '9'; }
int isupper(int c) { return c >= 'A' && c <= 'Z'; }
int islower(int c) { return c >= 'a' && c <= 'z'; }
int isalpha(int c) { return isupper(c) || islower(c); }
int isalnum(int c) { return isalpha(c) || isdigit(c); }
int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int isspace(int c) { return c == ' ' || (c >= 9 && c <= 13); }
int isblank(int c) { return c == ' ' || c == '\t'; }
int isprint(int c) { return c >= 32 && c < 127; }
int isgraph(int c) { return c > 32 && c < 127; }
int iscntrl(int c) { return (c >= 0 && c < 32) || c == 127; }
int ispunct(int c) { return isgraph(c) && !isalnum(c); }

// ---------------------------------------------------------------- numbers from text
static int digit_of(int c) {
    if (isdigit(c)) return c - '0';
    if (c >= 'a' && c <= 'z') return c - 'a' + 10;
    if (c >= 'A' && c <= 'Z') return c - 'A' + 10;
    return 99;
}
unsigned long long strtoull(const char *s, char **end, int base) {
    const char *p = s;
    while (isspace(*p)) p++;
    int neg = 0;
    if (*p == '+' || *p == '-') neg = *p++ == '-';
    if ((!base || base == 16) && p[0] == '0' && (p[1] == 'x' || p[1] == 'X') && digit_of(p[2]) < 16) p += 2, base = 16;
    else if (!base) base = *p == '0' ? 8 : 10;
    unsigned long long v = 0;
    const char *start = p;
    int over = 0;
    for (; digit_of(*p) < base; p++) {
        unsigned long long nv = v * base + digit_of(*p);
        if (nv / base != v) over = 1;
        v = nv;
    }
    if (p == start) p = s;
    if (end) *end = (char *)p;
    if (over) { err_no = 34; return ~0ULL; }
    return neg ? -v : v;
}
long long strtoll(const char *s, char **end, int base) {
    const char *p = s;
    while (isspace(*p)) p++;
    int neg = *p == '-';
    unsigned long long v = strtoull(p + (neg || *p == '+'), end, base);
    if (end && *end == p + (neg || *p == '+')) *end = (char *)s;
    if (!neg && v > 0x7fffffffffffffffULL) { err_no = 34; return 0x7fffffffffffffffLL; }
    if (neg && v > 0x8000000000000000ULL) { err_no = 34; return (long long)0x8000000000000000ULL; }
    return neg ? -(long long)v : (long long)v;
}
long strtol(const char *s, char **end, int base) {
    long long v = strtoll(s, end, base);
    if (v > 2147483647LL) { err_no = 34; return 2147483647L; }
    if (v < -2147483648LL) { err_no = 34; return -2147483647L - 1; }
    return (long)v;
}
unsigned long strtoul(const char *s, char **end, int base) {
    unsigned long long v = strtoull(s, end, base);
    if (v > 0xffffffffULL && v < 0xffffffff00000000ULL) { err_no = 34; return 0xffffffffUL; }
    return (unsigned long)v;
}
int atoi(const char *s) { return (int)strtol(s, 0, 10); }
long atol(const char *s) { return strtol(s, 0, 10); }
long long atoll(const char *s) { return strtoll(s, 0, 10); }

static double pow10i(int e) {      // 10^e, exact up to 10^22
    static const double small[] = { 1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11,
        1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22 };
    double r = 1, f = 10;
    int neg = e < 0;
    if (neg) e = -e;
    if (e <= 22) r = small[e];
    else for (; e; e >>= 1, f *= f) if (e & 1) r *= f;
    return neg ? 1 / r : r;
}
double strtod(const char *s, char **end) {
    const char *p = s;
    while (isspace(*p)) p++;
    int neg = 0;
    if (*p == '+' || *p == '-') neg = *p++ == '-';
    if (!strncasecmp(p, "inf", 3)) {
        p += strncasecmp(p, "infinity", 8) ? 3 : 8;
        if (end) *end = (char *)p;
        return neg ? -1e300 * 1e300 : 1e300 * 1e300;
    }
    if (!strncasecmp(p, "nan", 3)) {
        if (end) *end = (char *)p + 3;
        double z = 0;
        return z / z;
    }
    unsigned long long m = 0;
    int digits = 0, exp = 0, any = 0;
    for (; isdigit(*p); p++, any = 1) {
        if (digits < 19) { m = m * 10 + (*p - '0'); if (m) digits++; } else exp++;
    }
    if (*p == '.') {
        for (p++; isdigit(*p); p++, any = 1)
            if (digits < 19) { m = m * 10 + (*p - '0'); if (m) digits++; exp--; }
    }
    if (!any) { if (end) *end = (char *)s; return 0; }
    if (*p == 'e' || *p == 'E') {
        const char *q = p + 1;
        int eneg = 0, e = 0;
        if (*q == '+' || *q == '-') eneg = *q++ == '-';
        if (isdigit(*q)) {
            for (; isdigit(*q); q++) if (e < 10000) e = e * 10 + (*q - '0');
            exp += eneg ? -e : e;
            p = q;
        }
    }
    if (end) *end = (char *)p;
    double v = (double)m;
    if (exp < -300) { v *= pow10i(-300); exp += 300; }
    v = exp < 0 ? v / pow10i(-exp) : v * pow10i(exp);
    if (v > 1.7976931348623157e308) err_no = 34;
    return neg ? -v : v;
}
float strtof(const char *s, char **end) { return (float)strtod(s, end); }
long double strtold(const char *s, char **end) { return strtod(s, end); }
double atof(const char *s) { return strtod(s, 0); }

int abs(int x) { return x < 0 ? -x : x; }
long labs(long x) { return x < 0 ? -x : x; }
long long llabs(long long x) { return x < 0 ? -x : x; }
typedef struct { int quot, rem; } div_t;
div_t div(int a, int b) { div_t d = { a / b, a % b }; return d; }

static unsigned long long seed = 1;
int rand(void) { seed = seed * 6364136223846793005ULL + 1442695040888963407ULL; return (int)(seed >> 33) & 32767; }
void srand(unsigned s) { seed = s; }

void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *)) {
    char *a = base;                                      // shell sort: small, and fast enough
    for (size_t gap = n / 2; gap; gap = gap == 2 ? 1 : gap * 5 / 11)
        for (size_t i = gap; i < n; i++)
            for (size_t j = i; j >= gap && cmp(a + (j - gap) * size, a + j * size) > 0; j -= gap)
                for (size_t k = 0; k < size; k++) {
                    char t = a[(j - gap) * size + k];
                    a[(j - gap) * size + k] = a[j * size + k];
                    a[j * size + k] = t;
                }
}
void *bsearch(const void *key, const void *base, size_t n, size_t size, int (*cmp)(const void *, const void *)) {
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        const char *p = (const char *)base + mid * size;
        int c = cmp(key, p);
        if (!c) return (void *)p;
        if (c < 0) hi = mid; else lo = mid + 1;
    }
    return 0;
}
char *getenv(const char *name) { (void)name; return 0; }

// ---------------------------------------------------------------- maths
double sqrt(double x) { return x < 0 ? (x - x) / (x - x) : m_sqrt(x); }
double exp(double x) { return m_exp(x); }
double log(double x) { if (x < 0) { err_no = 33; return (x - x) / (x - x); } if (x == 0) return -1e300 * 1e300; return m_log(x); }
double log10(double x) { return log(x) / 2.302585092994045684; }
double log2(double x) { return log(x) / 0.693147180559945309; }
double sin(double x) { return m_sin(x); }
double cos(double x) { return m_cos(x); }
double tan(double x) { return m_sin(x) / m_cos(x); }
double atan2(double y, double x) { return m_atan2(y, x); }
double atan(double x) { return m_atan2(x, 1); }
double asin(double x) { return m_atan2(x, sqrt(1 - x * x)); }
double acos(double x) { return m_atan2(sqrt(1 - x * x), x); }
double sinh(double x) { double e = m_exp(x); return (e - 1 / e) / 2; }
double cosh(double x) { double e = m_exp(x); return (e + 1 / e) / 2; }
double tanh(double x) { if (x > 20) return 1; if (x < -20) return -1; double e = m_exp(2 * x); return (e - 1) / (e + 1); }
double floor(double x) { return m_floor(x); }
double ceil(double x) { return -m_floor(-x); }
double trunc(double x) { return x < 0 ? ceil(x) : floor(x); }
double round(double x) { return x < 0 ? -m_floor(-x + 0.5) : m_floor(x + 0.5); }
double fabs(double x) { return x < 0 ? -x : x; }
double fmod(double x, double y) { if (y == 0) return (y - y) / (y - y); return x - trunc(x / y) * y; }
double ldexp(double x, int e) { return m_ldexp(x, e); }
double hypot(double x, double y) { return sqrt(x * x + y * y); }
double modf(double x, double *ip) { double t = trunc(x); *ip = t; return x - t; }
double frexp(double x, int *e) {
    *e = 0;
    if (x == 0 || x != x) return x;
    union { double d; unsigned long long u; } v = { x };
    int ex = (int)((v.u >> 52) & 0x7ff);
    if (!ex) { v.d = x * 18014398509481984.0; ex = (int)((v.u >> 52) & 0x7ff) - 54; }   // tiny numbers
    *e = ex - 1022;
    v.u = (v.u & ~(0x7ffULL << 52)) | (1022ULL << 52);
    return v.d;
}
double pow(double x, double y) {
    if (y == 0) return 1;
    if (x == 0) return y > 0 ? 0 : 1e300 * 1e300;
    if (x > 0) return m_pow(x, y);
    if (y != trunc(y)) { err_no = 33; return (y - y) / (y - y); }
    double r = m_pow(-x, y);
    return fmod(y, 2) ? -r : r;
}
int isnan(double x) { return x != x; }
int isinf(double x) { return x == x && x - x != 0; }
float sqrtf(float x) { return (float)sqrt(x); }
float sinf(float x) { return (float)m_sin(x); }
float cosf(float x) { return (float)m_cos(x); }
float fabsf(float x) { return x < 0 ? -x : x; }
float floorf(float x) { return (float)m_floor(x); }
// ---------------------------------------------------------------- printf
typedef struct { char *buf; size_t n, cap; } Out;      // writes up to cap-1 bytes, counts all
static void out_c(Out *o, char c) { if (o->n + 1 < o->cap) o->buf[o->n] = c; o->n++; }
static void out_pad(Out *o, int n, char c) { while (n-- > 0) out_c(o, c); }

// digits of a positive double: %f with prec places (or %e when e_style); 0 if too big for %f
static int fmt_double(char *s, double v, int prec, int e_style, int *exp10) {
    int e = 0;
    if (e_style) {
        if (v != 0) {
            while (v >= 10) { v /= 10; e++; }
            while (v < 1) { v *= 10; e--; }
        }
        *exp10 = e;
    } else if (v >= 1e18) return 0;
    if (prec > 40) prec = 40;
    double r = 0.5;                                 // round at the last place shown
    for (int i = 0; i < prec; i++) r /= 10;
    v += r;
    if (e_style && v >= 10) { v /= 10; *exp10 = ++e; }
    unsigned long long ip = (unsigned long long)v;
    double frac = v - (double)ip;
    char t[24];
    int k = 0, n = 0;
    do t[k++] = '0' + ip % 10; while (ip /= 10);
    while (k) s[n++] = t[--k];
    if (prec) {
        s[n++] = '.';
        for (int i = 0; i < prec; i++) {
            frac *= 10;
            int d = (int)frac;
            if (d > 9) d = 9;
            s[n++] = '0' + d;
            frac -= d;
        }
    }
    s[n] = 0;
    return n;
}

static void vformat(Out *o, const char *f, va_list ap) {
    for (; *f; f++) {
        if (*f != '%') { out_c(o, *f); continue; }
        f++;
        int left = 0, plus = 0, space = 0, alt = 0, zero = 0, width = 0, prec = -1, size = 0;
        for (;; f++) {
            if (*f == '-') left = 1;
            else if (*f == '+') plus = 1;
            else if (*f == ' ') space = 1;
            else if (*f == '#') alt = 1;
            else if (*f == '0') zero = 1;
            else break;
        }
        if (*f == '*') { width = va_arg(ap, int); if (width < 0) left = 1, width = -width; f++; }
        else while (isdigit(*f)) width = width * 10 + (*f++ - '0');
        if (*f == '.') {
            f++;
            prec = 0;
            if (*f == '*') { prec = va_arg(ap, int); f++; }
            else while (isdigit(*f)) prec = prec * 10 + (*f++ - '0');
        }
        for (;; f++) {                                  // h hh l ll z j t L I64
            if (*f == 'h') size = size == -1 ? -2 : -1;
            else if (*f == 'l') size++;
            else if (*f == 'z' || *f == 'j' || *f == 't' || *f == 'L') size = 2;
            else if (*f == 'I' && f[1] == '6' && f[2] == '4') { size = 2; f += 2; }
            else break;
        }
        char c = *f, tmp[400];
        const char *s = tmp;
        int len = 0;
        char sign = 0;
        const char *prefix = "";
        switch (c) {
        case 'd': case 'i': {
            long long v = size >= 2 ? va_arg(ap, long long) : va_arg(ap, int);
            if (size == -1) v = (short)v;
            if (size == -2) v = (signed char)v;
            unsigned long long u = v < 0 ? -(unsigned long long)v : (unsigned long long)v;
            sign = v < 0 ? '-' : plus ? '+' : space ? ' ' : 0;
            int k = 0;
            char t[24];
            do t[k++] = '0' + u % 10; while (u /= 10);
            if (prec == 0 && v == 0) k = 0;
            while (k < prec) t[k++] = '0';
            while (k) tmp[len++] = t[--k];
            if (prec >= 0) zero = 0;
            break;
        }
        case 'u': case 'x': case 'X': case 'o': case 'p': case 'b': {
            unsigned long long u;
            if (c == 'p') u = (unsigned long long)va_arg(ap, void *), size = 2, alt = 1, c = 'x';
            else u = size >= 2 ? va_arg(ap, unsigned long long) : va_arg(ap, unsigned);
            if (size == -1) u = (unsigned short)u;
            if (size == -2) u = (unsigned char)u;
            int base = c == 'u' ? 10 : c == 'o' ? 8 : c == 'b' ? 2 : 16;
            const char *dig = c == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
            if (alt && u && base == 16) prefix = c == 'X' ? "0X" : "0x";
            if (alt && base == 8) prefix = "0";
            int k = 0;
            char t[70];
            do t[k++] = dig[u % base]; while (u /= base);
            if (prec == 0 && !u && t[0] == '0' && k == 1) k = 0;
            while (k < prec) t[k++] = '0';
            while (k) tmp[len++] = t[--k];
            if (prec >= 0) zero = 0;
            break;
        }
        case 'c': tmp[len++] = (char)va_arg(ap, int); break;
        case 's': {
            s = va_arg(ap, const char *);
            if (!s) s = "(null)";
            len = (int)(prec >= 0 ? strnlen(s, prec) : strlen(s));
            zero = 0;
            break;
        }
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': {
            double v = va_arg(ap, double);
            if (prec < 0) prec = 6;
            union { double d; unsigned long long u; } bits = { v };
            sign = bits.u >> 63 ? '-' : plus ? '+' : space ? ' ' : 0;
            if (sign == '-') v = -v;
            if (v != v || v - v != 0) {                    // nan, inf
                scpy(tmp, v != v ? "nan" : "inf");
                if (c >= 'A' && c <= 'Z') for (int i = 0; tmp[i]; i++) tmp[i] -= 32;
                len = 3;
                zero = 0;
                break;
            }
            int e10 = 0, g = c == 'g' || c == 'G', e_style = c == 'e' || c == 'E';
            if (g) {
                if (!prec) prec = 1;
                char probe[64];
                fmt_double(probe, v, prec - 1, 1, &e10);
                if (e10 < -4 || e10 >= prec) e_style = 1, prec--;
                else prec = prec - 1 - e10;
            }
            if (!fmt_double(tmp, v, prec, e_style, &e10)) {   // too big for %f
                e_style = 1;
                fmt_double(tmp, v, prec, 1, &e10);
            }
            len = (int)strlen(tmp);
            if (g && !alt && strchr(tmp, '.')) {             // %g drops trailing zeros
                while (tmp[len - 1] == '0') len--;
                if (tmp[len - 1] == '.') len--;
            }
            if (alt && !prec) tmp[len++] = '.';
            if (e_style) {
                tmp[len++] = c == 'E' || c == 'G' ? 'E' : 'e';
                tmp[len++] = e10 < 0 ? '-' : '+';
                int a = e10 < 0 ? -e10 : e10;
                if (a >= 100) tmp[len++] = '0' + a / 100;
                tmp[len++] = '0' + a / 10 % 10;
                tmp[len++] = '0' + a % 10;
            }
            break;
        }
        case 'n': {
            int *p = va_arg(ap, int *);
            if (p) *p = (int)o->n;
            continue;
        }
        case '%': tmp[len++] = '%'; break;
        case 0: f--; continue;
        default: tmp[len++] = '%'; tmp[len++] = c; break;
        }
        int extra = (sign != 0) + (int)strlen(prefix);
        int pad = width - len - extra;
        if (!left && !zero) out_pad(o, pad, ' ');
        if (sign) out_c(o, sign);
        for (const char *q = prefix; *q; q++) out_c(o, *q);
        if (!left && zero) out_pad(o, pad, '0');
        for (int i = 0; i < len; i++) out_c(o, s[i]);
        if (left) out_pad(o, pad, ' ');
    }
    if (o->cap) o->buf[o->n < o->cap ? o->n : o->cap - 1] = 0;
}
int vsnprintf(char *buf, size_t n, const char *f, va_list ap) {
    Out o = { buf, 0, n };
    vformat(&o, f, ap);
    return (int)o.n;
}
int vsprintf(char *buf, const char *f, va_list ap) { return vsnprintf(buf, (size_t)1 << 40, f, ap); }
int snprintf(char *buf, size_t n, const char *f, ...) {
    va_list ap;
    va_start(ap, f);
    int r = vsnprintf(buf, n, f, ap);
    va_end(ap);
    return r;
}
int sprintf(char *buf, const char *f, ...) {
    va_list ap;
    va_start(ap, f);
    int r = vsprintf(buf, f, ap);
    va_end(ap);
    return r;
}

static void check_stop(void);
// ---------------------------------------------------------------- files
// A file is read whole into memory when opened, and written back whole when flushed or closed.
// The screen and keyboard are files 0, 1 and 2. Files by number (open, read ...) are the same.
typedef struct CFile {
    char *data;
    size_t len, cap, pos;
    int readable, writable, dirty, eof, error, con, ungot;
    char name[400];
} CFile;
#define MAX_FILES 64
static CFile con_in = { .con = 1, .readable = 1, .ungot = -1 }, con_out = { .con = 1, .writable = 1, .ungot = -1 },
             con_err = { .con = 2, .writable = 1, .ungot = -1 };
static CFile *files[MAX_FILES] = { &con_in, &con_out, &con_err };

CFile *tryonos_std(int n) { return files[n < 0 || n > 2 ? 2 : n]; }

static const char *in_next;      // what's left of the keyboard line, or of the piped input
static size_t in_left;
static char in_line[1024];
static int con_getc(void) {
    if (!in_left) {
        if (piped) {
            if (in_next) return -1;             // all of the pipe has been read
            in_next = piped;
            in_left = piped_len;
            if (!in_left) return -1;
        } else {
            flush();
            check_stop();
            int n = readline(in_line, sizeof in_line - 2);
            if (n < 0) return -1;               // Ctrl+C
            n = (int)strlen(in_line);
            in_line[n++] = '\n';
            in_next = in_line;
            in_left = n;
        }
    }
    in_left--;
    return (unsigned char)*in_next++;
}

static int flush_file(CFile *f) {
    if (f->con) { flush(); return 0; }
    if (!f->dirty) return 0;
    f->dirty = 0;
    if (!f->name[0]) return 0;                  // in memory only: a tmpfile, or a pipe's text
    if (!write_file(f->name, f->data ? f->data : "", f->len)) { f->error = 1; err_no = 5; return -1; }
    return 0;
}
static int grow(CFile *f, size_t need) {
    if (need <= f->cap) return 1;
    size_t cap = f->cap ? f->cap : 4096;
    while (cap < need) cap *= 2;
    char *d = realloc(f->data, cap);
    if (!d) return 0;
    f->data = d;
    f->cap = cap;
    return 1;
}
static CFile *open_file(const char *name, const char *mode) {
    int plus = strchr(mode, '+') != 0;
    char m = mode[0];
    if ((m != 'r' && m != 'w' && m != 'a') || !name || !*name || !valid_path(name)) { err_no = 22; return 0; }
    if (m != 'r' && is_protected(name)) { err_no = 13; return 0; }
    int k = kind(name);
    if (k == 2) { err_no = 13; return 0; }
    if (m == 'r' && !k) { err_no = 2; return 0; }
    CFile *f = calloc(1, sizeof *f);
    if (!f) return 0;
    f->readable = m == 'r' || plus;
    f->writable = m != 'r' || plus;
    f->ungot = -1;
    full_path(name, f->name);
    if (!f->name[0]) { free(f); err_no = 22; return 0; }
    if (m != 'w' && k) {
        UINTN n;
        char *d = read_file(name, &n);
        if (!d) { free(f); err_no = 5; return 0; }
        if (!grow(f, n + 1)) { lib_free(d); free(f); return 0; }
        memcpy(f->data, d, n);
        lib_free(d);
        f->len = n;
        if (m == 'a') f->pos = n;
    }
    if (m == 'w' || (m == 'a' && !k)) {
        f->dirty = 1;                           // create it now, as C programs expect
        if (flush_file(f)) { free(f->data); free(f); return 0; }
    }
    return f;
}
static int add_fd(CFile *f) {
    for (int i = 3; i < MAX_FILES; i++) if (!files[i]) { files[i] = f; return i; }
    err_no = 24;
    return -1;
}
static int fd_of(CFile *f) {
    for (int i = 0; i < MAX_FILES; i++) if (files[i] == f) return i;
    return -1;
}
CFile *fopen(const char *name, const char *mode) {
    CFile *f = open_file(name, mode);
    if (f && add_fd(f) < 0) { free(f->data); free(f); return 0; }
    return f;
}
int fclose(CFile *f) {
    if (!f) return -1;
    int r = flush_file(f);
    int i = fd_of(f);
    if (i < 3) return r;                        // the screen and keyboard stay open
    files[i] = 0;
    free(f->data);
    free(f);
    return r;
}
int fflush(CFile *f) {
    if (f) return flush_file(f);
    int r = 0;
    for (int i = 0; i < MAX_FILES; i++) if (files[i] && flush_file(files[i])) r = -1;
    return r;
}
size_t fwrite(const void *p, size_t size, size_t n, CFile *f) {
    size_t bytes = size * n;
    if (!f || !f->writable || !size) return 0;
    check_stop();
    if (f->con) {
        if (f->con == 2) flush();
        const char *s = p;
        for (size_t i = 0; i < bytes; i++) putch(s[i]);
        if (f->con == 2) flush();
        return n;
    }
    if (!grow(f, f->pos + bytes + 1)) { f->error = 1; return 0; }
    if (f->pos > f->len) memset(f->data + f->len, 0, f->pos - f->len);
    memcpy(f->data + f->pos, p, bytes);
    f->pos += bytes;
    if (f->pos > f->len) f->len = f->pos;
    f->dirty = 1;
    return n;
}
size_t fread(void *p, size_t size, size_t n, CFile *f) {
    if (!f || !f->readable || !size) return 0;
    char *d = p;
    size_t bytes = size * n, got = 0;
    if (f->ungot >= 0 && bytes) { d[got++] = (char)f->ungot; f->ungot = -1; }
    if (f->con) {
        while (got < bytes) {
            int c = con_getc();
            if (c < 0) { f->eof = 1; break; }
            d[got++] = (char)c;
            if (c == '\n') break;              // a line at a time, like a terminal
        }
        return got / size;
    }
    size_t left = f->pos < f->len ? f->len - f->pos : 0;
    size_t take = bytes - got < left ? bytes - got : left;
    memcpy(d + got, f->data + f->pos, take);
    f->pos += take;
    got += take;
    if (got < bytes) f->eof = 1;
    return got / size;
}
int fgetc(CFile *f) {
    unsigned char c;
    if (!f) return -1;
    if (f->ungot >= 0) { c = (unsigned char)f->ungot; f->ungot = -1; return c; }
    if (f->con) { int k = con_getc(); if (k < 0) f->eof = 1; return k; }
    return fread(&c, 1, 1, f) == 1 ? c : -1;
}
int getc(CFile *f) { return fgetc(f); }
int getchar(void) { return fgetc(files[0]); }
int ungetc(int c, CFile *f) {
    if (!f || c < 0) return -1;
    f->ungot = c & 255;
    f->eof = 0;
    return c;
}
char *fgets(char *s, int n, CFile *f) {
    int i = 0;
    while (i < n - 1) {
        int c = fgetc(f);
        if (c < 0) break;
        s[i++] = (char)c;
        if (c == '\n') break;
    }
    if (!i) return 0;
    s[i] = 0;
    return s;
}
int fputc(int c, CFile *f) { char ch = (char)c; return fwrite(&ch, 1, 1, f) == 1 ? (unsigned char)c : -1; }
int putc(int c, CFile *f) { return fputc(c, f); }
int putchar(int c) { return fputc(c, files[1]); }
int fputs(const char *s, CFile *f) { size_t n = strlen(s); return fwrite(s, 1, n, f) == n || !n ? 0 : -1; }
int puts(const char *s) { fputs(s, files[1]); return putchar('\n'); }
int fseek(CFile *f, long off, int whence) {
    if (!f || f->con) { err_no = 29; return -1; }
    long long base = whence == 0 ? 0 : whence == 1 ? (long long)f->pos : (long long)f->len;
    if (base + off < 0) { err_no = 22; return -1; }
    f->pos = (size_t)(base + off);
    f->eof = 0;
    f->ungot = -1;
    return 0;
}
long ftell(CFile *f) { return f && !f->con ? (long)f->pos - (f->ungot >= 0) : -1; }
void rewind(CFile *f) { fseek(f, 0, 0); if (f) f->error = 0; }
int feof(CFile *f) { return f ? f->eof : 1; }
int ferror(CFile *f) { return f ? f->error : 1; }
void clearerr(CFile *f) { if (f) f->eof = f->error = 0; }
int fileno(CFile *f) { return fd_of(f); }
int setvbuf(CFile *f, char *b, int mode, size_t n) { (void)f, (void)b, (void)mode, (void)n; return 0; }
int vfprintf(CFile *f, const char *fmt, va_list ap) {
    char small[512];
    va_list again;
    va_copy(again, ap);
    int n = vsnprintf(small, sizeof small, fmt, ap);
    if (n < (int)sizeof small) fwrite(small, 1, n, f);
    else {
        char *big = malloc(n + 1);
        if (big) { vsnprintf(big, n + 1, fmt, again); fwrite(big, 1, n, f); free(big); }
    }
    va_end(again);
    return n;
}
int vprintf(const char *fmt, va_list ap) { return vfprintf(files[1], fmt, ap); }
int fprintf(CFile *f, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vfprintf(f, fmt, ap);
    va_end(ap);
    return r;
}
int printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vfprintf(files[1], fmt, ap);
    va_end(ap);
    return r;
}
void perror(const char *s) {
    if (s && *s) fprintf(files[2], "%s: ", s);
    fprintf(files[2], "%s\n", strerror(err_no));
}

// by number
int open(const char *name, int flags, ...) {
    int acc = flags & 3;
    const char *mode = flags & 8 ? (acc == 2 ? "a+" : "a")
                     : acc == 0 ? "r"
                     : flags & 0x200 ? (acc == 2 ? "w+" : "w")
                     : kind(name) == 1 ? "r+" : (flags & 0x100) ? "w+" : "r+";
    if ((flags & 0x400) && kind(name)) { err_no = 17; return -1; }
    CFile *f = open_file(name, mode);
    if (!f) return -1;
    if (acc == 1) f->readable = 0;
    int fd = add_fd(f);
    if (fd < 0) { free(f->data); free(f); }
    return fd;
}
static CFile *by_fd(int fd) {
    CFile *f = fd >= 0 && fd < MAX_FILES ? files[fd] : 0;
    if (!f) err_no = 9;
    return f;
}
int read(int fd, void *buf, unsigned n) { CFile *f = by_fd(fd); return f ? (int)fread(buf, 1, n, f) : -1; }
int write(int fd, const void *buf, unsigned n) { CFile *f = by_fd(fd); return f ? (int)fwrite(buf, 1, n, f) : -1; }
int close(int fd) { CFile *f = by_fd(fd); return f ? fclose(f) : -1; }
long lseek(int fd, long off, int whence) {
    CFile *f = by_fd(fd);
    return f && !fseek(f, off, whence) ? (long)f->pos : -1;
}
int dup(int fd) {
    CFile *f = by_fd(fd), *g;
    if (!f) return -1;
    if (f->con) return fd;
    g = malloc(sizeof *g);
    if (!g) return -1;
    *g = *f;
    g->data = 0, g->cap = 0;
    if (!grow(g, f->len + 1)) { free(g); return -1; }
    memcpy(g->data, f->data, f->len);
    int r = add_fd(g);
    if (r < 0) { free(g->data); free(g); }
    return r;
}
CFile *fdopen(int fd, const char *mode) { (void)mode; return by_fd(fd); }
int isatty(int fd) { return fd >= 0 && fd < 3; }
void libc_close_all(void) {
    for (int i = 3; i < MAX_FILES; i++) if (files[i]) fclose(files[i]);
    flush();
    in_next = 0, in_left = 0;
}

int unlink(const char *name) {
    if (!valid_path(name) || is_protected(name)) { err_no = 13; return -1; }
    if (kind(name) != 1) { err_no = 2; return -1; }
    FILE *f = fopen_(name, MODE_READ | MODE_WRITE, 0);
    if (!f || ERR(f->Delete(f))) { err_no = 5; return -1; }
    return 0;
}
int remove(const char *name) { return unlink(name); }
int rename(const char *from, const char *to) {
    UINTN n;
    if (kind(from) != 1 || !valid_path(to) || is_protected(to) || kind(to) == 2) { err_no = 22; return -1; }
    char *d = read_file(from, &n);
    if (!d) { err_no = 5; return -1; }
    int ok = write_file(to, d, n);
    lib_free(d);
    if (!ok) { err_no = 5; return -1; }
    return unlink(from);
}
char *getcwd(char *buf, size_t n) {
    size_t k = strlen(cwd);
    if (n < k + 2) { err_no = 34; return 0; }
    if (!k) { strcpy(buf, "/"); return buf; }
    for (size_t i = 0; i <= k; i++) buf[i] = cwd[i] == '\\' ? '/' : cwd[i];
    return buf;
}
int chdir(const char *dir) {
    if (!valid_path(dir) || kind(dir) != 2) { err_no = 2; return -1; }
    char p[512];
    full_path(dir, p);
    scpy(cwd, p);
    return 0;
}
struct stat { long long st_size; int st_mode; };
int stat(const char *name, struct stat *st) {
    int k = valid_path(name) ? kind(name) : 0;
    if (!k) { err_no = 2; return -1; }
    st->st_mode = k == 2 ? 0040000 : 0100000;
    st->st_size = 0;
    if (k == 1) {
        FILE *f = fopen_(name, MODE_READ, 0);
        FILE_INFO *i = f ? finfo(f) : 0;
        if (i) st->st_size = (long long)i->FileSize;
        if (f) f->Close(f);
    }
    return 0;
}
int chmod(const char *name, int mode) { (void)name, (void)mode; return 0; }
int mkdir(const char *name, ...) {
    if (!valid_path(name) || is_protected(name)) { err_no = 13; return -1; }
    if (kind(name)) { err_no = 17; return -1; }
    FILE *f = fopen_(name, MODE_READ | MODE_WRITE | MODE_CREATE, ATTR_DIR);
    if (!f) { err_no = 5; return -1; }
    f->Close(f);
    return 0;
}
int mprotect(void *p, size_t n, int prot) { (void)p, (void)n, (void)prot; return 0; }   // all memory is open

// ---------------------------------------------------------------- scanf (the common parts)
static int vscan(const char *s, const char *f, va_list ap) {
    int count = 0;
    const char *start = s;
    for (; *f; f++) {
        if (isspace(*f)) { while (isspace(*s)) s++; continue; }
        if (*f != '%') { if (*s != *f) break; s++; continue; }
        f++;
        if (*f == '%') { if (*s != '%') break; s++; continue; }
        int skip = 0, width = 0, size = 0;
        if (*f == '*') skip = 1, f++;
        while (isdigit(*f)) width = width * 10 + (*f++ - '0');
        for (;; f++) {
            if (*f == 'l') size++;
            else if (*f == 'h') size = -1;
            else if (*f == 'z' || *f == 'j' || *f == 'L') size = 2;
            else break;
        }
        char c = *f;
        if (c == 'n') { if (!skip) *va_arg(ap, int *) = (int)(s - start); continue; }
        if (c != 'c' && c != '[') while (isspace(*s)) s++;
        if (!*s) return count ? count : -1;
        char field[128];
        int n = 0, max = width ? width : 127;
        if (max > 127) max = 127;
        if (c == 'c') {
            if (!width) width = 1;
            char *out = skip ? 0 : va_arg(ap, char *);
            for (int i = 0; i < width && *s; i++, s++) if (out) out[i] = *s;
            if (!skip) count++;
            continue;
        }
        if (c == 's' || c == '[') {
            char set[256] = { 0 };
            int neg = 0;
            if (c == '[') {
                f++;
                if (*f == '^') neg = 1, f++;
                if (*f == ']') set[']'] = 1, f++;
                for (; *f && *f != ']'; f++) {
                    if (f[1] == '-' && f[2] && f[2] != ']') { for (int k = (unsigned char)f[0]; k <= (unsigned char)f[2]; k++) set[k] = 1; f += 2; }
                    else set[(unsigned char)*f] = 1;
                }
            }
            char *out = skip ? 0 : va_arg(ap, char *);
            int i = 0, lim = width ? width : 1 << 30;
            while (*s && i < lim && (c == 's' ? !isspace(*s) : set[(unsigned char)*s] != neg)) { if (out) out[i] = *s; i++, s++; }
            if (!i) break;
            if (out) out[i] = 0;
            if (!skip) count++;
            continue;
        }
        while (s[n] && n < max && !isspace(s[n])) { field[n] = s[n]; n++; }
        field[n] = 0;
        char *end;
        if (c == 'd' || c == 'i' || c == 'u' || c == 'x' || c == 'X' || c == 'o') {
            int base = c == 'd' || c == 'u' ? 10 : c == 'i' ? 0 : c == 'o' ? 8 : 16;
            long long v = (long long)strtoull(field, &end, base);
            if (end == field) break;
            s += end - field;
            if (!skip) {
                if (size >= 2) *va_arg(ap, long long *) = v;
                else if (size == -1) *va_arg(ap, short *) = (short)v;
                else *va_arg(ap, int *) = (int)v;          // long is 32 bits here too
                count++;
            }
        } else if (c == 'f' || c == 'e' || c == 'g' || c == 'E' || c == 'G') {
            double v = strtod(field, &end);
            if (end == field) break;
            s += end - field;
            if (!skip) {
                if (size) *va_arg(ap, double *) = v; else *va_arg(ap, float *) = (float)v;
                count++;
            }
        } else break;
    }
    return count;
}
int sscanf(const char *s, const char *f, ...) {
    va_list ap;
    va_start(ap, f);
    int r = vscan(s, f, ap);
    va_end(ap);
    return r;
}
int scanf(const char *f, ...) {
    char line[1024];
    if (!fgets(line, sizeof line, files[0])) return -1;
    va_list ap;
    va_start(ap, f);
    int r = vscan(line, f, ap);
    va_end(ap);
    return r;
}

// ---------------------------------------------------------------- time
typedef long long time_t;
struct tm { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst; };
static long long days_from_civil(long long y, unsigned m, unsigned d) {   // days since 1970-01-01
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (long long)doe - 719468;
}
time_t time(time_t *t) {         // the clock's time (TryonOS keeps no time zone: the clock is the time)
    EFI_TIME e;
    time_t r = 0;
    if (!ERR(ST->RuntimeServices->GetTime(&e, 0)))
        r = days_from_civil(e.Year, e.Month, e.Day) * 86400 + e.Hour * 3600 + e.Minute * 60 + e.Second;
    if (t) *t = r;
    return r;
}
static struct tm tm_buf;
struct tm *gmtime(const time_t *t) {
    long long s = *t, days = s / 86400, rem = s % 86400;
    if (rem < 0) rem += 86400, days--;
    tm_buf.tm_hour = (int)(rem / 3600);
    tm_buf.tm_min = (int)(rem / 60 % 60);
    tm_buf.tm_sec = (int)(rem % 60);
    tm_buf.tm_wday = (int)((days % 7 + 11) % 7);      // 1970-01-01 was a Thursday
    long long z = days + 719468, era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long y = (long long)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153, d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
    tm_buf.tm_year = (int)(y - 1900);
    tm_buf.tm_mon = (int)m - 1;
    tm_buf.tm_mday = (int)d;
    tm_buf.tm_yday = (int)(days - days_from_civil(y, 1, 1));
    tm_buf.tm_isdst = 0;
    return &tm_buf;
}
struct tm *localtime(const time_t *t) { return gmtime(t); }
time_t mktime(struct tm *tm) {
    long long y = tm->tm_year + 1900 + tm->tm_mon / 12, m = tm->tm_mon % 12;
    if (m < 0) m += 12, y--;
    return days_from_civil(y, (unsigned)m + 1, 1) * 86400 + (tm->tm_mday - 1) * 86400LL +
           tm->tm_hour * 3600LL + tm->tm_min * 60LL + tm->tm_sec;
}
double difftime(time_t a, time_t b) { return (double)(a - b); }
long long clock(void) { return (long long)(time_us() / 1000); }
static const char *const wday_names[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
static const char *const month_names[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
char *asctime(const struct tm *t) {
    static char buf[32];
    snprintf(buf, sizeof buf, "%s %s %2d %02d:%02d:%02d %d\n", wday_names[t->tm_wday % 7], month_names[t->tm_mon % 12],
             t->tm_mday, t->tm_hour, t->tm_min, t->tm_sec, t->tm_year + 1900);
    return buf;
}
char *ctime(const time_t *t) { return asctime(localtime(t)); }
size_t strftime(char *out, size_t n, const char *f, const struct tm *t) {
    size_t k = 0;
    char tmp[40];
    for (; *f && k + 1 < n; f++) {
        if (*f != '%') { out[k++] = *f; continue; }
        f++;
        switch (*f) {
        case 'Y': snprintf(tmp, sizeof tmp, "%d", t->tm_year + 1900); break;
        case 'm': snprintf(tmp, sizeof tmp, "%02d", t->tm_mon + 1); break;
        case 'd': snprintf(tmp, sizeof tmp, "%02d", t->tm_mday); break;
        case 'H': snprintf(tmp, sizeof tmp, "%02d", t->tm_hour); break;
        case 'M': snprintf(tmp, sizeof tmp, "%02d", t->tm_min); break;
        case 'S': snprintf(tmp, sizeof tmp, "%02d", t->tm_sec); break;
        case 'a': scpy(tmp, wday_names[t->tm_wday % 7]); break;
        case 'b': scpy(tmp, month_names[t->tm_mon % 12]); break;
        case 'j': snprintf(tmp, sizeof tmp, "%03d", t->tm_yday + 1); break;
        case '%': scpy(tmp, "%"); break;
        default: tmp[0] = '%', tmp[1] = *f, tmp[2] = 0;
        }
        for (char *p = tmp; *p && k + 1 < n; p++) out[k++] = *p;
    }
    out[k] = 0;
    return k;
}
struct timeval { long long tv_sec, tv_usec; };
int gettimeofday(struct timeval *tv, void *tz) {
    (void)tz;
    tv->tv_sec = time(0);
    tv->tv_usec = (long long)(time_us() % 1000000);
    return 0;
}
void tcc_sleep_ms(u64 ms);
unsigned sleep(unsigned s) { flush(); tcc_sleep_ms(s * 1000ULL); return 0; }
int usleep(unsigned us) { flush(); tcc_sleep_ms(us / 1000); return 0; }

// ---------------------------------------------------------------- leaving, and jumping
// xmm6-15 are kept across calls too, in clang's code. Code tcc made never keeps anything in
// them, so in the .efi programs tcc makes (all tcc's code) there's nothing there to keep.
#ifdef __TINYC__
#define XMM_SAVE ""
#define XMM_LOAD ""
#else
#define XMM_SAVE \
    "  movdqu %xmm6, 80(%rcx)\n  movdqu %xmm7, 96(%rcx)\n  movdqu %xmm8, 112(%rcx)\n"\
    "  movdqu %xmm9, 128(%rcx)\n  movdqu %xmm10, 144(%rcx)\n  movdqu %xmm11, 160(%rcx)\n"\
    "  movdqu %xmm12, 176(%rcx)\n  movdqu %xmm13, 192(%rcx)\n  movdqu %xmm14, 208(%rcx)\n"\
    "  movdqu %xmm15, 224(%rcx)\n"
#define XMM_LOAD \
    "  movdqu 80(%rcx), %xmm6\n  movdqu 96(%rcx), %xmm7\n  movdqu 112(%rcx), %xmm8\n"\
    "  movdqu 128(%rcx), %xmm9\n  movdqu 144(%rcx), %xmm10\n  movdqu 160(%rcx), %xmm11\n"\
    "  movdqu 176(%rcx), %xmm12\n  movdqu 192(%rcx), %xmm13\n  movdqu 208(%rcx), %xmm14\n"\
    "  movdqu 224(%rcx), %xmm15\n"
#endif
// setjmp/longjmp, Microsoft x64: rbx rbp rdi rsi r12-r15, the stack, where to return, xmm6-15
__asm__(
    ".globl tryonos_setjmp\n"
    "tryonos_setjmp:\n"
    "  movq %rbx, 0(%rcx)\n  movq %rbp, 8(%rcx)\n  movq %rdi, 16(%rcx)\n  movq %rsi, 24(%rcx)\n"
    "  movq %r12, 32(%rcx)\n  movq %r13, 40(%rcx)\n  movq %r14, 48(%rcx)\n  movq %r15, 56(%rcx)\n"
    "  leaq 8(%rsp), %rdx\n  movq %rdx, 64(%rcx)\n  movq (%rsp), %rdx\n  movq %rdx, 72(%rcx)\n"
    XMM_SAVE
    "  xorl %eax, %eax\n  ret\n"
    ".globl tryonos_longjmp\n"
    "tryonos_longjmp:\n"
    "  movl %edx, %eax\n  testl %eax, %eax\n  jnz 1f\n  incl %eax\n1:\n"
    "  movq 0(%rcx), %rbx\n  movq 8(%rcx), %rbp\n  movq 16(%rcx), %rdi\n  movq 24(%rcx), %rsi\n"
    "  movq 32(%rcx), %r12\n  movq 40(%rcx), %r13\n  movq 48(%rcx), %r14\n  movq 56(%rcx), %r15\n"
    XMM_LOAD
    "  movq 64(%rcx), %rsp\n  jmp *72(%rcx)\n"
    // What TinyCC's code calls (their names there are __chkstk and alloca): a function with a
    // big stack frame starts with mov $size, %eax; call __chkstk, which also makes the frame.
    ".globl tcc_chkstk\n"
    ".globl __chkstk\n"
    "tcc_chkstk:\n"
    "__chkstk:\n"
    "  popq %r11\n  pushq %rbp\n  movq %rsp, %rbp\n  subq %rax, %rsp\n  jmp *%r11\n"
    // alloca(size): room on the stack, 16-byte aligned (TinyCC adds its scratch space after)
    ".globl tcc_alloca\n"
    ".globl alloca\n"
    "tcc_alloca:\n"
    "alloca:\n"
    "  popq %rdx\n  movq %rcx, %rax\n  addq $15, %rax\n  andq $-16, %rax\n"
    "  subq %rax, %rsp\n  movq %rsp, %rax\n  pushq %rdx\n  ret\n"
);
int tryonos_setjmp(void *env) __attribute__((returns_twice));
void tryonos_longjmp(void *env, int value) __attribute__((noreturn));

// exit: main.c sets exit_point before compiling and before running, and exit returns there
void *libc_exit_point;
int libc_exit_status;
static void (*at_exit[32])(void);
static int n_at_exit;
int atexit(void (*fn)(void)) { if (n_at_exit == 32) return -1; at_exit[n_at_exit++] = fn; return 0; }
void libc_run_atexit(void) { while (n_at_exit) at_exit[--n_at_exit](); }
void exit(int status) {
    libc_exit_status = status;
    if (libc_exit_point) tryonos_longjmp(libc_exit_point, 1);
    flush();
    ((EFI_STATUS (*)(EFI_HANDLE, EFI_STATUS, UINTN, void *))BS->Exit)(IMAGE, status ? 1 : 0, 0, 0);
    for (;;);
}
void abort(void) { fputs("abort\n", files[2]); exit(3); }
void tryonos_assert(const char *what, const char *file, int line) {
    fprintf(files[2], "%s:%d: assert(%s) failed\n", file, line, what);
    exit(3);
}
// Graphics, as compiled programs see it: tcc puts the text screen back if a program ends
// (or is stopped) still showing graphics.
static int gfx_on;
u32 *tcc_gfx_start(int *w, int *h) { u32 *p = gfx_start(w, h); if (p) gfx_on = 1; return p; }
void tcc_gfx_end(void) { gfx_on = 0; gfx_end(); }
void libc_gfx_done(void) { if (gfx_on) tcc_gfx_end(); }

// A time limit (tcc -t: chat uses it, so a program that never ends can't hang it). A timer
// fires when time is up. It runs inside the firmware's timer interrupt, so it can't jump out
// from there; instead it finds where the interrupt will return to in the program's code (the
// CPU saved it on the stack: rip, cs, rflags, rsp, ss) and points it at tcc_stop, so the
// program stops itself as soon as the interrupt is over. If the program is in a library call
// just then, the timer looks again 50 ms later, and the calls that wait check too.
static EFI_EVENT watchdog;
int libc_timed_out;
static u64 code_lo, code_hi;
void libc_code_range(void *p, size_t n) { code_lo = (u64)p; code_hi = (u64)p + n; }
void tcc_stop_c(void) {
    libc_exit_status = 1;
    if (libc_exit_point) tryonos_longjmp(libc_exit_point, 1);
}
__asm__(".globl tcc_stop\ntcc_stop:\n  andq $-16, %rsp\n  call tcc_stop_c\n  ud2\n");
void tcc_stop(void);
static void check_stop(void) { if (libc_timed_out) tcc_stop_c(); }
static void set_timer(u64 ticks_100ns) {
    ((EFI_STATUS (*)(EFI_EVENT, u32, u64))BS->SetTimer)(watchdog, 2 /* relative */, ticks_100ns);
}
static void time_up(EFI_EVENT e, void *ctx) {
    (void)e, (void)ctx;
    libc_timed_out = 1;
    u64 *sp = (u64 *)__builtin_frame_address(0), cs, ss;
    __asm__ volatile("movq %%cs, %0\n movq %%ss, %1" : "=r"(cs), "=r"(ss));
    for (int i = 0; i < 16384; i++) {
        u64 *f = sp + i;
        if (f[0] >= code_lo && f[0] < code_hi && (f[1] & 0xffff) == (cs & 0xffff) &&
            (f[2] & 0x202) == 0x202 && !(f[2] >> 22) && f[3] >= (u64)(f + 5) &&
            f[3] < (u64)f + 0x100000 && (f[4] & 0xffff) == (ss & 0xffff)) {
            // EDK2-based firmware keeps a copy of the saved registers (rip too) between here
            // and the CPU's frame, and puts them back before returning: change that copy too
            u64 old = f[0];
            for (int j = 0; j < i; j++) if (sp[j] == old) sp[j] = (u64)tcc_stop;
            f[0] = (u64)tcc_stop;
            return;
        }
    }
    set_timer(500000);
}
void libc_watchdog(unsigned seconds) {
    if (watchdog) { BS->CloseEvent(watchdog); watchdog = 0; }
    if (!seconds) return;
    if (ERR(BS->CreateEvent(0x80000200 /* timer, notify */, 8 /* TPL_CALLBACK */, (void *)time_up, 0, &watchdog))) return;
    set_timer(seconds * 10000000ULL);
}
// what compiled programs get for the TryonOS calls that wait
int tcc_getkey(void) {
    for (;;) {
        int k = pollkey();
        if (k >= 0) return k;
        check_stop();
        sleep_ms(10);
    }
}
void tcc_sleep_ms(u64 ms) {
    while (ms) {
        u64 k = ms > 50 ? 50 : ms;
        sleep_ms(k);
        ms -= k;
        check_stop();
    }
}

int system(const char *command) {          // runs a TryonOS command
    char name[64];
    int i = 0;
    if (!command) return 1;
    while (isspace(*command)) command++;
    while (*command && !isspace(*command) && i < 63) name[i++] = *command++;
    name[i] = 0;
    while (isspace(*command)) command++;
    flush();
    return run_program(name, command, 0, 0);
}

// ---------------------------------------------------------------- more of POSIX
// What programs from Unix expect beyond standard C, as far as TryonOS has it: folders
// (dirent.h), pipes to and from TryonOS commands (popen), temporary files, access, getopt,
// getline, signals (raise calls the handler; nothing else sends them) and the C locale.

// folders: opendir, readdir, closedir
struct dirent { char d_name[256]; unsigned char d_type; long long d_ino; };
typedef struct DIR_ { FILE *f; struct dirent e; } DIR_;
DIR_ *opendir(const char *name) {
    if (!name) { err_no = 22; return 0; }
    if (name[0] == '.' && !name[1]) name = "";
    if (name[0]) {
        int k = valid_path(name) ? kind(name) : 0;
        if (k != 2) { err_no = k ? 20 : 2; return 0; }     // ENOTDIR, ENOENT
    }
    FILE *f = fopen_(name, MODE_READ, 0);
    if (!f) { err_no = 2; return 0; }
    DIR_ *d = calloc(1, sizeof *d);
    if (!d) { f->Close(f); return 0; }
    d->f = f;
    return d;
}
struct dirent *readdir(DIR_ *d) {
    static union { FILE_INFO fi; u8 raw[1024]; } e;
    for (;;) {
        UINTN size = sizeof e;
        if (!d || ERR(d->f->Read(d->f, &size, &e)) || size == 0) return 0;
        int k = 0;
        for (; e.fi.Name[k] && k < 255; k++) d->e.d_name[k] = (char)e.fi.Name[k];
        d->e.d_name[k] = 0;
        if (!k) continue;
        d->e.d_type = (e.fi.Attribute & ATTR_DIR) ? 4 : 8;      // DT_DIR, DT_REG
        d->e.d_ino++;
        return &d->e;
    }
}
void rewinddir(DIR_ *d) {
    if (d) ((EFI_STATUS (*)(FILE *, u64))d->f->SetPosition)(d->f, 0);
}
int closedir(DIR_ *d) {
    if (!d) { err_no = 9; return -1; }
    d->f->Close(d->f);
    free(d);
    return 0;
}
int rmdir(const char *name) {                   // only an empty folder
    if (!name || !valid_path(name) || is_protected(name)) { err_no = 13; return -1; }
    if (kind(name) != 2) { err_no = kind(name) ? 20 : 2; return -1; }
    DIR_ *d = opendir(name);
    struct dirent *e;
    while (d && (e = readdir(d)))
        if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) { closedir(d); err_no = 39; return -1; }   // ENOTEMPTY
    if (d) closedir(d);
    FILE *f = fopen_(name, MODE_READ | MODE_WRITE, 0);
    if (!f || ERR(f->Delete(f))) { err_no = 5; return -1; }
    return 0;
}
int access(const char *name, int mode) {        // F_OK 0, X_OK 1, W_OK 2, R_OK 4
    int k = name && valid_path(name) ? kind(name) : 0;
    if (!k) { err_no = 2; return -1; }
    if ((mode & 2) && is_protected(name)) { err_no = 13; return -1; }
    return 0;
}
int getpid(void) { return 1; }
int getppid(void) { return 0; }
int getuid(void) { return 0; }
int geteuid(void) { return 0; }
int getgid(void) { return 0; }
int getegid(void) { return 0; }
int fstat(int fd, struct stat *st) {
    if (fd < 0 || fd >= MAX_FILES || !files[fd]) { err_no = 9; return -1; }
    CFile *f = files[fd];
    st->st_mode = f->con ? 0020000 : 0100000;     // the screen and keyboard: a character device
    st->st_size = f->con ? 0 : (long long)f->len;
    return 0;
}

// temporary files: in memory, gone when closed
CFile *tmpfile(void) {
    CFile *f = calloc(1, sizeof *f);
    if (!f) return 0;
    f->readable = f->writable = 1;
    f->ungot = -1;
    if (add_fd(f) < 0) { free(f); return 0; }
    return f;
}
char *tmpnam(char *buf) {
    static char own[40];
    static int n;
    char *b = buf ? buf : own;
    do snprintf(b, 40, "/home/.tmp%d", ++n); while (kind(b));
    return b;
}
CFile *freopen(const char *name, const char *mode, CFile *f) {
    if (!f) return 0;
    if (!name) return f;                        // only a new mode: TryonOS's files don't mind
    CFile *g = open_file(name, mode);
    if (!g) return 0;
    flush_file(f);
    if (!f->con) free(f->data);
    *f = *g;                                    // keeps its number (stdin stays stdin)
    free(g);
    return f;
}

// pipes: popen("cmd args", "r") runs it at once and what it printed is what's read;
// "w" keeps what's written and gives it to the command as its input at pclose.
static CFile *pipes[MAX_FILES];
static char pipe_cmd[MAX_FILES][300];
static void split_cmd(const char *c, char *name, const char **rest) {
    int i = 0;
    while (isspace(*c)) c++;
    while (*c && !isspace(*c) && i < 63) name[i++] = *c++;
    name[i] = 0;
    while (isspace(*c)) c++;
    *rest = c;
}
CFile *popen(const char *command, const char *mode) {
    if (!command || !mode || (mode[0] != 'r' && mode[0] != 'w')) { err_no = 22; return 0; }
    CFile *f = calloc(1, sizeof *f);
    if (!f) return 0;
    f->ungot = -1;
    int fd = add_fd(f);
    if (fd < 0) { free(f); return 0; }
    pipes[fd] = f;
    if (mode[0] == 'w') {
        f->writable = 1;
        size_t n = strlen(command);
        if (n > 299) n = 299;
        memcpy(pipe_cmd[fd], command, n); pipe_cmd[fd][n] = 0;
        return f;
    }
    f->readable = 1;
    enum { MAXOUT = 4 << 20 };
    char *buf = malloc(MAXOUT + 1), name[64];
    const char *rest;
    if (!buf) { files[fd] = 0; pipes[fd] = 0; free(f); return 0; }
    split_cmd(command, name, &rest);
    flush();
    if (!run_piped(name, rest, 0, 0, buf, MAXOUT)) { free(buf); files[fd] = 0; pipes[fd] = 0; free(f); err_no = 2; return 0; }
    size_t n = 0;
    for (size_t i = 0; buf[i]; i++) if (buf[i] != '\r') buf[n++] = buf[i];     // the screen's line ends
    f->data = buf; f->len = n; f->cap = MAXOUT + 1;
    return f;
}
int pclose(CFile *f) {
    int fd = fd_of(f);
    if (fd < 3 || pipes[fd] != f) { err_no = 9; return -1; }
    int r = 0;
    if (f->writable && pipe_cmd[fd][0]) {
        char name[64];
        const char *rest;
        split_cmd(pipe_cmd[fd], name, &rest);
        flush();
        r = run_piped(name, rest, f->data ? f->data : "", f->len, 0, 0) ? 0 : 127;
        pipe_cmd[fd][0] = 0;
    }
    pipes[fd] = 0;
    files[fd] = 0;
    free(f->data);
    free(f);
    return r;
}

// getline: a whole line of any length, into a buffer that grows
long long getdelim(char **line, size_t *cap, int delim, CFile *f) {
    if (!line || !cap || !f) { err_no = 22; return -1; }
    size_t n = 0;
    int c;
    while ((c = fgetc(f)) != -1) {
        if (n + 2 > *cap) {
            size_t nc = *cap ? *cap * 2 : 128;
            char *p = realloc(*line, nc);
            if (!p) return -1;
            *line = p; *cap = nc;
        }
        (*line)[n++] = (char)c;
        if (c == delim) break;
    }
    if (!n) return -1;
    (*line)[n] = 0;
    return (long long)n;
}
long long getline(char **line, size_t *cap, CFile *f) { return getdelim(line, cap, '\n', f); }

// getopt: options like -a -b value -bvalue, up to the first that isn't one (or --)
char *optarg;
int optind = 1, opterr = 1, optopt;
char **tryonos_optarg(void) { return &optarg; }
int *tryonos_optind(void) { return &optind; }
int *tryonos_opterr(void) { return &opterr; }
int *tryonos_optopt(void) { return &optopt; }
int getopt(int argc, char *const argv[], const char *opts) {
    static int at = 1;                          // where we are inside a group like -abc
    optarg = 0;
    if (optind >= argc || !argv[optind] || argv[optind][0] != '-' || !argv[optind][1]) return -1;
    if (!strcmp(argv[optind], "--")) { optind++; return -1; }
    int c = argv[optind][at];
    const char *o = c == ':' ? 0 : strchr(opts, c);
    optopt = c;
    if (!o) {
        if (opterr && opts[0] != ':') fprintf(tryonos_std(2), "%s: unknown option -%c\n", argv[0], c);
        if (!argv[optind][++at]) { optind++; at = 1; }
        return '?';
    }
    if (o[1] == ':') {
        if (argv[optind][at + 1]) optarg = argv[optind] + at + 1;
        else if (optind + 1 < argc) optarg = argv[++optind];
        else {
            optind++; at = 1;
            if (opts[0] == ':') return ':';
            if (opterr) fprintf(tryonos_std(2), "%s: -%c needs a value\n", argv[0], c);
            return '?';
        }
        optind++; at = 1;
        return c;
    }
    if (!argv[optind][++at]) { optind++; at = 1; }
    return c;
}

// random numbers with more bits than rand's
long random(void) { seed = seed * 6364136223846793005ULL + 1442695040888963407ULL; return (long)(seed >> 33); }
void srandom(unsigned s) { seed = s; }

// signals: TryonOS doesn't send any (Ctrl+C stops a program its own way), but raise calls
// the handler a program set, and abort-like defaults end the program
typedef void (*sig_handler)(int);
static sig_handler handlers[32];
sig_handler signal(int sig, sig_handler h) {
    if (sig < 1 || sig >= 32) { err_no = 22; return (sig_handler)-1; }
    sig_handler old = handlers[sig];
    handlers[sig] = h;
    return old;
}
int raise(int sig) {
    if (sig < 1 || sig >= 32) { err_no = 22; return -1; }
    sig_handler h = handlers[sig];
    if (h == (sig_handler)1) return 0;          // SIG_IGN
    if (h) { h(sig); return 0; }
    exit(128 + sig);                            // SIG_DFL ends the program
    return 0;
}

// the locale: always "C"
struct lconv { char *decimal_point, *thousands_sep, *grouping, *int_curr_symbol, *currency_symbol,
               *mon_decimal_point, *mon_thousands_sep, *mon_grouping, *positive_sign, *negative_sign;
               char int_frac_digits, frac_digits, p_cs_precedes, p_sep_by_space, n_cs_precedes,
                    n_sep_by_space, p_sign_posn, n_sign_posn; };
char *setlocale(int category, const char *name) {
    (void)category;
    if (!name || !*name || !strcmp(name, "C") || !strcmp(name, "POSIX")) return "C";
    return 0;
}
struct lconv *localeconv(void) {
    static struct lconv c = { ".", "", "", "", "", "", "", "", "", "-", 127, 127, 127, 127, 127, 127, 127, 127 };
    return &c;
}

// wide characters: TryonOS's text is single bytes, so each is its own value
typedef unsigned short wchar_t_;
int mblen(const char *s, size_t n) { return !s ? 0 : !n ? -1 : *s != 0; }
int mbtowc(wchar_t_ *wc, const char *s, size_t n) {
    if (!s) return 0;
    if (!n) return -1;
    if (wc) *wc = (unsigned char)*s;
    return *s != 0;
}
int wctomb(char *s, wchar_t_ wc) {
    if (!s) return 0;
    if (wc > 255) { err_no = 84; return -1; }   // EILSEQ
    *s = (char)wc;
    return 1;
}
int iswalpha(unsigned c) { return c < 256 && isalpha((int)c); }
int iswdigit(unsigned c) { return c < 256 && isdigit((int)c); }
int iswalnum(unsigned c) { return c < 256 && isalnum((int)c); }
int iswspace(unsigned c) { return c < 256 && isspace((int)c); }
int iswupper(unsigned c) { return c < 256 && isupper((int)c); }
int iswlower(unsigned c) { return c < 256 && islower((int)c); }
int iswprint(unsigned c) { return c < 256 && isprint((int)c); }
int iswpunct(unsigned c) { return c < 256 && ispunct((int)c); }
unsigned towupper(unsigned c) { return c < 256 ? (unsigned)toupper((int)c) : c; }
unsigned towlower(unsigned c) { return c < 256 ? (unsigned)tolower((int)c) : c; }

// the environment: TryonOS has none
static char *no_env[1];
char **environ = no_env;
int fcntl(int fd, int cmd, ...) {
    if (fd < 0 || fd >= MAX_FILES || !files[fd]) { err_no = 9; return -1; }
    if (cmd == 3) return files[fd]->writable ? (files[fd]->readable ? 2 : 1) : 0;   // F_GETFL
    return 0;
}

// A command line into words, as Unix shells do it, for C programs' argv: 'single quotes' keep
// everything as it is, "double quotes" too but for \" and \\, and quoted parts join the
// letters around them (-F':' is -F:). An apostrophe between letters (don't) is only a letter,
// unless another closes it before the next space (-F'a').
int tryonos_args(char *s, char **w, int max) {
    int n = 0;
    char *out = s;
    while (*s && n < max) {
        while (*s == ' ' || *s == '\t') s++;
        if (!*s) break;
        w[n++] = out;
        char *start = out;
        while (*s && *s != ' ' && *s != '\t') {
            char q = *s;
            int apostrophe = q == '\'' && out > start && isalpha((unsigned char)out[-1]) && isalpha((unsigned char)s[1]);
            if (apostrophe) {                   // unless it closes in this word: -F'a'
                const char *c = s + 1;
                while (*c && *c != ' ' && *c != '\'') c++;
                if (*c == '\'') apostrophe = 0;
            }
            if ((q == '\'' && !apostrophe) || q == '"') {
                s++;
                while (*s && *s != q) {
                    if (q == '"' && *s == '\\' && (s[1] == '"' || s[1] == '\\')) s++;
                    *out++ = *s++;
                }
                if (*s) s++;                    // the closing quote
            } else *out++ = *s++;
        }
        int more = *s != 0;
        if (more) s++;
        *out++ = 0;                             // never past s: quotes only shrink the text
        if (!more) break;
    }
    return n;
}

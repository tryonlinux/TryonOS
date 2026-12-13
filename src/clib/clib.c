// What third-party C built with src/clib's headers needs that lib.c doesn't have: memory that
// knows its size (lib.c's malloc with the size kept in front, 16 bytes so blocks stay aligned),
// and a few string and number functions. lib.c (memcpy, memmove, memset, malloc, free) is linked too.
#include <stdlib.h>
#include <string.h>
#include <math.h>
#undef malloc
#undef calloc
#undef realloc
#undef free
void *malloc(size_t n);
void free(void *p);

void *clib_malloc(size_t n) {
    size_t *p = malloc(n + 16);
    if (!p) return 0;
    p[0] = n;
    return (char *)p + 16;
}
void clib_free(void *p) { if (p) free((char *)p - 16); }
void *clib_calloc(size_t n, size_t size) {
    void *p = clib_malloc(n * size);
    if (p) memset(p, 0, n * size);
    return p;
}
void *clib_realloc(void *p, size_t n) {
    if (!p) return clib_malloc(n);
    size_t had = *(size_t *)((char *)p - 16);
    void *q = clib_malloc(n);
    if (!q) return 0;
    memcpy(q, p, had < n ? had : n);
    clib_free(p);
    return q;
}
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return (unsigned char)*a - (unsigned char)*b; }
int memcmp(const void *a, const void *b, size_t n) {
    const unsigned char *x = a, *y = b;
    for (; n; n--, x++, y++) if (*x != *y) return *x - *y;
    return 0;
}
double frexp(double x, int *e) {        // x = m * 2^e, 0.5 <= |m| < 1 (normal numbers; 0 stays 0)
    union { double d; unsigned long long u; } v = { x };
    int ex = (int)(v.u >> 52 & 0x7ff);
    if (!ex || ex == 0x7ff) { *e = 0; return x; }
    *e = ex - 1022;
    v.u = (v.u & ~(0x7ffull << 52)) | 1022ull << 52;
    return v.d;
}

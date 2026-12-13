// A few C library headers, for building third-party C (minimp3, shine, stb_image) into TryonOS
// programs: just what they use. Their memory goes through src/clib/clib.c, which keeps each
// block's size (for realloc; lib.c's malloc doesn't).
#pragma once
#include <stddef.h>
void *clib_malloc(size_t n);
void *clib_calloc(size_t n, size_t size);
void *clib_realloc(void *p, size_t n);
void clib_free(void *p);
#define malloc clib_malloc
#define calloc clib_calloc
#define realloc clib_realloc
#define free clib_free
#define abs(x) __builtin_abs(x)
#define labs(x) __builtin_labs(x)
char *getenv(const char *name);

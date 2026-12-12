// Just what minimp3 and shine use, for building them into TryonOS programs. Their memory goes
// through src/mp3/mp3.c, which keeps each block's size (for realloc; lib.c's malloc doesn't).
#pragma once
#include <stddef.h>
void *mp3_malloc(size_t n);
void *mp3_calloc(size_t n, size_t size);
void *mp3_realloc(void *p, size_t n);
void mp3_free(void *p);
#define malloc mp3_malloc
#define calloc mp3_calloc
#define realloc mp3_realloc
#define free mp3_free
char *getenv(const char *name);
#define abs(x) __builtin_abs(x)
#define labs(x) __builtin_labs(x)

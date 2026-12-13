// zstd's educational decoder (third_party/zstd, from make fetch: BSD), built against src/clib.
// It ends with exit() on bad data; here that jumps back into zim.c (zstd_fail) instead.
#include <stddef.h>
__attribute__((noreturn)) void zstd_fail(void);
#define exit(x) zstd_fail()
#define ZDEC_NO_MESSAGE
#include "zstd_decompress.c"

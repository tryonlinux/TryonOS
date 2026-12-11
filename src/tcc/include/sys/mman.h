/* TryonOS has no memory protection: mprotect only says yes. */
#ifndef _SYS_MMAN_H
#define _SYS_MMAN_H
#include <stddef.h>
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4
int mprotect(void *p, size_t n, int prot);
#endif

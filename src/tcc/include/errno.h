/* TryonOS C library: error numbers. */
#ifndef _ERRNO_H
#define _ERRNO_H
int *tryonos_errno(void);
#define errno (*tryonos_errno())
#define EPERM 1
#define ENOENT 2
#define EIO 5
#define EBADF 9
#define ENOMEM 12
#define EACCES 13
#define EEXIST 17
#define EINVAL 22
#define ENOSPC 28
#define ERANGE 34
#define EDOM 33
#endif

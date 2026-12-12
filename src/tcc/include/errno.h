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
#define EINTR 4
#define EAGAIN 11
#define EXDEV 18
#define ENOTDIR 20
#define EISDIR 21
#define EMFILE 24
#define ESPIPE 29
#define EPIPE 32
#define ENOSYS 38
#define ENOTEMPTY 39
#endif

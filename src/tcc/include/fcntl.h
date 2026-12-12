/* TryonOS C library: opening files by number (open/read/write/close: see unistd.h). */
#ifndef _FCNTL_H
#define _FCNTL_H
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_APPEND 8
#define O_CREAT 0x100
#define O_TRUNC 0x200
#define O_EXCL 0x400
#define O_BINARY 0x8000
#define O_TEXT 0
int open(const char *name, int flags, ...);
/* fcntl: only the flags programs ask about; there's nothing else to set (no processes) */
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define FD_CLOEXEC 1
int fcntl(int fd, int cmd, ...);
#endif

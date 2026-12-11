/* TryonOS C library: files by number. */
#ifndef _UNISTD_H
#define _UNISTD_H
#include <stddef.h>
typedef long long ssize_t;
typedef long long off_t;
int read(int fd, void *buf, unsigned n);
int write(int fd, const void *buf, unsigned n);
int close(int fd);
int dup(int fd);
long lseek(int fd, long off, int whence);
int unlink(const char *name);
char *getcwd(char *buf, size_t n);
int chdir(const char *dir);
unsigned sleep(unsigned seconds);
int usleep(unsigned us);
int isatty(int fd);
#endif

#ifndef _SYS_STAT_H
#define _SYS_STAT_H
struct stat { long long st_size; int st_mode; };
#define S_IFMT 0170000
#define S_IFDIR 0040000
#define S_IFREG 0100000
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
int stat(const char *name, struct stat *st);
int chmod(const char *name, int mode);
int mkdir(const char *name, ...);
#endif

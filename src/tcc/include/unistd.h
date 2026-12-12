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
int rmdir(const char *name);
int access(const char *name, int mode);
#define F_OK 0
#define X_OK 1
#define W_OK 2
#define R_OK 4
#define STDIN_FILENO 0
#define STDOUT_FILENO 1
#define STDERR_FILENO 2
extern char **environ;                  /* empty: TryonOS has no environment */
int getpid(void);
int getppid(void);
int getuid(void);
int geteuid(void);
int getgid(void);
int getegid(void);
/* getopt's variables, through functions (like errno) so programs tcc runs in memory reach them */
char **tryonos_optarg(void);
int *tryonos_optind(void), *tryonos_opterr(void), *tryonos_optopt(void);
#ifndef TRYONOS_NO_GETOPT                /* TinyCC's own source has variables with these names */
#define optarg (*tryonos_optarg())
#define optind (*tryonos_optind())
#define opterr (*tryonos_opterr())
#define optopt (*tryonos_optopt())
#endif
int getopt(int argc, char *const argv[], const char *opts);
#endif

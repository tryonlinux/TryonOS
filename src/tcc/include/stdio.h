/* TryonOS C library: printing, and files on the USB stick (paths like the shell's: games/x.txt). */
#ifndef _STDIO_H
#define _STDIO_H
#include <stddef.h>
#include <stdarg.h>
typedef struct FILE_ FILE;
FILE *tryonos_std(int n);               /* 0 stdin, 1 stdout, 2 stderr */
#define stdin (tryonos_std(0))
#define stdout (tryonos_std(1))
#define stderr (tryonos_std(2))
#define EOF (-1)
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#define BUFSIZ 512
#define FILENAME_MAX 260
#define FOPEN_MAX 60
typedef long long fpos_t;
int printf(const char *fmt, ...);
int fprintf(FILE *f, const char *fmt, ...);
int sprintf(char *out, const char *fmt, ...);
int snprintf(char *out, size_t n, const char *fmt, ...);
int vprintf(const char *fmt, va_list ap);
int vfprintf(FILE *f, const char *fmt, va_list ap);
int vsprintf(char *out, const char *fmt, va_list ap);
int vsnprintf(char *out, size_t n, const char *fmt, va_list ap);
int sscanf(const char *s, const char *fmt, ...);
int scanf(const char *fmt, ...);
int puts(const char *s);
int putchar(int c);
int fputs(const char *s, FILE *f);
int fputc(int c, FILE *f);
int putc(int c, FILE *f);
int getchar(void);
int fgetc(FILE *f);
int getc(FILE *f);
int ungetc(int c, FILE *f);
char *fgets(char *s, int n, FILE *f);
FILE *fopen(const char *name, const char *mode);
FILE *fdopen(int fd, const char *mode);
int fclose(FILE *f);
size_t fread(void *p, size_t size, size_t n, FILE *f);
size_t fwrite(const void *p, size_t size, size_t n, FILE *f);
int fseek(FILE *f, long off, int whence);
long ftell(FILE *f);
void rewind(FILE *f);
int fflush(FILE *f);
int feof(FILE *f);
int ferror(FILE *f);
void clearerr(FILE *f);
int fileno(FILE *f);
int remove(const char *name);
int rename(const char *from, const char *to);
void perror(const char *s);
int setvbuf(FILE *f, char *buf, int mode, size_t size);
FILE *freopen(const char *name, const char *mode, FILE *f);
FILE *tmpfile(void);                    /* in memory: gone when closed */
char *tmpnam(char *buf);
#define L_tmpnam 40
#define TMP_MAX 10000
/* POSIX: a TryonOS command's output to read ("r"), or input to write ("w", run at pclose) */
FILE *popen(const char *command, const char *mode);
int pclose(FILE *f);
long long getline(char **line, size_t *cap, FILE *f);
long long getdelim(char **line, size_t *cap, int delim, FILE *f);
#define _IOFBF 0
#define _IOLBF 1
#define _IONBF 2
#endif

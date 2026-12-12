// The functions a program compiled by tcc can call (see main.c), by name.
// Built with -fno-builtin: the names here are only addresses, so their types don't matter.
#include "../../third_party/tinycc/libtcc.h"

// Everything a compiled program can call, by name. A program declares them through the
// headers in /bin/tcc/include; TinyCC finds them here.
#define FUNCS(X) \
    /* stdlib */ X(malloc) X(calloc) X(realloc) X(free) X(exit) X(abort) X(atexit) X(atoi) X(atol) \
    X(atoll) X(atof) X(strtol) X(strtoul) X(strtoll) X(strtoull) X(strtod) X(strtof) X(strtold) \
    X(abs) X(labs) X(llabs) X(div) X(rand) X(srand) X(qsort) X(bsearch) X(getenv) X(system) \
    /* stdio */ X(tryonos_std) X(printf) X(fprintf) X(sprintf) X(snprintf) X(vprintf) X(vfprintf) \
    X(vsprintf) X(vsnprintf) X(sscanf) X(scanf) X(puts) X(putchar) X(fputs) X(fputc) X(putc) \
    X(getchar) X(fgetc) X(getc) X(ungetc) X(fgets) X(fopen) X(fdopen) X(fclose) X(fread) X(fwrite) \
    X(fseek) X(ftell) X(rewind) X(fflush) X(feof) X(ferror) X(clearerr) X(fileno) X(remove) \
    X(rename) X(perror) X(setvbuf) \
    /* string */ X(memcpy) X(memmove) X(memset) X(memcmp) X(memchr) X(strlen) X(strnlen) X(strcpy) \
    X(strncpy) X(strcat) X(strncat) X(strcmp) X(strncmp) X(strcasecmp) X(strncasecmp) X(stricmp) \
    X(strnicmp) X(strcoll) X(strchr) X(strrchr) X(strstr) X(strpbrk) X(strspn) X(strcspn) \
    X(strtok) X(strdup) X(strndup) X(strerror) X(tryonos_errno) \
    /* ctype */ X(isalnum) X(isalpha) X(isdigit) X(isxdigit) X(isspace) X(isupper) X(islower) \
    X(isprint) X(isgraph) X(ispunct) X(iscntrl) X(isblank) X(toupper) X(tolower) \
    /* math */ X(sqrt) X(pow) X(exp) X(log) X(log10) X(log2) X(sin) X(cos) X(tan) X(asin) X(acos) \
    X(atan) X(atan2) X(sinh) X(cosh) X(tanh) X(floor) X(ceil) X(round) X(trunc) X(fabs) X(fmod) \
    X(ldexp) X(frexp) X(modf) X(hypot) X(sqrtf) X(sinf) X(cosf) X(fabsf) X(floorf) X(isnan) X(isinf) \
    X(__fixunsdfdi) X(__fixunssfdi) X(__floatundidf) X(__floatundisf) \
    /* files by number, time */ X(open) X(read) X(write) X(close) X(lseek) X(dup) X(unlink) \
    X(getcwd) X(chdir) X(sleep) X(usleep) X(isatty) X(stat) X(chmod) X(mkdir) X(time) X(clock) \
    X(localtime) X(gmtime) X(mktime) X(difftime) X(strftime) X(ctime) X(asctime) X(gettimeofday) \
    X(tryonos_setjmp) X(tryonos_longjmp) X(tryonos_assert) \
    /* POSIX */ X(opendir) X(readdir) X(rewinddir) X(closedir) X(rmdir) X(access) X(getpid) \
    X(getppid) X(getuid) X(geteuid) X(getgid) X(getegid) X(fstat) X(tmpfile) X(tmpnam) X(freopen) \
    X(popen) X(pclose) X(getline) X(getdelim) X(getopt) X(random) X(srandom) X(signal) X(raise) \
    X(setlocale) X(localeconv) X(mblen) X(mbtowc) X(wctomb) X(iswalpha) \
    X(iswdigit) X(iswalnum) X(iswspace) X(iswupper) X(iswlower) X(iswprint) X(iswpunct) X(towupper) \
    X(towlower) X(fcntl) X(tryonos_optarg) X(tryonos_optind) X(tryonos_opterr) X(tryonos_optopt) \
    /* tryonos.h */ X(pollkey) X(con_attr) X(con_clear) X(con_goto) X(con_size) \
    X(con_cursor) X(flush) X(gfx_show) X(gfx_clear) X(gfx_pixel) \
    X(gfx_line) X(gfx_rect) X(gfx_circle) X(gfx_text) X(gfx_text_width) X(sound_play) \
    X(sound_tick) X(sound_wait) X(sound_stop) X(time_us)
#define DECLARE(name) void name(void);
FUNCS(DECLARE)
void tcc_chkstk(void);
void tcc_alloca(void);
void tcc_gfx_start(void);
void tcc_gfx_end(void);
void tcc_getkey(void);
void tcc_sleep_ms(void);
#define ENTRY(name) { #name, (void *)name },
static const struct { const char *name; void *addr; } funcs[] = {
    FUNCS(ENTRY)
    { "__chkstk", (void *)tcc_chkstk },
    { "alloca", (void *)tcc_alloca },
    { "_alloca", (void *)tcc_alloca },
    { "gfx_start", (void *)tcc_gfx_start },
    { "gfx_end", (void *)tcc_gfx_end },
    { "getkey", (void *)tcc_getkey },
    { "sleep_ms", (void *)tcc_sleep_ms },
};

void tryonos_symbols(TCCState *s) {
    for (unsigned i = 0; i < sizeof funcs / sizeof funcs[0]; i++) tcc_add_symbol(s, funcs[i].name, funcs[i].addr);
}

// A stand-in for the TryonOS library, so a program like chat can be built and tested as an
// ordinary Mac/Linux program (much faster than QEMU, which has to emulate an x86 CPU).
//   cc -O2 -o build/host/chat src/bin/apps/chat.c src/math.c tests/host.c
// Files are read from the folder in TRYONOS_ROOT (default: build/hostroot), which plays the USB stick.
#define putw libc_putw          // stdio has its own putw; ours is TryonOS's
#include <stdio.h>
#undef putw
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <dirent.h>
#include <sys/stat.h>
#include <pthread.h>
#include <unistd.h>

typedef unsigned long long u64;
char cwd[400] = "\\home", args[400];
static const char *root(void) { const char *r = getenv("TRYONOS_ROOT"); return r ? r : "build/hostroot"; }
static void host_path(char *out, const char *dir, const char *name) {   // TryonOS path -> Mac path
    if (name && (*name == '/' || *name == '\\')) dir = "";     // an absolute path
    snprintf(out, 1024, "%s%s%s%s", root(), dir, (name && *name) ? "/" : "", name ? name : "");
    for (char *p = out; *p; p++) if (*p == '\\') *p = '/';
}

int prog_init(void *image, void *st) { (void)image; (void)st; return 1; }
int slen(const char *s) { return (int)strlen(s); }
int seq(const char *a, const char *b) { return !strcmp(a, b); }
int scmp(const char *a, const char *b) { return strcmp(a, b); }
int memeq(const void *a, const void *b, u64 n) { return !memcmp(a, b, n); }
int sieq(const char *a, const char *b) { return !strcasecmp(a, b); }
void scpy(char *d, const char *s) { strcpy(d, s); }
void scat(char *d, const char *s) { strcat(d, s); }
int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
void *alloc_big(u64 n) { return malloc(n); }
void free_big(void *p) { free(p); }

static int col;                                  // the column the cursor is in
void flush(void) { fflush(stdout); }
int con_col(void) { return col; }
void putch(int c) { putchar(c); col = c == '\n' ? 0 : col + 1; if (c == '\n') fflush(stdout); }
void putw(unsigned short c) {                    // as UTF-8
    col++;
    if (c < 0x80) putchar(c);
    else if (c < 0x800) { putchar(0xC0 | c >> 6); putchar(0x80 | (c & 63)); }
    else { putchar(0xE0 | c >> 12); putchar(0x80 | ((c >> 6) & 63)); putchar(0x80 | (c & 63)); }
}
void puts_(const char *s) { while (*s) putch(*s++); }
void print(const char *f, ...) {                 // TryonOS's print: %d %u(64-bit) %s %c with widths
    va_list ap; va_start(ap, f);
    for (; *f; f++) {
        if (*f != '%') { putch(*f); continue; }
        char spec[16] = "%"; int k = 1;
        while (f[1] == '-' || (f[1] >= '0' && f[1] <= '9')) spec[k++] = *++f;
        char c = *++f;
        if (c == 'd') { spec[k++] = 'd'; spec[k] = 0; printf(spec, va_arg(ap, int)); }
        else if (c == 'u') { spec[k++] = 'l'; spec[k++] = 'l'; spec[k++] = 'u'; spec[k] = 0; printf(spec, va_arg(ap, u64)); }
        else if (c == 's') { spec[k++] = 's'; spec[k] = 0; printf(spec, va_arg(ap, char *)); }
        else if (c == 'c') putchar(va_arg(ap, int));
        else putchar(c);
    }
    va_end(ap);
    fflush(stdout);
}
int con_attr_dummy;
void con_attr(int a) { (void)a; }
int pollkey(void) { return -1; }
int getkey(void) { int c = getchar(); return c < 0 ? 'n' : c; }
int readline(char *b, int max) {
    if (!fgets(b, max, stdin)) return -1;
    b[strcspn(b, "\n")] = 0;
    printf("%s\n", b);
    return (int)strlen(b);
}
u64 time_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000ull + t.tv_nsec / 1000; }

long long file_size_abs(const char *path) {
    char p[1024]; struct stat s; host_path(p, path, 0);
    return stat(p, &s) || S_ISDIR(s.st_mode) ? -1 : (long long)s.st_size;
}
int read_abs(const char *path, void *buf, u64 size, void (*progress)(u64)) {
    char p[1024]; host_path(p, path, 0);
    FILE *f = fopen(p, "rb"); if (!f) return 0;
    u64 done = 0;
    while (done < size) {
        u64 n = size - done > (64 << 20) ? (64 << 20) : size - done;
        if (fread((char *)buf + done, 1, n, f) != n) { fclose(f); return 0; }
        done += n;
        if (progress) progress(done);
    }
    fclose(f); return 1;
}
int list_dir_abs(const char *path, char names[][64], int max) {
    char p[1024]; host_path(p, path, 0);
    DIR *d = opendir(p); if (!d) return 0;
    int n = 0; struct dirent *e;
    while (n < max && (e = readdir(d))) if (e->d_name[0] != '.') snprintf(names[n++], 64, "%s", e->d_name);
    closedir(d); return n;
}
int is_protected(const char *name) { (void)name; return 0; }
int find_program(const char *name, char *path) { (void)name; (void)path; return 0; }
const char *real_name(const char *name) { return name; }
void *config_table(void *guid) { (void)guid; return 0; }   // no services (voiced ...) on the Mac
typedef struct { unsigned short Year; unsigned char Month, Day, Hour, Minute, Second, Pad1; unsigned Nanosecond; short TimeZone; unsigned char Daylight, Pad2; } EFI_TIME;
int get_time(EFI_TIME *t) {
    time_t now = time(0); struct tm *l = localtime(&now);
    memset(t, 0, sizeof *t);
    t->Year = l->tm_year + 1900; t->Month = l->tm_mon + 1; t->Day = l->tm_mday;
    t->Hour = l->tm_hour; t->Minute = l->tm_min; t->Second = l->tm_sec; t->TimeZone = 2047;
    return 1;
}
int split(char *s, char **w, int max) {          // words, cut at spaces (as TryonOS's)
    int n = 0;
    while (*s && n < max) {
        while (*s == ' ') *s++ = 0;
        if (!*s) break;
        w[n++] = s;
        while (*s && *s != ' ') s++;
    }
    return n;
}
void full_path(const char *name, char *out) { if (name[0] == '/') out[0] = 0; else strcpy(out, cwd); if (*name) { strcat(out, "\\"); strcat(out, name[0] == '/' ? name + 1 : name); } }
int valid_name(const char *n) { if (!*n) return 0; for (; *n; n++) if (*n == '/' || *n == '\\' || *n == ' ') return 0; return 1; }
int kind(const char *name) {
    char p[1024]; struct stat s; host_path(p, cwd, name);
    return stat(p, &s) ? 0 : S_ISDIR(s.st_mode) ? 2 : 1;
}
char *read_file(const char *name, u64 *len) {
    char p[1024]; host_path(p, cwd, name);
    FILE *f = fopen(p, "rb"); if (!f) return 0;
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    char *b = malloc(n + 1); fread(b, 1, n, f); b[n] = 0; fclose(f);
    *len = n; return b;
}
int write_file(const char *name, const void *data, u64 len) {
    char p[1024]; host_path(p, cwd, name);
    FILE *f = fopen(p, "wb"); if (!f) return 0;
    int ok = fwrite(data, 1, len, f) == len; fclose(f); return ok;
}
// Programs: the Mac's own commands stand in (ls, cat ...); del and rm become rm.
int run_program(const char *name, const char *a, char *cap, int max) {
    char dir[1024], cmd[2048];
    host_path(dir, cwd, 0);
    snprintf(cmd, sizeof cmd, "cd '%s' && %s %s 2>&1", dir, !strcmp(name, "del") ? "rm" : name, a);
    FILE *p = popen(cmd, "r"); if (!p) return 0;
    int n = 0, c;
    while ((c = fgetc(p)) != EOF) { putchar(c); if (cap && n < max - 1) cap[n++] = (char)c; }
    if (cap) cap[n] = 0;
    return pclose(p) != 127 << 8;
}

// EFI child-image piping is unavailable in the CPU-only host chat harness.
int run_piped(const char *name, const char *args, const char *input, u64 len, char *cap, int max) {
    (void)name; (void)args; (void)input; (void)len; (void)cap; (void)max;
    return 0;
}

// TryonOS passes the arguments as one line; join the Mac's back together.
unsigned long long efi_main(void *image, void *st);
int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        if (i > 1) strcat(args, " ");
        strncat(args, argv[i], sizeof args - strlen(args) - 2);
    }
    return (int)efi_main(0, 0);
}

// All cores, with threads: the same scheme as lib.c (workers wait for a new round, then
// everyone takes item numbers from a shared counter).
static struct { void (*fn)(int, void *); void *arg; int n; } job;
static volatile int next_item, items_done, round_no, quit, helpers;
static pthread_t threads[64];
static void take_items(void) {
    for (;;) {
        int i = __atomic_fetch_add(&next_item, 1, __ATOMIC_SEQ_CST);
        if (i >= job.n) return;
        job.fn(i, job.arg);
        __atomic_fetch_add(&items_done, 1, __ATOMIC_SEQ_CST);
    }
}
static void *worker(void *u) {
    (void)u;
    int seen = round_no;
    while (!quit) { if (round_no == seen) continue; seen = round_no; take_items(); }
    return 0;
}
#ifdef __x86_64__                                // an x86 build under Rosetta: AVX2 if it has it
int enable_avx2(void) { return getenv("NOAVX") ? 0 : __builtin_cpu_supports("avx2"); }
#else
int enable_avx2(void) { return 0; }             // a Mac with an ARM chip has no AVX2
#endif
int cpu_turbo(char *report) { strcpy(report, "(the Mac sets its own speed)"); return 0; }
int cores_start(void) {
    if (helpers) return helpers + 1;
    int n = (int)sysconf(_SC_NPROCESSORS_ONLN);
    if (getenv("CORES")) n = atoi(getenv("CORES"));
    if (n > 64) n = 64;
    quit = 0;
    for (int i = 0; i < n - 1; i++) pthread_create(&threads[i], 0, worker, 0);
    helpers = n - 1;
    return n;
}
void cores_stop(void) {
    quit = 1;
    for (int i = 0; i < helpers; i++) pthread_join(threads[i], 0);
    helpers = 0;
}
void parallel(void (*fn)(int, void *), int n, void *arg) {
    if (!helpers) { for (int i = 0; i < n; i++) fn(i, arg); return; }
    job.fn = fn; job.arg = arg; job.n = n;
    items_done = 0;
    __atomic_store_n(&next_item, 0, __ATOMIC_SEQ_CST);
    __atomic_fetch_add(&round_no, 1, __ATOMIC_SEQ_CST);
    take_items();
    while (__atomic_load_n(&items_done, __ATOMIC_SEQ_CST) < n) ;
}

// chat's model menu: memory (pretend all of the Mac's RAM is free) and sizes.
#include <sys/sysctl.h>
void memory_info(u64 *total, u64 *avail, u64 *largest) {
    u64 m = 0; size_t len = sizeof m;
    sysctlbyname("hw.memsize", &m, &len, 0, 0);
    *total = *avail = *largest = m;
}
void print_size(u64 b) {
    if (b >= (1ull << 30)) printf("%.1f GB", b / 1073741824.0);
    else printf("%llu MB", (unsigned long long)(b >> 20));
}

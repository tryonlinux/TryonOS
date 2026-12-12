// tcc: compile a C program and run it, all in memory.  Usage: tcc [-I dir] [-D NAME[=value]] <file.c> ... [-- arguments]
// TinyCC (third_party/tinycc, by Fabrice Bellard and others, LGPL) does the compiling; this is the
// part that drives it on TryonOS: it hands TinyCC the C library (libc.c) and TryonOS's own
// functions (tryonos.h), then runs the program's main. Headers are in /bin/tcc/include.
//
#include "../../third_party/tinycc/libtcc.h"

typedef void *EFI_HANDLE;
int prog_init(EFI_HANDLE image, void *st);
extern char args[400];
int tryonos_args(char *s, char **words, int max);
void print(const char *fmt, ...);
void flush(void);
int printf(const char *fmt, ...);
int strcmp(const char *a, const char *b);
unsigned long long strlen(const char *s);
int tryonos_setjmp(void *env) __attribute__((returns_twice));
extern void *libc_exit_point;
extern int libc_exit_status;
void libc_run_atexit(void);
void libc_close_all(void);
void libc_free_all(void);
void libc_watchdog(unsigned seconds);
void libc_code_range(void *p, unsigned long long n);
void *malloc(unsigned long long n);
extern int libc_timed_out;

__attribute__((used)) const char tryonos_about[] = "TRYONOS-ABOUT:<file.c> [arguments]\tcompile a C program and run it";
void tryonos_symbols(TCCState *s);       // symbols.c
void libc_gfx_done(void);

static int ends_with_c(const char *s) {
    unsigned long long n = strlen(s);
    return n > 2 && s[n - 2] == '.' && (s[n - 1] == 'c' || s[n - 1] == 'C');
}

static unsigned long long jump[32] __attribute__((aligned(16)));

unsigned long long efi_main(EFI_HANDLE image, void *st) {
    if (!prog_init(image, st)) return 1;
    char *w[64];
    int n = tryonos_args(args, w, 64);          // quotes as Unix shells read them (libc.c)
    TCCState *s = tcc_new();
    if (!s) { print("tcc: out of memory\n"); return 1; }
    // -o name.efi makes a program file; without it the program runs straight from memory
    static char out[400];
    out[0] = 0;
    for (int k = 0; k < n && strcmp(w[k], "--"); k++)
        if (!strcmp(w[k], "-o") && k + 1 < n) {
            unsigned long long l = strlen(w[k + 1]);
            if (l > 380) l = 380;
            for (unsigned long long j = 0; j <= l; j++) out[j] = j < l ? w[k + 1][j] : 0;
            if (l < 4 || out[l - 4] != '.' || (out[l - 3] | 32) != 'e' || (out[l - 2] | 32) != 'f' || (out[l - 1] | 32) != 'i')
                for (const char *e = ".efi"; *e; e++) out[l++] = *e, out[l] = 0;
        }
    if (out[0]) {
        // a UEFI program (subsystem efiapp). TinyCC gives only DLLs the relocations UEFI needs
        // to load a program anywhere, and UEFI doesn't mind that it's marked a DLL.
        tcc_set_options(s, "-nostdlib -Wl,-subsystem=efiapp");
        tcc_set_output_type(s, TCC_OUTPUT_DLL);
    } else {
        tcc_set_options(s, "-nostdlib");             // no Windows libraries: ours are added below
        tcc_set_output_type(s, TCC_OUTPUT_MEMORY);
        tryonos_symbols(s);
    }
    tcc_define_symbol(s, "__TRYONOS__", "1");

    static int status, files, i;             // static: they keep their values through exit's jump
    static unsigned seconds;
    status = 1;
    libc_exit_point = jump;
    if (tryonos_setjmp(jump)) {                  // TinyCC or the program called exit()
        status = libc_exit_status;
        goto done;
    }
    for (; i < n; i++) {
        if (!strcmp(w[i], "--")) { i++; break; }
        // after the .c files, the rest is the program's own (its -options too), unless it's -o
        if (files && !out[0] && !ends_with_c(w[i])) break;
        if (w[i][0] == '-' && (w[i][1] == 'I' || w[i][1] == 'D')) {
            const char *v = w[i][2] ? w[i] + 2 : i + 1 < n ? w[++i] : "";
            if (w[i - (v == w[i])][1] == 'I') tcc_add_include_path(s, v);
            else {
                char name[128];
                int k = 0;
                while (v[k] && v[k] != '=' && k < 127) name[k] = v[k], k++;
                name[k] = 0;
                tcc_define_symbol(s, name, v[k] == '=' ? v + k + 1 : "1");
            }
            continue;
        }
        if (!strcmp(w[i], "-o") && i + 1 < n) { i++; continue; }
        if (!strcmp(w[i], "-t") && i + 1 < n) {         // a time limit in seconds, for chat
            seconds = 0;
            for (const char *d = w[++i]; *d >= '0' && *d <= '9'; d++) seconds = seconds * 10 + (*d - '0');
            continue;
        }
        if (w[i][0] == '-') { print("tcc: I don't know %s\n", w[i]); goto done; }
        if (files && !ends_with_c(w[i])) {        // the program's own arguments start here
            if (out[0]) { print("tcc: %s isn't a .c file (with -o, give only .c files)\n", w[i]); goto done; }
            break;
        }
        tcc_set_options(s, "-xn");                // each file's type from its name
        if (tcc_add_file(s, w[i]) < 0) goto done;
        files++;
    }
    if (!files) {
        print("Usage: tcc <file.c> [more.c ...] [arguments]   or   tcc <file.c> -o <name.efi>   (help tcc)\n");
        goto done;
    }
    if (out[0]) {
        tcc_set_options(s, "-xn");
        if (tcc_add_file(s, "/bin/tcc/lib/start.o") < 0 || tcc_add_file(s, "/bin/tcc/lib/tryonos.a") < 0) goto done;
        if (tcc_output_file(s, out) < 0) goto done;
        const char *base = out;                       // how to run it: by name from /bin, else by path
        for (const char *c = out; *c; c++) if (*c == '/') base = c + 1;
        int in_bin = out[0] == '/' && out[1] == 'b' && out[2] == 'i' && out[3] == 'n' && out[4] == '/';   // /bin or a folder in it
        if (in_bin) printf("made %s: type %.*s to run it\n", out, (int)strlen(base) - 4, base);
        else printf("made %s: type %s to run it\n", out, out);
        status = 0;
        goto done;
    }
    int size = tcc_relocate(s, 0);                // how much memory the program needs
    void *code = size > 0 ? malloc(size) : 0;
    if (!code || tcc_relocate(s, code) < 0) goto done;
    libc_code_range(code, size);
    int (*main_fn)(int, char **) = (int (*)(int, char **))tcc_get_symbol(s, "main");
    if (!main_fn) { print("tcc: the program has no main()\n"); goto done; }

    char *argv[66];
    int argc = 0;
    argv[argc++] = w[0];
    for (int k = 0; k < n; k++) if (ends_with_c(w[k])) { argv[0] = w[k]; break; }
    for (; i < n && argc < 65; i++) argv[argc++] = w[i];
    argv[argc] = 0;
    libc_watchdog(seconds);
    status = main_fn(argc, argv);
done:
    libc_watchdog(0);
    libc_exit_point = 0;
    libc_gfx_done();
    if (libc_timed_out) { print("\ntcc: stopped: it ran for more than %u seconds\n", seconds); }
    libc_run_atexit();
    libc_close_all();
    tcc_delete(s);
    libc_free_all();          // everything the program and TinyCC allocated, the program's code too
    flush();
    return status ? 1 : 0;
}

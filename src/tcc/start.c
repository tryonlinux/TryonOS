// The start of every .efi program tcc makes (tcc hello.c -o hello.efi): UEFI starts the program
// here; this sets up TryonOS's library, splits the command line into argv, runs main, and
// tidies up after it (files, graphics, memory), as tcc does for the programs it runs itself.
// Compiled by TinyCC into /bin/tcc/lib/tryonos.a, with the C library and TryonOS's library.
#include "../lib.h"

int main(int argc, char **argv);
extern void *libc_exit_point;
extern int libc_exit_status;
void libc_run_atexit(void);
void libc_close_all(void);
void libc_gfx_done(void);
void libc_free_all(void);
int tryonos_setjmp(void *env);
int tryonos_args(char *s, char **w, int max);

extern void (*lib_kill_hook)(void);
void exit(int status);
static void killed(void) { print("\n(killed)\n"); exit(130); }   // (ps, kill: lib.c calls this)

static unsigned long long jump[32];
static char *argv[66];
static int argc, status;

EFI_STATUS _dllstart(EFI_HANDLE image, SYSTEM_TABLE *st) {     // tcc's name for the entry point
    if (!prog_init(image, st)) return 1;
    argv[0] = prog_name[0] ? prog_name : "program";     // its own name, as the shell ran it
    argc = 1 + tryonos_args(args, argv + 1, 64);      // quotes as Unix shells read them
    argv[argc] = 0;
    libc_exit_point = jump;
    lib_kill_hook = killed;
    if (tryonos_setjmp(jump)) status = libc_exit_status;       // the program called exit()
    else status = main(argc, argv);
    libc_exit_point = 0;
    libc_run_atexit();
    libc_close_all();
    libc_gfx_done();
    libc_free_all();
    flush();
    return status ? 1 : 0;
}

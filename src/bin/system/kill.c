// kill: ends the program running in a pane of the terminals (src/tasks.c), by its ID in ps,
// or stops a service (voiced, micd ...) by its name.
#include "../../lib.h"

ABOUT("ID | SERVICE", "end the program in that pane (ps lists them; at the prompt, close the pane), or stop a service")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    TASK_SERVICE *ts = tasks();
    if (!ts) { print("kill: nothing else runs here (the shell's own console didn't start)\n"); return 1; }
    const char *a = args;
    while (*a == ' ') a++;
    if (*a && (*a < '0' || *a > '9')) {         // a service's name
        if (service_stop(a)) { print("kill: stopped %s (service start %s loads it again)\n", a, a); return 0; }
        print("kill: no service %s is running (ps shows them)\n", a);
        return 1;
    }
    int id = 0;
    for (; *a >= '0' && *a <= '9'; a++) id = id * 10 + (*a - '0');
    while (*a == ' ') a++;
    if (!id || *a) { print("usage: kill ID   or   kill SERVICE   (ps shows them)\n"); return 1; }
    static PROC_INFO p[TERM_PANES];
    int n = ts->procs(p);
    for (int i = 0; i < n; i++) {
        if (p[i].pane != id - 1) continue;
        if (p[i].me) { print("kill: that's this pane (kill runs in it)\n"); return 1; }
        if (!ts->kill(id - 1)) { print("kill: pane 1 stays (terminal 1's first shell)\n"); return 1; }
        if (p[i].cmd[0]) print("kill: ending %s in pane %d\n", p[i].cmd, id);
        else print("kill: pane %d closes\n", id);
        return 0;
    }
    print("kill: no pane %d (ps shows them)\n", id);
    return 1;
}

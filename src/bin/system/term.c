// term: the terminals (src/tasks.c): what each is doing, and switching to one.
#include "../../lib.h"

ABOUT("[1-6 | new]", "list the terminals, or switch to one (Alt+F1..F6 do it too)")

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    TASK_SERVICE *ts = tasks();
    if (!ts) { print("term: no terminals here (the shell's own console didn't start)\n"); return 1; }
    TERM_INFO ti[TERMS];
    int me = ts->list(ti);
    const char *a = args;
    while (*a == ' ') a++;
    if (seq(a, "new")) {
        for (int n = 0; n < TERMS; n++)
            if (!ti[n].state) { ts->show(n); return 0; }
        print("term: all %d terminals are open (exit ends one)\n", TERMS);
        return 1;
    }
    if (a[0] >= '1' && a[0] <= '0' + TERMS && !a[1]) {
        if (!ts->show(a[0] - '1')) { print("term: terminal %c didn't start (not enough memory?)\n", a[0]); return 1; }
        return 0;
    }
    if (*a) { print("usage: term [1-%d | new]\n", TERMS); return 1; }
    for (int n = 0; n < TERMS; n++) {
        if (!ti[n].state) continue;
        con_attr(n == me ? 0x0b : 0x07);
        print("%c %d  ", n == me ? '*' : ' ', n + 1);
        const char *what = ti[n].state == T_PROMPT ? "at the prompt" : ti[n].state == T_WAITING ? "waiting for a key" : "working";
        if (ti[n].what[0]) { con_attr(0x0f); print("%-12s ", n == me ? "term" : ti[n].what); }
        else print("%-12s ", "");
        con_attr(ti[n].state == T_BUSY && n != me ? 0x0e : ti[n].state == T_WAITING ? 0x0b : 0x08);
        print("%s", n == me ? "(this one)" : what);
        if (ti[n].done) { con_attr(0x0a); print(", finished something"); }
        con_attr(0x07);
        print("\n");
    }
    print("Alt+F1..F6 or Ctrl+B 1..6 switch; Ctrl+B n/p next/previous, c a new one, l the last one.\n");
    return 0;
}

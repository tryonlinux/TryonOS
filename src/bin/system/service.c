// service: the services, the drivers that stay loaded and work in the background (voiced,
// micd, whisperd, chatd, gpuchatd: lib.h's services). Lists them, starts one, stops one (its
// memory freed), or both. TryonOS starts some at boot (config: Startup).
//   service                          each one: running (how far loaded, its memory) or not
//   service start whisperd -m base.en   start one (what follows its name goes to it)
//   service stop voiced              stop one
//   service restart voiced           both
#include "../../lib.h"

ABOUT("[start|stop|restart NAME [options]]", "list, start and stop the services (voiced, micd, whisperd ...)")

static const char *const known[] = { "voiced", "micd", "whisperd", "chatd", "gpuchatd" };
static const char *const about[] = { "keeps the say voice loaded", "keeps the built-in microphones recording",
                                     "keeps whisper loaded, for hey paddy", "keeps chat's model ready on the CPU",
                                     "keeps a chat model ready on the NVIDIA GPU" };
enum { KNOWN = 5 };

static int installed(const char *name) {
    char path[64] = "/bin/system/";
    scat(path, name); scat(path, ".efi");
    return file_size_abs(path) > 0;
}
static void line(const char *name, const char *what) {
    SERVICE_INFO *s = service_find(name);
    con_attr(0x0f); print(" %-10s", name);
    if (!s) { con_attr(0x08); print("%-12s", "stopped"); print("%28s%s\n", "", what); con_attr(0x07); return; }
    int pct = 0, st = s->state ? s->state(&pct) : 1;
    con_attr(st > 0 ? 0x0a : st < 0 ? 0x0c : 0x0e);
    if (st == 0) { print("loading %2d%% ", pct); }
    else print("%-12s", st > 0 ? "ready" : "failed");
    u64 mb = s->mem ? s->mem() >> 20 : 0, up = service_up(s);
    con_attr(0x07);
    print("%6u MB  %3u:%u%u:%u%u    ", mb, up / 3600, up % 3600 / 600, up % 600 / 60, up % 60 / 10, up % 10);
    con_attr(0x08); print("%s\n", s->what[0] ? s->what : what);
    con_attr(0x07);
}
static int list(void) {
    con_attr(0x08); print(" SERVICE   STATE        MEMORY       UP    WHAT\n"); con_attr(0x07);
    for (int i = 0; i < KNOWN; i++) if (installed(known[i]) || service_find(known[i])) line(known[i], about[i]);
    SERVICE_INFO *l = services();               // (any others that listed themselves)
    for (int i = 0; l && i < SERVICES; i++) {
        int k = 0;
        while (k < KNOWN && !seq(l[i].name, known[k])) k++;
        if (l[i].name[0] && k == KNOWN) line(l[i].name, "");
    }
    return 0;
}
static int stop(const char *name) {
    SERVICE_INFO *s = service_find(name);
    if (!s) { print("service: %s isn't running\n", name); return 1; }
    u64 mb = s->mem ? s->mem() >> 20 : 0;
    service_stop(name);
    print("service: stopped %s", name);
    if (mb) print(" (%u MB freed)", mb);
    print("\n");
    return 0;
}
static int start(const char *name, const char *opts) {
    if (service_find(name)) { print("service: %s is running already (service restart %s starts it anew)\n", name, name); return 1; }
    if (!installed(name)) { print("service: no service called %s (service lists them)\n", name); return 1; }
    run_program(name, opts, 0, 0);              // (it says what it does, or why not)
    return service_find(name) ? 0 : 1;
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    if (!services()) { print("service: the services list needs the shell's terminals\n"); return 1; }
    char a[300], *w[3];
    scpy(a, args);
    int n = split(a, w, 2);
    if (n == 0) return list();
    if (n < 2) { print("usage: service [start|stop|restart NAME [options]]\n"); return 1; }
    const char *opts = args;                    // what follows the name, as typed
    while (*opts == ' ') opts++;
    for (int k = 0; k < 2; k++) {
        while (*opts && *opts != ' ') opts++;
        while (*opts == ' ') opts++;
    }
    if (seq(w[0], "stop")) return stop(w[1]);
    if (seq(w[0], "start")) return start(w[1], opts);
    if (seq(w[0], "restart")) { if (service_find(w[1])) stop(w[1]); return start(w[1], opts); }
    print("usage: service [start|stop|restart NAME [options]]\n");
    return 1;
}

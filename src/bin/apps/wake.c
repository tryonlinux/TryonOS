// wake: "hey paddy" listening, on or off, and what answers. Kept in /home/.wake: the first line
// on, off or show (off if it's not there), which micd reads at boot; then "ai <program> [model]"
// and "reply say|print|off". With it on, say "hey paddy" and then what you want while the shell
// waits at its prompt: whisper writes it down, the shell shows it and asks the AI (gpuchat 4b
// unless wake ai says otherwise), whose reply is shown and spoken.
//   wake                   how it's set
//   wake on                start listening (and at every boot)
//   wake off               stop
//   wake show              on, and show everything heard (in grey): what whisper makes of it
//   wake ai gpuchat 8b     what answers: a program (gpuchat, chat) and the model in /models;
//                          kept loaded by gpuchatd (on the GPU) or chatd (the CPU), so it answers
//                          at once (the default: gpuchat 4b)
//   wake reply print       the reply shown only (say: shown and spoken; off: no AI at all)
//   wake whisper base.en   the whisper model that listens (tiny.en: the default, quickest)
#include "../../lib.h"
ABOUT("[on|off|show] [ai program model] [reply say|print|off] [whisper model]", "listen for \"hey paddy\" at the shell prompt and ask the AI (built-in mics)")

static char mode[8] = "off", ai[80] = "gpuchat 4b", reply[16] = "say", whisper[24] = "tiny.en";

static void load(void) {
    UINTN len;
    char *f = read_file("/home/.wake", &len);
    for (UINTN i = 0, line = 0; f && i < len; line++) {
        UINTN e = i;
        while (e < len && f[e] != '\n' && f[e] != '\r') e++;
        char l[100];
        int n = 0;
        for (UINTN j = i; j < e && n < 99; j++) l[n++] = f[j];
        l[n] = 0;
        if (line == 0 && n && n < 8) scpy(mode, l);
        else if (memeq(l, "ai ", 3) && n < 83) scpy(ai, l + 3);
        else if (memeq(l, "reply ", 6) && n < 22) scpy(reply, l + 6);
        else if (memeq(l, "whisper ", 8) && n < 32) scpy(whisper, l + 8);
        i = e + 1;
        while (i < len && (f[i] == '\n' || f[i] == '\r')) i++;
    }
    free(f);
}
static int save(void) {
    char t[200];
    scpy(t, mode); scat(t, "\nai "); scat(t, ai); scat(t, "\nreply "); scat(t, reply);
    scat(t, "\nwhisper "); scat(t, whisper); scat(t, "\n");
    return write_file("/home/.wake", t, slen(t));
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    MIC_SERVICE *m = config_table(&MIC_SERVICE_ID);
    if (m && m->magic != MIC_SERVICE_MAGIC) m = 0;
    load();
    char a[200];
    scpy(a, args);
    char *w[8];
    int n = split(a, w, 8), changed = 0, started = 0;
    if (n == 1 && (seq(w[0], "on") || seq(w[0], "off") || seq(w[0], "show"))) {
        started = !seq(w[0], "off") && seq(mode, "off");
        scpy(mode, w[0]); changed = 1;
    } else if (n >= 2 && seq(w[0], "ai")) {
        scpy(ai, w[1]);
        for (int i = 2; i < n; i++) { scat(ai, " "); scat(ai, w[i]); }
        changed = 1;
    } else if (n == 2 && seq(w[0], "reply") && (seq(w[1], "say") || seq(w[1], "print") || seq(w[1], "off"))) {
        scpy(reply, w[1]); changed = 1;
    } else if (n == 2 && seq(w[0], "whisper") && slen(w[1]) < 20) {
        scpy(whisper, w[1]); changed = 1;
    } else if (n) {
        print("usage: wake [on|off|show]   wake ai gpuchat 4b   wake reply say|print|off   wake whisper base.en\n");
        return 1;
    }
    if (changed && !save()) { print("wake: can't write /home/.wake\n"); return 1; }
    int on = !seq(mode, "off");
    if (m) m->wake(on);
    char sv[16];                                                     // (config's Startup can turn these off)
    if (on && !(conf_get("/home/.startup", "mics", sv, sizeof sv) && seq(sv, "off")) && !m) {
        run_program("micd", "-boot", 0, 0);                          // the mics, to listen with
        m = config_table(&MIC_SERVICE_ID);
        if (m && m->magic != MIC_SERVICE_MAGIC) m = 0;
        if (m) m->wake(on);
    }
    if (on && !(conf_get("/home/.startup", "voice", sv, sizeof sv) && seq(sv, "off")))
        run_program("voiced", "-boot", 0, 0);                        // the voice, to answer with
    if (on && !(conf_get("/home/.startup", "whisper", sv, sizeof sv) && seq(sv, "off"))) {
        char wm[40] = "-boot -m ";
        scat(wm, whisper);
        run_program("whisperd", wm, 0, 0);                           // whisper, loaded in the background (once)
    }
    if (on && !(conf_get("/home/.startup", "ai", sv, sizeof sv) && seq(sv, "off"))) {
        char prog[40], model[64], c[100] = "-boot -m ";            // and the AI's model, kept loaded
        int i = 0;
        while (ai[i] && ai[i] != ' ' && i < 39) { prog[i] = ai[i]; i++; }
        prog[i] = 0;
        while (ai[i] == ' ') i++;
        scpy(model, ai[i] ? ai + i : seq(prog, "gpuchat") ? "4b" : "0.6b");
        int gpu = seq(prog, "gpuchat");
        if (gpu || seq(prog, "chat")) {
            scat(c, model);
            run_program(gpu ? "gpuchatd" : "chatd", c, 0, 0);
            CHAT_SERVICE *cs = config_table(gpu ? &GPUCHAT_SERVICE_ID : &CHAT_SERVICE_ID);
            if (cs && cs->magic == CHAT_SERVICE_MAGIC && !seq(cs->model(), model))
                print("(%s has %s loaded: %s is kept loaded after a restart, and run as %s until then)\n",
                      gpu ? "gpuchatd" : "chatd", cs->model(), model, prog);
        }
    }
    if (!m) print("wake: the microphones aren't running (micd), so nothing is listening\n");
    else if (m->state() < 0) print("wake: no microphones (%s)\n", m->why());
    print("hey paddy listening: %s%s\n", mode, seq(mode, "show") ? " (everything heard is shown)" : "");
    print("whisper: %s\n", whisper);
    print("what answers: %s, reply %s\n", ai, seq(reply, "say") ? "shown and spoken" : seq(reply, "print") ? "shown" : "off (just what you said)");
    if (started) print("say \"hey paddy\", then what you want, while the shell waits at its prompt\n");
    return 0;
}

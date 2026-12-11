#include "../../lib.h"
#include "../../voice/voice.h"
#include "../../voice/settings.h"
ABOUT("[-list | -default voice | -voice voice] text", "speak offline with Pocket TTS; select a shared default voice")
void libc_free_all(void);
EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char selected[32]; voice_default(selected);
    const char *text=args;
    if (seq(args,"-list")) {
        print("Pocket TTS voices (default: %s):\n",selected);
        for (unsigned i=0;i<sizeof voice_names/sizeof *voice_names;i++)
            print("  %s%s\n",voice_names[i],voice_installed(voice_names[i])?"":" (not installed)");
        print("cosette and jean: non-commercial voice sources; see help say.\n");
        return 0;
    }
    int save = slen(args)>=9 && memeq(args,"-default ",9);
    if (save || (slen(args)>=7 && memeq(args,"-voice ",7))) {
        text += save?9:7;
        while (*text==' ') text++;
        int n=0;
        while (*text && *text!=' ' && n<31) selected[n++]=*text++;
        selected[n]=0;
        if ((*text && *text!=' ') || !voice_known(selected)) { print("say: unknown voice; use say -list\n"); return 1; }
        while (*text==' ') text++;
        if (!voice_installed(selected)) { print("say: voice not installed; run tools/fetch_voice.py on the host\n"); return 1; }
        if (save) {
            if (*text) { print("usage: say -default NAME\n"); return 1; }
            if (!write_file("/home/.voice",selected,slen(selected))) { print("say: couldn't save /home/.voice\n"); return 1; }
            print("Default voice: %s (say, chat and gpuchat)\n",selected); return 0;
        }
    }
    char *input=0;
    if (seq(text,"-stdin")) {
        if (!piped || !piped_len || piped_len>32768) { print("say: expected piped text (up to 32 KB)\n"); return 1; }
        input=malloc(piped_len+1); if (!input) return 1;
        memcpy(input,piped,piped_len); input[piped_len]=0; text=input;
    }
    if (!text[0]) { print("usage: say [-voice NAME] text\n  say -list\n  say -default NAME\nDefault: %s\n",selected); free(input); return 0; }
    if (!voice_installed(selected)) { print("say: %s is not installed (help say)\n",selected); free(input); return 1; }
    VOICE_SERVICE *kept=config_table(&VOICE_SERVICE_ID);    // voiced has it loaded: speak through it
    if (kept && kept->magic==VOICE_SERVICE_MAGIC) { int ok=kept->say(text,selected); free(input); return ok?0:1; }
    int ok=voice_say(text,selected);
    voice_end(); free(input); libc_free_all();
    return ok?0:1;
}

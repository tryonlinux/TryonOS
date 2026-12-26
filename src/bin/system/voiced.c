// voiced: keeps the voice (Pocket TTS) loaded, so say, chat and gpuchat speak at once. TryonOS
// starts it at boot. It's a UEFI driver: it stays in memory after it returns. It returns at
// once, so the shell isn't kept waiting, and reads the model in the background: a timer
// reads 256 KB, then lets everything else run for 5 ms, and so on; then it builds the networks
// and the default voice (/home/.voice). say speaks through it (src/voice/voice.c).
//   voiced          how it's doing (loading, ready)
#include "../../lib.h"
#include "../../voice/voice.h"
ABOUT("", "keep the say voice loaded (TryonOS starts it at boot)")

static EFI_EVENT timer;
static void again(void) { ((EFI_STATUS (*)(EFI_EVENT, u32, u64))BS->SetTimer)(timer, 1, 50000); }    // every 5 ms
static void tick(EFI_EVENT e, void *context) {
    (void)e; (void)context;
    if (voice_tick() == 0) again();     // (ready or failed: no more ticks)
}

static void quit(void) {                    // service stop voiced (ps, kill)
    UINTN old = BS->RaiseTPL(8);            // (the timer waits meanwhile)
    BS->CloseEvent(timer);
    BS->InstallConfigurationTable(&VOICE_SERVICE_ID, 0);
    voice_quit();
    BS->RestoreTPL(old);
}

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    VOICE_SERVICE *s = config_table(&VOICE_SERVICE_ID);
    if (s && s->magic == VOICE_SERVICE_MAGIC) {         // already running: say how it's doing
        int pct, state = s->state(&pct);
        if (state > 0) print("voiced: the voice is loaded\n");
        else if (state == 0) print("voiced: loading the voice (%d%%)\n", pct);
        else print("voiced: the voice didn't load (say will tell you why)\n");
        return 1;                                       // (not success: this copy is unloaded)
    }
    if (file_size_abs("/models/pocket-tts/tts_b6369a24.safetensors") < 8) {
        if (!seq(args, "-boot")) print("voiced: no voice model in /models/pocket-tts (make fetch)\n");
        return 1;
    }
    static VOICE_SERVICE service = { VOICE_SERVICE_MAGIC, voice_service_say, voice_service_state,
                                     voice_service_part, voice_service_pump, voice_service_wait,
                                     voice_service_heard, voice_service_stop };
    if (ERR(BS->CreateEvent(0x80000200 /* timer, notify */, 8 /* TPL_CALLBACK */, (void *)tick, 0, &timer))) return 1;
    if (ERR(BS->InstallConfigurationTable(&VOICE_SERVICE_ID, &service))) return 1;
    service_add("voiced", "pocket-tts", voice_service_state, quit, voice_mem);
    again();
    if (!seq(args, "-boot")) print("voiced: loading the voice in the background\n");
    return 0;                                           // a driver that succeeds stays loaded
}

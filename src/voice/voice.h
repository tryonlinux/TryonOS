#pragma once
int voice_say(const char *text, const char *selected);
void voice_end(void);

// The voice kept loaded (src/bin/system/voiced.c, started at boot): it reads Pocket TTS in
// the background, a slice at a time, then keeps it built, so say, chat and gpuchat speak at
// once. say finds it here and speaks through it; without it, say loads the model itself.
typedef struct {
    u64 magic;
    int (*say)(const char *text, const char *voice);    // 1 if it spoke (finishes loading first)
    int (*state)(int *percent);                          // 1 ready, 0 loading (percent), -1 failed
    // Speaking while the words are still being written (chat): part makes the speech for a piece
    // and returns while it plays; pump (often: every token) keeps it playing; wait until it's all
    // been heard (Esc stops it), then the next part starts fresh.
    int (*part)(const char *text, const char *voice);   // 0 if it failed or Esc was pressed
    void (*pump)(void);
    int (*wait)(void);
    // Following along (src/readaloud.c: bible, texty, tvim): how much has been heard so far,
    // and made so far (*made), both in 48 kHz frames since voiced started; and stopping at
    // once, dropping what's left.
    u64 (*heard)(u64 *made);
    void (*stop)(void);
} VOICE_SERVICE;
#define VOICE_SERVICE_MAGIC 0x6563696f7679656cull    // (changes when the functions above do)
static EFI_GUID VOICE_SERVICE_ID = { 0x5b2e9c71, 0x84d3, 0x4f06, { 0xa1, 0x7e, 0x3c, 0x58, 0x92, 0x0d, 0x6b, 0x44 } };

// voiced's side: one step of loading (at most `bytes` read), and the service's functions
int voice_load_step(u64 bytes);         // 1 ready, 0 more to do, -1 failed
int voice_service_say(const char *text, const char *voice);
int voice_service_state(int *percent);
int voice_service_part(const char *text, const char *voice);
void voice_service_pump(void);
int voice_service_wait(void);
u64 voice_service_heard(u64 *made);
void voice_service_stop(void);
int voice_tick(void);                   // voiced's timer: 1 ready, 0 more to do, -1 failed
void voice_quit(void);                  // voiced stopped: everything freed
u64 voice_mem(void);                    // bytes it holds (about)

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
} VOICE_SERVICE;
#define VOICE_SERVICE_MAGIC 0x6563696f7679656bull
static EFI_GUID VOICE_SERVICE_ID = { 0x5b2e9c71, 0x84d3, 0x4f06, { 0xa1, 0x7e, 0x3c, 0x58, 0x92, 0x0d, 0x6b, 0x44 } };

// voiced's side: one step of loading (at most `bytes` read), and the service's functions
int voice_load_step(u64 bytes);         // 1 ready, 0 more to do, -1 failed
int voice_service_say(const char *text, const char *voice);
int voice_service_state(int *percent);
int voice_tick(void);                   // voiced's timer: 1 ready, 0 more to do, -1 failed

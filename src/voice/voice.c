// Pocket TTS neural speech, played through TryonOS's PCM sound service.
#include "../lib.h"
#include "../../third_party/pocket-tts/ptts.h"
#include "voice.h"
static ptts_ctx *voice;
static int cancelled;
static int prefix(const char *s, const char *tag) {
    while (*tag) if (*s++ != *tag++) return 0;
    return 1;
}
int voice_cancelled(void) {
    int k = pollkey();
    if (k == K_ESC || k == CTRL('c')) cancelled = 1;
    return cancelled;
}
static int play_audio(const ptts_audio *a) {
    if (!a || a->sample_rate != 24000 || a->channels != 1 || a->num_samples <= 0) return 0;
    short pcm[1024];
    int at = 0;
    while (at < a->num_samples) {
        if (voice_cancelled()) return 0;
        int n = a->num_samples - at;
        if (n > 256) n = 256;
        for (int i = 0; i < n; i++) {
            float v = a->samples[at+i];
            if (!(v == v)) v = 0;
            if (v > 1) v = 1;
            if (v < -1) v = -1;
            short q = (short)(v * 32767);
            // 24 kHz mono to the sound service's 48 kHz stereo.
            pcm[i*4] = pcm[i*4+1] = pcm[i*4+2] = pcm[i*4+3] = q;
        }
        int sent = 0;
        while (sent < n*2) {
            if (voice_cancelled()) return 0;
            int wrote = sound_stream(pcm + sent*2, n*2-sent);
            if (wrote < 0) return 0;
            sent += wrote;
            if (!wrote) sleep_ms(2);
        }
        at += n;
    }
    while (sound_stream_waiting() > 0) {
        if (voice_cancelled()) return 0;
        sleep_ms(2);
    }
    return 1;
}
int voice_say(const char *text, const char *selected) {
    cancelled = 0;
    if (sound_stream_waiting() < 0) { print("voice: HD Audio is required (build HDA=1).\n"); return 0; }
    if (!voice) {
        print("voice: loading Pocket TTS...\n");
        voice = ptts_load_dir("/models/pocket-tts");
        if (!voice) { print("voice: %s; see help say for model setup.\n", ptts_get_error()); return 0; }
        if (ptts_verify_weights(voice, 0)) { print("voice: incompatible model weights\n"); voice_end(); return 0; }
    }
    // Keep synthesis bounded; skip model thinking, tool markup and fenced code.
    char chunk[241]; int n = 0, hidden = 0, code = 0;
    for (const char *p = text; ; p++) {
        if (p[0] && p[0]=='<' && p[1]=='t') {
            if (prefix(p,"<think>")) { hidden=1; p+=6; continue; }
            if (prefix(p,"<tool_call>")) { hidden=1; p+=10; continue; }
        }
        if (p[0]=='<' && p[1]=='/' && hidden) {
            while (*p && *p!='>') p++;
            hidden=0;
            if (*p) continue;
        }
        if (p[0]=='`' && p[1]=='`' && p[2]=='`') { code=!code; p+=2; continue; }
        unsigned char c = *p;
        if (c && !hidden && !code && c != '*' && c != '`' && c != '#') chunk[n++] = c;
        if ((!c || n>=200 || c=='.' || c=='!' || c=='?') && n) {
            // Prefer a word boundary at the chunk limit.
            if (c && n<240 && n>=200 && c!=' ' && c!='\n' && c!='.' && c!='!' && c!='?') continue;
            chunk[n]=0;
            ptts_params params = PTTS_PARAMS_DEFAULT;
            params.seed = 42;
            ptts_audio *a = ptts_generate(voice, chunk, selected, &params);
            if (!a || !play_audio(a)) {
                if (!cancelled) print("voice: synthesis/playback failed: %s\n", ptts_get_error());
                ptts_audio_free(a); sound_stream_clear(); return 0;
            }
            ptts_audio_free(a); n=0;
        }
        if (!c) break;
    }
    return 1;
}
void voice_end(void) { sound_stream_clear(); if (voice) ptts_free(voice); voice=0; }

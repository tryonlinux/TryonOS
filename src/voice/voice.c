// Pocket TTS neural speech, played through TryonOS's PCM sound service.
#include "../lib.h"
#include "../../third_party/pocket-tts/ptts.h"
#include "voice.h"
#include "settings.h"
FILE *open_abs(const char *path);
static ptts_ctx *voice;
static int cancelled;
static int prefix(const char *s, const char *tag) {
    while (*tag) if (*s++ != *tag++) return 0;
    return 1;
}
// Speech waiting to play (48 kHz stereo), so the next sentence is made while this one plays:
// pump() hands the sound service what fits, and runs between every frame Pocket TTS makes.
static short *q; static int q_len, q_at, q_cap;
static u64 q_made;                              // frames ever queued (for voice_service_heard)
static void pump(void) {
    while (q_at < q_len) {
        int wrote = sound_stream(q + q_at * 2, q_len - q_at);
        if (wrote <= 0) break;
        q_at += wrote;
    }
    if (q_at == q_len) q_at = q_len = 0;
}
int voice_cancelled(void) {
    int k = pollkey();
    if (k == K_ESC || k == CTRL('c') || k == ' ') cancelled = 1;    // (other keys are dropped)
    if (!cancelled) pump();
    return cancelled;
}
static int queue_audio(const ptts_audio *a) {
    if (!a || a->sample_rate != 24000 || a->channels != 1 || a->num_samples <= 0) return 0;
    int need = q_len + a->num_samples * 2;
    if (need > q_cap) {
        if (q_at) { memmove(q, q + q_at * 2, (u64)(q_len - q_at) * 4); q_len -= q_at; need -= q_at; q_at = 0; }
        if (need > q_cap) {
            int cap = need * 2;
            short *nq = malloc((u64)cap * 4);
            if (!nq) return 0;
            if (q) { memcpy(nq, q, (u64)q_len * 4); free(q); }
            q = nq; q_cap = cap;
        }
    }
    for (int i = 0; i < a->num_samples; i++) {
        float v = a->samples[i];
        if (!(v == v)) v = 0;
        if (v > 1) v = 1;
        if (v < -1) v = -1;
        short s = (short)(v * 32767);
        // 24 kHz mono to the sound service's 48 kHz stereo.
        short *o = q + (u64)(q_len + i * 2) * 2;
        o[0] = o[1] = o[2] = o[3] = s;
    }
    q_len += a->num_samples * 2;
    q_made += (u64)a->num_samples * 2;
    pump();
    return 1;
}
static int play_rest(void) {                     // until everything queued has been heard
    while (q_len || sound_stream_waiting() > 0) {
        if (voice_cancelled()) return 0;
        sleep_ms(2);
    }
    return 1;
}
int voice_fast_begin(void);
void voice_fast_end(void);
static int say_chunks(const char *text, const char *selected);
int voice_say(const char *text, const char *selected) {
    cancelled = 0;
    if (sound_stream_waiting() < 0) { print("voice: HD Audio is required (build HDA=1).\n"); return 0; }
    voice_fast_begin();                          // every core, while speaking
    int ok = say_chunks(text, selected);
    voice_fast_end();
    if (ok) ok = play_rest();
    if (!ok) sound_stream_clear();
    q_at = q_len = 0;
    return ok;
}
static int say_chunks(const char *text, const char *selected) {
    if (!voice) {
        print("voice: loading Pocket TTS...\n");
        voice = ptts_load_dir("/models/pocket-tts");
        if (!voice) { print("voice: %s; see help say for model setup.\n", ptts_get_error()); return 0; }
        if (ptts_verify_weights(voice, 0)) { print("voice: incompatible model weights\n"); voice_end(); return 0; }
    }
    // Keep synthesis bounded; skip model thinking, tool markup and fenced code.
    // The first piece stops at a comma too, so speech starts sooner.
    char chunk[241]; int n = 0, hidden = 0, code = 0, first = 1;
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
        if ((!c || n>=200 || c=='.' || c=='!' || c=='?' || (first && n>=12 && (c==',' || c==';' || c==':'))) && n) {
            // Prefer a word boundary at the chunk limit.
            if (c && n<240 && n>=200 && c!=' ' && c!='\n' && c!='.' && c!='!' && c!='?') continue;
            chunk[n]=0;
            ptts_params params = PTTS_PARAMS_DEFAULT;
            params.seed = 42;
            ptts_audio *a = ptts_generate(voice, chunk, selected, &params);
            if (!a || !queue_audio(a)) {
                if (!cancelled) print("voice: synthesis/playback failed: %s\n", ptts_get_error());
                ptts_audio_free(a); return 0;
            }
            ptts_audio_free(a); n=0; first=0;
        }
        if (!c) break;
    }
    return 1;
}
// ---------------------------------------------------------------- kept loaded (voiced)
// The weights file is read into memory a slice at a time (from voiced's timer, between the
// shell's own work), handed to Pocket TTS whole, then the networks and the default voice are
// built, one part per step.
#define VOICE_DIR "/models/pocket-tts"
#define VOICE_WEIGHTS VOICE_DIR "/tts_b6369a24.safetensors"
static struct { int stage; FILE *f; u8 *data; u64 size, done; const char *error; } ld;
static volatile int voice_busy;          // a step or a say running: the timer leaves it alone
void *voice_take_preloaded(const char *path, size_t *size) {
    int n = slen(path), m = slen("tts_b6369a24.safetensors");
    if (!ld.data || ld.done != ld.size || n < m || !seq(path + n - m, "tts_b6369a24.safetensors")) return 0;
    void *d = ld.data;
    *size = (size_t)ld.size;
    ld.data = 0;
    return d;
}
static int load_failed(const char *why) {
    ld.error = why; ld.stage = -1;
    if (ld.f) { ld.f->Close(ld.f); ld.f = 0; }
    free(ld.data); ld.data = 0;
    return -1;
}
int voice_load_step(u64 bytes) {
    switch (ld.stage) {
    case 0: {                                           // open the weights
        i64 n = file_size_abs(VOICE_WEIGHTS);
        if (n < 8) return load_failed("the Pocket TTS model isn't in " VOICE_DIR " (make fetch)");
        ld.size = (u64)n; ld.done = 0;
        ld.data = malloc(ld.size);
        ld.f = open_abs(VOICE_WEIGHTS);
        if (!ld.data || !ld.f) return load_failed("not enough memory for the voice");
        ld.stage = 1;
        return 0;
    }
    case 1: {                                           // read a slice
        UINTN n = ld.size - ld.done < bytes ? ld.size - ld.done : bytes;
        if (ERR(ld.f->Read(ld.f, &n, ld.data + ld.done)) || n == 0) return load_failed("couldn't read the voice model");
        ld.done += n;
        if (ld.done == ld.size) { ld.f->Close(ld.f); ld.f = 0; ld.stage = 2; }
        return 0;
    }
    case 2:                                             // parse it, and the tokenizer
        voice = ptts_load_dir(VOICE_DIR);
        if (!voice) return load_failed("the voice model didn't load");
        if (ptts_verify_weights(voice, 0)) { voice_end(); return load_failed("incompatible voice model weights"); }
        ld.stage = 3;
        return 0;
    case 3: case 4:                                     // build FlowLM, then Mimi
        if (ptts_prepare(voice, ld.stage - 3, 0) != 0) return load_failed("the voice networks didn't build");
        ld.stage++;
        return 0;
    case 5: {                                           // the default voice (/home/.voice)
        char name[32];
        voice_default(name);
        ptts_prepare(voice, 2, name);                   // (if it fails, say reports it later)
        ld.stage = 6;
        return 1;
    }
    case 6: return 1;
    default: return -1;
    }
}
int voice_service_state(int *percent) {
    if (percent) *percent = ld.size ? (int)(ld.done * 100 / ld.size) : 0;
    return ld.stage == 6 ? 1 : ld.stage < 0 ? -1 : 0;
}
int voice_service_say(const char *text, const char *name) {
    voice_busy = 1;
    int r, shown = -1;
    while ((r = voice_load_step(16 << 20)) == 0)        // still loading: finish it now, at full speed
        if (ld.stage == 1) {
            int pct = (int)(ld.done * 100 / ld.size);
            if (pct / 10 != shown) { print("\rvoice: loading Pocket TTS (%d%%)...", pct); shown = pct / 10; }
        }
    if (shown >= 0) print("\r                                        \r");
    if (r < 0) { print("voice: %s\n", ld.error ? ld.error : "the voice didn't load"); voice_busy = 0; return 0; }
    int ok = voice_say(text, name);
    sound_stream_clear();
    voice_busy = 0;
    return ok;
}
// Speaking a reply as it's written: a piece at a time, played while the next is written
int voice_service_part(const char *text, const char *name) {
    if (cancelled) return 0;
    if (sound_stream_waiting() < 0) return 0;
    voice_busy = 1;
    int r;
    while ((r = voice_load_step(16 << 20)) == 0) {}      // (chat only streams once it's loaded)
    int ok = r > 0;
    if (ok) { voice_fast_begin(); ok = say_chunks(text, name); voice_fast_end(); }
    voice_busy = 0;
    return ok;
}
void voice_service_pump(void) { if (!cancelled) pump(); }
int voice_service_wait(void) {
    int ok = !cancelled && play_rest();
    sound_stream_clear();
    q_at = q_len = 0;
    cancelled = 0;
    return ok;
}
u64 voice_service_heard(u64 *made) {
    int waiting = sound_stream_waiting();
    u64 left = (u64)(q_len - q_at) + (u64)(waiting > 0 ? waiting : 0);
    if (made) *made = q_made;
    return q_made > left ? q_made - left : 0;
}
void voice_service_stop(void) {
    sound_stream_clear();
    q_at = q_len = 0;
    cancelled = 0;
}
// Stopped (service stop voiced): the voice and its weights freed. Asked again, it says so.
void voice_quit(void) {
    voice_service_stop();
    if (ld.f) { ld.f->Close(ld.f); ld.f = 0; }
    free(ld.data); ld.data = 0;
    voice_end();
    ld.stage = -1; ld.error = "voiced was stopped (service start voiced loads it again)";
}
u64 voice_mem(void) { return ld.stage > 0 ? ld.size : 0; }   // (about: the weights are most of it)
// voiced's timer: one step, if nothing else is using the voice
int voice_tick(void) {
    if (voice_busy) return 0;
    voice_busy = 1;
    int r = voice_load_step(256 << 10);   // (a little at a time: the shell stays quick)
    voice_busy = 0;
    return r;
}

void voice_end(void) { sound_stream_clear(); if (voice) ptts_free(voice); voice=0; }

// Reading aloud (see readaloud.h): bible, tvim and texty, through voiced's VOICE_SERVICE.
#include "lib.h"
#include "voice/voice.h"
#include "voice/settings.h"
#include "readaloud.h"

static VOICE_SERVICE *voice_service(void) {
    VOICE_SERVICE *v = config_table(&VOICE_SERVICE_ID);
    if (!v || v->magic != VOICE_SERVICE_MAGIC) {
        run_program("voiced", "-boot", 0, 0);
        v = config_table(&VOICE_SERVICE_ID);
    }
    return v && v->magic == VOICE_SERVICE_MAGIC ? v : 0;
}

int read_aloud(int at, const READER *r, const char **why) {
    if (sound_stream_waiting() < 0) { *why = "Reading aloud needs HD Audio (the ThinkPad build)."; return 0; }
    r->note("Starting the voice...");
    VOICE_SERVICE *vs = voice_service();
    if (!vs) { *why = "Reading aloud needs the say voice in /models/pocket-tts (make fetch)."; return 0; }
    if (vs->state(0) < 0) { *why = "The voice didn't load (say hello shows why)."; return 0; }
    char voice[32];
    voice_default(voice);
    r->hearing(at);
    r->note(vs->state(0) > 0 ? "Reading aloud.   Space or Esc: stop" : "Loading the voice (it takes a while the first time)...");
    static char t[1500];
    struct { int at; u64 end; } q[2];   // made and not all heard yet: where each starts, and where its sound ends
    int nq = 0, next = at, shown = at, loading = vs->state(0) <= 0;
    for (;;) {
        u64 made, heard = vs->heard(&made);
        while (nq && q[0].end <= heard) { q[0] = q[1]; nq--; }
        if (!nq && next < 0) break;                     // all of it heard
        if (nq && (q[0].at != shown || loading)) {
            if (loading) { loading = 0; r->note("Reading aloud.   Space or Esc: stop"); }
            shown = q[0].at;
            r->hearing(shown);
        }
        if (next >= 0 && nq < 2) {                      // make the next piece while this one is heard
            int after = r->piece(next, t, sizeof t);
            if (after < 0) { next = -1; continue; }
            if (!vs->part(t, voice)) break;             // Space or Esc (or it failed)
            vs->heard(&made);
            q[nq].at = next; q[nq].end = made; nq++;
            next = after;
            continue;
        }
        if (pollkey() >= 0) break;                      // any key stops it
        vs->pump();
        sleep_ms(2);
    }
    vs->stop();
    return 1;
}

static int space(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
int read_sentence(int (*ch)(int i), int at, char *out, int max) {
    while (space(ch(at))) at++;
    if (ch(at) < 0) return -1;
    int k = 0, c;
    while ((c = ch(at)) >= 0 && k < max - 2) {
        at++;
        if (c == '\n') {
            int n = ch(at);
            if (n == '\n' || n == '\r' || n == '-' || n == '*' || n == '#' || n < 0) break;   // a paragraph, list or heading
            if (out[0] == '-' || out[0] == '*' || out[0] == '#') break;    // a list item or heading is its line
        }
        if (space(c)) { if (k && out[k - 1] != ' ') out[k++] = ' '; }
        else out[k++] = (char)c;
        if (c == '.' || c == '!' || c == '?') {
            while ((ch(at) == '"' || ch(at) == '\'' || ch(at) == ')') && k < max - 2) out[k++] = (char)ch(at++);
            if (ch(at) < 0 || space(ch(at))) break;
        }
        if (k >= 400 && c == ' ') break;                 // a long one: in parts
    }
    out[k] = 0;
    while (space(ch(at))) at++;
    return at;
}

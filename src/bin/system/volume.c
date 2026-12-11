// volume: how loud sound is, 0 (silent) to 10, 3 dB a step; kept in /home/.volume for next
// time. Only with a sound driver (HD Audio); the PC speaker has no volume.
#include "../../lib.h"

ABOUT("[0-10 | up | down]", "show or set how loud sound is")

static const short blip[] = { 660, 90, 0, 30, 880, 120, 0, 0 };

EFI_STATUS efi_main(EFI_HANDLE image, SYSTEM_TABLE *st) {
    if (!prog_init(image, st)) return 1;
    char a[100], *w[2];
    scpy(a, args);
    int nw = split(a, w, 2), now = sound_volume(-1);
    if (now < 0) { print("volume: no sound driver here (the PC speaker has no volume)\n"); return 1; }
    if (nw == 0) { print("volume %d of 10\n", now); return 0; }
    int want = -1;
    if (seq(w[0], "up") || seq(w[0], "+")) want = now + 1;
    else if (seq(w[0], "down") || seq(w[0], "-")) want = now - 1;
    else if (w[0][0] >= '0' && w[0][0] <= '9') { want = 0; for (char *p = w[0]; *p >= '0' && *p <= '9'; p++) want = want * 10 + *p - '0'; }
    if (want < 0 && nw) { if (w[0][0] == '-' || seq(w[0], "down")) want = 0; else { print("usage: volume [0-10 | up | down]\n"); return 1; } }
    if (want > 10) want = 10;
    now = sound_volume(want);
    char s[4];
    int n = 0;
    if (now >= 10) s[n++] = '1', s[n++] = '0'; else s[n++] = (char)('0' + now);
    s[n++] = '\n';
    write_file("/home/.volume", s, (UINTN)n);
    print("volume %d of 10\n", now);
    sound_play(blip);                           // hear it
    sound_wait();
    return 0;
}

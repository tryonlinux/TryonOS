// mp3 for TryonOS programs (listen, whisper, rec): decoding through minimp3 (CC0),
// encoding through shine (LGPL 2), both from make fetch into third_party/. Programs built with
// them get -DMP3 (see the Makefile); without make fetch, they just say mp3 isn't built in.
#pragma once

// Is this an mp3 file? (Its start: an ID3 tag, or an mp3 frame.)
int mp3_is(const unsigned char *data, unsigned long long len);

// How long it is: frames (samples per channel); its channels (1 or 2) and sample rate.
// 0 frames: no mp3 in it.
unsigned long long mp3_scan(const unsigned char *data, unsigned long long len, int *channels, int *rate);

// Decodes it into out (16-bit, the channels side by side), at most max frames; says how far it
// is through the file now and then (done, of len) if progress is given. Returns the frames.
unsigned long long mp3_decode(const unsigned char *data, unsigned long long len, short *out,
                              unsigned long long max, void (*progress)(unsigned long long done, unsigned long long len));

// Encodes 16-bit samples (side by side when stereo) at kbps into out (room bytes: mp3_room
// gives enough). Returns its length, or 0 if it can't (a rate or bitrate mp3 doesn't have, no
// memory). Rates: 8000 to 48000 (8, 11.025, 12, 16, 22.05, 24, 32, 44.1, 48 kHz).
unsigned long long mp3_room(unsigned long long frames, int rate, int kbps);
unsigned long long mp3_encode(const short *pcm, unsigned long long frames, int channels, int rate, int kbps,
                              unsigned char *out, unsigned long long room);
// The usual bitrate: 64 kbps for mono speech at 16 kHz or less, 128 for stereo, 96 otherwise
int mp3_kbps(int channels, int rate);

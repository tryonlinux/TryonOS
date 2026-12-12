// Dictation for the editors (texty, tvim): what's said goes in as text. The built-in mics come
// through micd and the words through whisperd (both started here if they aren't running; the
// ThinkPad build has the mics). See src/dictate.c.
#pragma once

// Listens until a key is pressed (Esc: never mind) or the talking stops, then writes it down.
// status(s) shows how it's going, in the editor's message line. Returns the text's length (out
// is plain ASCII text, no line breaks), 0 if nothing was said or it was cancelled, -1 if it
// can't: out then says why. Starting micd or whisperd runs them as programs, which can leave the
// screen and its colours changed: restore() is called after that, to put the editor back.
int dictate(char *out, int max, void (*status)(const char *s), void (*restore)(void));

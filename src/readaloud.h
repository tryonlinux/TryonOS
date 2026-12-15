#pragma once
// Reading aloud with the say voice, through voiced (src/bin/system/voiced.c, started here if
// it isn't running): pieces of text one after another (bible's verses, the editors' sentences),
// each made while the one before it is heard. Space or Esc stops it (any key, between pieces).
// A piece is found by where it starts (`at`: a verse's number, a place in the text).
typedef struct {
    int (*piece)(int at, char *out, int max);   // the piece at `at` into out; returns where the
                                                // next one starts, or -1 if there is none
    void (*hearing)(int at);                    // the piece at `at` is being heard now: show it
    void (*note)(const char *s);                // a note for the bottom line, shown at once
} READER;

// Reads from `at` until there's no more or it's stopped: 1. 0 if it couldn't start, with
// the reason in *why (for the bottom line).
int read_aloud(int at, const READER *r, const char **why);

// For text: the sentence starting at or after `at` (lines joined; a paragraph, a heading or a
// list item ends one too), from ch(i), the character at i (-1 past the end).
int read_sentence(int (*ch)(int i), int at, char *out, int max);

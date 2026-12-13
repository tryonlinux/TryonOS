// Spelling (src/spell.c, for tvim and diary): /dict/words.txt (made by tools/words.py from
// SCOWL's en_US dictionary), plus the words you added (/home/.words, one per line).
//
// A word is letters, with apostrophes inside (don't). Anything joined to a digit, an underscore or
// a non-ASCII letter isn't checked, and nor are mixed-case names (camelCase) or single letters.
// "Paris" must be capitalised; "the", "The" and "THE" are all right.
#ifndef SPELL_H
#define SPELL_H

int spell_load(const char *user_words);  // 1 once loaded (again: does nothing); 0 if there's no dictionary
// The next word to check at or after byte i of s[0..n): 1 and [*a, *b), or 0 if none is left.
int spell_next_word(const char *s, int n, int i, int *a, int *b);
int spell_ok(const char *w, int n);      // spelt right (or not a word to check)?
// The first misspelt word at or after byte i: 1 and [*a, *b), or 0.
int spell_next_bad(const char *s, int n, int i, int *a, int *b);
// Up to max likely words for w, best first, in w's case (Teh -> The). Returns how many.
int spell_suggest(const char *w, int n, char out[][40], int max);
void spell_accept(const char *w, int n); // right from now on (until the program ends)
int spell_save_word(const char *path, const char *w, int n);   // and adds it to that file
void spell_forget(void);                 // wipes the words accepted (the diary's)

#endif

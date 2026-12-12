/* TryonOS C library: wide characters. TryonOS's text is single bytes (the C locale), so a
   wide character is just a byte's value. */
#ifndef _WCTYPE_H
#define _WCTYPE_H
#include <wchar.h>
int iswalpha(wint_t c);
int iswdigit(wint_t c);
int iswalnum(wint_t c);
int iswspace(wint_t c);
int iswupper(wint_t c);
int iswlower(wint_t c);
int iswprint(wint_t c);
int iswpunct(wint_t c);
wint_t towupper(wint_t c);
wint_t towlower(wint_t c);
#endif

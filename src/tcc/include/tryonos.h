/* TryonOS's own things, for C programs compiled by tcc: keys, graphics, sound, the clock.
   (The standard C headers have the rest: stdio.h, stdlib.h, string.h, math.h ...) */
#ifndef _TRYONOS_H
#define _TRYONOS_H
/* What "help" says about a program you make with tcc -o (put it once, outside any function):
   ABOUT("[name]", "says hello")  */
#define ABOUT(usage, text) const char tryonos_about[] = "TRYONOS-ABOUT:" usage "\t" text;
/* Keys: letters and Enter come back as themselves (Enter is 13, Ctrl+S is 19), others as K_ */
enum { K_UP = 0x101, K_DOWN, K_RIGHT, K_LEFT, K_HOME, K_END, K_INS, K_DEL, K_PGUP, K_PGDN,
       K_F1, K_F2, K_F3, K_F4, K_F5, K_F6, K_F7, K_F8, K_F9, K_F10, K_ESC = 0x117 };
int getkey(void);                 /* waits for a key */
int pollkey(void);                /* a key, or -1 if none is waiting */
/* The text screen: colours are 0-15, foreground | background << 4 */
void con_attr(int attr);
void con_clear(void);
void con_goto(int col, int row);
void con_size(int *cols, int *rows);
void con_cursor(int on);
void flush(void);                 /* show what's been printed so far */
/* Graphics: gfx_start gives the screen as w x h pixels in memory, each 0xRRGGBB (or 0 if
   there's no graphics). Draw, then gfx_show puts it on the screen; gfx_end goes back to text. */
unsigned *gfx_start(int *w, int *h);
void gfx_show(void);
void gfx_end(void);
void gfx_clear(unsigned color);
void gfx_pixel(int x, int y, unsigned color);
void gfx_line(int x0, int y0, int x1, int y1, unsigned color);
void gfx_rect(int x, int y, int w, int h, unsigned color);
void gfx_circle(int cx, int cy, int r, unsigned color);
void gfx_text(int x, int y, int scale, unsigned color, const char *s);   /* A-Z 0-9 : - . ! space */
int gfx_text_width(const char *s, int scale);
/* Sound from the PC speaker: a tune is pairs of {pitch in Hz, length in ms}, ending with 0.
   sound_play starts it; call sound_tick often to keep it going, or sound_wait to play it all. */
void sound_play(const short *tune);
void sound_tick(void);
void sound_wait(void);
void sound_stop(void);
/* Time */
void sleep_ms(unsigned long long ms);
unsigned long long time_us(void);  /* microseconds since the program started */
#endif

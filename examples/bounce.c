/* A ball bouncing around the screen, in C with TryonOS's graphics (tryonos.h).
   Run it with: tcc bounce.c     Arrow keys push the ball, Space adds a ball, Esc quits.
   Or make it a program of its own: tcc bounce.c -o /bin/games/bounce.efi, then type bounce */
#include <stdlib.h>
#include <tryonos.h>

ABOUT("", "bouncing balls, made with tcc (Space: one more, Esc: quit)")

#define MAX 20
struct ball { double x, y, dx, dy; int r; unsigned color; };

int main(void) {
    int w, h;
    if (!gfx_start(&w, &h)) return 1;            /* no graphics on this screen */
    struct ball b[MAX];
    int n = 0;
    srand((unsigned)time_us());
    for (;;) {
        int key = pollkey();
        if (key == K_ESC || key == 'q') break;
        if ((key == ' ' || n == 0) && n < MAX) {
            struct ball *p = &b[n++];
            p->r = 15 + rand() % 25;
            p->x = w / 2; p->y = h / 3;
            p->dx = (rand() % 13) - 6; p->dy = (rand() % 7) - 3;
            p->color = 0x404040 + (rand() % 0xbf) * 0x10000 + (rand() % 0xbf) * 0x100 + rand() % 0xbf;
        }
        for (int i = 0; i < n; i++) {
            struct ball *p = &b[i];
            if (key == K_LEFT) p->dx -= 2;
            if (key == K_RIGHT) p->dx += 2;
            if (key == K_UP) p->dy -= 6;
            p->dy += 0.4;                          /* gravity */
            p->x += p->dx; p->y += p->dy;
            if (p->x < p->r) { p->x = p->r; p->dx = -p->dx; }
            if (p->x > w - p->r) { p->x = w - p->r; p->dx = -p->dx; }
            if (p->y > h - p->r) { p->y = h - p->r; p->dy = -p->dy * 0.9; }
            if (p->y < p->r) { p->y = p->r; p->dy = -p->dy; }
        }
        gfx_clear(0x101828);
        for (int i = 0; i < n; i++) gfx_circle((int)b[i].x, (int)b[i].y, b[i].r, b[i].color);
        gfx_text(20, 20, 3, 0xffffff, "BOUNCE");
        gfx_text(20, 60, 2, 0x8899aa, "SPACE: ANOTHER BALL  ESC: QUIT");
        gfx_show();
        sleep_ms(16);
    }
    gfx_end();
    return 0;
}

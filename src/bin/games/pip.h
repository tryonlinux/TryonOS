// pip.h: Pip the penguin, round and chubby with a scarf, drawn into the gfx picture.
// Shared by leap and play. Pip is drawn from ovals and boxes on a 16 x 16 grid of little
// units, facing right (mirrored to face left, upside down when flipped).
#pragma once
#include "../../gfx.h"


typedef struct {
    int x, y;               // top-left corner of the 16 x 16 grid, in pixels
    float unit;             // pixels per grid unit
    int face;               // 1 right, -1 left
    int flip;               // upside down
    int flipper_up;         // in the air: flipper raised
    int waddle;             // which foot is forward
    int eyes_shut;
    float flap;             // how far the scarf's end hangs down (0 or so to 0.8)
    u32 scarf, scarf_dark;
} Penguin;

static int pen_x, pen_y, pen_face, pen_flip;
static float pen_u;
static int ux(float x) { return pen_x + (int)((pen_face < 0 ? 16 - x : x) * pen_u); }
static int uy(float y) { return pen_y + (int)((pen_flip ? 16 - y : y) * pen_u); }
static void oval(float x, float y, float rx, float ry, u32 c) { gfx_oval(ux(x), uy(y), (int)(rx * pen_u), (int)(ry * pen_u), c); }
static void box(float x, float y, float w, float h, u32 c) {
    int x0 = ux(x), x1 = ux(x + w), y0 = uy(y), y1 = uy(y + h);
    gfx_rect(x0 < x1 ? x0 : x1, y0 < y1 ? y0 : y1, x1 > x0 ? x1 - x0 : x0 - x1, y1 > y0 ? y1 - y0 : y0 - y1, c);
}

static void draw_penguin(const Penguin *p) {
    const u32 coat = 0x1c2438, shine = 0x3a4868, belly = 0xfafaf4, orange = 0xffa020;
    const u32 cheek = 0xffa0b0, black = 0x101010;
    pen_x = p->x; pen_y = p->y; pen_u = p->unit; pen_face = p->face; pen_flip = p->flip;
    // Feet: they take turns stepping forward while walking.
    oval(p->waddle ? 10.5f : 9, 15.2f, 2.4f, 1.1f, orange);
    oval(p->waddle ? 5 : 6.5f, 15.2f, 2.4f, 1.1f, orange);
    // The round body, a shine on its back, and the white belly.
    oval(8, 9, 7, 6.8f, coat);
    oval(5, 5.5f, 1.6f, 1.6f, shine);
    oval(9.2f, 10.5f, 4.6f, 4.6f, belly);
    // The flipper: down, or up in the air.
    if (!p->flipper_up) oval(3.2f, 10.5f, 1.6f, 3, shine);
    else oval(2.2f, 7.5f, 3, 1.4f, shine);
    // Face: two eyes looking ahead, rosy cheeks, and the beak.
    oval(9.6f, 4.6f, 1.5f, 1.8f, belly);
    oval(12.6f, 4.6f, 1.5f, 1.8f, belly);
    if (p->eyes_shut) { box(9, 4.3f, 1.6f, 0.6f, black); box(12, 4.3f, 1.6f, 0.6f, black); }
    else { oval(10.2f, 4.9f, 0.8f, 1.1f, black); oval(13.2f, 4.9f, 0.8f, 1.1f, black); }
    oval(8.6f, 6.8f, 1, 0.6f, cheek);
    oval(14.3f, 6.8f, 0.8f, 0.6f, cheek);
    oval(13.4f, 6.4f, 2.6f, 0.9f, orange);
    // The scarf round the neck, its end flapping out behind.
    box(2.6f, 7.9f, 11.2f, 1.6f, p->scarf);
    box(2.6f, 9.1f, 11.2f, 0.4f, p->scarf_dark);
    box(0.2f, 8.6f + p->flap, 3, 1.3f, p->scarf);
    box(0.4f, 9.6f + p->flap, 2.2f, 1.2f, p->scarf_dark);
}

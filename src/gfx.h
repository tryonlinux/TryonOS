// gfx.h: the shared graphics and sound kit for the games, built on lib's pixel picture
// (gfx_start, gfx_rect, gfx_line, gfx_text ...) and its PC speaker (sound_play ...).
// Every program in /bin is linked with it; see src/gfx.c.
#pragma once
#include "lib.h"

// ---- shapes, all filled, in picture pixels
void gfx_oval(int cx, int cy, int rx, int ry, u32 c);
void gfx_poly(const float *xs, const float *ys, int n, u32 c);    // any polygon, even star shapes
void gfx_triangle(float x0, float y0, float x1, float y1, float x2, float y2, u32 c);
void gfx_star(int cx, int cy, int r, float turn, u32 c);           // five points; turn in radians
void gfx_heart(int cx, int cy, int r, u32 c);
void gfx_thick_line(float x0, float y0, float x1, float y1, int width, u32 c);

// ---- text
void gfx_text_shadow(int x, int y, int scale, u32 c, const char *s);      // with a black shadow
void gfx_text_center(int cx, int y, int scale, u32 c, const char *s);     // centred on cx, shadowed
// A big line and a small one (centred on cx, cy; -1 means the middle of the picture), shown
// until Space or Enter (returns 1) or q, Esc or Ctrl+C (returns 0).
int gfx_ask(int cx, int cy, int scale, const char *big, u32 color, const char *small);

// ---- colours and chance
extern const u32 gfx_bright[8];             // red, orange, yellow, green, blue, purple, pink, teal
u32 gfx_any_bright(void);
int gfx_rand(int n);                        // 0 .. n-1
float gfx_frand(float lo, float hi);

// ---- sparks: little squares that fly out, fall and fade
void sparks_add(float x, float y, int n, float speed, u32 c);      // c 0: every colour
void sparks_step(float gravity);
void sparks_draw(int size);
void sparks_clear(void);

// ---- snow falling down to y = bottom
void snow_start(int n, int w, int bottom, float speed);
void snow_step(float wind);
void snow_draw(int size, u32 c);

// ---- sound: tunes are {hz, ms} pairs ending 0, 0; hz 0 is a rest
short *tune_new(void);                      // a buffer for a tune made on the fly (8 in turn)
int scale_hz(int i);                        // a happy scale: mashing notes from it sounds nice
void beep(int hz, int ms);
void sound_slide(int from_hz, int to_hz, int ms);                  // a swoop up or down
void sound_noise(int lo_hz, int hi_hz, int ms);                    // a rumble, for booms

// ---- 3D wireframe: x right, y up, z ahead. A camera stands at (x, y, z) facing yaw
// (radians, 0 = along +z, growing to the right). focal is how many pixels one unit at
// distance one covers; (cx, cy) is the middle of the view on the picture.
typedef struct { float x, y, z; } Vec3;
typedef struct { float x, y, z, yaw, focal; int cx, cy; float s, c; } Camera;
void cam_set(Camera *cam, float x, float y, float z, float yaw, float focal, int cx, int cy);
Vec3 cam_view(const Camera *cam, Vec3 p);   // into the camera's own space (z: how far ahead)
int cam_project(const Camera *cam, Vec3 p, int *sx, int *sy);      // 0 if behind the camera
void line3d(const Camera *cam, Vec3 a, Vec3 b, u32 c);             // clipped where it passes behind
// A wireframe model: nv points (x, y, z, x, y, z ...) and ne lines between them (pairs of
// point numbers), drawn at (x, y, z), turned by yaw and sized by scale.
typedef struct { const float *v; int nv; const unsigned char *e; int ne; } Model;
void model_draw(const Camera *cam, const Model *m, float x, float y, float z, float yaw, float scale, u32 c);

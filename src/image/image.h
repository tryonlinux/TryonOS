// Pictures for TryonOS programs (view, paint): stb_image reads them, stb_image_write saves PNGs
// (both public domain, from make fetch into third_party/stb). Programs built with them get
// -DPICTURES (see the Makefile); without make fetch they say pictures aren't built in.
#pragma once

// Reads a picture from its file's bytes: JPEG (baseline and progressive), PNG, GIF, BMP, TGA, PSD,
// PNM, PIC. The pixels are 0xAARRGGBB (AA: 255 solid, 0 see-through), w x h, rows top to bottom;
// a GIF can have several frames, one after another, delays[i] ms each (delays 0 if there's one).
// A JPEG is turned the way its EXIF tag says (photos from phones). 0 if it can't: image_why().
unsigned *image_read(const unsigned char *data, unsigned long long len, int *w, int *h, int *frames, int **delays);
const char *image_why(void);
void image_free(void *p);

// The picture as a PNG file's bytes (*len of them; image_free them after). px: 0x..RRGGBB.
unsigned char *image_png(const unsigned *px, int w, int h, int *len);

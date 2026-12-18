// NXGallery - tiny software renderer
#pragma once
#include "common.h"

typedef struct {
    u32 *px;
    int w, h, stride;
    // clip rect
    int cx0, cy0, cx1, cy1;
} Canvas;

typedef struct {
    int w, h;
    u32 *px; // RGBA bytes in memory
} Image;

// colors are 0xRRGGBB (opaque) or with alpha via the 'a' parameter
u32  gfx_rgb(u32 rgb);
void gfx_set_clip(Canvas *c, int x, int y, int w, int h);
void gfx_reset_clip(Canvas *c);
void gfx_clear(Canvas *c, u32 rgb);
void gfx_rect(Canvas *c, int x, int y, int w, int h, u32 rgb, int a);
void gfx_rrect(Canvas *c, int x, int y, int w, int h, int r, u32 rgb, int a);
void gfx_rrect_outline(Canvas *c, int x, int y, int w, int h, int r, int t, u32 rgb, int a);
void gfx_circle(Canvas *c, int cx, int cy, int r, u32 rgb, int a);
void gfx_round_corners(Canvas *c, int x, int y, int w, int h, int r, u32 bg);
void gfx_triangle_right(Canvas *c, int x, int y, int size, u32 rgb, int a);
void gfx_check(Canvas *c, int cx, int cy, int size, u32 rgb);
// draw image scaled to cover (crop) or fit inside the target rect
void gfx_image_cover(Canvas *c, const Image *img, int x, int y, int w, int h, int alpha);
void gfx_image_fit(Canvas *c, const Image *img, int x, int y, int w, int h);
// draw a sub-rectangle of the image (sx,sy,sw,sh) into (x,y,w,h)
void gfx_image_region(Canvas *c, const Image *img, float sx, float sy, float sw, float sh, int x, int y, int w, int h);
void gfx_vgradient(Canvas *c, int x, int y, int w, int h, u32 rgb, int a_top, int a_bottom);

bool image_from_jpeg(Image *img, const u8 *data, size_t size);
void image_free(Image *img);

/* ---------- text ---------- */
bool font_init(const void *ttf, size_t size);
int  text_draw(Canvas *c, int x, int y, int px, u32 rgb, const char *utf8);  // y = baseline
int  text_width(int px, const char *utf8);
// draws text truncated with "..." to fit max_w
int  text_draw_fit(Canvas *c, int x, int y, int px, u32 rgb, const char *utf8, int max_w);
void text_draw_center(Canvas *c, int cx, int y, int px, u32 rgb, const char *utf8);

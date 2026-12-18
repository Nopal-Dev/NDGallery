// NXGallery - tiny software renderer (RGBA8888, little-endian)
#include "gfx.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#include "stb_image.h"

#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"

static inline u32 pack(u32 r, u32 g, u32 b) { return r | (g << 8) | (b << 16) | 0xFF000000u; }
u32 gfx_rgb(u32 rgb) { return pack((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF); }

static inline u32 blend(u32 dst, u32 src, int a) {
    if (a >= 255) return src;
    if (a <= 0) return dst;
    u32 ia = 255 - a;
    u32 r = ((src & 0xFF) * a + (dst & 0xFF) * ia) / 255;
    u32 g = (((src >> 8) & 0xFF) * a + ((dst >> 8) & 0xFF) * ia) / 255;
    u32 b = (((src >> 16) & 0xFF) * a + ((dst >> 16) & 0xFF) * ia) / 255;
    return r | (g << 8) | (b << 16) | 0xFF000000u;
}

void gfx_set_clip(Canvas *c, int x, int y, int w, int h) {
    c->cx0 = x < 0 ? 0 : x;
    c->cy0 = y < 0 ? 0 : y;
    c->cx1 = x + w > c->w ? c->w : x + w;
    c->cy1 = y + h > c->h ? c->h : y + h;
}
void gfx_reset_clip(Canvas *c) { c->cx0 = 0; c->cy0 = 0; c->cx1 = c->w; c->cy1 = c->h; }

void gfx_clear(Canvas *c, u32 rgb) {
    u32 v = gfx_rgb(rgb);
    for (int y = 0; y < c->h; y++) {
        u32 *row = c->px + y * c->stride;
        for (int x = 0; x < c->w; x++) row[x] = v;
    }
}

void gfx_rect(Canvas *c, int x, int y, int w, int h, u32 rgb, int a) {
    int x0 = x < c->cx0 ? c->cx0 : x, y0 = y < c->cy0 ? c->cy0 : y;
    int x1 = x + w > c->cx1 ? c->cx1 : x + w, y1 = y + h > c->cy1 ? c->cy1 : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    u32 v = gfx_rgb(rgb);
    for (int yy = y0; yy < y1; yy++) {
        u32 *row = c->px + yy * c->stride;
        if (a >= 255) for (int xx = x0; xx < x1; xx++) row[xx] = v;
        else for (int xx = x0; xx < x1; xx++) row[xx] = blend(row[xx], v, a);
    }
}

static inline void plot(Canvas *c, int x, int y, u32 v, int a) {
    if (x < c->cx0 || y < c->cy0 || x >= c->cx1 || y >= c->cy1 || a <= 0) return;
    u32 *p = c->px + y * c->stride + x;
    *p = blend(*p, v, a);
}

// coverage of pixel (px,py) for a rounded rect; returns 0..1
static float rr_cov(float px, float py, float x, float y, float w, float h, float r) {
    float cx = px < x + r ? x + r : (px > x + w - r ? x + w - r : px);
    float cy = py < y + r ? y + r : (py > y + h - r ? y + h - r : py);
    float dx = px - cx, dy = py - cy;
    float d = sqrtf(dx * dx + dy * dy);
    float cov = r - d + 0.5f;
    if (cov > 1) cov = 1;
    if (cov < 0) cov = 0;
    return cov;
}

void gfx_rrect(Canvas *c, int x, int y, int w, int h, int r, u32 rgb, int a) {
    if (r <= 0) { gfx_rect(c, x, y, w, h, rgb, a); return; }
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    // middle band
    gfx_rect(c, x, y + r, w, h - 2 * r, rgb, a);
    u32 v = gfx_rgb(rgb);
    for (int yy = y; yy < y + r; yy++) {
        for (int pass = 0; pass < 2; pass++) {
            int ry = pass ? (y + h - 1 - (yy - y)) : yy;
            for (int xx = x; xx < x + w; xx++) {
                float cov;
                if (xx >= x + r && xx < x + w - r) cov = 1.0f;
                else cov = rr_cov(xx + 0.5f, ry + 0.5f, x, y, w, h, r);
                if (cov > 0) plot(c, xx, ry, v, (int)(a * cov));
            }
        }
    }
}

void gfx_rrect_outline(Canvas *c, int x, int y, int w, int h, int r, int t, u32 rgb, int a) {
    u32 v = gfx_rgb(rgb);
    int ri = r - t < 0 ? 0 : r - t;
    for (int yy = y; yy < y + h; yy++) {
        if (yy < c->cy0 || yy >= c->cy1) continue;
        bool in_band = (yy >= y + t + ri) && (yy < y + h - t - ri);
        for (int xx = x; xx < x + w; xx++) {
            if (in_band && xx >= x + t && xx < x + w - t) { xx = x + w - t - 1; continue; }
            float co = rr_cov(xx + 0.5f, yy + 0.5f, x, y, w, h, r);
            float ci = 0;
            if (xx >= x + t && xx < x + w - t && yy >= y + t && yy < y + h - t)
                ci = rr_cov(xx + 0.5f, yy + 0.5f, x + t, y + t, w - 2 * t, h - 2 * t, ri);
            float cov = co - ci;
            if (cov > 0) plot(c, xx, yy, v, (int)(a * cov));
        }
    }
}

void gfx_circle(Canvas *c, int cx, int cy, int r, u32 rgb, int a) {
    gfx_rrect(c, cx - r, cy - r, r * 2, r * 2, r, rgb, a);
}

void gfx_round_corners(Canvas *c, int x, int y, int w, int h, int r, u32 bg) {
    u32 v = gfx_rgb(bg);
    for (int yy = 0; yy < r; yy++) {
        for (int xx = 0; xx < r; xx++) {
            float cov = rr_cov(x + xx + 0.5f, y + yy + 0.5f, x, y, w, h, r);
            int a = (int)(255 * (1.0f - cov));
            if (a <= 0) continue;
            plot(c, x + xx, y + yy, v, a);
            plot(c, x + w - 1 - xx, y + yy, v, a);
            plot(c, x + xx, y + h - 1 - yy, v, a);
            plot(c, x + w - 1 - xx, y + h - 1 - yy, v, a);
        }
    }
}

void gfx_triangle_right(Canvas *c, int x, int y, int size, u32 rgb, int a) {
    u32 v = gfx_rgb(rgb);
    for (int yy = 0; yy < size; yy++) {
        float half = size / 2.0f;
        float dy = fabsf(yy + 0.5f - half);
        float len = (half - dy) * 1.7f;
        int ilen = (int)len;
        for (int xx = 0; xx <= ilen; xx++) {
            int aa = a;
            if (xx == ilen) aa = (int)(a * (len - ilen));
            plot(c, x + xx, y + yy, v, aa);
        }
    }
}

void gfx_check(Canvas *c, int cx, int cy, int size, u32 rgb) {
    // simple thick check mark made of small squares
    u32 v = gfx_rgb(rgb);
    int t = size / 6 + 1;
    for (int i = 0; i <= size / 3; i++) {
        for (int k = 0; k < t; k++) for (int j = 0; j < t; j++)
            plot(c, cx - size / 3 + i + k, cy + i - t / 2 + j, v, 255);
    }
    for (int i = 0; i <= size * 2 / 3; i++) {
        for (int k = 0; k < t; k++) for (int j = 0; j < t; j++)
            plot(c, cx + i + k, cy + size / 3 - i - t / 2 + j, v, 255);
    }
}

void gfx_image_region(Canvas *c, const Image *img, float sx, float sy, float sw, float sh, int x, int y, int w, int h) {
    if (!img || !img->px || w <= 0 || h <= 0) return;
    int x0 = x < c->cx0 ? c->cx0 : x, y0 = y < c->cy0 ? c->cy0 : y;
    int x1 = x + w > c->cx1 ? c->cx1 : x + w, y1 = y + h > c->cy1 ? c->cy1 : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    float fx = sw / w, fy = sh / h;
    // precompute x lookup
    static int lut[SCREEN_W * 2];
    for (int xx = x0; xx < x1 && (xx - x0) < SCREEN_W * 2; xx++) {
        int s = (int)(sx + (xx - x + 0.5f) * fx);
        if (s < 0) s = 0;
        if (s >= img->w) s = img->w - 1;
        lut[xx - x0] = s;
    }
    for (int yy = y0; yy < y1; yy++) {
        int s = (int)(sy + (yy - y + 0.5f) * fy);
        if (s < 0) s = 0;
        if (s >= img->h) s = img->h - 1;
        const u32 *src = img->px + s * img->w;
        u32 *dst = c->px + yy * c->stride;
        for (int xx = x0; xx < x1; xx++) dst[xx] = src[lut[xx - x0]] | 0xFF000000u;
    }
}

void gfx_image_cover(Canvas *c, const Image *img, int x, int y, int w, int h, int alpha) {
    (void)alpha;
    if (!img || !img->px) return;
    float ia = (float)img->w / img->h, ta = (float)w / h;
    float sw = img->w, sh = img->h, sx = 0, sy = 0;
    if (ia > ta) { sw = img->h * ta; sx = (img->w - sw) / 2; }
    else { sh = img->w / ta; sy = (img->h - sh) / 2; }
    gfx_image_region(c, img, sx, sy, sw, sh, x, y, w, h);
}

void gfx_image_fit(Canvas *c, const Image *img, int x, int y, int w, int h) {
    if (!img || !img->px) return;
    // fast path: same size as the target and fully visible (video frames)
    if (img->w == w && img->h == h && x >= c->cx0 && y >= c->cy0 && x + w <= c->cx1 && y + h <= c->cy1) {
        for (int yy = 0; yy < h; yy++) memcpy(c->px + (y + yy) * c->stride + x, img->px + yy * img->w, (size_t)w * 4);
        return;
    }
    float s = fminf((float)w / img->w, (float)h / img->h);
    int dw = (int)(img->w * s), dh = (int)(img->h * s);
    gfx_image_region(c, img, 0, 0, img->w, img->h, x + (w - dw) / 2, y + (h - dh) / 2, dw, dh);
}

void gfx_vgradient(Canvas *c, int x, int y, int w, int h, u32 rgb, int a_top, int a_bottom) {
    for (int i = 0; i < h; i++) {
        int a = a_top + (a_bottom - a_top) * i / (h > 1 ? h - 1 : 1);
        gfx_rect(c, x, y + i, w, 1, rgb, a);
    }
}

bool image_from_jpeg(Image *img, const u8 *data, size_t size) {
    int w, h, n;
    u8 *p = stbi_load_from_memory(data, (int)size, &w, &h, &n, 4);
    if (!p) return false;
    img->w = w;
    img->h = h;
    img->px = (u32 *)p;
    return true;
}

void image_free(Image *img) {
    if (img->px) stbi_image_free(img->px);
    img->px = NULL;
    img->w = img->h = 0;
}

/* ---------------- text ---------------- */
static stbtt_fontinfo g_font;
static bool g_font_ok;

typedef struct {
    u32 cp;
    int px;
    int w, h, xoff, yoff, adv;
    u8 *bmp;
} Glyph;

#define GCACHE 1024
static Glyph g_cache[GCACHE];

bool font_init(const void *ttf, size_t size) {
    (void)size;
    int off = stbtt_GetFontOffsetForIndex(ttf, 0);
    g_font_ok = stbtt_InitFont(&g_font, ttf, off) != 0;
    return g_font_ok;
}

static Glyph *glyph(u32 cp, int px) {
    u32 hsh = (cp * 2654435761u) ^ (u32)(px * 40503);
    for (int probe = 0; probe < 8; probe++) {
        Glyph *g = &g_cache[(hsh + probe) % GCACHE];
        if (g->px == px && g->cp == cp) return g;
        if (g->px == 0 || probe == 7) {
            if (g->bmp) stbtt_FreeBitmap(g->bmp, NULL);
            float sc = stbtt_ScaleForPixelHeight(&g_font, (float)px);
            int adv, lsb;
            stbtt_GetCodepointHMetrics(&g_font, cp, &adv, &lsb);
            g->bmp = stbtt_GetCodepointBitmap(&g_font, 0, sc, cp, &g->w, &g->h, &g->xoff, &g->yoff);
            g->adv = (int)lroundf(adv * sc);
            g->cp = cp;
            g->px = px;
            return g;
        }
    }
    return NULL;
}

static u32 utf8_next(const char **s) {
    const u8 *p = (const u8 *)*s;
    u32 c = *p++;
    if (c >= 0xF0 && p[0] && p[1] && p[2]) { c = ((c & 7) << 18) | ((p[0] & 63) << 12) | ((p[1] & 63) << 6) | (p[2] & 63); p += 3; }
    else if (c >= 0xE0 && p[0] && p[1]) { c = ((c & 15) << 12) | ((p[0] & 63) << 6) | (p[1] & 63); p += 2; }
    else if (c >= 0xC0 && p[0]) { c = ((c & 31) << 6) | (p[0] & 63); p += 1; }
    *s = (const char *)p;
    return c;
}

int text_draw(Canvas *c, int x, int y, int px, u32 rgb, const char *s) {
    if (!g_font_ok || !s) return 0;
    u32 v = gfx_rgb(rgb);
    int pen = x;
    while (*s) {
        u32 cp = utf8_next(&s);
        Glyph *g = glyph(cp, px);
        if (!g) continue;
        if (g->bmp) {
            for (int j = 0; j < g->h; j++) {
                int yy = y + g->yoff + j;
                if (yy < c->cy0 || yy >= c->cy1) continue;
                for (int i = 0; i < g->w; i++) {
                    int a = g->bmp[j * g->w + i];
                    if (a) plot(c, pen + g->xoff + i, yy, v, a);
                }
            }
        }
        pen += g->adv;
    }
    return pen - x;
}

int text_width(int px, const char *s) {
    if (!g_font_ok || !s) return 0;
    int w = 0;
    while (*s) {
        u32 cp = utf8_next(&s);
        Glyph *g = glyph(cp, px);
        if (g) w += g->adv;
    }
    return w;
}

int text_draw_fit(Canvas *c, int x, int y, int px, u32 rgb, const char *s, int max_w) {
    if (text_width(px, s) <= max_w) return text_draw(c, x, y, px, rgb, s);
    char buf[256];
    size_t n = strlen(s);
    if (n > sizeof(buf) - 4) n = sizeof(buf) - 4;
    memcpy(buf, s, n);
    buf[n] = 0;
    int ew = text_width(px, "...");
    while (n > 0) {
        // step back one UTF-8 character
        n--;
        while (n > 0 && ((u8)buf[n] & 0xC0) == 0x80) n--;
        buf[n] = 0;
        if (text_width(px, buf) + ew <= max_w) break;
    }
    strcat(buf, "...");
    return text_draw(c, x, y, px, rgb, buf);
}

void text_draw_center(Canvas *c, int cx, int y, int px, u32 rgb, const char *s) {
    text_draw(c, cx - text_width(px, s) / 2, y, px, rgb, s);
}

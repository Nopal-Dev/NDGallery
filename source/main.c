// NXGallery - main loop
#include "app.h"
#include "gfx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef NXGALLERY_PC
int main(int argc, char **argv) {
    if (argc > 0) plat_set_self_path(argv[0]);
    if (!plat_init()) return 1;
    size_t fsz = 0;
    const void *font = plat_font(&fsz);
    if (font) font_init(font, fsz);
    album_init();
    app_init();

    // We draw into our own back buffer only when something changed, then copy it to the
    // (double-buffered) framebuffer for the next two frames so both buffers are up to date.
    Canvas back = {0};
    back.w = SCREEN_W; back.h = SCREEN_H; back.stride = SCREEN_W;
    back.px = malloc(sizeof(u32) * SCREEN_W * SCREEN_H);
    if (!back.px) { plat_exit(); return 1; }
    gfx_reset_clip(&back);

    Input in = {0};
    int present = 0;
    bool first = true;
    while (plat_loop()) {
        plat_input(&in);
        if (!app_update(&in)) break;
        gfx_reset_clip(&back);
        if (app_render(&back, first)) present = 2;
        first = false;
        if (present > 0) {
            int stride = 0;
            u32 *px = plat_fb_begin(&stride);
            for (int y = 0; y < SCREEN_H; y++) memcpy(px + y * stride, back.px + y * SCREEN_W, SCREEN_W * 4);
            plat_fb_end();
            present--;
        } else {
            plat_sleep_ms(16);
        }
    }
    app_exit();
    album_exit();
    plat_exit();
    free(back.px);
    return 0;
}
#endif

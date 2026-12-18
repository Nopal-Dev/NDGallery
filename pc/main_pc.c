// NDGallery - scripted PC run: drives the app with fake input and saves screenshots
#include "../source/app.h"
#include "../source/settings.h"
#include "../source/updater.h"
#include "../source/player.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../source/stb_image_write.h"

static Canvas c;

static void frame(u32 down) {
    Input in = {0};
    in.down = down;
    app_update(&in);
    gfx_reset_clip(&c);
    app_render(&c, false);
}

static void settle(int n) { for (int i = 0; i < n; i++) frame(0); }

static void shot(const char *name) {
    char p[256];
    snprintf(p, sizeof p, "pc/out/%s.png", name);
    // convert to opaque RGB
    u8 *rgb = malloc(SCREEN_W * SCREEN_H * 3);
    for (int i = 0; i < SCREEN_W * SCREEN_H; i++) {
        u32 v = c.px[i];
        rgb[i * 3] = v & 0xFF; rgb[i * 3 + 1] = (v >> 8) & 0xFF; rgb[i * 3 + 2] = (v >> 16) & 0xFF;
    }
    stbi_write_png(p, SCREEN_W, SCREEN_H, 3, rgb, SCREEN_W * 3);
    free(rgb);
    printf("saved %s\n", p);
}

static void press(u32 b) { frame(b); settle(12); }

int main(int argc, char **argv) {
    system("mkdir -p pc/out");
    if (!(argc > 1 && !strcmp(argv[1], "restore"))) system("rm -rf pc_config");
    c.w = SCREEN_W; c.h = SCREEN_H; c.stride = SCREEN_W;
    c.px = malloc(sizeof(u32) * SCREEN_W * SCREEN_H);
    size_t fsz;
    const void *font = plat_font(&fsz);
    font_init(font, fsz);
    album_init();
    if (getenv("NXG_API_BASE")) updater_set_api_base(getenv("NXG_API_BASE"));
    if (getenv("NXG_TEST_CA")) {
        FILE *f = fopen(getenv("NXG_TEST_CA"), "rb");
        static char pem[16384];
        if (f) { size_t n = fread(pem, 1, sizeof pem - 1, f); pem[n] = 0; fclose(f); updater_add_ca(pem); }
    }
    plat_set_self_path("pc_config/NDGallery.nro");
    app_init();
    gfx_reset_clip(&c);
    app_render(&c, true);
    shot("00_loading");
    settle(20);
    shot("01_gallery");

    if (argc > 1 && !strcmp(argv[1], "restore")) { shot("r1_restored"); app_exit(); return 0; }
    if (argc > 1 && !strcmp(argv[1], "play")) {
        press(BTN_A); settle(4);
        press(BTN_PLUS); settle(2); shot("p1_dialog");
        press(BTN_B); settle(2); shot("p2_cancelled");
        press(BTN_PLUS); settle(2);
        Input in = {0}; in.down = BTN_A;
        bool keep = app_update(&in);
        printf("after A: keep_running=%d\n", keep);
        app_exit();
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "play_applet")) {
        press(BTN_A); settle(4);
        press(BTN_PLUS); settle(2); shot("p3_applet");
        app_exit(); return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "touch")) {
        for (int i = 0; i < 5; i++) press(BTN_DOWN);
        press(BTN_RIGHT);
        // tap the focused cell twice -> opens viewer (first tap), then test gestures
        press(BTN_A); settle(4);
        // a photo? move right until it is a screenshot
        shot("t0_viewer");
        Input in = {0};
        // pinch out from 200px to 500px apart around (800,300)
        in.touching = true; in.touch_start = true; in.touch_count = 2; in.tx = 700; in.ty = 300; in.tx2 = 900; in.ty2 = 300;
        app_update(&in); app_render(&c, false);
        for (int k = 1; k <= 10; k++) {
            Input m = {0}; m.touching = true; m.touch_count = 2; m.tx = 700 - k * 15; m.ty = 300; m.tx2 = 900 + k * 15; m.ty2 = 300;
            app_update(&m); app_render(&c, false);
        }
        Input e = {0}; e.touch_end = true; e.tx = 550; e.ty = 300; app_update(&e); settle(2);
        shot("t1_pinched");
        // drag with one finger to pan
        Input s1 = {0}; s1.touching = true; s1.touch_start = true; s1.touch_count = 1; s1.tx = 600; s1.ty = 400; app_update(&s1);
        for (int k = 1; k <= 10; k++) { Input m = {0}; m.touching = true; m.touch_count = 1; m.tx = 600 + k * 30; m.ty = 400 + k * 10; app_update(&m); app_render(&c, false); }
        Input e2 = {0}; e2.touch_end = true; e2.tx = 900; e2.ty = 500; app_update(&e2); settle(2);
        shot("t2_panned");
        // double tap -> back to 1x
        for (int r = 0; r < 2; r++) {
            Input a = {0}; a.touching = true; a.touch_start = true; a.touch_count = 1; a.tx = 400; a.ty = 300; app_update(&a);
            Input b = {0}; b.touch_end = true; b.tx = 400; b.ty = 300; app_update(&b); usleep(50000);
        }
        settle(2); shot("t3_doubletap_out");
        for (int r = 0; r < 2; r++) {
            Input a = {0}; a.touching = true; a.touch_start = true; a.touch_count = 1; a.tx = 300; a.ty = 200; app_update(&a);
            Input b = {0}; b.touch_end = true; b.tx = 300; b.ty = 200; app_update(&b); usleep(50000);
        }
        settle(2); shot("t4_doubletap_in");
        for (int r = 0; r < 2; r++) {
            Input a = {0}; a.touching = true; a.touch_start = true; a.touch_count = 1; a.tx = 300; a.ty = 200; app_update(&a);
            Input b = {0}; b.touch_end = true; b.tx = 300; b.ty = 200; app_update(&b); usleep(50000);
        }
        // swipe left -> next
        Input w = {0}; w.touching = true; w.touch_start = true; w.touch_count = 1; w.tx = 900; w.ty = 360; app_update(&w);
        for (int k = 1; k <= 8; k++) { Input m = {0}; m.touching = true; m.touch_count = 1; m.tx = 900 - k * 60; m.ty = 360; app_update(&m); }
        Input we = {0}; we.touch_end = true; we.tx = 420; we.ty = 360; app_update(&we); settle(4);
        shot("t5_swiped_next");
        app_exit();   // saves the position
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "video")) {
        press(BTN_R); press(BTN_R);          // Videos tab
        frame(BTN_A);                        // open first clip
        frame(BTN_Y);                        // performance overlay
        u64 t0 = plat_ms();
        int frames = 0;
        double lastpos = -1; int changes = 0, maxgap = 0, gap = 0;
        extern double pc_player_pos(void);
        while (plat_ms() - t0 < 6000) {
            frame(0); frames++; usleep(16000);
            double pos = pc_player_pos();
            if (pos != lastpos) { changes++; if (gap > maxgap && lastpos >= 0) maxgap = gap; gap = 0; lastpos = pos; } else gap++;
        }
        printf("distinct frames shown in 6 s: %d, longest freeze: %d loops (~%d ms)\n", changes, maxgap, maxgap * 17);
        printf("rendered %d loops\n", frames);
        shot("v1_playing");
        frame(BTN_A); settle(3); shot("v2_paused");
        usleep(800000); frame(0); shot("v2b_still_paused");
        frame(BTN_A);                        // resume
        frame(BTN_RIGHT);                    // +5 s
        t0 = plat_ms();
        while (plat_ms() - t0 < 1000) { frame(0); usleep(16000); }
        shot("v3_after_seek");
        t0 = plat_ms();
        while (plat_ms() - t0 < 5000) { frame(0); usleep(16000); }
        shot("v4_ended");
        frame(BTN_A);                        // replay
        t0 = plat_ms();
        while (plat_ms() - t0 < 1500) { frame(0); usleep(16000); }
        shot("v5_replay");
        frame(BTN_B); settle(3);
        shot("v6_back");
        app_exit();
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "update")) {
        system("mkdir -p pc_config && echo old-build > pc_config/NDGallery.nro");
        // the app checked for updates at start-up; wait for the answer
        u64 t0 = plat_ms();
        while (plat_ms() - t0 < 8000 && updater_info().state == UPD_CHECKING) { frame(0); usleep(20000); }
        settle(3);
        printf("state=%d latest=%s err=%s\n", updater_info().state, updater_info().latest, updater_info().error);
        shot("u1_dialog");
        frame(BTN_A);
        t0 = plat_ms();
        while (plat_ms() - t0 < 15000 && updater_info().state == UPD_DOWNLOADING) { frame(0); usleep(20000); }
        settle(3);
        printf("state=%d err=%s\n", updater_info().state, updater_info().error);
        shot("u2_done");
        extern int g_pc_relaunch;
        Input in = {0}; in.down = BTN_A;
        bool keep = app_update(&in);
        printf("app continues=%d relaunch=%d\n", keep, g_pc_relaunch);
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "serve")) {
        press(BTN_X);
        shot("serve_share");
        printf("PIN=%s\n", server_pin());
        fflush(stdout);
        int secs = argc > 2 ? atoi(argv[2]) : 20;
        for (int i = 0; i < secs * 10; i++) { usleep(100000); frame(0); }
        shot("serve_share_after");
        app_exit();
        return 0;
    }

    for (int i = 0; i < 4; i++) press(BTN_DOWN);
    shot("02_gallery_scrolled");
    for (int i = 0; i < 6; i++) press(BTN_DOWN);
    shot("03_gallery_loaded_more");
    press(BTN_Y); press(BTN_A); press(BTN_RIGHT); press(BTN_A); press(BTN_RIGHT); press(BTN_RIGHT); press(BTN_A);
    shot("04_select_mode");
    press(BTN_B);
    for (int i = 0; i < 10; i++) press(BTN_UP);
    press(BTN_A); settle(4);
    shot("05_viewer");
    press(BTN_ZR); settle(2);
    shot("06_viewer_zoom");
    press(BTN_ZL);
    // find a video
    for (int i = 0; i < 40; i++) {
        press(BTN_RIGHT);
        char tmp[8]; (void)tmp;
        // stop on first video: check pixel? simpler: rely on known sample ordering
    }
    shot("07_viewer_later");
    press(BTN_B);
    press(BTN_R); press(BTN_R);
    shot("08_videos_tab");
    press(BTN_R);
    shot("09_games");
    press(BTN_RIGHT); press(BTN_A);
    shot("10_game_filtered");
    press(BTN_B);
    press(BTN_L); press(BTN_L); press(BTN_L);
    press(BTN_MINUS);
    shot("11_settings_en_dark");
    press(BTN_A); // language -> Spanish
    press(BTN_DOWN); press(BTN_A); // theme -> light
    press(BTN_DOWN); press(BTN_RIGHT); press(BTN_RIGHT); press(BTN_RIGHT); // accent -> purple
    press(BTN_DOWN); press(BTN_RIGHT); // initial items -> 20
    press(BTN_DOWN); press(BTN_RIGHT); // columns -> 5
    shot("12_settings_es_light");
    press(BTN_B);
    shot("13_gallery_es_light_5cols");
    press(BTN_X); settle(3);
    shot("14_share");
    press(BTN_B);
    press(BTN_MINUS);
    for (int i = 0; i < 9; i++) press(BTN_DOWN);
    press(BTN_A);
    shot("15_settings_reset");
    press(BTN_B);
    app_exit();
    return 0;
}

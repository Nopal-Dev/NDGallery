// NDGallery - common types and platform interface
#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define APP_NAME    "NDGallery"
#define APP_VERSION "0.3.0"
#define UPDATE_REPO "Nopal-Dev/NDGallery"
#define UPDATE_ASSET "NDGallery.nro"
#define UPDATE_ASSET_OLD "NXGallery.nro"   // name used before 0.3.0

#define SCREEN_W 1280
#define SCREEN_H 720

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t  s64;

/* ---------- buttons (our own bit layout, mapped per platform) ---------- */
enum {
    BTN_A      = 1 << 0,
    BTN_B      = 1 << 1,
    BTN_X      = 1 << 2,
    BTN_Y      = 1 << 3,
    BTN_L      = 1 << 4,
    BTN_R      = 1 << 5,
    BTN_ZL     = 1 << 6,
    BTN_ZR     = 1 << 7,
    BTN_PLUS   = 1 << 8,
    BTN_MINUS  = 1 << 9,
    BTN_UP     = 1 << 10,
    BTN_DOWN   = 1 << 11,
    BTN_LEFT   = 1 << 12,
    BTN_RIGHT  = 1 << 13,
    BTN_RS_UP   = 1 << 14,
    BTN_RS_DOWN = 1 << 15,
};

typedef struct {
    u32 down;      // pressed this frame
    u32 held;      // currently held
    float lx, ly;  // left stick -1..1 (y up positive)
    float rx, ry;  // right stick
    bool touching;
    bool touch_start;
    bool touch_end;
    int tx, ty;    // touch position (first finger)
    int touch_count;
    int tx2, ty2;  // second finger
} Input;

/* ---------- platform ---------- */
bool        plat_init(void);
void        plat_exit(void);
bool        plat_loop(void);                 // false when the app must quit
void        plat_input(Input *in);
u32        *plat_fb_begin(int *stride_px);  // RGBA8888 framebuffer
void        plat_fb_end(void);
const void *plat_font(size_t *size);
u64         plat_ms(void);
bool        plat_get_ip(char *out, size_t len);
const char *plat_config_dir(void);
int         plat_system_lang(void);         // 0 = English, 1 = Spanish
void        plat_sleep_ms(int ms);
void        plat_cpu_boost(bool on);        // faster CPU while playing clips
bool        plat_is_applet_mode(void);
bool        plat_clock(int *hour, int *minute);           // local time
bool        plat_battery(int *percent, bool *charging);      // true when started from the Album (less CPU and memory)
const char *plat_self_path(void);           // path of this .nro
void        plat_set_self_path(const char *argv0);
// 0 = the system will start the game once we exit, 1 = not possible in applet mode, 2 = failed
int         plat_launch_game(u64 app_id);
void        plat_relaunch(void);            // ask the homebrew loader to start this .nro again after exit
void        plat_rand(void *buf, size_t len);

/* ---------- audio (48 kHz, stereo, s16) ---------- */
bool plat_audio_open(void);
void plat_audio_write(const int16_t *pcm, int frames);   // blocks while the output queue is full
u64  plat_audio_played(void);                            // frames actually played since open/flush
void plat_audio_flush(void);
void plat_audio_close(void);

/* ---------- album ---------- */
typedef struct {
    u8   raw[32];       // platform file id
    u64  app_id;
    u64  size;
    u16  year;
    u8   month, day, hour, minute, second, sub;
    bool is_video;
    int  game;          // index into game table
} AlbumItem;

typedef struct {
    u64  app_id;
    char name[128];
    int  count;
    u8  *icon_jpg;      // may be NULL
    size_t icon_size;
    bool installed;     // the game can be launched from here
} AlbumGame;

bool album_init(void);
void album_exit(void);
// Fills items (sorted newest first) and games. Caller owns nothing; data lives until next call.
bool album_scan(AlbumItem **items, int *count, AlbumGame **games, int *game_count);
bool album_thumb(const AlbumItem *it, u8 *buf, size_t cap, size_t *out);   // JPEG 320x180
bool album_image(const AlbumItem *it, u8 *buf, size_t cap, size_t *out);   // full JPEG (screenshots)
// Video streaming
bool album_video_open(const AlbumItem *it, u64 *handle, u64 *size);
bool album_video_read(u64 handle, s64 offset, void *buf, size_t size, u64 *actual);
void album_video_close(u64 handle);
#define ALBUM_VIDEO_CHUNK 0x40000

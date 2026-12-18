// NDGallery - PC test platform (headless; used to check the UI and the web server)
#include "../source/common.h"
#include "../source/settings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/stat.h>

static u8 *s_font;

bool plat_init(void) { return true; }
void plat_exit(void) {}
bool plat_loop(void) { return true; }
void plat_input(Input *in) { memset(in, 0, sizeof *in); }
u32 *plat_fb_begin(int *s) { *s = SCREEN_W; return NULL; }
void plat_fb_end(void) {}

const void *plat_font(size_t *size) {
    FILE *f = fopen("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    s_font = malloc((size_t)n);
    fread(s_font, 1, (size_t)n, f);
    fclose(f);
    *size = (size_t)n;
    return s_font;
}

u64 plat_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (u64)ts.tv_sec * 1000 + (u64)ts.tv_nsec / 1000000;
}
void plat_sleep_ms(int ms) { usleep((useconds_t)ms * 1000); }
bool plat_get_ip(char *out, size_t len) { snprintf(out, len, "192.168.1.50"); return true; }
const char *plat_config_dir(void) { return "pc_config"; }
int plat_system_lang(void) { return 0; }

/* ---------------- fake album ---------------- */
typedef struct { char thumb[64], file[64]; } PcFile;
static PcFile *s_files;
static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static const char *s_dir = "pc/sample";

bool album_init(void) { return true; }
void album_exit(void) {}

static bool read_file(const char *name, u8 *buf, size_t cap, size_t *out) {
    char p[256];
    snprintf(p, sizeof p, "%s/%s", s_dir, name);
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    *out = fread(buf, 1, cap, f);
    fclose(f);
    return *out > 0;
}

bool album_scan(AlbumItem **items, int *count, AlbumGame **games, int *game_count) {
    char p[256];
    snprintf(p, sizeof p, "%s/album.txt", s_dir);
    FILE *f = fopen(p, "r");
    if (!f) return false;
    AlbumItem *list = NULL;
    AlbumGame *g = NULL;
    int n = 0, gc = 0;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char game[128], stamp[32], thumb[64], file[64];
        int video;
        if (sscanf(line, "%127[^|]|%31[^|]|%d|%63[^|]|%63s", game, stamp, &video, thumb, file) != 5) continue;
        list = realloc(list, sizeof(AlbumItem) * (size_t)(n + 1));
        s_files = realloc(s_files, sizeof(PcFile) * (size_t)(n + 1));
        AlbumItem *it = &list[n];
        memset(it, 0, sizeof *it);
        sscanf(stamp, "%4hu%2hhu%2hhu%2hhu%2hhu%2hhu", &it->year, &it->month, &it->day, &it->hour, &it->minute, &it->second);
        it->is_video = video != 0;
        snprintf(s_files[n].thumb, sizeof s_files[n].thumb, "%s", thumb);
        snprintf(s_files[n].file, sizeof s_files[n].file, "%s", file);
        int k;
        for (k = 0; k < gc; k++) if (!strcmp(g[k].name, game)) break;
        if (k == gc) {
            g = realloc(g, sizeof(AlbumGame) * (size_t)(gc + 1));
            memset(&g[gc], 0, sizeof(AlbumGame));
            g[gc].installed = true;
            snprintf(g[gc].name, sizeof g[gc].name, "%s", game);
            char icon[200], ip[300];
            snprintf(icon, sizeof icon, "icon_%s.jpg", game);
            for (char *c = icon; *c; c++) if (*c == ' ') *c = '_';
            snprintf(ip, sizeof ip, "%s/%s", s_dir, icon);
            struct stat st;
            if (!stat(ip, &st)) {
                g[gc].icon_jpg = malloc((size_t)st.st_size);
                read_file(icon, g[gc].icon_jpg, (size_t)st.st_size, &g[gc].icon_size);
            }
            gc++;
        }
        g[k].count++;
        it->game = k;
        // store file index in raw
        memcpy(it->raw, &n, sizeof n);
        char fp[256];
        snprintf(fp, sizeof fp, "%s/%s", s_dir, file);
        struct stat st;
        if (!stat(fp, &st)) it->size = (u64)st.st_size;
        n++;
    }
    fclose(f);
    // sort newest first, keeping raw indices
    for (int i = 1; i < n; i++) {
        AlbumItem t = list[i];
        int j = i - 1;
        #define K(x) (((u64)(x).year << 40) | ((u64)(x).month << 32) | ((u64)(x).day << 24) | ((u64)(x).hour << 16) | ((u64)(x).minute << 8) | (x).second)
        while (j >= 0 && K(list[j]) < K(t)) { list[j + 1] = list[j]; j--; }
        list[j + 1] = t;
    }
    *items = list; *count = n; *games = g; *game_count = gc;
    return true;
}

static int idx_of(const AlbumItem *it) { int i; memcpy(&i, it->raw, sizeof i); return i; }

bool album_thumb(const AlbumItem *it, u8 *buf, size_t cap, size_t *out) {
    pthread_mutex_lock(&s_lock);
    bool ok = read_file(s_files[idx_of(it)].thumb, buf, cap, out);
    pthread_mutex_unlock(&s_lock);
    return ok;
}
bool album_image(const AlbumItem *it, u8 *buf, size_t cap, size_t *out) {
    if (it->is_video) return false;
    pthread_mutex_lock(&s_lock);
    bool ok = read_file(s_files[idx_of(it)].file, buf, cap, out);
    pthread_mutex_unlock(&s_lock);
    return ok;
}

static FILE *s_vid[8];
bool album_video_open(const AlbumItem *it, u64 *handle, u64 *size) {
    char p[256];
    snprintf(p, sizeof p, "%s/%s", s_dir, s_files[idx_of(it)].file);
    for (int i = 0; i < 8; i++) if (!s_vid[i]) {
        s_vid[i] = fopen(p, "rb");
        if (!s_vid[i]) return false;
        fseek(s_vid[i], 0, SEEK_END);
        *size = (u64)ftell(s_vid[i]);
        *handle = (u64)i;
        return true;
    }
    return false;
}
bool album_video_read(u64 h, s64 off, void *buf, size_t size, u64 *actual) {
    memset(buf, 0, size);
    fseek(s_vid[h], (long)off, SEEK_SET);
    fread(buf, 1, size, s_vid[h]);
    *actual = size;
    return true;
}
void album_video_close(u64 h) { fclose(s_vid[h]); s_vid[h] = NULL; }

/* ---------------- misc ---------------- */
static char s_self[512] = "pc_config/NDGallery.nro";
void plat_set_self_path(const char *a) { if (a && a[0]) snprintf(s_self, sizeof s_self, "%s", a); }
const char *plat_self_path(void) { return s_self; }
int g_pc_relaunch;
void plat_relaunch(void) { g_pc_relaunch = 1; }
void plat_cpu_boost(bool on) { (void)on; }
void plat_rand(void *buf, size_t len) {
    FILE *f = fopen("/dev/urandom", "rb");
    if (f) { fread(buf, 1, len, f); fclose(f); }
}

/* ---------------- audio: real-time simulation (no sound) ---------------- */
static pthread_mutex_t s_am = PTHREAD_MUTEX_INITIALIZER;
static u64 s_written, s_played, s_last;
static bool s_aopen;
u64 g_pc_audio_frames_total;

static void a_update(void) {
    u64 now = plat_ms();
    if (s_last) {
        u64 add = (now - s_last) * 48;
        s_played += add;
        if (s_played > s_written) s_played = s_written;
    }
    s_last = now;
}
bool plat_audio_open(void) { s_aopen = true; s_written = s_played = 0; s_last = 0; return true; }
void plat_audio_write(const int16_t *pcm, int frames) {
    (void)pcm;
    for (;;) {
        pthread_mutex_lock(&s_am);
        a_update();
        bool full = s_written - s_played > 6 * 1024;
        if (!full) { s_written += (u64)frames; g_pc_audio_frames_total += (u64)frames; }
        pthread_mutex_unlock(&s_am);
        if (!full) return;
        usleep(2000);
    }
}
u64 plat_audio_played(void) {
    pthread_mutex_lock(&s_am);
    a_update();
    u64 v = s_played;
    pthread_mutex_unlock(&s_am);
    return v;
}
void plat_audio_flush(void) { pthread_mutex_lock(&s_am); s_written = s_played = 0; s_last = 0; pthread_mutex_unlock(&s_am); }
void plat_audio_close(void) { s_aopen = false; }
bool plat_is_applet_mode(void) { return getenv("NXG_APPLET") != NULL; }
bool plat_clock(int *h, int *m) {
    if (getenv("NXG_FAKE_TIME")) { *h = 15; *m = 43; return true; }
    time_t t = time(NULL); struct tm tm; localtime_r(&t, &tm); *h = tm.tm_hour; *m = tm.tm_min; return true;
}
bool plat_battery(int *p, bool *c) { *p = 76; *c = false; return true; }
u64 g_pc_launched;
int plat_launch_game(u64 app_id) {
    if (getenv("NXG_APPLET")) return 1;
    g_pc_launched = app_id ? app_id : 1;
    fprintf(stderr, "launch game %016llx\n", (unsigned long long)app_id);
    return 0;
}

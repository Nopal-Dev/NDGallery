// NDGallery - album access on the Switch (caps:a + ns)
#include <switch.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <pthread.h>
#include "../common.h"
#include "../settings.h"

static pthread_mutex_t s_lock = PTHREAD_MUTEX_INITIALIZER;
static bool s_caps, s_ns;
static AlbumItem *s_items;
static AlbumGame *s_games;

_Static_assert(sizeof(CapsAlbumFileId) <= 32, "file id too big");

bool album_init(void) {
    s_caps = R_SUCCEEDED(capsaInitialize());
    s_ns = R_SUCCEEDED(nsInitialize());
    return s_caps;
}

void album_exit(void) {
    if (s_ns) nsExit();
    if (s_caps) capsaExit();
}

static int cmp_items(const void *a, const void *b) {
    const AlbumItem *x = a, *y = b;
    #define K(i) (((u64)(i)->year << 40) | ((u64)(i)->month << 32) | ((u64)(i)->day << 24) | ((u64)(i)->hour << 16) | ((u64)(i)->minute << 8) | (u64)(i)->second)
    u64 kx = K(x), ky = K(y);
    if (kx != ky) return kx > ky ? -1 : 1;
    return (int)y->sub - (int)x->sub;
    #undef K
}

static void game_info(AlbumGame *g) {
    g->icon_jpg = NULL;
    g->icon_size = 0;
    snprintf(g->name, sizeof g->name, "%016llX", (unsigned long long)g->app_id);
    if ((g->app_id >> 32) == 0x01000000ULL) {
        // system applets (HOME Menu, settings, album...)
        snprintf(g->name, sizeof g->name, "%s", T(S_SYSTEM));
        return;
    }
    if (!s_ns) return;
    NsApplicationControlData *buf = malloc(sizeof(NsApplicationControlData));
    if (!buf) return;
    u64 actual = 0;
    if (R_SUCCEEDED(nsGetApplicationControlData(NsApplicationControlSource_Storage, g->app_id, buf, sizeof(*buf), &actual)) &&
        actual >= sizeof(NacpStruct)) {
        g->installed = true;
        NacpLanguageEntry *le = NULL;
        if (R_SUCCEEDED(nacpGetLanguageEntry(&buf->nacp, &le)) && le && le->name[0])
            { size_t l = strnlen(le->name, sizeof le->name); if (l >= sizeof g->name) l = sizeof g->name - 1; memcpy(g->name, le->name, l); g->name[l] = 0; }
        size_t isz = actual - sizeof(NacpStruct);
        if (isz > 0 && isz <= sizeof(buf->icon)) {
            g->icon_jpg = malloc(isz);
            if (g->icon_jpg) { memcpy(g->icon_jpg, buf->icon, isz); g->icon_size = isz; }
        }
    }
    free(buf);
}

bool album_scan(AlbumItem **items, int *count, AlbumGame **games, int *game_count) {
    *items = NULL; *count = 0; *games = NULL; *game_count = 0;
    if (!s_caps) return false;
    pthread_mutex_lock(&s_lock);
    int total = 0, cap = 0;
    AlbumItem *list = NULL;
    bool any = false;
    for (int st = 0; st < 2; st++) {
        CapsAlbumStorage storage = st == 0 ? CapsAlbumStorage_Nand : CapsAlbumStorage_Sd;
        bool mounted = true;
        // if the query itself fails we still try to read the list
        if (R_SUCCEEDED(capsaIsAlbumMounted(storage, &mounted)) && !mounted) continue;
        u64 n = 0;
        if (R_FAILED(capsaGetAlbumFileCount(storage, &n))) continue;
        any = true;
        if (!n) continue;
        CapsAlbumEntry *e = malloc(sizeof(CapsAlbumEntry) * n);
        if (!e) continue;
        u64 got = 0;
        if (R_SUCCEEDED(capsaGetAlbumFileList(storage, &got, e, n))) {
            if (total + (int)got > cap) { cap = total + (int)got; list = realloc(list, sizeof(AlbumItem) * (size_t)cap); }
            for (u64 i = 0; i < got; i++) {
                AlbumItem *it = &list[total++];
                memset(it, 0, sizeof *it);
                memcpy(it->raw, &e[i].file_id, sizeof(CapsAlbumFileId));
                it->app_id = e[i].file_id.application_id;
                it->size = e[i].size;
                it->year = e[i].file_id.datetime.year;
                it->month = e[i].file_id.datetime.month;
                it->day = e[i].file_id.datetime.day;
                it->hour = e[i].file_id.datetime.hour;
                it->minute = e[i].file_id.datetime.minute;
                it->second = e[i].file_id.datetime.second;
                it->sub = e[i].file_id.datetime.id;
                it->is_video = e[i].file_id.content == CapsAlbumFileContents_Movie || e[i].file_id.content == CapsAlbumFileContents_ExtraMovie;
                it->game = -1;
            }
        }
        free(e);
    }
    if (total) qsort(list, (size_t)total, sizeof(AlbumItem), cmp_items);
    // games
    AlbumGame *g = NULL;
    int gc = 0;
    for (int i = 0; i < total; i++) {
        int k;
        for (k = 0; k < gc; k++) if (g[k].app_id == list[i].app_id) break;
        if (k == gc) {
            g = realloc(g, sizeof(AlbumGame) * (size_t)(gc + 1));
            memset(&g[gc], 0, sizeof(AlbumGame));
            g[gc].app_id = list[i].app_id;
            game_info(&g[gc]);
            gc++;
        }
        g[k].count++;
        list[i].game = k;
    }
    s_items = list;
    s_games = g;
    *items = list; *count = total; *games = g; *game_count = gc;
    pthread_mutex_unlock(&s_lock);
    return any;
}

bool album_thumb(const AlbumItem *it, u8 *buf, size_t cap, size_t *out) {
    pthread_mutex_lock(&s_lock);
    u64 sz = 0;
    Result rc = capsaLoadAlbumFileThumbnail((const CapsAlbumFileId *)it->raw, &sz, buf, cap);
    pthread_mutex_unlock(&s_lock);
    *out = (size_t)sz;
    return R_SUCCEEDED(rc) && sz > 0;
}

bool album_image(const AlbumItem *it, u8 *buf, size_t cap, size_t *out) {
    pthread_mutex_lock(&s_lock);
    u64 sz = 0;
    Result rc = capsaLoadAlbumFile((const CapsAlbumFileId *)it->raw, &sz, buf, cap);
    pthread_mutex_unlock(&s_lock);
    *out = (size_t)sz;
    return R_SUCCEEDED(rc) && sz > 0;
}

bool album_video_open(const AlbumItem *it, u64 *handle, u64 *size) {
    pthread_mutex_lock(&s_lock);
    Result rc = capsaOpenAlbumMovieStream(handle, (const CapsAlbumFileId *)it->raw);
    if (R_SUCCEEDED(rc)) {
        rc = capsaGetAlbumMovieStreamSize(*handle, size);
        if (R_FAILED(rc)) capsaCloseAlbumMovieStream(*handle);
    }
    pthread_mutex_unlock(&s_lock);
    return R_SUCCEEDED(rc);
}

bool album_video_read(u64 handle, s64 offset, void *buf, size_t size, u64 *actual) {
    pthread_mutex_lock(&s_lock);
    Result rc = capsaReadMovieDataFromAlbumMovieReadStream(handle, offset, buf, size, actual);
    pthread_mutex_unlock(&s_lock);
    return R_SUCCEEDED(rc);
}

void album_video_close(u64 handle) {
    pthread_mutex_lock(&s_lock);
    capsaCloseAlbumMovieStream(handle);
    pthread_mutex_unlock(&s_lock);
}

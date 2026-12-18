// NXGallery - application logic and screens
#include "app.h"
#include "settings.h"
#include "qrcodegen.h"
#include "player.h"
#include "updater.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <strings.h>
#include <sys/stat.h>

AlbumItem *g_items;
int        g_item_count;
AlbumGame *g_games;
int        g_game_count;
int        g_sel[MAX_SEL];
int        g_sel_count;

typedef enum { SCR_GALLERY, SCR_GAMES, SCR_VIEWER, SCR_SHARE, SCR_SETTINGS } Screen;

/* ---------------- layout constants ---------------- */
#define TOP_H     84
#define BOTTOM_H  56
#define MARGIN    40
#define GAP       14
#define HEADER_H  56

/* ---------------- state ---------------- */
static Screen s_screen = SCR_GALLERY;
static Screen s_back_to = SCR_GALLERY;
static int    s_tab;            // 0 all, 1 screenshots, 2 videos, 3 games
static int    s_game_filter = -1;
static bool   s_scanned, s_scan_ok;
static bool   s_dirty = true;

static int   *s_view;           // indices into g_items
static int    s_view_count;
static int    s_loaded;         // how many of the view are loaded into the grid
static int    s_focus;
static float  s_scroll, s_scroll_target;
static bool   s_select_mode;
static bool  *s_picked;

typedef struct { int type; int y, h; int first, count; int year, month, day; } Row; // type 0 header, 1 items, 2 footer
static Row   *s_rows;
static int    s_row_count;
static int   *s_row_of;          // view index -> row
static int    s_content_h;

static int    s_games_focus;
static float  s_games_scroll;
static int   *s_game_order;
static Image *s_game_icons;
static bool  *s_game_icon_tried;

// viewer
static int    s_vfocus;          // view index
static Image  s_full;
static int    s_full_for = -1;
static bool   s_full_failed;
static float  s_zoom = 1;
static bool   s_pinch;
static float  s_pinch_d0, s_pinch_z0;
static int    s_drag_x, s_drag_y, s_touch_y0v;
static bool   s_vmoved;
static u64    s_last_tap;
static int    s_last_tap_x, s_last_tap_y;
static float  s_panx, s_pany;
static bool   s_full_pending;

// share
static char   s_url[128];
static bool   s_share_ok, s_share_nonet;
static u8     s_qr[qrcodegen_BUFFER_LEN_MAX];
static int    s_last_sent = -1;

// settings
static int    s_set_focus;
static u64    s_toast_until;
static char   s_toast[96];

// touch
static int    s_touch_x0, s_touch_y0, s_touch_lasty;
static bool   s_touch_moved;

static void player_stop(void);
static UpdState s_upd_last_state = UPD_IDLE;
static u64 s_upd_last_done;
static int upd_dialog_input(const Input *in);
static void draw_update_dialog(Canvas *c, Theme *t);

/* ---------------- thumbnail cache ---------------- */
#define CACHE_N 160
typedef struct { int item; Image img; u64 used; bool failed; } Thumb;
static Thumb  s_cache[CACHE_N];
static u8    *s_jpg;
#define JPG_CAP (4 * 1024 * 1024)
static u64    s_tick;

static Thumb *thumb_find(int item) {
    for (int i = 0; i < CACHE_N; i++)
        if (s_cache[i].item == item && (s_cache[i].img.px || s_cache[i].failed)) { s_cache[i].used = ++s_tick; return &s_cache[i]; }
    return NULL;
}

static void thumb_load(int item) {
    int victim = 0;
    for (int i = 0; i < CACHE_N; i++) {
        if (!s_cache[i].img.px && !s_cache[i].failed) { victim = i; break; }
        if (s_cache[i].used < s_cache[victim].used) victim = i;
    }
    Thumb *t = &s_cache[victim];
    image_free(&t->img);
    t->failed = false;
    t->item = item;
    t->used = ++s_tick;
    size_t sz = 0;
    if (!album_thumb(&g_items[item], s_jpg, JPG_CAP, &sz) || !image_from_jpeg(&t->img, s_jpg, sz)) t->failed = true;
}

/* ---------------- helpers ---------------- */
const char *game_name_of(const AlbumItem *it) {
    if (it->game >= 0 && it->game < g_game_count) return g_games[it->game].name;
    return T(S_UNKNOWN_GAME);
}

void download_name(const AlbumItem *it, char *out, size_t len) {
    char g[96];
    size_t n = 0;
    const char *s = game_name_of(it);
    bool us = false;
    for (; *s && n < sizeof g - 1; s++) {
        unsigned char ch = (unsigned char)*s;
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) { g[n++] = (char)ch; us = false; }
        else if (ch < 0x80 && !us && n > 0) { g[n++] = '_'; us = true; }
    }
    while (n > 0 && g[n - 1] == '_') n--;
    g[n] = 0;
    char date[48];
    snprintf(date, sizeof date, "%04d-%02d-%02d_%02d-%02d-%02d", it->year, it->month, it->day, it->hour, it->minute, it->second);
    char sub[8] = "";
    if (it->sub) snprintf(sub, sizeof sub, "-%d", it->sub);
    const char *ext = it->is_video ? "mp4" : "jpg";
    if (g_set.name_style == 0) snprintf(out, len, "%s_%s%s.%s", n ? g : "Switch", date, sub, ext);
    else snprintf(out, len, "%s%s.%s", date, sub, ext);
}

static int cols(void) { return g_set.columns < 3 ? 3 : (g_set.columns > 6 ? 6 : g_set.columns); }
static int cell_w(void) { return (SCREEN_W - 2 * MARGIN - (cols() - 1) * GAP) / cols(); }
static int cell_h(void) { return cell_w() * 9 / 16; }

static void toast(const char *msg) {
    snprintf(s_toast, sizeof s_toast, "%s", msg);
    s_toast_until = plat_ms() + 1800;
    s_dirty = true;
}

/* ---------------- view building ---------------- */
static void build_rows(void) {
    free(s_rows);
    int c = cols();
    int max_rows = s_loaded * 2 + 4;
    s_rows = calloc((size_t)max_rows, sizeof(Row));
    s_row_count = 0;
    int y = 16;
    int i = 0;
    while (i < s_loaded) {
        const AlbumItem *it = &g_items[s_view[i]];
        if (g_set.group_by_day) {
            Row *h = &s_rows[s_row_count++];
            h->type = 0; h->y = y; h->h = HEADER_H; h->year = it->year; h->month = it->month; h->day = it->day;
            y += HEADER_H;
        }
        // items of this day (or all) in rows of c
        int j = i;
        while (j < s_loaded) {
            const AlbumItem *b = &g_items[s_view[j]];
            if (g_set.group_by_day && (b->year != it->year || b->month != it->month || b->day != it->day)) break;
            j++;
        }
        for (int k = i; k < j; k += c) {
            Row *r = &s_rows[s_row_count++];
            r->type = 1; r->y = y; r->h = cell_h() + GAP; r->first = k; r->count = (j - k) < c ? (j - k) : c;
            for (int m = k; m < k + r->count; m++) s_row_of[m] = s_row_count - 1;
            y += r->h;
        }
        i = j;
    }
    if (s_loaded < s_view_count) {
        Row *r = &s_rows[s_row_count++];
        r->type = 2; r->y = y; r->h = 80;
        y += 80;
    }
    s_content_h = y + 24;
}

static void rebuild_view(bool keep_focus) {
    int old_item = (keep_focus && s_focus < s_view_count && s_view) ? s_view[s_focus] : -1;
    free(s_view);
    free(s_row_of);
    s_view = malloc(sizeof(int) * (size_t)(g_item_count + 1));
    s_row_of = malloc(sizeof(int) * (size_t)(g_item_count + 1));
    s_view_count = 0;
    for (int k = 0; k < g_item_count; k++) {
        int i = g_set.sort_oldest ? (g_item_count - 1 - k) : k;
        const AlbumItem *it = &g_items[i];
        if (s_tab == 1 && it->is_video) continue;
        if (s_tab == 2 && !it->is_video) continue;
        if (s_game_filter >= 0 && it->game != s_game_filter) continue;
        s_view[s_view_count++] = i;
    }
    s_loaded = s_view_count < g_set.initial_items ? s_view_count : g_set.initial_items;
    s_focus = 0;
    if (old_item >= 0) {
        for (int k = 0; k < s_view_count; k++) if (s_view[k] == old_item) {
            s_focus = k;
            while (s_loaded < s_view_count && s_loaded <= k) s_loaded += g_set.initial_items;
            if (s_loaded > s_view_count) s_loaded = s_view_count;
            break;
        }
    } else {
        s_scroll = s_scroll_target = 0;
    }
    build_rows();
    s_dirty = true;
}

static void load_more_if_needed(void) {
    if (s_loaded >= s_view_count) return;
    if (s_focus >= s_loaded - cols()) {
        s_loaded += g_set.initial_items;
        if (s_loaded > s_view_count) s_loaded = s_view_count;
        build_rows();
    }
}

static void ensure_focus_visible(void) {
    if (!s_view_count) return;
    Row *r = &s_rows[s_row_of[s_focus]];
    int view_h = SCREEN_H - TOP_H - BOTTOM_H;
    int top = r->y - 16;
    // include the day header above the first row of a day
    int ri = s_row_of[s_focus];
    if (ri > 0 && s_rows[ri - 1].type == 0) top = s_rows[ri - 1].y - 8;
    int bottom = r->y + r->h + 16;
    if (top < s_scroll_target) s_scroll_target = (float)top;
    if (bottom > s_scroll_target + view_h) s_scroll_target = (float)(bottom - view_h);
    if (s_scroll_target < 0) s_scroll_target = 0;
}

static void update_selection_list(void) {
    g_sel_count = 0;
    for (int i = 0; i < g_item_count && g_sel_count < MAX_SEL; i++) if (s_picked[i]) g_sel[g_sel_count++] = i;
}

/* ---------------- init ---------------- */
static int cmp_game(const void *a, const void *b) {
    const AlbumGame *ga = &g_games[*(const int *)a], *gb = &g_games[*(const int *)b];
    return strcasecmp(ga->name, gb->name);
}

bool app_init(void) {
    settings_load();
    s_jpg = malloc(JPG_CAP);
    for (int i = 0; i < CACHE_N; i++) s_cache[i].item = -1;
    return s_jpg != NULL;
}

/* ---------------- remember where the user was ---------------- */
static void state_path(char *out, size_t len) { snprintf(out, len, "%s/state.ini", plat_config_dir()); }

static void save_state(void) {
    if (!s_scanned) return;
    char p[256];
    state_path(p, sizeof p);
    mkdir(plat_config_dir(), 0777);
    FILE *f = fopen(p, "w");
    if (!f) return;
    fprintf(f, "tab=%d\nscreen=%d\n", s_tab, (s_screen == SCR_GAMES || (s_screen != SCR_GALLERY && s_tab == 3)) ? 1 : 0);
    if (s_game_filter >= 0 && s_game_filter < g_game_count) fprintf(f, "game=%016llx\n", (unsigned long long)g_games[s_game_filter].app_id);
    if (g_game_count && s_games_focus >= 0 && s_games_focus < g_game_count)
        fprintf(f, "games_focus=%016llx\n", (unsigned long long)g_games[s_game_order[s_games_focus]].app_id);
    int fi = (s_screen == SCR_VIEWER) ? s_vfocus : s_focus;
    if (s_view_count && fi >= 0 && fi < s_view_count) {
        const AlbumItem *it = &g_items[s_view[fi]];
        fprintf(f, "item=%016llx-%04d%02d%02d%02d%02d%02d-%d\n", (unsigned long long)it->app_id, it->year, it->month, it->day,
                it->hour, it->minute, it->second, it->sub);
    }
    fprintf(f, "scroll=%d\n", (int)s_scroll_target);
    fclose(f);
}

static int find_game(u64 app_id) {
    for (int i = 0; i < g_game_count; i++) if (g_games[i].app_id == app_id) return i;
    return -1;
}

static void restore_state(void) {
    char p[256];
    state_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f) return;
    int tab = 0, screen = 0, scroll = 0;
    unsigned long long game = 0, gfocus = 0, iapp = 0;
    int y = 0, mo = 0, d = 0, h = 0, mi = 0, se = 0, sub = 0;
    bool have_game = false, have_gfocus = false, have_item = false;
    char line[160];
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, "tab=%d", &tab) == 1) continue;
        if (sscanf(line, "screen=%d", &screen) == 1) continue;
        if (sscanf(line, "scroll=%d", &scroll) == 1) continue;
        if (sscanf(line, "games_focus=%llx", &gfocus) == 1) { have_gfocus = true; continue; }
        if (sscanf(line, "game=%llx", &game) == 1) { have_game = true; continue; }
        if (sscanf(line, "item=%llx-%4d%2d%2d%2d%2d%2d-%d", &iapp, &y, &mo, &d, &h, &mi, &se, &sub) == 8) have_item = true;
    }
    fclose(f);
    if (tab < 0 || tab > 3) tab = 0;
    if (have_gfocus) {
        int gi = find_game((u64)gfocus);
        for (int i = 0; i < g_game_count; i++) if (s_game_order[i] == gi) s_games_focus = i;
    }
    if (screen == 1 && !have_game) { s_tab = 3; s_screen = SCR_GAMES; return; }
    s_tab = tab == 3 ? 0 : tab;
    s_game_filter = have_game ? find_game((u64)game) : -1;
    rebuild_view(false);
    if (!have_item) return;
    for (int k = 0; k < s_view_count; k++) {
        const AlbumItem *it = &g_items[s_view[k]];
        if (it->app_id == (u64)iapp && it->year == y && it->month == mo && it->day == d && it->hour == h &&
            it->minute == mi && it->second == se && it->sub == sub) {
            while (s_loaded <= k && s_loaded < s_view_count) s_loaded += g_set.initial_items;
            if (s_loaded > s_view_count) s_loaded = s_view_count;
            build_rows();
            s_focus = k;
            float maxs = (float)(s_content_h - (SCREEN_H - TOP_H - BOTTOM_H));
            s_scroll_target = (float)scroll;
            if (s_scroll_target > maxs) s_scroll_target = maxs > 0 ? maxs : 0;
            if (s_scroll_target < 0) s_scroll_target = 0;
            ensure_focus_visible();
            s_scroll = s_scroll_target;
            break;
        }
    }
}

static void do_scan(void) {
    s_scan_ok = album_scan(&g_items, &g_item_count, &g_games, &g_game_count);
    s_scanned = true;
    s_picked = calloc((size_t)g_item_count + 1, 1);
    s_game_order = malloc(sizeof(int) * (size_t)(g_game_count + 1));
    s_game_icons = calloc((size_t)g_game_count + 1, sizeof(Image));
    s_game_icon_tried = calloc((size_t)g_game_count + 1, 1);
    for (int i = 0; i < g_game_count; i++) s_game_order[i] = i;
    qsort(s_game_order, (size_t)g_game_count, sizeof(int), cmp_game);
    rebuild_view(false);
    restore_state();
    if (g_set.auto_update) updater_check();
}

void app_exit(void) {
    save_state();
    player_stop();
    server_stop();
    for (int i = 0; i < CACHE_N; i++) image_free(&s_cache[i].img);
    image_free(&s_full);
    settings_save();
}

/* ---------------- input per screen ---------------- */
static void open_viewer(int view_idx) {
    s_vfocus = view_idx;
    s_zoom = 1;
    s_panx = s_pany = 0;
    s_full_pending = true;
    s_back_to = s_screen;
    s_screen = SCR_VIEWER;
    s_dirty = true;
}

static void open_share(void) {
    update_selection_list();
    s_back_to = s_screen;
    s_screen = SCR_SHARE;
    s_share_ok = false;
    s_share_nonet = false;
    char ip[64];
    if (!plat_get_ip(ip, sizeof ip)) { s_share_nonet = true; s_dirty = true; return; }
    int port = 0;
    if (server_start(&port)) {
        if (g_set.share_pin) snprintf(s_url, sizeof s_url, "http://%s:%d/?k=%s", ip, port, server_pin());
        else snprintf(s_url, sizeof s_url, "http://%s:%d/", ip, port);
        u8 tmp[qrcodegen_BUFFER_LEN_MAX];
        s_share_ok = qrcodegen_encodeText(s_url, tmp, s_qr, qrcodegen_Ecc_MEDIUM, 1, 15, qrcodegen_Mask_AUTO, true);
    }
    s_last_sent = -1;
    s_dirty = true;
}

static void set_tab(int t) {
    if (t < 0) t = 3;
    if (t > 3) t = 0;
    s_tab = t;
    s_game_filter = -1;
    s_select_mode = false;
    if (t == 3) { s_screen = SCR_GAMES; }
    else { s_screen = SCR_GALLERY; rebuild_view(false); }
    s_dirty = true;
}

static int hit_cell(int tx, int ty) {
    if (ty < TOP_H || ty > SCREEN_H - BOTTOM_H) return -1;
    int cy = ty - TOP_H + (int)s_scroll;
    for (int r = 0; r < s_row_count; r++) {
        Row *row = &s_rows[r];
        if (row->type != 1 || cy < row->y || cy >= row->y + cell_h()) continue;
        for (int k = 0; k < row->count; k++) {
            int x = MARGIN + k * (cell_w() + GAP);
            if (tx >= x && tx < x + cell_w()) return row->first + k;
        }
    }
    return -1;
}

static int hit_tab(int tx, int ty);

static void gallery_input(const Input *in) {
    u32 d = in->down;
    int c = cols();
    if (d & BTN_L) { set_tab(s_tab - 1); return; }
    if (d & BTN_R) { set_tab(s_tab + 1); return; }
    if (d & BTN_MINUS) { s_back_to = s_screen; s_screen = SCR_SETTINGS; s_set_focus = 0; s_dirty = true; return; }
    if (d & BTN_B) {
        if (s_select_mode) { s_select_mode = false; memset(s_picked, 0, (size_t)g_item_count); s_dirty = true; }
        else if (s_game_filter >= 0) { s_game_filter = -1; s_tab = 3; s_screen = SCR_GAMES; s_dirty = true; }
        return;
    }
    if (d & BTN_Y) {
        s_select_mode = !s_select_mode;
        if (!s_select_mode) memset(s_picked, 0, (size_t)g_item_count);
        s_dirty = true;
    }
    if (d & BTN_X) { if (g_item_count) open_share(); return; }
    if (!s_view_count) return;

    int f = s_focus;
    if (d & BTN_LEFT) f--;
    if (d & BTN_RIGHT) f++;
    if (d & (BTN_UP | BTN_DOWN)) {
        int ri = s_row_of[f];
        int col = f - s_rows[ri].first;
        int dir = (d & BTN_UP) ? -1 : 1;
        int rj = ri + dir;
        while (rj >= 0 && rj < s_row_count && s_rows[rj].type != 1) rj += dir;
        if (rj >= 0 && rj < s_row_count) {
            Row *r = &s_rows[rj];
            f = r->first + (col < r->count ? col : r->count - 1);
        } else if (dir > 0) {
            f = s_loaded - 1;
        } else {
            f = 0;
        }
    }
    // right stick / RS buttons scroll by a page
    if (d & BTN_RS_DOWN) f += c * 3;
    if (d & BTN_RS_UP) f -= c * 3;
    if (f < 0) f = 0;
    if (f > s_loaded - 1) f = s_loaded - 1;
    if (f != s_focus) { s_focus = f; load_more_if_needed(); ensure_focus_visible(); s_dirty = true; }

    if (d & BTN_A) {
        int item = s_view[s_focus];
        if (s_select_mode) { s_picked[item] = !s_picked[item]; s_dirty = true; }
        else open_viewer(s_focus);
    }

    // touch: drag to scroll, tap to open
    if (in->touch_start) { s_touch_x0 = in->tx; s_touch_y0 = s_touch_lasty = in->ty; s_touch_moved = false; }
    if (in->touching) {
        int dy = in->ty - s_touch_lasty;
        if (abs(in->ty - s_touch_y0) > 12) s_touch_moved = true;
        if (s_touch_moved && dy) {
            s_scroll_target -= dy;
            s_scroll = s_scroll_target;
            float maxs = (float)(s_content_h - (SCREEN_H - TOP_H - BOTTOM_H));
            if (s_scroll_target > maxs) {
                s_scroll_target = s_scroll = maxs > 0 ? maxs : 0;
                if (s_loaded < s_view_count) { s_loaded += g_set.initial_items; if (s_loaded > s_view_count) s_loaded = s_view_count; build_rows(); }
            }
            if (s_scroll_target < 0) s_scroll_target = s_scroll = 0;
            s_dirty = true;
        }
        s_touch_lasty = in->ty;
    }
    if (in->touch_end && !s_touch_moved) {
        int t = hit_tab(s_touch_x0, s_touch_y0);
        if (t >= 0) { set_tab(t); return; }
        int hit = hit_cell(s_touch_x0, s_touch_y0);
        if (hit >= 0) {
            s_focus = hit;
            int item = s_view[hit];
            if (s_select_mode) s_picked[item] = !s_picked[item];
            else open_viewer(hit);
            s_dirty = true;
        }
    }
}

static void games_input(const Input *in) {
    u32 d = in->down;
    if (d & BTN_L) { set_tab(2); return; }
    if (d & BTN_R) { set_tab(0); return; }
    if (d & BTN_MINUS) { s_back_to = s_screen; s_screen = SCR_SETTINGS; s_set_focus = 0; s_dirty = true; return; }
    if (!g_game_count) return;
    int f = s_games_focus;
    if (d & BTN_LEFT) f--;
    if (d & BTN_RIGHT) f++;
    if (d & BTN_UP) f -= 2;
    if (d & BTN_DOWN) f += 2;
    if (f < 0) f = 0;
    if (f >= g_game_count) f = g_game_count - 1;
    if (f != s_games_focus) { s_games_focus = f; s_dirty = true; }
    bool open = (d & BTN_A) != 0;
    if (in->touch_end) {
        int t = hit_tab(in->tx, in->ty);
        if (t >= 0) { set_tab(t); return; }
        int cw = (SCREEN_W - 2 * MARGIN - GAP) / 2;
        int y = in->ty - TOP_H - 16 + (int)s_games_scroll;
        int col = (in->tx - MARGIN) / (cw + GAP);
        int row = y / (96 + GAP);
        int idx = row * 2 + col;
        if (in->ty > TOP_H && in->ty < SCREEN_H - BOTTOM_H && col >= 0 && col < 2 && idx >= 0 && idx < g_game_count) { s_games_focus = idx; open = true; }
    }
    if (open) {
        s_game_filter = s_game_order[s_games_focus];
        s_tab = 0;
        s_screen = SCR_GALLERY;
        rebuild_view(false);
    }
}

static Player *s_player;
static int     s_player_item = -1;
static u64     s_osd_until;
static bool    s_show_stats;
static u64     s_applet_tip_until;

#ifdef NXGALLERY_PC
double pc_player_pos(void);
#endif
static void player_stop(void) {
    if (s_player) { player_close(s_player); s_player = NULL; }
    s_player_item = -1;
}

// opens the player when the viewer shows a clip
static void player_sync(void) {
    if (s_screen != SCR_VIEWER || !s_view_count) { player_stop(); return; }
    int item = s_view[s_vfocus];
    if (!g_items[item].is_video) { player_stop(); return; }
    if (s_player_item == item) return;
    player_stop();
    s_player = player_open(&g_items[item]);
    s_player_item = item;
    s_osd_until = plat_ms() + 3000;
    static bool tip_shown;
    if (plat_is_applet_mode() && !tip_shown) { tip_shown = true; s_applet_tip_until = plat_ms() + 7000; }
}

static void open_play_dialog(int gi);
static bool game_launchable(int gi);
static int play_dialog_input(const Input *in);
static void draw_play_dialog(Canvas *c, Theme *t);

static void clamp_pan(void) {
    float lim = 0.5f - 0.5f / s_zoom;
    if (lim < 0) lim = 0;
    if (s_panx > lim) s_panx = lim;
    if (s_panx < -lim) s_panx = -lim;
    if (s_pany > lim) s_pany = lim;
    if (s_pany < -lim) s_pany = -lim;
}

static void viewer_input(const Input *in) {
    u32 d = in->down;
    bool is_vid = g_items[s_view[s_vfocus]].is_video;
    if (d || in->touch_start) s_osd_until = plat_ms() + 3000;
    // touch bookkeeping
    if (in->touch_start) {
        s_touch_x0 = s_drag_x = in->tx;
        s_touch_y0v = s_drag_y = in->ty;
        s_vmoved = false;
        s_pinch = false;
    }
    if (in->touching && (abs(in->tx - s_touch_x0) > 14 || abs(in->ty - s_touch_y0v) > 14)) s_vmoved = true;

    if (is_vid && s_player) {
        if (d & BTN_A) player_toggle_pause(s_player);
        if (d & BTN_Y) s_show_stats = !s_show_stats;
        if (d & BTN_LEFT) player_seek(s_player, player_position(s_player) - 5);
        if (d & BTN_RIGHT) player_seek(s_player, player_position(s_player) + 5);
        if (in->touch_end && !s_vmoved && in->ty > 120 && in->ty < SCREEN_H - 120) player_toggle_pause(s_player);
        d &= ~(BTN_LEFT | BTN_RIGHT);
    }
    if (d & BTN_PLUS) { open_play_dialog(g_items[s_view[s_vfocus]].game); return; }
    if (d & BTN_B) { player_stop(); s_screen = s_back_to; image_free(&s_full); s_full_for = -1; s_focus = s_vfocus; ensure_focus_visible(); s_dirty = true; return; }
    if (d & BTN_X) {
        int item = s_view[s_vfocus];
        player_stop();
        if (!g_sel_count) { s_picked[item] = true; }
        open_share();
        s_back_to = SCR_VIEWER;
        return;
    }
    int nv = s_vfocus;
    if (d & (BTN_LEFT | BTN_L)) nv--;
    if (d & (BTN_RIGHT | BTN_R)) nv++;

    if (!is_vid) {
        // two fingers: pinch to zoom
        if (in->touching && in->touch_count >= 2) {
            float dx = (float)(in->tx2 - in->tx), dy = (float)(in->ty2 - in->ty);
            float dist = sqrtf(dx * dx + dy * dy);
            if (!s_pinch) { s_pinch = true; s_pinch_d0 = dist > 1 ? dist : 1; s_pinch_z0 = s_zoom; }
            float z = s_pinch_z0 * dist / s_pinch_d0;
            if (z < 1) z = 1;
            if (z > 4) z = 4;
            if (fabsf(z - s_zoom) > 0.001f) { s_zoom = z; clamp_pan(); s_dirty = true; }
            s_vmoved = true;
            s_drag_x = in->tx;
            s_drag_y = in->ty;
        } else if (in->touching) {
            // one finger: drag to move around a zoomed photo
            if (s_zoom > 1.01f && s_vmoved) {
                s_panx -= (in->tx - s_drag_x) / (SCREEN_W * s_zoom);
                s_pany -= (in->ty - s_drag_y) / (SCREEN_H * s_zoom);
                clamp_pan();
                s_dirty = true;
            }
            s_drag_x = in->tx;
            s_drag_y = in->ty;
        }
    }
    if (in->touch_end) {
        int dx = in->tx - s_touch_x0, dy = in->ty - s_touch_y0v;
        if (!s_pinch && s_zoom <= 1.01f && abs(dx) > 80 && abs(dx) > abs(dy)) {
            nv += dx < 0 ? 1 : -1;               // swipe to the next / previous item
        } else if (!s_pinch && !s_vmoved && !is_vid) {
            u64 now = plat_ms();
            if (now - s_last_tap < 350 && abs(in->tx - s_last_tap_x) < 60 && abs(in->ty - s_last_tap_y) < 60) {
                // double tap: zoom in on that spot, or back out
                if (s_zoom > 1.01f) { s_zoom = 1; s_panx = s_pany = 0; }
                else {
                    s_zoom = 2.5f;
                    s_panx = (float)in->tx / SCREEN_W - 0.5f;
                    s_pany = (float)in->ty / SCREEN_H - 0.5f;
                    clamp_pan();
                }
                s_last_tap = 0;
                s_dirty = true;
            } else {
                s_last_tap = now;
                s_last_tap_x = in->tx;
                s_last_tap_y = in->ty;
            }
        }
        s_pinch = false;
    }

    if (nv >= 0 && nv < s_view_count && nv != s_vfocus) {
        s_vfocus = nv;
        if (s_vfocus >= s_loaded) { s_loaded = s_vfocus + 1; build_rows(); }
        s_zoom = 1; s_panx = s_pany = 0; s_full_pending = true; s_dirty = true;
    }
    bool vid = g_items[s_view[s_vfocus]].is_video;
    if (d & BTN_ZR && s_zoom < 4 && !vid) { s_zoom = s_zoom * 2 > 4 ? 4 : s_zoom * 2; s_dirty = true; }
    if (d & BTN_ZL && s_zoom > 1.01f) { s_zoom /= 2; if (s_zoom < 1.01f) { s_zoom = 1; s_panx = s_pany = 0; } clamp_pan(); s_dirty = true; }
    if (s_zoom > 1.01f && (fabsf(in->lx) > 0.15f || fabsf(in->ly) > 0.15f)) {
        s_panx += in->lx * 0.02f / s_zoom;
        s_pany -= in->ly * 0.02f / s_zoom;
        clamp_pan();
        s_dirty = true;
    }
}

static void share_input(const Input *in) {
    if (in->down & BTN_B) {
        server_stop();
        s_screen = s_back_to == SCR_VIEWER ? SCR_VIEWER : (s_tab == 3 ? SCR_GAMES : SCR_GALLERY);
        s_dirty = true;
    }
    if (server_running() && server_files_sent() != s_last_sent) { s_last_sent = server_files_sent(); s_dirty = true; }
}

enum { SET_LANG, SET_THEME, SET_ACCENT, SET_INITIAL, SET_COLUMNS, SET_SORT, SET_GROUP, SET_PIN, SET_NAMES, SET_UPDATES, SET_CHECK, SET_RESET, SET_COUNT };
static bool s_upd_dismissed, s_upd_manual;

static void settings_change(int row, int dir) {
    switch (row) {
    case SET_LANG: g_set.lang = !g_set.lang; break;
    case SET_THEME: g_set.theme = !g_set.theme; break;
    case SET_ACCENT: g_set.accent = (g_set.accent + dir + ACCENT_COUNT) % ACCENT_COUNT; break;
    case SET_INITIAL: {
        int k = 0;
        for (int i = 0; i < k_initial_option_count; i++) if (k_initial_options[i] == g_set.initial_items) k = i;
        k = (k + dir + k_initial_option_count) % k_initial_option_count;
        g_set.initial_items = k_initial_options[k];
        break;
    }
    case SET_COLUMNS: g_set.columns = 3 + ((g_set.columns - 3 + dir + 4) % 4); break;
    case SET_SORT: g_set.sort_oldest = !g_set.sort_oldest; break;
    case SET_GROUP: g_set.group_by_day = !g_set.group_by_day; break;
    case SET_PIN: g_set.share_pin = !g_set.share_pin; break;
    case SET_NAMES: g_set.name_style = !g_set.name_style; break;
    case SET_UPDATES: g_set.auto_update = !g_set.auto_update; break;
    case SET_CHECK:
        if (dir == 0) { s_upd_dismissed = false; s_upd_manual = true; updater_check(); }
        break;
    case SET_RESET:
        if (dir == 0) { settings_defaults(&g_set); toast(T(S_RESET_DONE)); }
        break;
    }
    s_dirty = true;
}

static void settings_input(const Input *in) {
    u32 d = in->down;
    if (d & (BTN_B | BTN_MINUS)) {
        settings_save();
        s_screen = s_back_to == SCR_SETTINGS ? SCR_GALLERY : s_back_to;
        if (s_screen == SCR_GALLERY) rebuild_view(false);
        s_dirty = true;
        return;
    }
    if (d & BTN_UP) { s_set_focus = (s_set_focus + SET_COUNT - 1) % SET_COUNT; s_dirty = true; }
    if (d & BTN_DOWN) { s_set_focus = (s_set_focus + 1) % SET_COUNT; s_dirty = true; }
    bool action = s_set_focus == SET_RESET || s_set_focus == SET_CHECK;
    if (d & BTN_LEFT && !action) settings_change(s_set_focus, -1);
    if (d & BTN_RIGHT && !action) settings_change(s_set_focus, 1);
    if (d & BTN_A) settings_change(s_set_focus, action ? 0 : 1);
    if (in->touch_end && in->ty > TOP_H && in->ty < TOP_H + 16 + SET_COUNT * 44) {
        int r = (in->ty - TOP_H - 16) / 44;
        if (r >= 0 && r < SET_COUNT) { s_set_focus = r; settings_change(r, (r == SET_RESET || r == SET_CHECK) ? 0 : 1); }
    }
}

bool app_update(const Input *in) {
    if (!s_scanned) return true;
    {
        UpdInfo ui = updater_info();
        if (ui.state != s_upd_last_state || ui.done != s_upd_last_done) { s_upd_last_state = ui.state; s_upd_last_done = ui.done; s_dirty = true; }
    }
    int ur = upd_dialog_input(in);
    if (ur < 0) return false;
    if (ur > 0) return true;
    int pr = play_dialog_input(in);
    if (pr < 0) return false;
    if (pr > 0) return true;
    if ((in->down & BTN_PLUS) && s_screen != SCR_SHARE && s_screen != SCR_VIEWER) return false;
    switch (s_screen) {
    case SCR_GALLERY: gallery_input(in); break;
    case SCR_GAMES: games_input(in); break;
    case SCR_VIEWER: viewer_input(in); break;
    case SCR_SHARE: share_input(in); break;
    case SCR_SETTINGS: settings_input(in); break;
    }
    if (s_screen == SCR_VIEWER) {
        player_sync();
        if (s_player) s_dirty = true;
    } else if (s_player) {
        player_stop();
    }
    if (fabsf(s_scroll_target - s_scroll) > 0.5f) {
        s_scroll += (s_scroll_target - s_scroll) * 0.35f;
        if (fabsf(s_scroll_target - s_scroll) <= 0.5f) s_scroll = s_scroll_target;
        s_dirty = true;
    }
    if (s_toast_until && plat_ms() > s_toast_until) { s_toast_until = 0; s_dirty = true; }
    {
        static int last_min = -1, last_pct = -1;
        static u64 next_check;
        if (plat_ms() >= next_check) {
            next_check = plat_ms() + 2000;
            int h, m, pct = -1;
            bool ch;
            if (plat_clock(&h, &m) && m != last_min) { last_min = m; s_dirty = true; }
            if (plat_battery(&pct, &ch) && pct != last_pct) { last_pct = pct; s_dirty = true; }
        }
    }
    return true;
}

/* ---------------- drawing helpers ---------------- */
static void draw_button(Canvas *c, int x, int cy, const char *label, Theme *t) {
    int w = text_width(16, label);
    int bw = w < 14 ? 28 : w + 16;
    gfx_rrect(c, x, cy - 14, bw, 28, 14, t->text, 255);
    text_draw(c, x + (bw - w) / 2, cy + 6, 16, t->bg, label);
}

// draws hints from right to left; returns nothing
static void draw_hints(Canvas *c, Theme *t, const char **btns, const char **labels, int n) {
    int x = SCREEN_W - MARGIN;
    int cy = SCREEN_H - BOTTOM_H / 2;
    for (int i = n - 1; i >= 0; i--) {
        int lw = text_width(18, labels[i]);
        x -= lw;
        text_draw(c, x, cy + 6, 18, t->text, labels[i]);
        int bl = text_width(16, btns[i]);
        int bw = bl < 14 ? 28 : bl + 16;
        x -= bw + 8;
        draw_button(c, x, cy, btns[i], t);
        x -= 28;
    }
}

static const char *tab_label(int i) {
    static const StrId ids[] = {S_TAB_ALL, S_TAB_SHOTS, S_TAB_VIDEOS, S_TAB_GAMES};
    return T(ids[i]);
}

static int s_tab_x[4], s_tab_w[4];

static int hit_tab(int tx, int ty) {
    if (ty > TOP_H) return -1;
    for (int i = 0; i < 4; i++) if (tx >= s_tab_x[i] && tx < s_tab_x[i] + s_tab_w[i]) return i;
    return -1;
}

// clock and battery at the right edge; returns the width used
static int draw_status(Canvas *c, Theme *t, int right_x, int baseline) {
    int x = right_x;
    int pct = 0;
    bool charging = false;
    if (plat_battery(&pct, &charging)) {
        int bw = 34, bh = 18, by = baseline - 15;
        x -= bw + 4;
        gfx_rrect_outline(c, x, by, bw, bh, 4, 2, t->text2, 255);
        gfx_rrect(c, x + bw, by + 5, 4, bh - 10, 1, t->text2, 255);
        int fill = (bw - 8) * (pct < 0 ? 0 : pct > 100 ? 100 : pct) / 100;
        u32 col = charging ? 0x2FBF71 : (pct <= 15 ? 0xFF4D5E : t->text);
        if (fill > 0) gfx_rect(c, x + 4, by + 4, fill, bh - 8, col, 255);
        char p[16];
        snprintf(p, sizeof p, "%d%%", pct);
        int pw = text_width(18, p);
        x -= pw + 8;
        text_draw(c, x, baseline, 18, t->text2, p);
    }
    int h, m;
    if (plat_clock(&h, &m)) {
        char tm[16];
        snprintf(tm, sizeof tm, "%d:%02d", h, m);
        int tw = text_width(20, tm);
        x -= tw + 20;
        text_draw(c, x, baseline, 20, t->text, tm);
    }
    return right_x - x;
}

static void draw_top(Canvas *c, Theme *t, const char *right) {
    gfx_rect(c, 0, 0, SCREEN_W, TOP_H, t->bg, 255);
    int x = MARGIN;
    x += text_draw(c, x, 52, 30, t->text, "NX");
    x += text_draw(c, x, 52, 30, t->accent, "Gallery");
    x += 40;
    for (int i = 0; i < 4; i++) {
        const char *l = tab_label(i);
        int w = text_width(19, l) + 36;
        bool on = (s_screen == SCR_GAMES && i == 3) || (s_screen != SCR_GAMES && s_game_filter < 0 && i == s_tab);
        s_tab_x[i] = x; s_tab_w[i] = w;
        if (on) gfx_rrect(c, x, 22, w, 40, 20, t->accent, 255);
        else gfx_rrect(c, x, 22, w, 40, 20, t->surface2, 255);
        text_draw(c, x + 18, 49, 19, on ? t->on_accent : t->text, l);
        x += w + 10;
    }
    int sw = draw_status(c, t, SCREEN_W - MARGIN, 49);
    if (right) {
        int w = text_width(18, right);
        int rx = SCREEN_W - MARGIN - sw - 28 - w;
        if (rx > x) text_draw(c, rx, 49, 18, t->text2, right);
    }
    gfx_rect(c, 0, TOP_H - 1, SCREEN_W, 1, t->line, 255);
}

static void draw_bottom(Canvas *c, Theme *t) {
    gfx_rect(c, 0, SCREEN_H - BOTTOM_H, SCREEN_W, BOTTOM_H, t->bg, 255);
    gfx_rect(c, 0, SCREEN_H - BOTTOM_H, SCREEN_W, 1, t->line, 255);
}

static void draw_video_badge(Canvas *c, int x, int y, int scale) {
    int h = 22 * scale, w = (scale > 1 ? 104 : 72);
    gfx_rrect(c, x, y, w, h, 6, 0x000000, 170);
    gfx_triangle_right(c, x + 9, y + h / 2 - 6, 12, 0xFFFFFF, 255);
    text_draw(c, x + 25, y + h / 2 + 5, 13 + (scale - 1) * 4, 0xFFFFFF, T(S_VIDEO));
}

static void draw_toast(Canvas *c, Theme *t) {
    if (!s_toast_until) return;
    int w = text_width(18, s_toast) + 40;
    int x = (SCREEN_W - w) / 2, y = SCREEN_H - BOTTOM_H - 70;
    gfx_rrect(c, x, y, w, 48, 24, t->text, 240);
    text_draw(c, x + 20, y + 31, 18, t->bg, s_toast);
}

/* ---------------- screens ---------------- */
static void render_gallery(Canvas *c, Theme *t) {
    gfx_clear(c, t->bg);
    char right[96];
    if (s_select_mode) {
        update_selection_list();
        snprintf(right, sizeof right, T(S_SELECTED), g_sel_count);
    } else {
        snprintf(right, sizeof right, "%d %s", s_view_count, T(S_ITEMS));
    }
    int view_h = SCREEN_H - TOP_H - BOTTOM_H;
    gfx_set_clip(c, 0, TOP_H, SCREEN_W, view_h);
    int sc = (int)s_scroll;

    if (s_game_filter >= 0) {
        // nothing extra; title drawn in header area below
    }
    if (!s_view_count) {
        text_draw_center(c, SCREEN_W / 2, TOP_H + view_h / 2 - 10, 28, t->text, T(S_EMPTY));
        text_draw_center(c, SCREEN_W / 2, TOP_H + view_h / 2 + 30, 18, t->text2, T(S_EMPTY_HINT));
    }

    int cw = cell_w(), ch = cell_h();
    int loads = 0;
    u64 t0 = plat_ms();
    for (int r = 0; r < s_row_count; r++) {
        Row *row = &s_rows[r];
        int y = TOP_H + row->y - sc;
        if (y + row->h < TOP_H || y > SCREEN_H - BOTTOM_H) continue;
        if (row->type == 0) {
            char day[96];
            format_day(day, sizeof day, row->year, row->month, row->day);
            text_draw(c, MARGIN, y + 36, 21, t->text, day);
        } else if (row->type == 2) {
            char a[96], b[96];
            snprintf(a, sizeof a, T(S_SHOWING), s_loaded, s_view_count);
            int more = s_view_count - s_loaded < g_set.initial_items ? s_view_count - s_loaded : g_set.initial_items;
            snprintf(b, sizeof b, T(S_LOAD_MORE_HINT), more);
            text_draw_center(c, SCREEN_W / 2, y + 34, 18, t->text2, a);
            text_draw_center(c, SCREEN_W / 2, y + 60, 16, t->text2, b);
        } else {
            for (int k = 0; k < row->count; k++) {
                int vi = row->first + k;
                int item = s_view[vi];
                int x = MARGIN + k * (cw + GAP);
                Thumb *th = thumb_find(item);
                if (!th && loads < 6 && plat_ms() - t0 < 40) { thumb_load(item); th = thumb_find(item); loads++; }
                if (th && th->img.px) gfx_image_cover(c, &th->img, x, y, cw, ch, 255);
                else {
                    gfx_rect(c, x, y, cw, ch, t->surface2, 255);
                    if (!th) s_dirty = true; // more to load next frame
                }
                gfx_round_corners(c, x, y, cw, ch, 10, t->bg);
                if (g_items[item].is_video) draw_video_badge(c, x + 8, y + ch - 30, 1);
                if (s_select_mode) {
                    bool p = s_picked[item];
                    int cx = x + cw - 22, cy = y + 22;
                    if (p) { gfx_circle(c, cx, cy, 14, t->accent, 255); gfx_check(c, cx - 2, cy - 1, 12, t->on_accent); }
                    else { gfx_circle(c, cx, cy, 14, 0x000000, 90); gfx_rrect_outline(c, cx - 14, cy - 14, 28, 28, 14, 3, 0xFFFFFF, 255); }
                    if (p) gfx_rrect_outline(c, x - 3, y - 3, cw + 6, ch + 6, 13, 3, t->accent, 255);
                }
                if (vi == s_focus) gfx_rrect_outline(c, x - 6, y - 6, cw + 12, ch + 12, 15, 4, t->text, 255);
            }
        }
    }
    gfx_reset_clip(c);
    // scrollbar
    if (s_content_h > view_h) {
        int bh = view_h * view_h / s_content_h;
        if (bh < 30) bh = 30;
        int by = TOP_H + (int)((view_h - bh) * (s_scroll / (float)(s_content_h - view_h)));
        gfx_rrect(c, SCREEN_W - 12, by, 5, bh, 2, t->text2, 120);
    }
    draw_top(c, t, right);
    if (s_game_filter >= 0) {
        // replace tabs' right text with the game name
        const char *gn = g_games[s_game_filter].name;
        gfx_rect(c, 700, 0, SCREEN_W - 700, TOP_H - 1, t->bg, 255);
        int sw = draw_status(c, t, SCREEN_W - MARGIN, 49);
        int maxw = SCREEN_W - MARGIN - sw - 28 - 720;
        int w = text_width(20, gn);
        if (w > maxw) w = maxw;
        text_draw_fit(c, SCREEN_W - MARGIN - sw - 28 - w, 49, 20, t->text, gn, maxw);
    }
    draw_bottom(c, t);
    if (s_select_mode) {
        const char *b[] = {"A", "X", "Y", "B"};
        const char *l[] = {T(S_H_TOGGLE), T(S_H_SHARE), T(S_H_DONE), T(S_H_BACK)};
        draw_hints(c, t, b, l, 4);
    } else if (s_game_filter >= 0) {
        const char *b[] = {"A", "Y", "X", "B", "-"};
        const char *l[] = {T(S_H_OPEN), T(S_H_SELECT), T(S_H_SHARE), T(S_H_BACK), T(S_H_SETTINGS)};
        draw_hints(c, t, b, l, 5);
    } else {
        const char *b[] = {"L/R", "A", "Y", "X", "-", "+"};
        const char *l[] = {T(S_H_TAB), T(S_H_OPEN), T(S_H_SELECT), T(S_H_SHARE), T(S_H_SETTINGS), T(S_H_EXIT)};
        draw_hints(c, t, b, l, 6);
    }
    draw_toast(c, t);
}

static void render_games(Canvas *c, Theme *t) {
    gfx_clear(c, t->bg);
    char right[64];
    snprintf(right, sizeof right, "%d %s", g_game_count, T(S_TAB_GAMES));
    int view_h = SCREEN_H - TOP_H - BOTTOM_H;
    int cw = (SCREEN_W - 2 * MARGIN - GAP) / 2, rh = 96;
    // keep focus visible
    int fy = (s_games_focus / 2) * (rh + GAP);
    if (fy < s_games_scroll) s_games_scroll = (float)fy;
    if (fy + rh + 32 > s_games_scroll + view_h) s_games_scroll = (float)(fy + rh + 32 - view_h);
    gfx_set_clip(c, 0, TOP_H, SCREEN_W, view_h);
    if (!g_game_count) text_draw_center(c, SCREEN_W / 2, TOP_H + view_h / 2, 26, t->text, T(S_EMPTY));
    for (int i = 0; i < g_game_count; i++) {
        int gi = s_game_order[i];
        AlbumGame *g = &g_games[gi];
        int x = MARGIN + (i % 2) * (cw + GAP);
        int y = TOP_H + 16 + (i / 2) * (rh + GAP) - (int)s_games_scroll;
        if (y + rh < TOP_H || y > SCREEN_H) continue;
        gfx_rrect(c, x, y, cw, rh, 14, t->surface, 255);
        // icon
        if (!s_game_icon_tried[gi] && g->icon_jpg) {
            s_game_icon_tried[gi] = true;
            image_from_jpeg(&s_game_icons[gi], g->icon_jpg, g->icon_size);
        }
        int is = 72;
        if (s_game_icons[gi].px) {
            gfx_image_cover(c, &s_game_icons[gi], x + 12, y + 12, is, is, 255);
            gfx_round_corners(c, x + 12, y + 12, is, is, 10, t->surface);
        } else {
            gfx_rrect(c, x + 12, y + 12, is, is, 10, t->accent, 255);
            char ini[8] = {0};
            ini[0] = g->name[0] ? g->name[0] : '?';
            text_draw_center(c, x + 12 + is / 2, y + 12 + is / 2 + 12, 34, t->on_accent, ini);
        }
        text_draw_fit(c, x + 100, y + 42, 21, t->text, g->name, cw - 120);
        char cnt[48];
        snprintf(cnt, sizeof cnt, T(S_GAME_FILES), g->count);
        text_draw(c, x + 100, y + 72, 17, t->text2, cnt);
        if (i == s_games_focus) gfx_rrect_outline(c, x - 5, y - 5, cw + 10, rh + 10, 18, 4, t->text, 255);
    }
    gfx_reset_clip(c);
    draw_top(c, t, right);
    draw_bottom(c, t);
    const char *b[] = {"L/R", "A", "-", "+"};
    const char *l[] = {T(S_H_TAB), T(S_H_OPEN), T(S_H_SETTINGS), T(S_H_EXIT)};
    draw_hints(c, t, b, l, 4);
}

static void render_viewer(Canvas *c, Theme *t) {
    gfx_clear(c, 0x000000);
    int item = s_view[s_vfocus];
    const AlbumItem *it = &g_items[item];
    if (s_full_for != item) {
        image_free(&s_full);
        s_full_failed = false;
        if (s_full_pending) {
            // first draw the thumbnail; load the full image on the next frame
            s_full_pending = false;
            s_dirty = true;
        } else if (!it->is_video) {
            size_t sz = 0;
            if (!(album_image(it, s_jpg, JPG_CAP, &sz) && image_from_jpeg(&s_full, s_jpg, sz))) s_full_failed = true;
            s_full_for = item;
        } else {
            s_full_for = item;
        }
    }
    const Image *img = s_full.px ? &s_full : NULL;
    const Image *vframe = (it->is_video && s_player) ? player_frame(s_player) : NULL;
    if (vframe) img = vframe;
    Thumb *th = thumb_find(item);
    if (!th) { thumb_load(item); th = thumb_find(item); }
    if (!img && th && th->img.px) img = &th->img;
    if (img) {
        if (s_zoom <= 1.01f || it->is_video) gfx_image_fit(c, img, 0, 0, SCREEN_W, SCREEN_H);
        else {
            float sw = img->w / s_zoom, sh = img->h / s_zoom;
            float cx = img->w * (0.5f + s_panx), cy = img->h * (0.5f + s_pany);
            gfx_image_region(c, img, cx - sw / 2, cy - sh / 2, sw, sh, 0, 0, SCREEN_W, SCREEN_H);
        }
    }
    bool osd = true;
    PlayerState ps = PLAYER_ERROR;
    if (it->is_video) {
        ps = s_player ? player_state(s_player) : PLAYER_ERROR;
        osd = ps != PLAYER_PLAYING || plat_ms() < s_osd_until;
        if (ps == PLAYER_LOADING) {
            gfx_rect(c, 0, 0, SCREEN_W, SCREEN_H, 0x000000, 90);
            text_draw_center(c, SCREEN_W / 2, SCREEN_H / 2 + 8, 22, 0xFFFFFF, T(S_PLAYER_LOADING));
        } else if (ps == PLAYER_ERROR) {
            gfx_rect(c, 0, 0, SCREEN_W, SCREEN_H, 0x000000, 140);
            text_draw_center(c, SCREEN_W / 2, SCREEN_H / 2 + 8, 22, 0xFFFFFF, T(S_PLAYER_ERROR));
        } else if (ps == PLAYER_PAUSED || ps == PLAYER_ENDED) {
            gfx_circle(c, SCREEN_W / 2, SCREEN_H / 2, 54, 0x000000, 160);
            if (ps == PLAYER_ENDED) {
                // replay: circle arrow approximated with a ring + triangle
                gfx_rrect_outline(c, SCREEN_W / 2 - 24, SCREEN_H / 2 - 24, 48, 48, 24, 6, 0xFFFFFF, 255);
                gfx_rect(c, SCREEN_W / 2 - 6, SCREEN_H / 2 - 30, 14, 12, 0x000000, 160);
                gfx_triangle_right(c, SCREEN_W / 2 + 2, SCREEN_H / 2 - 33, 18, 0xFFFFFF, 255);
            } else {
                gfx_triangle_right(c, SCREEN_W / 2 - 16, SCREEN_H / 2 - 26, 52, 0xFFFFFF, 255);
            }
        }
    }
    if (it->is_video && s_player && s_show_stats) {
        PlayerStats st = player_stats(s_player);
        char l[8][96];
        snprintf(l[0], 96, "%s: %.1f fps", T(S_ST_DECODE), st.decode_fps);
        snprintf(l[1], 96, "%s: %.1f fps", T(S_ST_SHOWN), st.shown_fps);
        snprintf(l[2], 96, "%s: %d", T(S_ST_DROPPED), st.dropped);
        snprintf(l[3], 96, "%s: %d / 3", T(S_ST_LEVEL), st.lag_level);
        snprintf(l[4], 96, "%s: %d", T(S_ST_THREADS), st.threads);
        snprintf(l[5], 96, "%s: %s", T(S_ST_MODE), st.applet_mode ? T(S_ST_APPLET) : T(S_ST_APP));
        snprintf(l[6], 96, "%s: %s", T(S_ST_MEM), st.in_memory ? T(S_ON) : T(S_OFF));
        snprintf(l[7], 96, "%s: %d", g_set.lang ? "Cola" : "Queue", st.queue);
        int bx = SCREEN_W - MARGIN - 330, by = 110;
        gfx_rrect(c, bx, by, 330, 8 * 26 + 24, 12, 0x000000, 190);
        for (int i = 0; i < 8; i++) text_draw(c, bx + 16, by + 32 + i * 26, 17, 0xFFFFFF, l[i]);
    }
    if (it->is_video && plat_ms() < s_applet_tip_until) {
        const char *tip = T(S_APPLET_TIP);
        int tw = text_width(18, tip) + 48;
        gfx_rrect(c, (SCREEN_W - tw) / 2, SCREEN_H - 210, tw, 48, 24, t->accent, 235);
        text_draw_center(c, SCREEN_W / 2, SCREEN_H - 180, 18, t->on_accent, tip);
        s_dirty = true;
    }
    if (!osd) return;
    // overlay
    gfx_vgradient(c, 0, 0, SCREEN_W, 110, 0x000000, 200, 0);
    text_draw_fit(c, MARGIN, 46, 24, 0xFFFFFF, game_name_of(it), 900);
    char when[128], day[96];
    format_day(day, sizeof day, it->year, it->month, it->day);
    snprintf(when, sizeof when, "%s · %02d:%02d:%02d", day, it->hour, it->minute, it->second);
    text_draw(c, MARGIN, 76, 17, 0xCCCCCC, when);
    char pos[32];
    snprintf(pos, sizeof pos, "%d / %d", s_vfocus + 1, s_view_count);
    text_draw(c, SCREEN_W - MARGIN - text_width(18, pos), 46, 18, 0xCCCCCC, pos);
    if (s_zoom > 1.01f && !it->is_video) {
        char z[16];
        snprintf(z, sizeof z, "%.1fx", s_zoom);
        gfx_rrect(c, SCREEN_W - MARGIN - 56, 62, 56, 30, 15, t->accent, 255);
        text_draw_center(c, SCREEN_W - MARGIN - 28, 83, 17, t->on_accent, z);
    }
    if (s_full_failed) text_draw_center(c, SCREEN_W / 2, SCREEN_H / 2, 20, 0xFFFFFF, T(S_ALBUM_ERROR));
    gfx_vgradient(c, 0, SCREEN_H - (it->is_video ? 140 : 80), SCREEN_W, it->is_video ? 140 : 80, 0x000000, 0, 220);
    Theme dark = *t;
    dark.text = 0xFFFFFF;
    dark.bg = 0x000000;
    if (it->is_video) {
        // progress bar with times
        double cur = s_player ? player_position(s_player) : 0, dur = s_player ? player_duration(s_player) : 0;
        int bx = MARGIN + 70, bw = SCREEN_W - 2 * MARGIN - 140, by = SCREEN_H - 92;
        gfx_rrect(c, bx, by, bw, 6, 3, 0xFFFFFF, 70);
        int fw = dur > 0 ? (int)(bw * (cur / dur)) : 0;
        if (fw > bw) fw = bw;
        if (fw > 0) gfx_rrect(c, bx, by, fw < 6 ? 6 : fw, 6, 3, t->accent, 255);
        gfx_circle(c, bx + fw, by + 3, 8, 0xFFFFFF, 255);
        char a[16], b2[16];
        int ci = (int)cur, di = (int)(dur + 0.5);
        snprintf(a, sizeof a, "%d:%02d", ci / 60, ci % 60);
        snprintf(b2, sizeof b2, "%d:%02d", di / 60, di % 60);
        text_draw(c, MARGIN, by + 8, 16, 0xFFFFFF, a);
        text_draw(c, SCREEN_W - MARGIN - text_width(16, b2), by + 8, 16, 0xFFFFFF, b2);
        const char *b[] = {"A", "</>", "L/R", "Y", "X", "+", "B"};
        const char *l[] = {T(S_H_PLAYPAUSE), T(S_H_SEEK), T(S_H_PREVNEXT), T(S_H_STATS), T(S_H_SHARE), T(S_H_PLAY), T(S_H_BACK)};
        bool pl = game_launchable(it->game);
        if (!pl) { b[5] = b[6]; l[5] = l[6]; }
        draw_hints(c, &dark, b, l, pl ? 7 : 6);
    } else {
        const char *b[] = {"L/R", "ZL/ZR", "X", "+", "B"};
        const char *l[] = {T(S_H_PREVNEXT), T(S_H_ZOOM), T(S_H_SHARE), T(S_H_PLAY), T(S_H_BACK)};
        bool pl = game_launchable(it->game);
        if (!pl) { b[3] = b[4]; l[3] = l[4]; }
        draw_hints(c, &dark, b, l, pl ? 5 : 4);
    }
}

static void render_share(Canvas *c, Theme *t) {
    gfx_clear(c, t->bg);
    int x = MARGIN, y = 40;
    x += text_draw(c, x, y + 30, 30, t->text, "NX");
    text_draw(c, x, y + 30, 30, t->accent, "Gallery");
    draw_status(c, t, SCREEN_W - MARGIN, y + 27);
    text_draw(c, MARGIN, y + 90, 34, t->text, T(S_SHARE_TITLE));

    int cardx = MARGIN, cardy = 170, cardw = SCREEN_W - 2 * MARGIN, cardh = 440;
    gfx_rrect(c, cardx, cardy, cardw, cardh, 20, t->surface, 255);
    if (s_share_nonet || !s_share_ok) {
        text_draw_center(c, SCREEN_W / 2, cardy + cardh / 2, 24, t->text, s_share_nonet ? T(S_SHARE_NO_NET) : T(S_SHARE_ERROR));
    } else {
        int size = qrcodegen_getSize(s_qr);
        int qs = 360;
        int mod = qs / (size + 8);
        int qw = mod * (size + 8);
        int qx = cardx + 40, qy = cardy + (cardh - qw) / 2;
        gfx_rrect(c, qx, qy, qw, qw, 12, 0xFFFFFF, 255);
        for (int yy = 0; yy < size; yy++)
            for (int xx = 0; xx < size; xx++)
                if (qrcodegen_getModule(s_qr, xx, yy)) gfx_rect(c, qx + (xx + 4) * mod, qy + (yy + 4) * mod, mod, mod, 0x000000, 255);
        int tx = qx + qw + 56, tw = cardx + cardw - tx - 40;
        int ty = cardy + 70;
        const char *steps[3] = {T(S_SHARE_STEP1), T(S_SHARE_STEP2), T(S_SHARE_STEP3)};
        for (int i = 0; i < 3; i++) {
            char n[4];
            snprintf(n, sizeof n, "%d", i + 1);
            gfx_circle(c, tx + 16, ty - 7, 16, t->accent, 255);
            text_draw_center(c, tx + 16, ty, 18, t->on_accent, n);
            text_draw_fit(c, tx + 46, ty, 20, t->text, steps[i], tw - 46);
            ty += 44;
            if (i == 1) {
                // url box
                char shown[128];
                snprintf(shown, sizeof shown, "%s", s_url);
                char *k = strstr(shown, "?k=");
                if (k) *k = 0; // PIN is shown separately
                gfx_rrect(c, tx + 46, ty - 26, tw - 46, 50, 10, t->surface2, 255);
                text_draw_fit(c, tx + 62, ty + 7, 24, t->accent, shown, tw - 78);
                ty += 56;
            }
        }
        ty += 6;
        if (g_set.share_pin) {
            text_draw(c, tx + 46, ty + 4, 20, t->text2, T(S_SHARE_PIN));
            text_draw(c, tx + 46 + text_width(20, T(S_SHARE_PIN)) + 16, ty + 8, 36, t->text, server_pin());
        } else {
            text_draw_fit(c, tx + 46, ty + 4, 17, t->text2, T(S_SHARE_NO_PIN), tw - 46);
        }
        // status line
        char st[96];
        snprintf(st, sizeof st, T(S_SHARE_REQUESTS), server_files_sent());
        gfx_circle(c, cardx + 40 + qw + 64, cardy + cardh - 34, 6, 0x2FBF71, 255);
        text_draw(c, cardx + 40 + qw + 80, cardy + cardh - 28, 17, t->text2, T(S_SHARE_RUNNING));
        text_draw(c, cardx + cardw - 40 - text_width(17, st), cardy + cardh - 28, 17, t->text2, st);
        if (g_sel_count) {
            char sn[128];
            snprintf(sn, sizeof sn, T(S_SHARE_SELECTED_NOTE), g_sel_count);
            text_draw_fit(c, cardx + 40 + qw + 56, cardy + 36, 17, t->accent, sn, tw);
        }
    }
    draw_bottom(c, t);
    const char *b[] = {"B"};
    const char *l[] = {T(S_H_BACK)};
    draw_hints(c, t, b, l, 1);
}

/* ---------------- updates ---------------- */
static bool s_upd_dl_started;

static void update_status_text(char *out, size_t len) {
    UpdInfo u = updater_info();
    switch (u.state) {
    case UPD_CHECKING: snprintf(out, len, "%s", T(S_UPD_CHECKING)); break;
    case UPD_UP_TO_DATE: snprintf(out, len, "%s", T(S_UPD_LATEST)); break;
    case UPD_AVAILABLE: case UPD_DOWNLOADING: case UPD_DONE: snprintf(out, len, T(S_UPD_AVAILABLE), u.latest); break;
    case UPD_ERROR: snprintf(out, len, T(S_UPD_ERROR), strcmp(u.error, "offline") ? u.error : T(S_UPD_OFFLINE)); break;
    default: snprintf(out, len, "v%s", APP_VERSION);
    }
}

static bool upd_dialog_visible(void) {
    if (s_upd_dismissed) return false;
    UpdState st = updater_info().state;
    if (st == UPD_AVAILABLE || st == UPD_DOWNLOADING || st == UPD_DONE) return true;
    if (st == UPD_ERROR && s_upd_dl_started) return true;
    return false;
}

// returns: 0 = not handled, 1 = handled, -1 = quit the app (restart)
/* ---------------- launch the game of a capture ---------------- */
static int  s_play_game = -1;     // game index shown in the dialog, -1 = closed
static int  s_play_msg;           // 0 = ask, else a StrId with an error to show
static bool s_play_quit;

static bool game_launchable(int gi) {
    if (gi < 0 || gi >= g_game_count) return false;
    if ((g_games[gi].app_id >> 32) == 0x01000000ULL) return false;   // HOME menu and other system screens
    return true;
}

static void open_play_dialog(int gi) {
    if (!game_launchable(gi)) return;
    if (s_player && !player_is_paused(s_player)) player_toggle_pause(s_player);
    s_play_game = gi;
    s_play_msg = g_games[gi].installed ? 0 : S_PLAY_NOT_INSTALLED;
    if (!s_play_msg && plat_is_applet_mode()) s_play_msg = S_PLAY_APPLET;
    s_dirty = true;
}

// 0 = not handled, 1 = handled, -1 = quit (the game starts after we exit)
static int play_dialog_input(const Input *in) {
    if (s_play_game < 0) return 0;
    u32 d = in->down;
    if (d & BTN_B) { s_play_game = -1; s_dirty = true; return 1; }
    if ((d & BTN_A) && !s_play_msg) {
        player_stop();
        int r = plat_launch_game(g_games[s_play_game].app_id);
        if (r == 0) { s_play_quit = true; return -1; }
        s_play_msg = r == 1 ? S_PLAY_APPLET : S_PLAY_FAILED;
        s_dirty = true;
    } else if ((d & BTN_A) && s_play_msg) {
        s_play_game = -1;
        s_dirty = true;
    }
    return 1;
}

static void draw_pill_button(Canvas *c, Theme *t, int x, int y, int bw, int bh, bool primary, const char *btn, const char *label) {
    gfx_rrect(c, x, y, bw, bh, bh / 2, primary ? t->accent : t->surface2, 255);
    int w = 36 + text_width(19, label);
    int bx = x + (bw - w) / 2;
    gfx_circle(c, bx + 13, y + bh / 2, 13, primary ? t->on_accent : t->text, 255);
    text_draw_center(c, bx + 13, y + bh / 2 + 6, 16, primary ? t->accent : t->surface2, btn);
    text_draw(c, bx + 36, y + bh / 2 + 7, 19, primary ? t->on_accent : t->text, label);
}

static void draw_play_dialog(Canvas *c, Theme *t) {
    if (s_play_game < 0) return;
    AlbumGame *g = &g_games[s_play_game];
    gfx_rect(c, 0, 0, SCREEN_W, SCREEN_H, 0x000000, 150);
    int w = 640, h = 300, x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2;
    gfx_rrect(c, x, y, w, h, 20, t->surface, 255);
    int gi = s_play_game, is = 96;
    if (!s_game_icon_tried[gi] && g->icon_jpg) {
        s_game_icon_tried[gi] = true;
        image_from_jpeg(&s_game_icons[gi], g->icon_jpg, g->icon_size);
    }
    if (s_game_icons[gi].px) {
        gfx_image_cover(c, &s_game_icons[gi], x + 32, y + 32, is, is, 255);
        gfx_round_corners(c, x + 32, y + 32, is, is, 14, t->surface);
    } else {
        gfx_rrect(c, x + 32, y + 32, is, is, 14, t->accent, 255);
        char ini[2] = {g->name[0] ? g->name[0] : '?', 0};
        text_draw_center(c, x + 32 + is / 2, y + 32 + is / 2 + 14, 40, t->on_accent, ini);
    }
    int tx = x + 32 + is + 24, tw = w - (tx - x) - 32;
    text_draw_fit(c, tx, y + 62, 18, t->text2, T(S_PLAY_TITLE), tw);
    text_draw_fit(c, tx, y + 100, 26, t->text, g->name, tw);
    const char *body = s_play_msg ? T((StrId)s_play_msg) : T(S_PLAY_BODY);
    // wrap the message on two lines if needed
    char buf[256];
    snprintf(buf, sizeof buf, "%s", body);
    int ly = y + 170, maxw = w - 64;
    char *p = buf;
    while (*p && ly < y + 230) {
        int len = (int)strlen(p), cut = len;
        char save;
        while (cut > 0) {
            save = p[cut]; p[cut] = 0;
            int fits = text_width(19, p) <= maxw;
            p[cut] = save;
            if (fits) break;
            while (cut > 0 && p[cut - 1] != ' ') cut--;
            if (cut > 0) cut--;
        }
        if (cut <= 0) cut = len;
        save = p[cut]; p[cut] = 0;
        text_draw(c, x + 32, ly, 19, s_play_msg ? t->text : t->text2, p);
        p[cut] = save;
        p += cut;
        while (*p == ' ') p++;
        ly += 28;
    }
    int bw = 200, bh = 52, by = y + h - 80;
    int rx = x + w - 32 - bw;
    if (s_play_msg) {
        draw_pill_button(c, t, rx, by, bw, bh, true, "A", "OK");
    } else {
        draw_pill_button(c, t, rx, by, bw, bh, true, "A", T(S_PLAY_GO));
        draw_pill_button(c, t, rx - 16 - bw, by, bw, bh, false, "B", T(S_PLAY_CANCEL));
    }
}

static int upd_dialog_input(const Input *in) {
    if (!upd_dialog_visible()) return 0;
    UpdState st = updater_info().state;
    u32 d = in->down;
    if (st == UPD_AVAILABLE) {
        if (d & BTN_A) { s_upd_dl_started = true; updater_download(); }
        if (d & BTN_B) { s_upd_dismissed = true; s_dirty = true; }
    } else if (st == UPD_DONE) {
        if (d & (BTN_A | BTN_B | BTN_PLUS)) { plat_relaunch(); return -1; }
    } else if (st == UPD_ERROR) {
        if (d & (BTN_A | BTN_B)) { s_upd_dismissed = true; s_upd_dl_started = false; s_dirty = true; }
    }
    return 1;
}

static void draw_update_dialog(Canvas *c, Theme *t) {
    if (!upd_dialog_visible()) return;
    UpdInfo u = updater_info();
    gfx_rect(c, 0, 0, SCREEN_W, SCREEN_H, 0x000000, 150);
    int w = 640, h = 330, x = (SCREEN_W - w) / 2, y = (SCREEN_H - h) / 2;
    gfx_rrect(c, x, y, w, h, 20, t->surface, 255);
    char line[256];
    if (u.state == UPD_AVAILABLE) {
        text_draw(c, x + 32, y + 56, 28, t->text, T(S_UPD_TITLE));
        snprintf(line, sizeof line, T(S_UPD_BODY), u.latest, APP_VERSION);
        text_draw_fit(c, x + 32, y + 96, 18, t->text2, line, w - 64);
        // first two lines of the release notes
        char notes[512];
        snprintf(notes, sizeof notes, "%s", u.notes);
        int ly = y + 140, n = 0;
        for (char *tok = strtok(notes, "\n"); tok && n < 4; tok = strtok(NULL, "\n")) {
            while (*tok == ' ' || *tok == '#' || *tok == '-' || *tok == '*') tok++;
            if (!*tok) continue;
            snprintf(line, sizeof line, "• %s", tok);
            text_draw_fit(c, x + 32, ly, 17, t->text, line, w - 64);
            ly += 26;
            n++;
        }
        int bw = 200, bh = 52, by = y + h - 84;
        int ux = x + w - 32 - bw, lx = ux - 16 - bw;
        gfx_rrect(c, ux, by, bw, bh, 26, t->accent, 255);
        gfx_rrect(c, lx, by, bw, bh, 26, t->surface2, 255);
        int uw = 36 + text_width(19, T(S_UPD_NOW)), lw = 36 + text_width(19, T(S_UPD_LATER));
        gfx_circle(c, ux + (bw - uw) / 2 + 13, by + bh / 2, 13, t->on_accent, 255);
        text_draw_center(c, ux + (bw - uw) / 2 + 13, by + bh / 2 + 6, 16, t->accent, "A");
        text_draw(c, ux + (bw - uw) / 2 + 36, by + bh / 2 + 7, 19, t->on_accent, T(S_UPD_NOW));
        gfx_circle(c, lx + (bw - lw) / 2 + 13, by + bh / 2, 13, t->text, 255);
        text_draw_center(c, lx + (bw - lw) / 2 + 13, by + bh / 2 + 6, 16, t->surface2, "B");
        text_draw(c, lx + (bw - lw) / 2 + 36, by + bh / 2 + 7, 19, t->text, T(S_UPD_LATER));
    } else if (u.state == UPD_DOWNLOADING) {
        text_draw(c, x + 32, y + 56, 28, t->text, T(S_UPD_DOWNLOADING));
        int bx = x + 32, bw = w - 64, by = y + 150;
        gfx_rrect(c, bx, by, bw, 14, 7, t->surface2, 255);
        int fw = u.total ? (int)((double)bw * u.done / u.total) : 0;
        if (fw > 0) gfx_rrect(c, bx, by, fw < 14 ? 14 : fw, 14, 7, t->accent, 255);
        snprintf(line, sizeof line, "%.1f / %.1f MB", u.done / 1048576.0, u.total / 1048576.0);
        text_draw(c, bx, by + 50, 18, t->text2, line);
    } else if (u.state == UPD_DONE) {
        text_draw(c, x + 32, y + 56, 28, t->text, T(S_UPD_DONE));
        snprintf(line, sizeof line, "NXGallery %s", u.latest);
        text_draw(c, x + 32, y + 100, 20, t->text2, line);
        text_draw(c, x + 32, y + 160, 20, t->text, T(S_UPD_RESTART));
    } else {
        snprintf(line, sizeof line, T(S_UPD_FAILED), strcmp(u.error, "offline") ? u.error : T(S_UPD_OFFLINE));
        text_draw(c, x + 32, y + 56, 26, t->text, T(S_UPD_TITLE));
        text_draw_fit(c, x + 32, y + 110, 18, t->text2, line, w - 64);
        draw_button(c, x + 32, y + h - 52, "B", t);
        text_draw(c, x + 70, y + h - 46, 17, t->text2, T(S_H_BACK));
    }
}

static void setting_value(int row, char *out, size_t len) {
    switch (row) {
    case SET_LANG: snprintf(out, len, "%s", g_set.lang ? "Español" : "English"); break;
    case SET_THEME: snprintf(out, len, "%s", T(g_set.theme ? S_LIGHT : S_DARK)); break;
    case SET_INITIAL: snprintf(out, len, "%d", g_set.initial_items); break;
    case SET_COLUMNS: snprintf(out, len, "%d", g_set.columns); break;
    case SET_SORT: snprintf(out, len, "%s", T(g_set.sort_oldest ? S_OLDEST : S_NEWEST)); break;
    case SET_GROUP: snprintf(out, len, "%s", T(g_set.group_by_day ? S_ON : S_OFF)); break;
    case SET_PIN: snprintf(out, len, "%s", T(g_set.share_pin ? S_ON : S_OFF)); break;
    case SET_NAMES: snprintf(out, len, "%s", T(g_set.name_style ? S_NAME_DATE : S_NAME_GAME)); break;
    case SET_UPDATES: snprintf(out, len, "%s", T(g_set.auto_update ? S_ON : S_OFF)); break;
    default: out[0] = 0;
    }
}

static void render_settings(Canvas *c, Theme *t) {
    gfx_clear(c, t->bg);
    int x = MARGIN;
    x += text_draw(c, x, 52, 30, t->text, "NX");
    x += text_draw(c, x, 52, 30, t->accent, "Gallery");
    text_draw(c, x + 24, 52, 30, t->text2, T(S_SETTINGS));
    draw_status(c, t, SCREEN_W - MARGIN, 49);
    gfx_rect(c, 0, TOP_H - 1, SCREEN_W, 1, t->line, 255);

    static const StrId labels[SET_COUNT] = {S_SET_LANG, S_SET_THEME, S_SET_ACCENT, S_SET_INITIAL, S_SET_COLUMNS,
                                            S_SET_SORT, S_SET_GROUP, S_SET_PIN, S_SET_NAMES, S_SET_UPDATES, S_SET_CHECK, S_SET_RESET};
    static const StrId descs[SET_COUNT] = {S_SET_LANG_DESC, S_SET_THEME_DESC, S_SET_ACCENT_DESC, S_SET_INITIAL_DESC, S_SET_COLUMNS_DESC,
                                           S_SET_SORT_DESC, S_SET_GROUP_DESC, S_SET_PIN_DESC, S_SET_NAMES_DESC, S_SET_UPDATES_DESC, S_SET_CHECK_DESC, S_SET_RESET_DESC};
    int listw = 760;
    int y = TOP_H + 16;
    for (int i = 0; i < SET_COUNT; i++) {
        bool f = i == s_set_focus;
        if (f) gfx_rrect(c, MARGIN - 12, y, listw + 24, 40, 12, t->surface2, 255);
        if (f) gfx_rrect(c, MARGIN - 12, y + 6, 5, 28, 2, t->accent, 255);
        y -= 3;
        text_draw(c, MARGIN + 8, y + 31, 20, (i == SET_RESET || i == SET_CHECK) ? t->accent : t->text, T(labels[i]));
        if (i == SET_ACCENT) {
            int sx = MARGIN + listw - ACCENT_COUNT * 34;
            for (int k = 0; k < ACCENT_COUNT; k++) {
                int cx = sx + k * 34 + 14, cy = y + 24;
                gfx_circle(c, cx, cy, 11, k_accents[k], 255);
                if (k == g_set.accent) gfx_rrect_outline(c, cx - 16, cy - 16, 32, 32, 16, 3, t->text, 255);
            }
        } else if (i != SET_RESET && i != SET_CHECK) {
            char v[96];
            setting_value(i, v, sizeof v);
            int vw = text_width(19, v);
            int vx = MARGIN + listw - vw - (f ? 28 : 0);
            text_draw(c, vx, y + 31, 19, f ? t->text : t->text2, v);
            if (f) {
                text_draw(c, vx - 24, y + 31, 19, t->accent, "<");
                text_draw(c, MARGIN + listw - 14, y + 31, 19, t->accent, ">");
            }
        }
        if (i == SET_CHECK) {
            char v[96];
            update_status_text(v, sizeof v);
            text_draw(c, MARGIN + listw - text_width(17, v), y + 31, 17, t->text2, v);
        }
        y += 47;
    }
    // side panel: description + preview
    int px = MARGIN + listw + 56, pw = SCREEN_W - px - MARGIN;
    gfx_rrect(c, px, TOP_H + 16, pw, 496, 18, t->surface, 255);
    text_draw(c, px + 24, TOP_H + 56, 22, t->text, T(labels[s_set_focus]));
    // wrap description
    const char *d = T(descs[s_set_focus]);
    char line[256];
    int ly = TOP_H + 92;
    size_t n = 0;
    line[0] = 0;
    const char *p = d;
    while (*p) {
        const char *sp = strchr(p, ' ');
        size_t wl = sp ? (size_t)(sp - p) : strlen(p);
        char test[256];
        snprintf(test, sizeof test, "%s%s%.*s", line, n ? " " : "", (int)wl, p);
        if (text_width(18, test) > pw - 48 && n) {
            text_draw(c, px + 24, ly, 18, t->text2, line);
            ly += 26;
            snprintf(line, sizeof line, "%.*s", (int)wl, p);
        } else {
            snprintf(line, sizeof line, "%s", test);
        }
        n = strlen(line);
        p += wl;
        while (*p == ' ') p++;
    }
    if (n) { text_draw(c, px + 24, ly, 18, t->text2, line); ly += 26; }
    // preview: a mini gallery in the current theme and accent
    int vx = px + 24, vy = TOP_H + 300, vw = pw - 48, vh = 150;
    gfx_rrect(c, vx, vy, vw, vh, 12, t->bg, 255);
    gfx_rrect(c, vx + 12, vy + 12, 60, 20, 10, t->accent, 255);
    gfx_rrect(c, vx + 80, vy + 12, 60, 20, 10, t->surface2, 255);
    int pc = g_set.columns;
    int pgap = 6, pcw = (vw - 24 - (pc - 1) * pgap) / pc, pch = pcw * 9 / 16;
    for (int r = 0; r < 2; r++)
        for (int k = 0; k < pc; k++) {
            int cx = vx + 12 + k * (pcw + pgap), cy = vy + 44 + r * (pch + pgap);
            if (cy + pch > vy + vh - 8) continue;
            gfx_rrect(c, cx, cy, pcw, pch, 5, t->surface2, 255);
            if (r == 0 && k == 0) gfx_rrect_outline(c, cx - 2, cy - 2, pcw + 4, pch + 4, 6, 2, t->accent, 255);
        }
    text_draw(c, px + 24, TOP_H + 476, 15, t->text2, T(S_SET_ABOUT));
    draw_bottom(c, t);
    const char *b[] = {"<  >", "A", "B"};
    const char *l[] = {T(S_H_CHANGE), T(S_H_CHANGE), T(S_H_BACK)};
    draw_hints(c, t, b + 1, l + 1, 2);
    draw_button(c, MARGIN, SCREEN_H - BOTTOM_H / 2, b[0], t);
    text_draw(c, MARGIN + text_width(16, b[0]) + 24, SCREEN_H - BOTTOM_H / 2 + 6, 18, t->text, T(S_H_CHANGE));
    draw_toast(c, t);
}

static void render_loading(Canvas *c, Theme *t) {
    gfx_clear(c, t->bg);
    int x = SCREEN_W / 2 - (text_width(40, "NX") + text_width(40, "Gallery")) / 2;
    x += text_draw(c, x, SCREEN_H / 2 - 10, 40, t->text, "NX");
    text_draw(c, x, SCREEN_H / 2 - 10, 40, t->accent, "Gallery");
    text_draw_center(c, SCREEN_W / 2, SCREEN_H / 2 + 40, 20, t->text2, T(S_LOADING));
}

bool app_render(Canvas *c, bool force) {
    Theme t = theme_current();
    if (!s_scanned) {
        static bool shown;
        if (!shown) { render_loading(c, &t); shown = true; return true; }
        do_scan();
        force = true;
    }
    if (!s_dirty && !force) return false;
    s_dirty = false;
    if (!s_scan_ok && !g_item_count) {
        gfx_clear(c, t.bg);
        draw_top(c, &t, NULL);
        text_draw_center(c, SCREEN_W / 2, SCREEN_H / 2, 24, t.text, T(S_ALBUM_ERROR));
        return true;
    }
    switch (s_screen) {
    case SCR_GALLERY: render_gallery(c, &t); break;
    case SCR_GAMES: render_games(c, &t); break;
    case SCR_VIEWER: render_viewer(c, &t); break;
    case SCR_SHARE: render_share(c, &t); break;
    case SCR_SETTINGS: render_settings(c, &t); break;
    }
    draw_play_dialog(c, &t);
    draw_update_dialog(c, &t);
    return true;
}

#ifdef NXGALLERY_PC
double pc_player_pos(void) { return s_player ? player_position(s_player) : -1; }
#endif

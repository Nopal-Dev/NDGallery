// NDGallery - settings and translations
#pragma once
#include "common.h"

#define ACCENT_COUNT 8

typedef struct {
    int lang;          // 0 English, 1 Spanish
    int theme;         // 0 dark, 1 light
    int accent;        // index into accent palette
    int initial_items; // items loaded at start (and per "load more" step)
    int columns;       // grid columns
    int sort_oldest;   // 0 newest first, 1 oldest first
    int group_by_day;  // 0/1
    int share_pin;     // 0/1
    int name_style;    // 0 "Game_date", 1 date only
    int auto_update;   // check for updates when the app starts
} Settings;

extern Settings g_set;

void settings_defaults(Settings *s);
void settings_load(void);
void settings_save(void);

extern const int  k_initial_options[];
extern const int  k_initial_option_count;
extern const u32  k_accents[ACCENT_COUNT];

typedef struct {
    u32 bg, surface, surface2, text, text2, line, accent, on_accent;
} Theme;
Theme theme_current(void);

/* ---------- strings ---------- */
typedef enum {
    S_TAB_ALL, S_TAB_SHOTS, S_TAB_VIDEOS, S_TAB_GAMES,
    S_ITEMS, S_LOADING, S_EMPTY, S_EMPTY_HINT, S_ALBUM_ERROR,
    S_SHOWING, S_LOAD_MORE_HINT,
    S_H_OPEN, S_H_BACK, S_H_SELECT, S_H_SHARE, S_H_SETTINGS, S_H_EXIT, S_H_TAB, S_H_ZOOM, S_H_PREVNEXT, S_H_CHANGE, S_H_TOGGLE, S_H_DONE,
    S_SELECTED, S_VIDEO, S_VIDEO_NOTE, S_SCREENSHOT,
    S_SHARE_TITLE, S_SHARE_STEP1, S_SHARE_STEP2, S_SHARE_STEP3, S_SHARE_PIN, S_SHARE_NO_PIN,
    S_SHARE_RUNNING, S_SHARE_REQUESTS, S_SHARE_NO_NET, S_SHARE_ERROR, S_SHARE_SELECTED_NOTE,
    S_SETTINGS, S_SET_LANG, S_SET_THEME, S_SET_ACCENT, S_SET_INITIAL, S_SET_COLUMNS, S_SET_SORT,
    S_SET_GROUP, S_SET_PIN, S_SET_NAMES, S_SET_RESET, S_SET_ABOUT,
    S_DARK, S_LIGHT, S_NEWEST, S_OLDEST, S_ON, S_OFF, S_NAME_GAME, S_NAME_DATE, S_RESET_DONE,
    S_SET_LANG_DESC, S_SET_THEME_DESC, S_SET_ACCENT_DESC, S_SET_INITIAL_DESC, S_SET_COLUMNS_DESC,
    S_SET_SORT_DESC, S_SET_GROUP_DESC, S_SET_PIN_DESC, S_SET_NAMES_DESC, S_SET_RESET_DESC,
    S_GAME_FILES, S_UNKNOWN_GAME, S_SYSTEM,
    S_SET_UPDATES, S_SET_UPDATES_DESC, S_SET_CHECK, S_SET_CHECK_DESC,
    S_UPD_CHECKING, S_UPD_LATEST, S_UPD_AVAILABLE, S_UPD_ERROR, S_UPD_TITLE, S_UPD_BODY, S_UPD_NOW, S_UPD_LATER,
    S_UPD_DOWNLOADING, S_UPD_DONE, S_UPD_RESTART, S_UPD_FAILED, S_H_PLAYPAUSE, S_H_SEEK, S_PLAYER_ERROR, S_PLAYER_LOADING, S_UPD_OFFLINE, S_H_STATS, S_APPLET_TIP, S_ST_DECODE, S_ST_SHOWN, S_ST_DROPPED, S_ST_LEVEL, S_ST_THREADS, S_ST_MODE, S_ST_MEM, S_ST_APP, S_ST_APPLET,
    S_H_PLAY, S_PLAY_TITLE, S_PLAY_BODY, S_PLAY_GO, S_PLAY_CANCEL, S_PLAY_APPLET, S_PLAY_FAILED, S_PLAY_NOT_INSTALLED,
    S_COUNT
} StrId;

const char *T(StrId id);
const char *month_name(int m);     // 1..12
const char *weekday_name(int w);   // 0 = Sunday
void format_day(char *out, size_t len, int y, int m, int d);

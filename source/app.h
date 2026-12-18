// NXGallery - shared app state
#pragma once
#include "common.h"
#include "gfx.h"

extern AlbumItem *g_items;
extern int        g_item_count;
extern AlbumGame *g_games;
extern int        g_game_count;

// indices (into g_items) selected in the gallery; shown first on the web page
extern int  g_sel[];
extern int  g_sel_count;
#define MAX_SEL 4096

bool app_init(void);
void app_exit(void);
// returns false when the app wants to quit
bool app_update(const Input *in);
// returns true if something was drawn (needs present)
bool app_render(Canvas *c, bool force);

/* server */
bool server_start(int *port_out);
void server_stop(void);
bool server_running(void);
int  server_files_sent(void);
const char *server_pin(void);

/* helpers shared with server */
const char *game_name_of(const AlbumItem *it);
void        download_name(const AlbumItem *it, char *out, size_t len);

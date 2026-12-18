// NDGallery - clip player (FFmpeg software decoding)
#pragma once
#include "common.h"
#include "gfx.h"

typedef struct Player Player;

typedef struct {
    float decode_fps, shown_fps;
    int dropped, lag_level, queue, threads;
    bool in_memory, applet_mode;
} PlayerStats;

typedef enum { PLAYER_LOADING, PLAYER_PLAYING, PLAYER_PAUSED, PLAYER_ENDED, PLAYER_ERROR } PlayerState;

Player     *player_open(const AlbumItem *it);
void        player_close(Player *p);
// Returns the frame that should be shown now (or NULL if none yet). The image stays valid until the next call.
const Image *player_frame(Player *p);
PlayerState player_state(Player *p);
double      player_position(Player *p);   // seconds
double      player_duration(Player *p);   // seconds
void        player_toggle_pause(Player *p);
bool        player_is_paused(Player *p);
void        player_seek(Player *p, double seconds_abs);
void        player_restart(Player *p);
PlayerStats player_stats(Player *p);

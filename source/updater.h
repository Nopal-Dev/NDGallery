// NXGallery - in-app updates from GitHub Releases
#pragma once
#include "common.h"

typedef enum {
    UPD_IDLE,
    UPD_CHECKING,
    UPD_UP_TO_DATE,
    UPD_AVAILABLE,
    UPD_DOWNLOADING,
    UPD_DONE,
    UPD_ERROR,
} UpdState;

typedef struct {
    UpdState state;
    char latest[32];       // e.g. "0.3.0"
    char notes[512];       // first lines of the release notes
    u64  done, total;      // download progress (bytes)
    char error[128];
} UpdInfo;

void    updater_check(void);       // starts a background check
void    updater_download(void);    // starts downloading the new .nro (after UPD_AVAILABLE)
UpdInfo updater_info(void);
void    updater_reset(void);       // back to idle (e.g. dismissed)
int     version_compare(const char *a, const char *b);   // <0, 0, >0

// For testing: override the API base URL (default https://api.github.com) and add a CA certificate (PEM).
void updater_set_api_base(const char *base);
void updater_add_ca(const char *pem);

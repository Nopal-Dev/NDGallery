// NDGallery - Switch platform layer (libnx)
#include <switch.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <arpa/inet.h>
#include <stdlib.h>
#include <malloc.h>
#include "../common.h"

static Framebuffer s_fb;
static PadState    s_pad;
static bool        s_net, s_nifm, s_pl, s_set, s_psm;
static PlFontData  s_font;
static bool        s_was_touching;
static u32         s_repeat_mask;
static u64         s_repeat_next;

bool plat_init(void) {
    // the app was called NXGallery before 0.3.0: keep the user's settings
    {
        struct stat st;
        if (stat("sdmc:/config/NDGallery", &st) != 0 && stat("sdmc:/config/NXGallery", &st) == 0)
            rename("sdmc:/config/NXGallery", "sdmc:/config/NDGallery");
    }

    s_set = R_SUCCEEDED(setInitialize());
    s_pl = R_SUCCEEDED(plInitialize(PlServiceType_User));
    s_net = R_SUCCEEDED(socketInitializeDefault());
    s_nifm = R_SUCCEEDED(nifmInitialize(NifmServiceType_User));
    s_psm = R_SUCCEEDED(psmInitialize());
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&s_pad);
    hidInitializeTouchScreen();
    if (R_FAILED(framebufferCreate(&s_fb, nwindowGetDefault(), SCREEN_W, SCREEN_H, PIXEL_FORMAT_RGBA_8888, 2))) return false;
    framebufferMakeLinear(&s_fb);
    mkdir("sdmc:/config", 0777);
    mkdir(plat_config_dir(), 0777);
    return true;
}

void plat_exit(void) {
    framebufferClose(&s_fb);
    if (s_psm) psmExit();
    if (s_nifm) nifmExit();
    if (s_net) socketExit();
    if (s_pl) plExit();
    if (s_set) setExit();
}

bool plat_loop(void) { return appletMainLoop(); }

u64 plat_ms(void) { return armTicksToNs(armGetSystemTick()) / 1000000ULL; }
void plat_sleep_ms(int ms) { svcSleepThread((s64)ms * 1000000LL); }

static u32 map_buttons(u64 b) {
    u32 o = 0;
    if (b & HidNpadButton_A) o |= BTN_A;
    if (b & HidNpadButton_B) o |= BTN_B;
    if (b & HidNpadButton_X) o |= BTN_X;
    if (b & HidNpadButton_Y) o |= BTN_Y;
    if (b & HidNpadButton_L) o |= BTN_L;
    if (b & HidNpadButton_R) o |= BTN_R;
    if (b & HidNpadButton_ZL) o |= BTN_ZL;
    if (b & HidNpadButton_ZR) o |= BTN_ZR;
    if (b & HidNpadButton_Plus) o |= BTN_PLUS;
    if (b & HidNpadButton_Minus) o |= BTN_MINUS;
    if (b & (HidNpadButton_Up | HidNpadButton_StickLUp)) o |= BTN_UP;
    if (b & (HidNpadButton_Down | HidNpadButton_StickLDown)) o |= BTN_DOWN;
    if (b & (HidNpadButton_Left | HidNpadButton_StickLLeft)) o |= BTN_LEFT;
    if (b & (HidNpadButton_Right | HidNpadButton_StickLRight)) o |= BTN_RIGHT;
    if (b & HidNpadButton_StickRUp) o |= BTN_RS_UP;
    if (b & HidNpadButton_StickRDown) o |= BTN_RS_DOWN;
    return o;
}

void plat_input(Input *in) {
    padUpdate(&s_pad);
    u32 held = map_buttons(padGetButtons(&s_pad));
    u32 down = map_buttons(padGetButtonsDown(&s_pad));
    // key repeat for navigation
    const u32 rep = BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT | BTN_RS_UP | BTN_RS_DOWN;
    u64 now = plat_ms();
    if (down & rep) { s_repeat_mask = down & rep; s_repeat_next = now + 380; }
    else if ((held & s_repeat_mask) && now >= s_repeat_next) { down |= held & s_repeat_mask; s_repeat_next = now + 85; }
    else if (!(held & s_repeat_mask)) s_repeat_mask = 0;
    in->down = down;
    in->held = held;
    HidAnalogStickState l = padGetStickPos(&s_pad, 0), r = padGetStickPos(&s_pad, 1);
    in->lx = l.x / 32767.0f; in->ly = l.y / 32767.0f;
    in->rx = r.x / 32767.0f; in->ry = r.y / 32767.0f;
    HidTouchScreenState ts = {0};
    bool touching = hidGetTouchScreenStates(&ts, 1) && ts.count > 0;
    in->touch_start = touching && !s_was_touching;
    in->touch_end = !touching && s_was_touching;
    in->touching = touching;
    in->touch_count = touching ? (int)ts.count : 0;
    if (touching) { in->tx = (int)ts.touches[0].x; in->ty = (int)ts.touches[0].y; }
    if (touching && ts.count > 1) { in->tx2 = (int)ts.touches[1].x; in->ty2 = (int)ts.touches[1].y; }
    s_was_touching = touching;
}

u32 *plat_fb_begin(int *stride_px) {
    u32 stride = 0;
    u32 *p = framebufferBegin(&s_fb, &stride);
    *stride_px = (int)(stride / 4);
    return p;
}

void plat_fb_end(void) { framebufferEnd(&s_fb); }

const void *plat_font(size_t *size) {
    if (!s_pl || R_FAILED(plGetSharedFontByType(&s_font, PlSharedFontType_Standard))) return NULL;
    *size = s_font.size;
    return s_font.address;
}

bool plat_get_ip(char *out, size_t len) {
    if (!s_nifm) return false;
    u32 ip = 0;
    if (R_FAILED(nifmGetCurrentIpAddress(&ip)) || !ip) return false;
    struct in_addr a;
    a.s_addr = ip;
    snprintf(out, len, "%s", inet_ntoa(a));
    return true;
}

const char *plat_config_dir(void) { return "sdmc:/config/NDGallery"; }

int plat_system_lang(void) {
    if (!s_set) return 0;
    u64 code = 0;
    SetLanguage lang;
    if (R_FAILED(setGetSystemLanguage(&code)) || R_FAILED(setMakeLanguage(code, &lang))) return 0;
    return (lang == SetLanguage_ES || lang == SetLanguage_ES419) ? 1 : 0;
}

/* ---------------- misc ---------------- */
static char s_self[512] = "sdmc:/switch/NDGallery.nro";

void plat_set_self_path(const char *argv0) {
    if (!argv0 || !argv0[0]) return;
    if (!strncmp(argv0, "sdmc:", 5)) snprintf(s_self, sizeof s_self, "%s", argv0);
    else if (argv0[0] == '/') snprintf(s_self, sizeof s_self, "sdmc:%s", argv0);
}
const char *plat_self_path(void) { return s_self; }

void plat_relaunch(void) {
    if (envHasNextLoad()) envSetNextLoad(s_self, s_self);
}

void plat_cpu_boost(bool on) { appletSetCpuBoostMode(on ? ApmCpuBoostMode_FastLoad : ApmCpuBoostMode_Normal); }

void plat_rand(void *buf, size_t len) { randomGet(buf, len); }

/* ---------------- audio (audout) ---------------- */
#define AUD_BUFS   6
#define AUD_FRAMES 1024
#define AUD_BYTES  (AUD_FRAMES * 4)   /* 4096: already 0x1000-aligned */
static AudioOutBuffer s_ab[AUD_BUFS];
static void *s_amem[AUD_BUFS];
static bool s_abusy[AUD_BUFS];
static int s_acur = -1;            /* buffer being filled */
static u32 s_afill;                /* frames in s_acur */
static bool s_aopen;
static u64 s_abase;                /* played count at open/flush */
static Mutex s_amutex;

static void aud_reap(bool wait) {
    AudioOutBuffer *rel = NULL;
    u32 cnt = 0;
    if (wait) audoutWaitPlayFinish(&rel, &cnt, 100000000ULL);
    else audoutGetReleasedAudioOutBuffer(&rel, &cnt);
    while (cnt && rel) {
        for (int i = 0; i < AUD_BUFS; i++) if (&s_ab[i] == rel) s_abusy[i] = false;
        rel = NULL; cnt = 0;
        audoutGetReleasedAudioOutBuffer(&rel, &cnt);
    }
}

bool plat_audio_open(void) {
    if (s_aopen) return true;
    if (R_FAILED(audoutInitialize())) return false;
    if (R_FAILED(audoutStartAudioOut())) { audoutExit(); return false; }
    for (int i = 0; i < AUD_BUFS; i++) {
        if (!s_amem[i]) s_amem[i] = memalign(0x1000, AUD_BYTES);
        memset(&s_ab[i], 0, sizeof s_ab[i]);
        s_ab[i].buffer = s_amem[i];
        s_ab[i].buffer_size = AUD_BYTES;
        s_abusy[i] = false;
    }
    mutexInit(&s_amutex);
    s_acur = -1;
    s_afill = 0;
    u64 played = 0;
    audoutGetAudioOutPlayedSampleCount(&played);
    s_abase = played;
    s_aopen = true;
    return true;
}

void plat_audio_write(const int16_t *pcm, int frames) {
    if (!s_aopen) return;
    while (frames > 0) {
        mutexLock(&s_amutex);
        if (s_acur < 0) {
            aud_reap(false);
            for (int i = 0; i < AUD_BUFS; i++) if (!s_abusy[i]) { s_acur = i; s_afill = 0; break; }
            if (s_acur < 0) {
                mutexUnlock(&s_amutex);
                mutexLock(&s_amutex);
                aud_reap(true); /* queue full: wait until a buffer is played */
                mutexUnlock(&s_amutex);
                continue;
            }
        }
        u32 n = AUD_FRAMES - s_afill;
        if ((int)n > frames) n = (u32)frames;
        memcpy((u8 *)s_amem[s_acur] + s_afill * 4, pcm, n * 4);
        s_afill += n;
        pcm += n * 2;
        frames -= (int)n;
        if (s_afill == AUD_FRAMES) {
            s_ab[s_acur].data_size = AUD_BYTES;
            s_ab[s_acur].data_offset = 0;
            armDCacheFlush(s_amem[s_acur], AUD_BYTES);
            s_abusy[s_acur] = true;
            audoutAppendAudioOutBuffer(&s_ab[s_acur]);
            s_acur = -1;
        }
        mutexUnlock(&s_amutex);
    }
}

u64 plat_audio_played(void) {
    if (!s_aopen) return 0;
    u64 played = 0;
    audoutGetAudioOutPlayedSampleCount(&played);
    return played >= s_abase ? played - s_abase : 0;
}

void plat_audio_flush(void) {
    if (!s_aopen) return;
    mutexLock(&s_amutex);
    bool flushed = false;
    audoutFlushAudioOutBuffers(&flushed);
    /* wait for the flushed buffers to come back */
    for (int tries = 0; tries < 20; tries++) {
        bool any = false;
        for (int i = 0; i < AUD_BUFS; i++) any |= s_abusy[i];
        if (!any) break;
        aud_reap(true);
    }
    for (int i = 0; i < AUD_BUFS; i++) s_abusy[i] = false;
    s_acur = -1;
    s_afill = 0;
    u64 played = 0;
    audoutGetAudioOutPlayedSampleCount(&played);
    s_abase = played;
    mutexUnlock(&s_amutex);
}

void plat_audio_close(void) {
    if (!s_aopen) return;
    audoutStopAudioOut();
    audoutExit();
    s_aopen = false;
}

bool plat_is_applet_mode(void) {
    AppletType t = appletGetAppletType();
    return t != AppletType_Application && t != AppletType_SystemApplication;
}

bool plat_clock(int *hour, int *minute) {
    u64 ts = 0;
    TimeCalendarTime cal;
    TimeCalendarAdditionalInfo info;
    if (R_FAILED(timeGetCurrentTime(TimeType_LocalSystemClock, &ts)) || R_FAILED(timeToCalendarTimeWithMyRule(ts, &cal, &info))) return false;
    *hour = cal.hour;
    *minute = cal.minute;
    return true;
}

bool plat_battery(int *percent, bool *charging) {
    if (!s_psm) return false;
    u32 pct = 0;
    PsmChargerType ct = PsmChargerType_Unconnected;
    if (R_FAILED(psmGetBatteryChargePercentage(&pct))) return false;
    psmGetChargerType(&ct);
    *percent = (int)pct;
    *charging = ct != PsmChargerType_Unconnected;
    return true;
}

int plat_launch_game(u64 app_id) {
    if (plat_is_applet_mode()) return 1;
    return R_SUCCEEDED(appletRequestLaunchApplication(app_id, NULL)) ? 0 : 2;
}

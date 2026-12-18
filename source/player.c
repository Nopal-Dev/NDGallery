// NDGallery - clip player
//
// Pipeline (three threads):
//   decoder thread: reads the whole clip into memory, demuxes and decodes it with FFmpeg,
//                   converts video to RGBA frames (queue) and audio to PCM (ring buffer)
//   audio thread:   feeds the PCM ring to the platform audio output
//   main thread:    shows the frame whose time has come, using the audio position as clock
//
// The decoder never waits for the audio output, and when it falls behind it first skips the
// H.264 loop filter and then non-reference frames, so playback stays smooth on the Switch CPU.
#include "player.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <pthread.h>
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/opt.h>
#include <libavutil/channel_layout.h>

#define QSIZE       6
#define OUT_W       SCREEN_W
#define OUT_H       SCREEN_H
#define IO_BUF      (64 * 1024)
#define RING_FRAMES (48000)          // 1 s of stereo PCM
#define MAX_INMEM   (96u * 1024 * 1024)

typedef struct { Image img; double pts; } VFrame;

struct Player {
    AlbumItem item;
    u64 handle, size;
    bool handle_open;

    // whole clip in memory (or a chunk cache when too big)
    u8 *data;
    s64 pos;
    u8 *chunk;
    s64 chunk_off;
    bool chunk_valid;

    AVFormatContext *fmt;
    AVIOContext *avio;
    AVCodecContext *vdec, *adec;
    int vidx, aidx;
    struct SwsContext *sws;
    SwrContext *swr;
    double duration;

    pthread_t th, ath;
    bool th_started, ath_started;
    pthread_mutex_t m;
    volatile bool quit, paused, eof, error, ready;
    volatile double seek_req;

    // video queue
    VFrame q[QSIZE];
    int qr, qn;
    Image shown;
    double shown_pts;
    volatile bool have_shown;

    // audio ring
    int16_t *ring;
    int rr, rw, rn;                // in frames
    volatile bool audio_flush_req;
    bool audio_ok;
    volatile double audio_base;
    volatile bool audio_base_set;
    u64 audio_pushed;

    // clock without audio
    u64 sys_start;
    double sys_base;
    bool sys_started;
    double pause_pos;

    // adaptive decoding
    volatile int lag_level;        // 0 normal, 1 skip loop filter, 2 skip non-reference frames, 3 keyframes only
    u64 last_conv_ms;              // last time a frame was converted for display
    u64 lag_ok_since;

    // stats
    volatile int st_dec, st_drop;
    int st_shown;
    u64 st_t0;
    PlayerStats stats;
};

/* ---------- I/O for FFmpeg ---------- */
static int io_read(void *opaque, uint8_t *buf, int n) {
    Player *p = opaque;
    if ((u64)p->pos >= p->size) return AVERROR_EOF;
    s64 left = (s64)p->size - p->pos;
    if (n > left) n = (int)left;
    if (p->data) {
        memcpy(buf, p->data + p->pos, (size_t)n);
        p->pos += n;
        return n;
    }
    s64 aligned = p->pos & ~(s64)(ALBUM_VIDEO_CHUNK - 1);
    if (!p->chunk_valid || aligned != p->chunk_off) {
        u64 actual = 0;
        if (!album_video_read(p->handle, aligned, p->chunk, ALBUM_VIDEO_CHUNK, &actual)) return AVERROR(EIO);
        p->chunk_off = aligned;
        p->chunk_valid = true;
    }
    s64 in_chunk = p->pos - aligned;
    s64 avail = ALBUM_VIDEO_CHUNK - in_chunk;
    if (n > avail) n = (int)avail;
    memcpy(buf, p->chunk + in_chunk, (size_t)n);
    p->pos += n;
    return n;
}

static int64_t io_seek(void *opaque, int64_t off, int whence) {
    Player *p = opaque;
    if (whence & AVSEEK_SIZE) return (int64_t)p->size;
    whence &= ~AVSEEK_FORCE;
    s64 np;
    if (whence == SEEK_SET) np = off;
    else if (whence == SEEK_CUR) np = p->pos + off;
    else if (whence == SEEK_END) np = (s64)p->size + off;
    else return -1;
    if (np < 0) return -1;
    p->pos = np;
    return np;
}

/* ---------- clock ---------- */
static double clock_now(Player *p) {
    if (p->audio_ok) {
        if (!p->audio_base_set) return -1;
        return p->audio_base + (double)plat_audio_played() / 48000.0;
    }
    if (!p->sys_started) return -1;
    if (p->paused) return p->pause_pos;
    return p->sys_base + (double)(plat_ms() - p->sys_start) / 1000.0;
}

/* ---------- audio ring + thread ---------- */
static void ring_push(Player *p, const int16_t *pcm, int frames) {
    while (frames > 0 && !p->quit && isnan(p->seek_req)) {
        pthread_mutex_lock(&p->m);
        int room = RING_FRAMES - p->rn;
        int n = frames < room ? frames : room;
        for (int i = 0; i < n; i++) {
            p->ring[p->rw * 2] = pcm[i * 2];
            p->ring[p->rw * 2 + 1] = pcm[i * 2 + 1];
            p->rw = (p->rw + 1) % RING_FRAMES;
        }
        p->rn += n;
        pthread_mutex_unlock(&p->m);
        pcm += n * 2;
        frames -= n;
        if (frames > 0) plat_sleep_ms(5);  // ring full: audio is well ahead, wait a bit
    }
}

static void *audio_thread(void *arg) {
    Player *p = arg;
    static int16_t buf[1024 * 2];
    while (!p->quit) {
        if (p->audio_flush_req) {
            pthread_mutex_lock(&p->m);
            p->rr = p->rw = p->rn = 0;
            pthread_mutex_unlock(&p->m);
            plat_audio_flush();
            p->audio_flush_req = false;
            continue;
        }
        if (p->paused) { plat_sleep_ms(10); continue; }
        pthread_mutex_lock(&p->m);
        int n = p->rn < 1024 ? p->rn : 1024;
        for (int i = 0; i < n; i++) {
            buf[i * 2] = p->ring[p->rr * 2];
            buf[i * 2 + 1] = p->ring[p->rr * 2 + 1];
            p->rr = (p->rr + 1) % RING_FRAMES;
        }
        p->rn -= n;
        pthread_mutex_unlock(&p->m);
        if (n == 0) { plat_sleep_ms(3); continue; }
        plat_audio_write(buf, n);
    }
    return NULL;
}

/* ---------- video queue ---------- */
static void queue_clear(Player *p) {
    pthread_mutex_lock(&p->m);
    p->qr = 0;
    p->qn = 0;
    pthread_mutex_unlock(&p->m);
}

static int queue_count(Player *p) {
    pthread_mutex_lock(&p->m);
    int n = p->qn;
    pthread_mutex_unlock(&p->m);
    return n;
}

static void push_video(Player *p, AVFrame *f, double pts) {
    while (!p->quit && isnan(p->seek_req) && queue_count(p) >= QSIZE) plat_sleep_ms(3);
    if (p->quit || !isnan(p->seek_req)) return;
    // drop frames that are already late without converting them (keep the first one so something shows)
    double now = clock_now(p);
    u64 ms = plat_ms();
    // a late frame is skipped, unless nothing was shown for a while (better a late frame than a frozen picture)
    if (p->have_shown && now >= 0 && pts < now - 0.5 && ms - p->last_conv_ms < 150) { p->st_drop++; return; }
    p->last_conv_ms = ms;
    p->sws = sws_getCachedContext(p->sws, f->width, f->height, f->format, OUT_W, OUT_H, AV_PIX_FMT_RGBA,
                                  SWS_FAST_BILINEAR, NULL, NULL, NULL);
    if (!p->sws) return;
    pthread_mutex_lock(&p->m);
    int slot = (p->qr + p->qn) % QSIZE;
    pthread_mutex_unlock(&p->m);
    VFrame *vf = &p->q[slot];
    uint8_t *dst[4] = {(uint8_t *)vf->img.px, NULL, NULL, NULL};
    int dst_ls[4] = {OUT_W * 4, 0, 0, 0};
    sws_scale(p->sws, (const uint8_t *const *)f->data, f->linesize, 0, f->height, dst, dst_ls);
    vf->pts = pts;
    pthread_mutex_lock(&p->m);
    p->qn++;
    pthread_mutex_unlock(&p->m);
}

static void push_audio(Player *p, AVFrame *f, double pts) {
    static int16_t out[8192 * 2];
    if (!p->audio_base_set) {
        p->audio_base = pts;
        p->audio_base_set = true;
    }
    uint8_t *o[1] = {(uint8_t *)out};
    int n = swr_convert(p->swr, o, 8192, (const uint8_t **)f->extended_data, f->nb_samples);
    if (n > 0) { ring_push(p, out, n); p->audio_pushed += (u64)n; }
}

static void apply_lag_level(Player *p) {
    if (!p->vdec) return;
    int lv = p->lag_level;
    p->vdec->skip_loop_filter = lv >= 1 ? AVDISCARD_ALL : AVDISCARD_NONREF;
    p->vdec->skip_frame = lv >= 3 ? AVDISCARD_NONKEY : lv >= 2 ? AVDISCARD_NONREF : AVDISCARD_DEFAULT;
}

static void do_seek(Player *p, double t) {
    if (t < 0) t = 0;
    if (p->duration > 0 && t > p->duration - 0.5) t = p->duration - 0.5;
    if (t < 0) t = 0;
    av_seek_frame(p->fmt, -1, (int64_t)(t * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
    if (p->vdec) avcodec_flush_buffers(p->vdec);
    if (p->adec) avcodec_flush_buffers(p->adec);
    queue_clear(p);
    if (p->audio_ok) {
        p->audio_flush_req = true;
        while (p->audio_flush_req && !p->quit) plat_sleep_ms(2);
    }
    p->audio_base_set = false;
    p->audio_pushed = 0;
    p->sys_started = false;
    p->eof = false;
}

static double frame_pts(Player *p, AVFrame *f, int idx) {
    int64_t ts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
    return ts == AV_NOPTS_VALUE ? 0 : ts * av_q2d(p->fmt->streams[idx]->time_base);
}

static AVCodecContext *open_decoder(AVStream *st, int threads) {
    const AVCodec *c = avcodec_find_decoder(st->codecpar->codec_id);
    if (!c) return NULL;
    AVCodecContext *ctx = avcodec_alloc_context3(c);
    if (!ctx) return NULL;
    avcodec_parameters_to_context(ctx, st->codecpar);
    if (threads > 1) {
        ctx->thread_count = threads;
        ctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    }
    ctx->flags2 |= AV_CODEC_FLAG2_FAST;
    if (avcodec_open2(ctx, c, NULL) < 0) { avcodec_free_context(&ctx); return NULL; }
    return ctx;
}

// Opens the clip, reads it into memory and prepares the decoders (on the worker thread, so the UI stays responsive)
static bool prepare(Player *p) {
    if (!album_video_open(&p->item, &p->handle, &p->size)) return false;
    p->handle_open = true;
    if (p->size > 0 && p->size <= MAX_INMEM) {
        u64 cap = (p->size + ALBUM_VIDEO_CHUNK - 1) & ~(u64)(ALBUM_VIDEO_CHUNK - 1);
        p->data = malloc(cap);
        if (p->data) {
            for (u64 off = 0; off < cap && !p->quit; off += ALBUM_VIDEO_CHUNK) {
                u64 actual = 0;
                if (!album_video_read(p->handle, (s64)off, p->data + off, ALBUM_VIDEO_CHUNK, &actual)) {
                    free(p->data);
                    p->data = NULL;
                    break;
                }
            }
            if (p->data) { album_video_close(p->handle); p->handle_open = false; }
        }
    }
    if (p->quit) return false;

    u8 *iob = av_malloc(IO_BUF);
    p->avio = avio_alloc_context(iob, IO_BUF, 0, p, io_read, NULL, io_seek);
    p->fmt = avformat_alloc_context();
    if (!p->avio || !p->fmt) return false;
    p->fmt->pb = p->avio;
    p->fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
    if (avformat_open_input(&p->fmt, NULL, NULL, NULL) < 0) { p->fmt = NULL; return false; }
    if (avformat_find_stream_info(p->fmt, NULL) < 0) return false;
    p->vidx = av_find_best_stream(p->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    p->aidx = av_find_best_stream(p->fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (p->vidx < 0) return false;
    int threads = plat_is_applet_mode() ? 2 : 3;
    p->stats.threads = threads;
    p->vdec = open_decoder(p->fmt->streams[p->vidx], threads);
    if (!p->vdec) return false;
    apply_lag_level(p);
    if (p->fmt->duration > 0) p->duration = p->fmt->duration / (double)AV_TIME_BASE;
    if (p->aidx >= 0) {
        p->adec = open_decoder(p->fmt->streams[p->aidx], 1);
        if (p->adec) {
            AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
            if (swr_alloc_set_opts2(&p->swr, &stereo, AV_SAMPLE_FMT_S16, 48000, &p->adec->ch_layout, p->adec->sample_fmt,
                                    p->adec->sample_rate, 0, NULL) == 0 && swr_init(p->swr) == 0) {
                p->ring = malloc(sizeof(int16_t) * 2 * RING_FRAMES);
                p->audio_ok = p->ring && plat_audio_open();
            }
            if (!p->audio_ok) { avcodec_free_context(&p->adec); p->aidx = -1; }
        }
    }
    if (p->audio_ok) {
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setstacksize(&at, 128 * 1024);
        p->ath_started = pthread_create(&p->ath, &at, audio_thread, p) == 0;
        pthread_attr_destroy(&at);
        if (!p->ath_started) { plat_audio_close(); p->audio_ok = false; }
    }
    return true;
}

static void *worker(void *arg) {
    Player *p = arg;
    if (!prepare(p)) { p->error = true; return NULL; }
    p->ready = true;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *f = av_frame_alloc();
    double drop_before = -1;
    int applied_lag = p->lag_level;
    while (!p->quit) {
        if (!isnan(p->seek_req)) {
            double t = p->seek_req;
            p->seek_req = NAN;
            do_seek(p, t);
            drop_before = t - 0.05;
        }
        if (applied_lag != p->lag_level) { applied_lag = p->lag_level; apply_lag_level(p); }
        if (p->paused || p->eof) { plat_sleep_ms(10); continue; }
        int r = av_read_frame(p->fmt, pkt);
        if (r < 0) {
            avcodec_send_packet(p->vdec, NULL);
            while (avcodec_receive_frame(p->vdec, f) == 0) push_video(p, f, frame_pts(p, f, p->vidx));
            p->eof = true;
            continue;
        }
        if (pkt->stream_index == p->vidx) {
            if (avcodec_send_packet(p->vdec, pkt) == 0) {
                while (avcodec_receive_frame(p->vdec, f) == 0) {
                    double pts = frame_pts(p, f, p->vidx);
                    p->st_dec++;
#ifdef NXGALLERY_PC
                    { static int slow = -1; if (slow < 0) slow = getenv("NXG_SLOW_MS") ? atoi(getenv("NXG_SLOW_MS")) : 0;
                      if (slow) plat_sleep_ms(slow); }   // test hook: simulate a slow CPU
#endif
                    if (drop_before >= 0 && pts < drop_before) continue;
                    drop_before = -1;
                    push_video(p, f, pts);
                }
            }
        } else if (pkt->stream_index == p->aidx && p->adec) {
            if (avcodec_send_packet(p->adec, pkt) == 0) {
                while (avcodec_receive_frame(p->adec, f) == 0) {
                    double pts = frame_pts(p, f, p->aidx);
                    if (drop_before >= 0 && pts < drop_before) continue;
                    push_audio(p, f, pts);
                }
            }
        }
        av_packet_unref(pkt);
    }
    av_frame_free(&f);
    av_packet_free(&pkt);
    return NULL;
}

/* ---------- public API ---------- */
Player *player_open(const AlbumItem *it) {
    Player *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->item = *it;
    p->seek_req = NAN;
    p->vidx = p->aidx = -1;
    pthread_mutex_init(&p->m, NULL);
    p->chunk = malloc(ALBUM_VIDEO_CHUNK);
    bool ok = p->chunk != NULL;
    for (int i = 0; i < QSIZE; i++) {
        p->q[i].img.w = OUT_W; p->q[i].img.h = OUT_H;
        p->q[i].img.px = malloc(sizeof(u32) * OUT_W * OUT_H);
        ok = ok && p->q[i].img.px;
    }
    p->shown.w = OUT_W; p->shown.h = OUT_H;
    p->shown.px = malloc(sizeof(u32) * OUT_W * OUT_H);
    ok = ok && p->shown.px;
    p->st_t0 = plat_ms();
    p->stats.applet_mode = plat_is_applet_mode();
    if (!ok) { p->error = true; return p; }
    plat_cpu_boost(true);
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 512 * 1024);
    int tr = pthread_create(&p->th, &at, worker, p);
    pthread_attr_destroy(&at);
    if (tr != 0) p->error = true;
    else p->th_started = true;
    return p;
}

void player_close(Player *p) {
    if (!p) return;
    p->quit = true;
    if (p->th_started) pthread_join(p->th, NULL);
    if (p->ath_started) pthread_join(p->ath, NULL);
    if (p->audio_ok) plat_audio_close();
    plat_cpu_boost(false);
    if (p->vdec) avcodec_free_context(&p->vdec);
    if (p->adec) avcodec_free_context(&p->adec);
    if (p->fmt) avformat_close_input(&p->fmt);
    if (p->avio) { av_freep(&p->avio->buffer); avio_context_free(&p->avio); }
    if (p->sws) sws_freeContext(p->sws);
    if (p->swr) swr_free(&p->swr);
    if (p->handle_open) album_video_close(p->handle);
    for (int i = 0; i < QSIZE; i++) free(p->q[i].img.px);
    free(p->shown.px);
    free(p->chunk);
    free(p->data);
    free(p->ring);
    pthread_mutex_destroy(&p->m);
    free(p);
}

static void update_stats(Player *p) {
    u64 now = plat_ms();
    if (now - p->st_t0 >= 1000) {
        float s = (now - p->st_t0) / 1000.0f;
        p->stats.decode_fps = p->st_dec / s;
        p->stats.shown_fps = p->st_shown / s;
        p->stats.dropped += p->st_drop;
        p->st_dec = p->st_shown = p->st_drop = 0;
        p->st_t0 = now;
    }
    p->stats.lag_level = p->lag_level;
    p->stats.in_memory = p->data != NULL;
    p->stats.queue = queue_count(p);
}

const Image *player_frame(Player *p) {
    if (!p || p->error) return p && p->have_shown ? &p->shown : NULL;
    double now = clock_now(p);
    bool late = false;
    for (;;) {
        pthread_mutex_lock(&p->m);
        if (!p->qn) { pthread_mutex_unlock(&p->m); break; }
        VFrame *vf = &p->q[p->qr];
        bool newer_due = p->qn > 1 && now >= 0 && p->q[(p->qr + 1) % QSIZE].pts <= now + 0.005;
        pthread_mutex_unlock(&p->m);
        if (!p->audio_ok && !p->sys_started) { p->sys_started = true; p->sys_base = vf->pts; p->sys_start = plat_ms(); now = vf->pts; }
        if (p->have_shown && (now < 0 || vf->pts > now + 0.005)) break;
        if (newer_due && p->have_shown) {
            // a newer frame is also due: skip this one without copying it
            p->st_drop++;
            late = true;
        } else {
            memcpy(p->shown.px, vf->img.px, sizeof(u32) * OUT_W * OUT_H);
            p->shown_pts = vf->pts;
            p->have_shown = true;
            p->st_shown++;
            if (now >= 0 && vf->pts < now - 0.06) late = true;
        }
        pthread_mutex_lock(&p->m);
        p->qr = (p->qr + 1) % QSIZE;
        p->qn--;
        pthread_mutex_unlock(&p->m);
        if (now < 0) break;
    }
    // how far behind the clock is the picture? choose how much decoding work to skip
    u64 t = plat_ms();
    if (!p->paused && !p->eof && p->have_shown && now >= 0) {
        double lag = now - p->shown_pts;
        int want = lag > 0.8 ? 3 : lag > 0.25 ? 2 : (lag > 0.1 || late) ? 1 : 0;
        if (want > p->lag_level) { p->lag_level = want; p->lag_ok_since = t; }
        else if (want < p->lag_level && t - p->lag_ok_since > 3000) { p->lag_level--; p->lag_ok_since = t; }
        else if (want >= p->lag_level) p->lag_ok_since = t;
    }
    update_stats(p);
    return p->have_shown ? &p->shown : NULL;
}

PlayerState player_state(Player *p) {
    if (!p || p->error) return PLAYER_ERROR;
    if (!p->ready || !p->have_shown) return PLAYER_LOADING;
    if (p->eof && queue_count(p) == 0) {
        bool audio_done = true;
        if (p->audio_ok) {
            pthread_mutex_lock(&p->m);
            int rn = p->rn;
            pthread_mutex_unlock(&p->m);
            audio_done = rn == 0 && plat_audio_played() + 2048 >= p->audio_pushed;
        }
        if (audio_done) return PLAYER_ENDED;
    }
    return p->paused ? PLAYER_PAUSED : PLAYER_PLAYING;
}

double player_position(Player *p) {
    if (!p) return 0;
    double c = p->have_shown ? p->shown_pts : 0;
    return c < 0 ? 0 : c;
}

double player_duration(Player *p) { return p ? p->duration : 0; }

PlayerStats player_stats(Player *p) {
    PlayerStats s = {0};
    if (p) s = p->stats;
    return s;
}

void player_toggle_pause(Player *p) {
    if (!p || p->error || !p->ready) return;
    if (player_state(p) == PLAYER_ENDED) { player_restart(p); return; }
    if (!p->paused) {
        p->pause_pos = clock_now(p);
        p->paused = true;
    } else {
        p->paused = false;
        if (!p->audio_ok && p->sys_started) { p->sys_base = p->pause_pos; p->sys_start = plat_ms(); }
    }
}

void player_seek(Player *p, double t) {
    if (!p || p->error || !p->ready) return;
    p->paused = false;
    p->seek_req = t;
}

void player_restart(Player *p) { player_seek(p, 0); }

bool player_is_paused(Player *p) { return p && p->paused; }

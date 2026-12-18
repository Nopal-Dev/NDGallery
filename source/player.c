// NXGallery - clip player
// Reads the clip straight from the album (no copy to the SD card), decodes it with FFmpeg on a
// worker thread, plays the sound through the platform audio output and uses the audio position
// as the clock for showing video frames.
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

#define QSIZE   4
#define OUT_W   SCREEN_W
#define OUT_H   SCREEN_H
#define IO_BUF  (64 * 1024)

typedef struct { Image img; double pts; } VFrame;

struct Player {
    AlbumItem item;
    u64 handle, size;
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

    pthread_t th;
    bool th_started;
    pthread_mutex_t m;
    volatile bool quit, paused, eof, error;
    volatile double seek_req;   // NAN when none
    volatile bool restart_req;

    VFrame q[QSIZE];
    int qr, qn;
    Image shown;
    double shown_pts;
    bool have_shown;

    // clock
    bool audio_ok;
    double audio_base;     // pts of the first audio sample written since open / seek
    bool audio_base_set;
    u64 audio_written;     // frames written since open / seek
    u64 sys_start;         // used when there is no audio
    double sys_base;
    bool sys_started;
    double pause_pos;
};

/* ---------- album I/O for FFmpeg ---------- */
static int io_read(void *opaque, uint8_t *buf, int n) {
    Player *p = opaque;
    if ((u64)p->pos >= p->size) return AVERROR_EOF;
    s64 aligned = p->pos & ~(s64)(ALBUM_VIDEO_CHUNK - 1);
    if (!p->chunk_valid || aligned != p->chunk_off) {
        u64 actual = 0;
        if (!album_video_read(p->handle, aligned, p->chunk, ALBUM_VIDEO_CHUNK, &actual)) return AVERROR(EIO);
        p->chunk_off = aligned;
        p->chunk_valid = true;
    }
    s64 in_chunk = p->pos - aligned;
    s64 avail = ALBUM_VIDEO_CHUNK - in_chunk;
    s64 left = (s64)p->size - p->pos;
    if (avail > left) avail = left;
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

/* ---------- worker ---------- */
static void queue_clear(Player *p) {
    pthread_mutex_lock(&p->m);
    p->qr = 0;
    p->qn = 0;
    pthread_mutex_unlock(&p->m);
}

static void push_video(Player *p, AVFrame *f) {
    // wait for room
    while (!p->quit && isnan(p->seek_req)) {
        pthread_mutex_lock(&p->m);
        bool room = p->qn < QSIZE;
        pthread_mutex_unlock(&p->m);
        if (room) break;
        plat_sleep_ms(4);
    }
    if (p->quit || !isnan(p->seek_req)) return;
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
    AVRational tb = p->fmt->streams[p->vidx]->time_base;
    int64_t ts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
    vf->pts = ts == AV_NOPTS_VALUE ? 0 : ts * av_q2d(tb);
    pthread_mutex_lock(&p->m);
    p->qn++;
    pthread_mutex_unlock(&p->m);
}

static void push_audio(Player *p, AVFrame *f) {
    static int16_t out[8192 * 2];
    AVRational tb = p->fmt->streams[p->aidx]->time_base;
    if (!p->audio_base_set) {
        int64_t ts = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : f->pts;
        p->audio_base = ts == AV_NOPTS_VALUE ? 0 : ts * av_q2d(tb);
        p->audio_base_set = true;
    }
    uint8_t *o[1] = {(uint8_t *)out};
    int n = swr_convert(p->swr, o, 8192, (const uint8_t **)f->extended_data, f->nb_samples);
    if (n > 0) { plat_audio_write(out, n); p->audio_written += (u64)n; }
}

static void do_seek(Player *p, double t) {
    if (t < 0) t = 0;
    if (p->duration > 0 && t > p->duration - 0.5) t = p->duration - 0.5;
    if (t < 0) t = 0;
    av_seek_frame(p->fmt, -1, (int64_t)(t * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
    if (p->vdec) avcodec_flush_buffers(p->vdec);
    if (p->adec) avcodec_flush_buffers(p->adec);
    queue_clear(p);
    if (p->audio_ok) plat_audio_flush();
    p->audio_base_set = false;
    p->audio_written = 0;
    p->sys_started = false;
    p->eof = false;
}

static void *worker(void *arg) {
    Player *p = arg;
    AVPacket *pkt = av_packet_alloc();
    AVFrame *f = av_frame_alloc();
    double drop_before = -1;
    while (!p->quit) {
        if (p->restart_req) { p->restart_req = false; p->seek_req = 0; }
        if (!isnan(p->seek_req)) {
            double t = p->seek_req;
            p->seek_req = NAN;
            do_seek(p, t);
            drop_before = t - 0.05;
        }
        if (p->paused || p->eof) { plat_sleep_ms(10); continue; }
        int r = av_read_frame(p->fmt, pkt);
        if (r < 0) {
            // drain decoders
            if (p->vdec) {
                avcodec_send_packet(p->vdec, NULL);
                while (avcodec_receive_frame(p->vdec, f) == 0) push_video(p, f);
            }
            p->eof = true;
            continue;
        }
        if (pkt->stream_index == p->vidx && p->vdec) {
            if (avcodec_send_packet(p->vdec, pkt) == 0) {
                while (avcodec_receive_frame(p->vdec, f) == 0) {
                    AVRational tb = p->fmt->streams[p->vidx]->time_base;
                    double pts = f->best_effort_timestamp * av_q2d(tb);
                    if (drop_before >= 0 && pts < drop_before) continue;
                    drop_before = -1;
                    push_video(p, f);
                }
            }
        } else if (pkt->stream_index == p->aidx && p->adec) {
            if (avcodec_send_packet(p->adec, pkt) == 0) {
                while (avcodec_receive_frame(p->adec, f) == 0) {
                    AVRational tb = p->fmt->streams[p->aidx]->time_base;
                    double pts = f->best_effort_timestamp * av_q2d(tb);
                    if (drop_before >= 0 && pts < drop_before) continue;
                    push_audio(p, f);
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
    if (avcodec_open2(ctx, c, NULL) < 0) { avcodec_free_context(&ctx); return NULL; }
    return ctx;
}

Player *player_open(const AlbumItem *it) {
    Player *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->item = *it;
    p->seek_req = NAN;
    p->vidx = p->aidx = -1;
    pthread_mutex_init(&p->m, NULL);
    p->chunk = malloc(ALBUM_VIDEO_CHUNK);
    for (int i = 0; i < QSIZE; i++) {
        p->q[i].img.w = OUT_W; p->q[i].img.h = OUT_H;
        p->q[i].img.px = malloc(sizeof(u32) * OUT_W * OUT_H);
    }
    p->shown.w = OUT_W; p->shown.h = OUT_H;
    p->shown.px = malloc(sizeof(u32) * OUT_W * OUT_H);
    if (!p->chunk || !p->shown.px || !p->q[QSIZE - 1].img.px) goto fail;
    if (!album_video_open(it, &p->handle, &p->size)) { p->handle = (u64)-1; goto fail; }

    u8 *iob = av_malloc(IO_BUF);
    p->avio = avio_alloc_context(iob, IO_BUF, 0, p, io_read, NULL, io_seek);
    p->fmt = avformat_alloc_context();
    if (!p->avio || !p->fmt) goto fail;
    p->fmt->pb = p->avio;
    p->fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
    if (avformat_open_input(&p->fmt, NULL, NULL, NULL) < 0) { p->fmt = NULL; goto fail; }
    if (avformat_find_stream_info(p->fmt, NULL) < 0) goto fail;
    p->vidx = av_find_best_stream(p->fmt, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    p->aidx = av_find_best_stream(p->fmt, AVMEDIA_TYPE_AUDIO, -1, -1, NULL, 0);
    if (p->vidx < 0) goto fail;
    p->vdec = open_decoder(p->fmt->streams[p->vidx], 3);
    if (!p->vdec) goto fail;
    if (p->fmt->duration > 0) p->duration = p->fmt->duration / (double)AV_TIME_BASE;
    if (p->aidx >= 0) {
        p->adec = open_decoder(p->fmt->streams[p->aidx], 1);
        if (p->adec) {
            AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
            if (swr_alloc_set_opts2(&p->swr, &stereo, AV_SAMPLE_FMT_S16, 48000, &p->adec->ch_layout, p->adec->sample_fmt,
                                    p->adec->sample_rate, 0, NULL) == 0 && swr_init(p->swr) == 0) {
                p->audio_ok = plat_audio_open();
            }
            if (!p->audio_ok) { avcodec_free_context(&p->adec); p->aidx = -1; }
        }
    }
    plat_cpu_boost(true);
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 512 * 1024);
    int tr = pthread_create(&p->th, &at, worker, p);
    pthread_attr_destroy(&at);
    if (tr != 0) goto fail;
    p->th_started = true;
    return p;
fail:
    p->error = true;
    return p;
}

void player_close(Player *p) {
    if (!p) return;
    p->quit = true;
    if (p->th_started) pthread_join(p->th, NULL);
    if (p->audio_ok) plat_audio_close();
    plat_cpu_boost(false);
    if (p->vdec) avcodec_free_context(&p->vdec);
    if (p->adec) avcodec_free_context(&p->adec);
    if (p->fmt) avformat_close_input(&p->fmt);
    if (p->avio) { av_freep(&p->avio->buffer); avio_context_free(&p->avio); }
    if (p->sws) sws_freeContext(p->sws);
    if (p->swr) swr_free(&p->swr);
    if (p->handle != (u64)-1 && p->size) album_video_close(p->handle);
    for (int i = 0; i < QSIZE; i++) free(p->q[i].img.px);
    free(p->shown.px);
    free(p->chunk);
    pthread_mutex_destroy(&p->m);
    free(p);
}

const Image *player_frame(Player *p) {
    if (!p || p->error) return p && p->have_shown ? &p->shown : NULL;
    double now = clock_now(p);
    for (;;) {
        pthread_mutex_lock(&p->m);
        if (!p->qn) { pthread_mutex_unlock(&p->m); break; }
        VFrame *vf = &p->q[p->qr];
        pthread_mutex_unlock(&p->m);
        // start the clock on the first frame when there is no audio
        if (!p->audio_ok && !p->sys_started) { p->sys_started = true; p->sys_base = vf->pts; p->sys_start = plat_ms(); now = vf->pts; }
        if (p->have_shown && (now < 0 || vf->pts > now + 0.005)) break;
        memcpy(p->shown.px, vf->img.px, sizeof(u32) * OUT_W * OUT_H);
        p->shown_pts = vf->pts;
        p->have_shown = true;
        pthread_mutex_lock(&p->m);
        p->qr = (p->qr + 1) % QSIZE;
        p->qn--;
        pthread_mutex_unlock(&p->m);
        if (now < 0) break;
    }
    return p->have_shown ? &p->shown : NULL;
}

PlayerState player_state(Player *p) {
    if (!p || p->error) return PLAYER_ERROR;
    if (!p->have_shown) return PLAYER_LOADING;
    if (p->eof) {
        pthread_mutex_lock(&p->m);
        int qn = p->qn;
        pthread_mutex_unlock(&p->m);
        bool audio_done = !p->audio_ok || plat_audio_played() + 2048 >= p->audio_written;
        if (!qn && audio_done) return PLAYER_ENDED;
    }
    return p->paused ? PLAYER_PAUSED : PLAYER_PLAYING;
}

double player_position(Player *p) {
    if (!p) return 0;
    double c = p->have_shown ? p->shown_pts : 0;
    return c < 0 ? 0 : c;
}

double player_duration(Player *p) { return p ? p->duration : 0; }

void player_toggle_pause(Player *p) {
    if (!p || p->error) return;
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
    if (!p || p->error) return;
    p->paused = false;
    p->seek_req = t;
}

void player_restart(Player *p) {
    if (!p || p->error) return;
    p->paused = false;
    p->seek_req = 0;
}

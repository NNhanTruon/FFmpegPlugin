#define _POSIX_C_SOURCE 200809L
#include "ffmpeg_runtime.h"
#include "diag_log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef __ANDROID__
#include <dlfcn.h>
#endif

#ifdef HAVE_FFMPEG_DEV
static int64_t monotonic_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000LL + (int64_t)(ts.tv_nsec / 1000LL);
}
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/imgutils.h>
#include <libavutil/pixdesc.h>
#include <libswscale/swscale.h>

struct FfmpegVideoPlayer {
    AVFormatContext *fmt_ctx;
    AVCodecContext *dec_ctx;
    AVPacket *pkt;
    AVFrame *frame;
    AVFrame *sw_frame;
    struct SwsContext *sws_ctx;
    int sws_src_w;
    int sws_src_h;
    int sws_src_fmt;
    enum AVPixelFormat target_av_fmt;
    VideoPixelFormat target_fmt;

    int video_stream_idx;
    VideoCodecId codec_id;
    DecoderSelectionResult selection;
    bool eof_flushing;
    bool hw_fallback_attempted;
    const MediaCodecDescriptor *hw_codecs;
    size_t hw_codec_count;
};

static VideoCodecId map_av_codec_id(enum AVCodecID id) {
    switch (id) {
        case AV_CODEC_ID_H264: return VIDEO_CODEC_H264;
        case AV_CODEC_ID_HEVC: return VIDEO_CODEC_HEVC;
        case AV_CODEC_ID_VP8:  return VIDEO_CODEC_VP8;
        case AV_CODEC_ID_VP9:  return VIDEO_CODEC_VP9;
        case AV_CODEC_ID_AV1:  return VIDEO_CODEC_AV1;
        default:               return VIDEO_CODEC_UNKNOWN;
    }
}

static bool has_ff_decoder_cb(const char *decoder_name, void *userdata) {
    (void)userdata;
    if (!decoder_name || !decoder_name[0]) return false;
    return avcodec_find_decoder_by_name(decoder_name) != NULL;
}

static VideoPixelFormat map_av_pix_fmt(enum AVPixelFormat fmt) {
    switch (fmt) {
        case AV_PIX_FMT_YUV420P:
        case AV_PIX_FMT_YUVJ420P:
            return VIDEO_PIX_FMT_YUV420P;
        case AV_PIX_FMT_NV12:
            return VIDEO_PIX_FMT_NV12;
        case AV_PIX_FMT_NV21:
            return VIDEO_PIX_FMT_NV21;
        case AV_PIX_FMT_RGBA:
            return VIDEO_PIX_FMT_RGBA;
        default:
            return VIDEO_PIX_FMT_NONE;
    }
}

static enum AVPixelFormat map_target_av_fmt(VideoPixelFormat fmt) {
    switch (fmt) {
        case VIDEO_PIX_FMT_NV12:    return AV_PIX_FMT_NV12;
        case VIDEO_PIX_FMT_NV21:    return AV_PIX_FMT_NV21;
        case VIDEO_PIX_FMT_RGBA:    return AV_PIX_FMT_RGBA;
        case VIDEO_PIX_FMT_YUV420P:
        default:                    return AV_PIX_FMT_YUV420P;
    }
}

static VideoColorSpace map_color_space(const AVFrame *f) {
    bool full = (f->color_range == AVCOL_RANGE_JPEG);
    bool bt709 = (f->colorspace == AVCOL_SPC_BT709);
    if (bt709) return full ? COLOR_SPACE_BT709_FULL : COLOR_SPACE_BT709_LIMITED;
    return full ? COLOR_SPACE_BT601_FULL : COLOR_SPACE_BT601_LIMITED;
}

static bool open_decoder_context(FfmpegVideoPlayer *p,
                                 const AVCodecParameters *par,
                                 const DecoderStreamSpec *spec,
                                 const DecoderSelectionEnv *env,
                                 DecoderSelectionResult *out_sel) {
    DecoderSelectionResult sel;
    if (!decoder_select(spec, env, &sel)) {
        if (out_sel) *out_sel = sel;
        return false;
    }

    const AVCodec *codec = avcodec_find_decoder_by_name(sel.ffmpeg_decoder_name);
    if (!codec) {
        diag_set_last_error("FFMPEG_INIT", "Decoder '%s' not found at open", sel.ffmpeg_decoder_name);
        return false;
    }

    AVCodecContext *ctx = avcodec_alloc_context3(codec);
    if (!ctx) {
        diag_set_last_error("MEM", "Failed to allocate AVCodecContext");
        return false;
    }

    int err = avcodec_parameters_to_context(ctx, par);
    if (err < 0) {
        char errbuf[128];
        av_strerror(err, errbuf, sizeof(errbuf));
        diag_set_last_error("FFMPEG_INIT", "avcodec_parameters_to_context failed: %s", errbuf);
        avcodec_free_context(&ctx);
        return false;
    }

    if (sel.backend == DECODER_BACKEND_FFMPEG_SW) {
        ctx->thread_count = sel.recommended_threads;
        ctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
    }

    err = avcodec_open2(ctx, codec, NULL);
    if (err < 0) {
        char errbuf[128];
        av_strerror(err, errbuf, sizeof(errbuf));
        diag_log(DIAG_LEVEL_WARN, "DECODER",
                 "avcodec_open2('%s') failed (%s)", sel.ffmpeg_decoder_name, errbuf);
        avcodec_free_context(&ctx);

        /* Automatic fallback if HW failed to open */
        if (sel.backend == DECODER_BACKEND_MEDIACODEC_HW) {
            DecoderSelectionEnv sw_env = *env;
            sw_env.hw_blacklisted[spec->codec] = true;
            if (!decoder_select(spec, &sw_env, &sel)) {
                if (out_sel) *out_sel = sel;
                return false;
            }
            codec = avcodec_find_decoder_by_name(sel.ffmpeg_decoder_name);
            if (!codec) {
                diag_set_last_error("DECODER", "Fallback SW decoder '%s' missing", sel.ffmpeg_decoder_name);
                return false;
            }
            ctx = avcodec_alloc_context3(codec);
            if (!ctx || avcodec_parameters_to_context(ctx, par) < 0) {
                avcodec_free_context(&ctx);
                diag_set_last_error("DECODER", "Failed to configure SW fallback context");
                return false;
            }
            ctx->thread_count = sel.recommended_threads;
            ctx->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
            err = avcodec_open2(ctx, codec, NULL);
            if (err < 0) {
                av_strerror(err, errbuf, sizeof(errbuf));
                diag_set_last_error("DECODER", "SW fallback open '%s' failed: %s",
                                    sel.ffmpeg_decoder_name, errbuf);
                avcodec_free_context(&ctx);
                return false;
            }
            sel.fallback_used = true;
        } else {
            diag_set_last_error("DECODER", "avcodec_open2('%s') failed: %s",
                                sel.ffmpeg_decoder_name, errbuf);
            return false;
        }
    }

    if (p->dec_ctx) avcodec_free_context(&p->dec_ctx);
    p->dec_ctx = ctx;
    p->selection = sel;
    if (out_sel) *out_sel = sel;
    return true;
}

bool ffmpeg_runtime_probe(const char *native_lib_dir, FfmpegRuntimeInfo *out_info) {
    (void)native_lib_dir;
    if (!out_info) return false;
    memset(out_info, 0, sizeof(*out_info));
    out_info->compiled_with_ffmpeg = true;
    out_info->runtime_libs_loaded = true;
    out_info->avutil_version = avutil_version();
    out_info->avcodec_version = avcodec_version();
    out_info->has_h264_sw = avcodec_find_decoder_by_name("h264") != NULL;
    out_info->has_hevc_sw = avcodec_find_decoder_by_name("hevc") != NULL;
    out_info->has_h264_mediacodec = avcodec_find_decoder_by_name("h264_mediacodec") != NULL;
    out_info->has_hevc_mediacodec = avcodec_find_decoder_by_name("hevc_mediacodec") != NULL;
    out_info->has_vp9_sw = avcodec_find_decoder_by_name("vp9") != NULL;
    out_info->has_av1_sw = (avcodec_find_decoder_by_name("libdav1d") != NULL) ||
                           (avcodec_find_decoder_by_name("av1") != NULL);
    snprintf(out_info->detail, sizeof(out_info->detail),
             "avcodec=%u avutil=%u h264=%d hevc=%d h264_mc=%d hevc_mc=%d vp9=%d av1=%d",
             out_info->avcodec_version, out_info->avutil_version,
             out_info->has_h264_sw, out_info->has_hevc_sw,
             out_info->has_h264_mediacodec, out_info->has_hevc_mediacodec,
             out_info->has_vp9_sw, out_info->has_av1_sw);
    return true;
}

FfmpegVideoPlayer *ffmpeg_player_open(const char *path,
                                      const MediaCodecDescriptor *hw_codecs,
                                      size_t hw_codec_count,
                                      bool prefer_hardware,
                                      VideoPixelFormat preferred_output_fmt,
                                      DecoderSelectionResult *out_selection) {
    if (!path || !path[0]) {
        diag_set_last_error("FFMPEG_INIT", "Input media path is empty");
        return NULL;
    }

    FfmpegVideoPlayer *p = (FfmpegVideoPlayer *)calloc(1, sizeof(FfmpegVideoPlayer));
    if (!p) {
        diag_set_last_error("MEM", "Failed to allocate FfmpegVideoPlayer");
        return NULL;
    }
    p->video_stream_idx = -1;
    p->target_fmt = (preferred_output_fmt != VIDEO_PIX_FMT_NONE)
                        ? preferred_output_fmt
                        : VIDEO_PIX_FMT_YUV420P;
    p->target_av_fmt = map_target_av_fmt(p->target_fmt);
    p->hw_codecs = hw_codecs;
    p->hw_codec_count = hw_codec_count;

    int err = avformat_open_input(&p->fmt_ctx, path, NULL, NULL);
    if (err < 0) {
        char errbuf[128];
        av_strerror(err, errbuf, sizeof(errbuf));
        diag_set_last_error("FFMPEG_INIT", "avformat_open_input('%s') failed: %s", path, errbuf);
        ffmpeg_player_close(p);
        return NULL;
    }

    err = avformat_find_stream_info(p->fmt_ctx, NULL);
    if (err < 0) {
        char errbuf[128];
        av_strerror(err, errbuf, sizeof(errbuf));
        diag_set_last_error("FFMPEG_INIT", "avformat_find_stream_info failed: %s", errbuf);
        ffmpeg_player_close(p);
        return NULL;
    }

    int best = av_find_best_stream(p->fmt_ctx, AVMEDIA_TYPE_VIDEO, -1, -1, NULL, 0);
    if (best < 0) {
        diag_set_last_error("FFMPEG_INIT", "No video stream found in '%s'", path);
        ffmpeg_player_close(p);
        return NULL;
    }
    p->video_stream_idx = best;

    AVCodecParameters *par = p->fmt_ctx->streams[best]->codecpar;
    p->codec_id = map_av_codec_id(par->codec_id);
    if (p->codec_id == VIDEO_CODEC_UNKNOWN) {
        const char *cname = avcodec_get_name(par->codec_id);
        diag_set_last_error("DECODER", "Unsupported video codec '%s'", cname ? cname : "unknown");
        ffmpeg_player_close(p);
        return NULL;
    }

    const AVPixFmtDescriptor *pdesc = av_pix_fmt_desc_get((enum AVPixelFormat)par->format);
    int bit_depth = (pdesc && pdesc->nb_components > 0) ? pdesc->comp[0].depth : 8;

    DecoderStreamSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.codec = p->codec_id;
    spec.width = par->width;
    spec.height = par->height;
    spec.bit_depth = bit_depth;
    spec.profile = par->profile;
    spec.prefer_hardware = prefer_hardware;

    DecoderSelectionEnv env;
    memset(&env, 0, sizeof(env));
    env.hw_codecs = hw_codecs;
    env.hw_codec_count = hw_codec_count;
    env.has_ffmpeg_decoder = has_ff_decoder_cb;

    if (!open_decoder_context(p, par, &spec, &env, out_selection)) {
        ffmpeg_player_close(p);
        return NULL;
    }

    p->pkt = av_packet_alloc();
    p->frame = av_frame_alloc();
    p->sw_frame = av_frame_alloc();
    if (!p->pkt || !p->frame || !p->sw_frame) {
        diag_set_last_error("MEM", "Failed to allocate AVPacket/AVFrame");
        ffmpeg_player_close(p);
        return NULL;
    }

    return p;
}

static bool convert_and_push(FfmpegVideoPlayer *p, const AVFrame *src, FramePacer *pacer,
                             uint64_t decode_us) {
    AVStream *st = p->fmt_ctx->streams[p->video_stream_idx];
    int64_t pts = (src->best_effort_timestamp != AV_NOPTS_VALUE)
                      ? src->best_effort_timestamp
                      : src->pts;
    int64_t pts_us = (pts != AV_NOPTS_VALUE)
                         ? av_rescale_q(pts, st->time_base, (AVRational){1, 1000000})
                         : (int64_t)(pacer->metrics.frames_decoded * 33333LL);

    VideoPixelFormat direct_fmt = map_av_pix_fmt((enum AVPixelFormat)src->format);
    VideoFrameData vframe;
    memset(&vframe, 0, sizeof(vframe));
    vframe.width = src->width;
    vframe.height = src->height;
    vframe.color_space = map_color_space(src);

    if (direct_fmt != VIDEO_PIX_FMT_NONE &&
        (direct_fmt == p->target_fmt || p->target_fmt == VIDEO_PIX_FMT_YUV420P)) {
        /* Zero-swscale fast path: upload planar/semi-planar FFmpeg frame directly */
        vframe.format = direct_fmt;
        int nplanes = (direct_fmt == VIDEO_PIX_FMT_YUV420P) ? 3
                    : (direct_fmt == VIDEO_PIX_FMT_RGBA) ? 1 : 2;
        for (int i = 0; i < nplanes; i++) {
            vframe.planes[i] = src->data[i];
            vframe.strides[i] = src->linesize[i];
        }
        return frame_pacer_push(pacer, &vframe, pts_us, decode_us);
    }

    /* Pixel format conversion needed (e.g., 10-bit YUV420P10LE -> YUV420P or RGBA) */
    if (!p->sws_ctx || p->sws_src_w != src->width || p->sws_src_h != src->height ||
        p->sws_src_fmt != src->format) {
        sws_freeContext(p->sws_ctx);
        p->sws_ctx = sws_getContext(src->width, src->height, (enum AVPixelFormat)src->format,
                                    src->width, src->height, p->target_av_fmt,
                                    SWS_BILINEAR, NULL, NULL, NULL);
        if (!p->sws_ctx) {
            diag_set_last_error("DECODER", "sws_getContext failed for format %s -> %s",
                                av_get_pix_fmt_name((enum AVPixelFormat)src->format),
                                pixel_format_name(p->target_fmt));
            return false;
        }
        p->sws_src_w = src->width;
        p->sws_src_h = src->height;
        p->sws_src_fmt = src->format;
        av_frame_unref(p->sw_frame);
        p->sw_frame->format = p->target_av_fmt;
        p->sw_frame->width = src->width;
        p->sw_frame->height = src->height;
        if (av_frame_get_buffer(p->sw_frame, 1) < 0) {
            diag_set_last_error("MEM", "av_frame_get_buffer failed for sw_frame");
            return false;
        }
    }

    if (av_frame_make_writable(p->sw_frame) < 0) {
        diag_set_last_error("MEM", "av_frame_make_writable failed");
        return false;
    }

    sws_scale(p->sws_ctx,
              (const uint8_t *const *)src->data, src->linesize, 0, src->height,
              p->sw_frame->data, p->sw_frame->linesize);

    vframe.format = p->target_fmt;
    int nplanes = (p->target_fmt == VIDEO_PIX_FMT_YUV420P) ? 3
                : (p->target_fmt == VIDEO_PIX_FMT_RGBA) ? 1 : 2;
    for (int i = 0; i < nplanes; i++) {
        vframe.planes[i] = p->sw_frame->data[i];
        vframe.strides[i] = p->sw_frame->linesize[i];
    }
    return frame_pacer_push(pacer, &vframe, pts_us, decode_us);
}

bool ffmpeg_player_decode_next(FfmpegVideoPlayer *p, FramePacer *pacer, bool *out_eof) {
    if (out_eof) *out_eof = false;
    if (!p || !pacer) return false;

    int64_t t0 = monotonic_us();
    while (1) {
        int ret = avcodec_receive_frame(p->dec_ctx, p->frame);
        if (ret == 0) {
            int64_t t1 = monotonic_us();
            bool ok = convert_and_push(p, p->frame, pacer, (uint64_t)(t1 - t0));
            av_frame_unref(p->frame);
            return ok;
        }
        if (ret == AVERROR_EOF) {
            if (out_eof) *out_eof = true;
            return false;
        }
        if (ret != AVERROR(EAGAIN)) {
            char errbuf[128];
            av_strerror(ret, errbuf, sizeof(errbuf));
            diag_set_last_error("DECODER", "avcodec_receive_frame failed: %s", errbuf);
            return false;
        }

        if (p->eof_flushing) {
            if (out_eof) *out_eof = true;
            return false;
        }

        /* Read next packet for video stream */
        while (1) {
            int rret = av_read_frame(p->fmt_ctx, p->pkt);
            if (rret == AVERROR_EOF) {
                p->eof_flushing = true;
                avcodec_send_packet(p->dec_ctx, NULL);
                break;
            }
            if (rret < 0) {
                char errbuf[128];
                av_strerror(rret, errbuf, sizeof(errbuf));
                diag_set_last_error("DECODER", "av_read_frame failed: %s", errbuf);
                return false;
            }
            if (p->pkt->stream_index == p->video_stream_idx) {
                int sret = avcodec_send_packet(p->dec_ctx, p->pkt);
                av_packet_unref(p->pkt);
                if (sret < 0 && sret != AVERROR(EAGAIN)) {
                    char errbuf[128];
                    av_strerror(sret, errbuf, sizeof(errbuf));
                    diag_set_last_error("DECODER", "avcodec_send_packet failed: %s", errbuf);
                    return false;
                }
                break;
            }
            av_packet_unref(p->pkt);
        }
    }
}

bool ffmpeg_player_benchmark(const char *path,
                             GlVideoRenderer *renderer,
                             const MediaCodecDescriptor *hw_codecs,
                             size_t hw_codec_count,
                             bool prefer_hardware,
                             int max_frames,
                             DecoderSelectionResult *out_selection,
                             PlaybackMetrics *out_metrics) {
    if (!path || !renderer || !out_metrics) {
        diag_set_last_error("FFMPEG_INIT", "Invalid benchmark arguments");
        return false;
    }

    int64_t init_t0 = monotonic_us();
    DecoderSelectionResult sel;
    FfmpegVideoPlayer *player = ffmpeg_player_open(path, hw_codecs, hw_codec_count,
                                                   prefer_hardware, VIDEO_PIX_FMT_YUV420P, &sel);
    int64_t init_t1 = monotonic_us();
    if (out_selection) *out_selection = sel;
    if (!player) return false;

    FramePacer pacer;
    frame_pacer_init(&pacer, 4, 40000);
    pacer.metrics.decoder_init_us = (uint64_t)(init_t1 - init_t0);

    bool ok = true;
    int decoded = 0;
    while (max_frames <= 0 || decoded < max_frames) {
        bool eof = false;
        if (!ffmpeg_player_decode_next(player, &pacer, &eof)) {
            if (eof) break;
            ok = false;
            break;
        }
        decoded++;

        VideoFrameData frame;
        int64_t pts_us = 0;
        if (frame_pacer_pop(&pacer, &frame, &pts_us)) {
            int64_t u0 = monotonic_us();
            if (!gl_renderer_upload_and_draw(renderer, &frame)) {
                ok = false;
                break;
            }
            int64_t u1 = monotonic_us();
            frame_pacer_record_render(&pacer, u1, (uint64_t)(u1 - u0), (uint64_t)(u1 - u0));
        }
    }

    frame_pacer_finalize_metrics(&pacer, out_metrics);
    frame_pacer_destroy(&pacer);
    ffmpeg_player_close(player);
    return ok;
}

void ffmpeg_player_close(FfmpegVideoPlayer *p) {
    if (!p) return;
    if (p->sws_ctx) sws_freeContext(p->sws_ctx);
    if (p->sw_frame) av_frame_free(&p->sw_frame);
    if (p->frame) av_frame_free(&p->frame);
    if (p->pkt) av_packet_free(&p->pkt);
    if (p->dec_ctx) avcodec_free_context(&p->dec_ctx);
    if (p->fmt_ctx) avformat_close_input(&p->fmt_ctx);
    free(p);
}

#else /* !HAVE_FFMPEG_DEV */

bool ffmpeg_runtime_probe(const char *native_lib_dir, FfmpegRuntimeInfo *out_info) {
    if (!out_info) return false;
    memset(out_info, 0, sizeof(*out_info));
    out_info->compiled_with_ffmpeg = false;

#ifdef __ANDROID__
    if (native_lib_dir && native_lib_dir[0]) {
        char path_util[512], path_codec[512];
        snprintf(path_util, sizeof(path_util), "%s/libavutil.so", native_lib_dir);
        snprintf(path_codec, sizeof(path_codec), "%s/libavcodec.so", native_lib_dir);
        void *hu = dlopen(path_util, RTLD_LAZY | RTLD_LOCAL);
        void *hc = dlopen(path_codec, RTLD_LAZY | RTLD_LOCAL);
        if (hu && hc) {
            typedef unsigned (*fn_ver)(void);
            fn_ver uver = (fn_ver)dlsym(hu, "avutil_version");
            fn_ver cver = (fn_ver)dlsym(hc, "avcodec_version");
            out_info->avutil_version = uver ? uver() : 0;
            out_info->avcodec_version = cver ? cver() : 0;
            out_info->runtime_libs_loaded = true;
            typedef const void *(*fn_find)(const char *);
            fn_find find_dec = (fn_find)dlsym(hc, "avcodec_find_decoder_by_name");
            if (find_dec) {
                out_info->has_h264_sw = find_dec("h264") != NULL;
                out_info->has_hevc_sw = find_dec("hevc") != NULL;
                out_info->has_h264_mediacodec = find_dec("h264_mediacodec") != NULL;
                out_info->has_hevc_mediacodec = find_dec("hevc_mediacodec") != NULL;
                out_info->has_vp9_sw = find_dec("vp9") != NULL;
                out_info->has_av1_sw = (find_dec("libdav1d") != NULL) || (find_dec("av1") != NULL);
            }
            dlclose(hc);
            dlclose(hu);
            snprintf(out_info->detail, sizeof(out_info->detail),
                     "dlopen OK: avcodec=%u avutil=%u h264_mc=%d hevc_mc=%d",
                     out_info->avcodec_version, out_info->avutil_version,
                     out_info->has_h264_mediacodec, out_info->has_hevc_mediacodec);
            return true;
        }
        if (hc) dlclose(hc);
        if (hu) dlclose(hu);
        snprintf(out_info->detail, sizeof(out_info->detail),
                 "dlopen failed in %s: %s", native_lib_dir, dlerror());
        diag_set_last_error("FFMPEG_INIT", "%s", out_info->detail);
        return false;
    }
#else
    (void)native_lib_dir;
#endif
    snprintf(out_info->detail, sizeof(out_info->detail),
             "Built without HAVE_FFMPEG_DEV headers; run scripts/build_libs.sh first");
    return false;
}

FfmpegVideoPlayer *ffmpeg_player_open(const char *path,
                                      const MediaCodecDescriptor *hw_codecs,
                                      size_t hw_codec_count,
                                      bool prefer_hardware,
                                      VideoPixelFormat preferred_output_fmt,
                                      DecoderSelectionResult *out_selection) {
    (void)path;
    (void)hw_codecs;
    (void)hw_codec_count;
    (void)prefer_hardware;
    (void)preferred_output_fmt;
    (void)out_selection;
    diag_set_last_error("FFMPEG_INIT",
                        "libffmpeg_bridge built without FFmpeg dev headers; run scripts/build_libs.sh");
    return NULL;
}

bool ffmpeg_player_decode_next(FfmpegVideoPlayer *player, FramePacer *pacer, bool *out_eof) {
    (void)player;
    (void)pacer;
    if (out_eof) *out_eof = true;
    return false;
}

bool ffmpeg_player_benchmark(const char *path,
                             GlVideoRenderer *renderer,
                             const MediaCodecDescriptor *hw_codecs,
                             size_t hw_codec_count,
                             bool prefer_hardware,
                             int max_frames,
                             DecoderSelectionResult *out_selection,
                             PlaybackMetrics *out_metrics) {
    (void)path;
    (void)renderer;
    (void)hw_codecs;
    (void)hw_codec_count;
    (void)prefer_hardware;
    (void)max_frames;
    (void)out_selection;
    (void)out_metrics;
    diag_set_last_error("FFMPEG_INIT",
                        "libffmpeg_bridge built without FFmpeg dev headers; run scripts/build_libs.sh");
    return false;
}

void ffmpeg_player_close(FfmpegVideoPlayer *player) {
    (void)player;
}

#endif /* HAVE_FFMPEG_DEV */

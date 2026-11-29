#include "decoder_selector.h"
#include "diag_log.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#ifdef __ANDROID__
#include <dlfcn.h>
#include <unistd.h>
#endif

static bool str_icontains(const char *haystack, const char *needle) {
    if (!haystack || !needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    for (const char *p = haystack; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) return true;
    }
    return false;
}

static bool str_istarts_with(const char *s, const char *prefix) {
    if (!s || !prefix) return false;
    while (*prefix) {
        if (!*s || tolower((unsigned char)*s) != tolower((unsigned char)*prefix)) {
            return false;
        }
        s++;
        prefix++;
    }
    return true;
}

const char *video_codec_name(VideoCodecId codec) {
    switch (codec) {
        case VIDEO_CODEC_H264: return "H.264";
        case VIDEO_CODEC_HEVC: return "H.265/HEVC";
        case VIDEO_CODEC_VP8:  return "VP8";
        case VIDEO_CODEC_VP9:  return "VP9";
        case VIDEO_CODEC_AV1:  return "AV1";
        default:               return "UNKNOWN";
    }
}

const char *video_codec_mime(VideoCodecId codec) {
    switch (codec) {
        case VIDEO_CODEC_H264: return "video/avc";
        case VIDEO_CODEC_HEVC: return "video/hevc";
        case VIDEO_CODEC_VP8:  return "video/x-vnd.on2.vp8";
        case VIDEO_CODEC_VP9:  return "video/x-vnd.on2.vp9";
        case VIDEO_CODEC_AV1:  return "video/av01";
        default:               return "";
    }
}

bool mediacodec_name_is_software(const char *codec_name) {
    if (!codec_name || !codec_name[0]) return true;
    if (str_istarts_with(codec_name, "OMX.google.")) return true;
    if (str_istarts_with(codec_name, "c2.android.")) return true;
    if (str_istarts_with(codec_name, "OMX.ffmpeg.")) return true;
    if (str_icontains(codec_name, ".sw.") || str_icontains(codec_name, "swdec")) return true;
    return false;
}

size_t decoder_probe_ndk_mediacodecs(MediaCodecDescriptor *out_list, size_t max_items) {
    if (!out_list || max_items == 0) return 0;
#ifdef __ANDROID__
    void *lib = dlopen("libmediandk.so", RTLD_LAZY | RTLD_LOCAL);
    if (!lib) {
        diag_log(DIAG_LEVEL_WARN, "MEDIACODEC", "libmediandk.so unavailable via dlopen: %s", dlerror());
        return 0;
    }
    typedef void *(*fn_create_by_type)(const char *);
    typedef int (*fn_delete)(void *);
    typedef int (*fn_get_name)(void *, char **);
    typedef void (*fn_free_name)(void *, char *);

    fn_create_by_type create_dec = (fn_create_by_type)dlsym(lib, "AMediaCodec_createDecoderByType");
    fn_delete del_dec = (fn_delete)dlsym(lib, "AMediaCodec_delete");
    fn_get_name get_name = (fn_get_name)dlsym(lib, "AMediaCodec_getName");
    fn_free_name free_name = (fn_free_name)dlsym(lib, "AMediaCodec_freeName");

    if (!create_dec || !del_dec) {
        diag_log(DIAG_LEVEL_WARN, "MEDIACODEC", "AMediaCodec symbols missing in libmediandk.so");
        dlclose(lib);
        return 0;
    }

    const VideoCodecId codecs[] = {
        VIDEO_CODEC_H264, VIDEO_CODEC_HEVC, VIDEO_CODEC_VP8, VIDEO_CODEC_VP9, VIDEO_CODEC_AV1
    };
    size_t count = 0;
    for (size_t i = 0; i < sizeof(codecs) / sizeof(codecs[0]) && count < max_items; i++) {
        const char *mime = video_codec_mime(codecs[i]);
        void *codec = create_dec(mime);
        if (!codec) continue;

        MediaCodecDescriptor desc;
        memset(&desc, 0, sizeof(desc));
        desc.codec = codecs[i];
        desc.supports_yuv420 = true;
        desc.max_width = 4096;
        desc.max_height = 2160;

        char *ndk_name = NULL;
        if (get_name && get_name(codec, &ndk_name) == 0 && ndk_name) {
            snprintf(desc.name, sizeof(desc.name), "%s", ndk_name);
            if (free_name) free_name(codec, ndk_name);
        } else {
            snprintf(desc.name, sizeof(desc.name), "ndk.%s", mime);
        }
        del_dec(codec);

        desc.is_software_only = mediacodec_name_is_software(desc.name);
        desc.is_hardware = !desc.is_software_only;
        out_list[count++] = desc;
    }
    dlclose(lib);
    return count;
#else
    (void)out_list;
    (void)max_items;
    return 0;
#endif
}

static const char *ff_mediacodec_name_for(VideoCodecId codec) {
    switch (codec) {
        case VIDEO_CODEC_H264: return "h264_mediacodec";
        case VIDEO_CODEC_HEVC: return "hevc_mediacodec";
        case VIDEO_CODEC_VP8:  return "vp8_mediacodec";
        case VIDEO_CODEC_VP9:  return "vp9_mediacodec";
        case VIDEO_CODEC_AV1:  return "av1_mediacodec";
        default:               return "";
    }
}

static void get_sw_candidates(VideoCodecId codec, const char **out1, const char **out2) {
    *out1 = "";
    *out2 = "";
    switch (codec) {
        case VIDEO_CODEC_H264: *out1 = "h264"; break;
        case VIDEO_CODEC_HEVC: *out1 = "hevc"; break;
        case VIDEO_CODEC_VP8:  *out1 = "vp8"; *out2 = "libvpx"; break;
        case VIDEO_CODEC_VP9:  *out1 = "vp9"; *out2 = "libvpx-vp9"; break;
        case VIDEO_CODEC_AV1:  *out1 = "libdav1d"; *out2 = "av1"; break;
        default: break;
    }
}

static int clamp_threads(int cores) {
    if (cores <= 0) {
#ifdef __ANDROID__
        long n = sysconf(_SC_NPROCESSORS_ONLN);
        cores = (n > 0) ? (int)n : 4;
#else
        cores = 4;
#endif
    }
    if (cores < 1) return 1;
    if (cores > 8) return 8;
    return cores;
}

static bool has_ff_dec(const DecoderSelectionEnv *env, const char *name) {
    if (!name || !name[0]) return false;
    if (!env || !env->has_ffmpeg_decoder) {
        /* Conservative assumption when called without live FFmpeg registry: standard SW codecs exist */
        return (strcmp(name, "h264") == 0 || strcmp(name, "hevc") == 0 ||
                strcmp(name, "vp8") == 0 || strcmp(name, "vp9") == 0);
    }
    return env->has_ffmpeg_decoder(name, env->userdata);
}

bool decoder_select(const DecoderStreamSpec *spec,
                    const DecoderSelectionEnv *env,
                    DecoderSelectionResult *out_result) {
    if (!spec || !out_result) {
        diag_set_last_error("DECODER", "Null argument passed to decoder_select");
        return false;
    }

    memset(out_result, 0, sizeof(*out_result));
    out_result->recommended_threads = clamp_threads(spec->cpu_cores);

    if (spec->codec == VIDEO_CODEC_UNKNOWN) {
        snprintf(out_result->reason, sizeof(out_result->reason),
                 "Unsupported or unknown video codec");
        diag_set_last_error("DECODER", "%s", out_result->reason);
        return false;
    }
    if (spec->width <= 0 || spec->height <= 0) {
        snprintf(out_result->reason, sizeof(out_result->reason),
                 "Invalid stream dimensions %dx%d for %s",
                 spec->width, spec->height, video_codec_name(spec->codec));
        diag_set_last_error("DECODER", "%s", out_result->reason);
        return false;
    }

    const int bit_depth = (spec->bit_depth > 0) ? spec->bit_depth : 8;
    const char *hw_ff_name = ff_mediacodec_name_for(spec->codec);
    bool hw_rejected = false;
    char hw_reject_reason[224] = {0};

    /* Step 1 & 2: Test Android MediaCodec hardware decoding if preferred and not blacklisted */
    if (spec->prefer_hardware && env) {
        if ((int)spec->codec >= 0 && (int)spec->codec < 6 && env->hw_blacklisted[spec->codec]) {
            hw_rejected = true;
            snprintf(hw_reject_reason, sizeof(hw_reject_reason),
                     "HW decoder blacklisted after prior runtime failure");
        } else if (!has_ff_dec(env, hw_ff_name)) {
            hw_rejected = true;
            snprintf(hw_reject_reason, sizeof(hw_reject_reason),
                     "%s not compiled into FFmpeg", hw_ff_name);
        } else {
            const MediaCodecDescriptor *best_hw = NULL;
            for (size_t i = 0; i < env->hw_codec_count; i++) {
                const MediaCodecDescriptor *d = &env->hw_codecs[i];
                if (d->codec != spec->codec) continue;
                if (!d->is_hardware || d->is_software_only || mediacodec_name_is_software(d->name)) {
                    continue;
                }
                if (bit_depth > 8 && !d->supports_10bit) {
                    snprintf(hw_reject_reason, sizeof(hw_reject_reason),
                             "HW codec %s lacks %d-bit profile support", d->name, bit_depth);
                    continue;
                }
                if ((d->max_width > 0 && spec->width > d->max_width) ||
                    (d->max_height > 0 && spec->height > d->max_height)) {
                    snprintf(hw_reject_reason, sizeof(hw_reject_reason),
                             "Resolution %dx%d exceeds HW limit %dx%d (%s)",
                             spec->width, spec->height, d->max_width, d->max_height, d->name);
                    continue;
                }
                best_hw = d;
                break;
            }

            if (best_hw) {
                bool probe_ok = true;
                if (env->probe_mediacodec_hw) {
                    probe_ok = env->probe_mediacodec_hw(video_codec_mime(spec->codec),
                                                        best_hw->name,
                                                        spec->width, spec->height,
                                                        env->userdata);
                }
                if (probe_ok) {
                    out_result->backend = DECODER_BACKEND_MEDIACODEC_HW;
                    snprintf(out_result->ffmpeg_decoder_name,
                             sizeof(out_result->ffmpeg_decoder_name), "%s", hw_ff_name);
                    snprintf(out_result->mediacodec_name,
                             sizeof(out_result->mediacodec_name), "%s", best_hw->name);
                    out_result->fallback_used = false;
                    snprintf(out_result->reason, sizeof(out_result->reason),
                             "Selected hardware MediaCodec %s (%s) for %s %dx%d (%d-bit)",
                             best_hw->name, hw_ff_name,
                             video_codec_name(spec->codec), spec->width, spec->height, bit_depth);
                    diag_log(DIAG_LEVEL_INFO, "DECODER", "%s", out_result->reason);
                    return true;
                } else {
                    hw_rejected = true;
                    snprintf(hw_reject_reason, sizeof(hw_reject_reason),
                             "MediaCodec runtime probe failed for %s", best_hw->name);
                }
            } else {
                hw_rejected = true;
                if (!hw_reject_reason[0]) {
                    snprintf(hw_reject_reason, sizeof(hw_reject_reason),
                             "No suitable hardware MediaCodec found for %s", video_codec_name(spec->codec));
                }
            }
        }
    }

    /* Step 3 & 4: Fall back to FFmpeg software decoders */
    const char *sw1 = NULL, *sw2 = NULL;
    get_sw_candidates(spec->codec, &sw1, &sw2);
    const char *candidates[2] = { sw1, sw2 };

    for (int i = 0; i < 2; i++) {
        const char *cand = candidates[i];
        if (cand && cand[0] && has_ff_dec(env, cand)) {
            out_result->backend = DECODER_BACKEND_FFMPEG_SW;
            snprintf(out_result->ffmpeg_decoder_name,
                     sizeof(out_result->ffmpeg_decoder_name), "%s", cand);
            out_result->fallback_used = hw_rejected || (i > 0);
            if (hw_rejected && hw_reject_reason[0]) {
                snprintf(out_result->reason, sizeof(out_result->reason),
                         "Using SW decoder '%s' (%d threads); HW skipped: %.180s",
                         cand, out_result->recommended_threads, hw_reject_reason);
            } else {
                snprintf(out_result->reason, sizeof(out_result->reason),
                         "Selected SW decoder '%s' (%d threads) for %s %dx%d (%d-bit)",
                         cand, out_result->recommended_threads,
                         video_codec_name(spec->codec), spec->width, spec->height, bit_depth);
            }
            diag_log(DIAG_LEVEL_INFO, "DECODER", "%s", out_result->reason);
            return true;
        }
    }

    /* Step 5: Diagnostic error */
    out_result->backend = DECODER_BACKEND_NONE;
    snprintf(out_result->reason, sizeof(out_result->reason),
             "No supported decoder for %s %dx%d (%d-bit)%s%.180s",
             video_codec_name(spec->codec), spec->width, spec->height, bit_depth,
             hw_reject_reason[0] ? "; " : "",
             hw_reject_reason[0] ? hw_reject_reason : "");
    diag_set_last_error("DECODER", "%s", out_result->reason);
    return false;
}

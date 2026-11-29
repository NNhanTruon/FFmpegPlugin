#ifndef FFMPEG_PLUGIN_DECODER_SELECTOR_H
#define FFMPEG_PLUGIN_DECODER_SELECTOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum VideoCodecId {
    VIDEO_CODEC_UNKNOWN = 0,
    VIDEO_CODEC_H264    = 1,
    VIDEO_CODEC_HEVC    = 2,
    VIDEO_CODEC_VP8     = 3,
    VIDEO_CODEC_VP9     = 4,
    VIDEO_CODEC_AV1     = 5
} VideoCodecId;

typedef enum DecoderBackend {
    DECODER_BACKEND_NONE          = 0,
    DECODER_BACKEND_MEDIACODEC_HW = 1,
    DECODER_BACKEND_FFMPEG_SW     = 2
} DecoderBackend;

typedef struct MediaCodecDescriptor {
    char name[96];
    VideoCodecId codec;
    bool is_hardware;
    bool is_software_only;
    bool supports_10bit;
    bool supports_yuv420;
    int max_width;
    int max_height;
} MediaCodecDescriptor;

typedef struct DecoderStreamSpec {
    VideoCodecId codec;
    int width;
    int height;
    int bit_depth;          /* 8 or 10 */
    int profile;            /* codec-specific profile, -1 if unknown */
    bool prefer_hardware;
    int cpu_cores;          /* <= 0 auto-detected */
} DecoderStreamSpec;

typedef struct DecoderSelectionEnv {
    const MediaCodecDescriptor *hw_codecs;
    size_t hw_codec_count;
    bool (*has_ffmpeg_decoder)(const char *decoder_name, void *userdata);
    bool (*probe_mediacodec_hw)(const char *mime, const char *codec_name,
                                int width, int height, void *userdata);
    void *userdata;
    bool hw_blacklisted[6]; /* indexed by VideoCodecId */
} DecoderSelectionEnv;

typedef struct DecoderSelectionResult {
    DecoderBackend backend;
    char ffmpeg_decoder_name[64];
    char mediacodec_name[96];
    int recommended_threads;
    bool fallback_used;
    char reason[256];
} DecoderSelectionResult;

const char *video_codec_name(VideoCodecId codec);
const char *video_codec_mime(VideoCodecId codec);
bool mediacodec_name_is_software(const char *codec_name);

/* Probes libmediandk.so (on Android) for baseline HW codec existence when Java MediaCodecList isn't provided. */
size_t decoder_probe_ndk_mediacodecs(MediaCodecDescriptor *out_list, size_t max_items);

/* Selects the safest & fastest decoder following:
 * 1. Verified Android MediaCodec HW (excluding software wrappers / unsupported bit-depth / oversized dims)
 * 2. FFmpeg software decoder (h264 / hevc / vp8 / vp9 / libdav1d -> av1)
 * 3. Alternate fallback codec if primary SW missing
 * 4. Explicit diagnostic failure
 */
bool decoder_select(const DecoderStreamSpec *spec,
                    const DecoderSelectionEnv *env,
                    DecoderSelectionResult *out_result);

#ifdef __cplusplus
}
#endif

#endif /* FFMPEG_PLUGIN_DECODER_SELECTOR_H */

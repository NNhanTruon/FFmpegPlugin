#ifndef FFMPEG_PLUGIN_FFMPEG_RUNTIME_H
#define FFMPEG_PLUGIN_FFMPEG_RUNTIME_H

#include "decoder_selector.h"
#include "frame_pacer.h"
#include "gl_video_renderer.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FfmpegRuntimeInfo {
    bool compiled_with_ffmpeg;
    bool runtime_libs_loaded;
    unsigned avutil_version;
    unsigned avcodec_version;
    bool has_h264_sw;
    bool has_hevc_sw;
    bool has_h264_mediacodec;
    bool has_hevc_mediacodec;
    bool has_vp9_sw;
    bool has_av1_sw;
    char detail[256];
} FfmpegRuntimeInfo;

typedef struct FfmpegVideoPlayer FfmpegVideoPlayer;

bool ffmpeg_runtime_probe(const char *native_lib_dir, FfmpegRuntimeInfo *out_info);

/* Opens a video file using intelligent decoder selection (HW MediaCodec -> SW fallback). */
FfmpegVideoPlayer *ffmpeg_player_open(const char *path,
                                      const MediaCodecDescriptor *hw_codecs,
                                      size_t hw_codec_count,
                                      bool prefer_hardware,
                                      VideoPixelFormat preferred_output_fmt,
                                      DecoderSelectionResult *out_selection);

/* Decodes the next video frame and pushes it into the FramePacer (or returns false on EOF/error).
 * Sets *out_eof = true when end-of-stream is reached cleanly.
 */
bool ffmpeg_player_decode_next(FfmpegVideoPlayer *player, FramePacer *pacer, bool *out_eof);

/* Convenience helper: decodes up to max_frames (0 = all) and uploads/draws into renderer,
 * collecting full timing & memory benchmarks.
 */
bool ffmpeg_player_benchmark(const char *path,
                             GlVideoRenderer *renderer,
                             const MediaCodecDescriptor *hw_codecs,
                             size_t hw_codec_count,
                             bool prefer_hardware,
                             int max_frames,
                             DecoderSelectionResult *out_selection,
                             PlaybackMetrics *out_metrics);

void ffmpeg_player_close(FfmpegVideoPlayer *player);

#ifdef __cplusplus
}
#endif

#endif /* FFMPEG_PLUGIN_FFMPEG_RUNTIME_H */

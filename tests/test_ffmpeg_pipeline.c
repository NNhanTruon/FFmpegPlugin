#include "diag_log.h"
#include "ffmpeg_runtime.h"
#include "mock_gl.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "Usage: %s <h264.mp4> <hevc.mp4> [hevc10.mp4]\n", argv[0]);
        return 2;
    }

    FfmpegRuntimeInfo info;
    assert(ffmpeg_runtime_probe(NULL, &info));
    assert(info.compiled_with_ffmpeg);
    assert(info.has_h264_sw);
    assert(info.has_hevc_sw);
    printf("FFmpeg runtime probe: %s\n", info.detail);

    GlApi gl;
    MockGlState *state = NULL;
    mock_gl_init(MOCK_GPU_MALI_G57_ES3, &gl, &state);
    GlVideoRenderer renderer;
    assert(gl_renderer_init(&renderer, &gl));

    /* Test 1: H.264 decode + Mali GLES3 PBO upload benchmark */
    DecoderSelectionResult sel;
    PlaybackMetrics metrics;
    assert(ffmpeg_player_benchmark(argv[1], &renderer, NULL, 0, true, 0, &sel, &metrics));
    assert(metrics.frames_decoded >= 10);
    assert(metrics.frames_rendered == metrics.frames_decoded);
    printf("H.264 Benchmark: decoder=%s decoded=%llu avg_decode=%.3fms avg_upload=%.3fms fps=%.1f peak_mem=%zuB\n",
           sel.ffmpeg_decoder_name,
           (unsigned long long)metrics.frames_decoded,
           metrics.avg_decode_ms, metrics.avg_upload_ms, metrics.avg_fps,
           metrics.peak_buffer_bytes);

    /* Test 2: H.265/HEVC decode + Mali GLES3 PBO upload benchmark */
    assert(ffmpeg_player_benchmark(argv[2], &renderer, NULL, 0, true, 0, &sel, &metrics));
    assert(metrics.frames_decoded >= 10);
    printf("HEVC 8-bit Benchmark: decoder=%s decoded=%llu avg_decode=%.3fms avg_upload=%.3fms fps=%.1f peak_mem=%zuB\n",
           sel.ffmpeg_decoder_name,
           (unsigned long long)metrics.frames_decoded,
           metrics.avg_decode_ms, metrics.avg_upload_ms, metrics.avg_fps,
           metrics.peak_buffer_bytes);

    /* Test 3: Optional H.265 10-bit pixel-format conversion (YUV420P10LE -> YUV420P) */
    if (argc >= 4) {
        assert(ffmpeg_player_benchmark(argv[3], &renderer, NULL, 0, true, 0, &sel, &metrics));
        assert(metrics.frames_decoded >= 10);
        printf("HEVC 10-bit Benchmark: decoder=%s decoded=%llu avg_decode=%.3fms avg_upload=%.3fms fps=%.1f\n",
               sel.ffmpeg_decoder_name,
               (unsigned long long)metrics.frames_decoded,
               metrics.avg_decode_ms, metrics.avg_upload_ms, metrics.avg_fps);
    }

    /* Test 4: Corrupt / nonexistent file produces explicit error */
    diag_clear_last_error();
    assert(ffmpeg_player_open("/nonexistent/corrupt_video.mp4", NULL, 0, true,
                              VIDEO_PIX_FMT_YUV420P, &sel) == NULL);
    assert(strlen(diag_get_last_error()) > 0);

    gl_renderer_destroy(&renderer);
    printf("test_ffmpeg_pipeline: ALL PASSED\n");
    return 0;
}

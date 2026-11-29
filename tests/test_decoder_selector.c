#include "decoder_selector.h"
#include "diag_log.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct FakeFfmpegRegistry {
    bool has_h264_mc;
    bool has_hevc_mc;
    bool has_h264_sw;
    bool has_hevc_sw;
    bool has_dav1d;
    bool has_av1;
    bool probe_hw_ok;
} FakeFfmpegRegistry;

static bool fake_has_decoder(const char *name, void *userdata) {
    const FakeFfmpegRegistry *reg = (const FakeFfmpegRegistry *)userdata;
    if (strcmp(name, "h264_mediacodec") == 0) return reg->has_h264_mc;
    if (strcmp(name, "hevc_mediacodec") == 0) return reg->has_hevc_mc;
    if (strcmp(name, "h264") == 0) return reg->has_h264_sw;
    if (strcmp(name, "hevc") == 0) return reg->has_hevc_sw;
    if (strcmp(name, "libdav1d") == 0) return reg->has_dav1d;
    if (strcmp(name, "av1") == 0) return reg->has_av1;
    return false;
}

static bool fake_probe_hw(const char *mime, const char *codec_name,
                          int width, int height, void *userdata) {
    (void)mime; (void)codec_name; (void)width; (void)height;
    const FakeFfmpegRegistry *reg = (const FakeFfmpegRegistry *)userdata;
    return reg->probe_hw_ok;
}

int main(void) {
    /* 1. Rejects software-emulated MediaCodec names and selects true HW decoder for H.265 */
    MediaCodecDescriptor codecs[] = {
        { .name = "c2.android.hevc.decoder", .codec = VIDEO_CODEC_HEVC,
          .is_hardware = true, .is_software_only = false, .max_width = 4096, .max_height = 2160 },
        { .name = "OMX.google.h264.decoder", .codec = VIDEO_CODEC_H264,
          .is_hardware = true, .is_software_only = false, .max_width = 4096, .max_height = 2160 },
        { .name = "c2.mtk.hevc.decoder", .codec = VIDEO_CODEC_HEVC,
          .is_hardware = true, .is_software_only = false, .supports_10bit = false,
          .max_width = 3840, .max_height = 2160 },
        { .name = "c2.mtk.avc.decoder", .codec = VIDEO_CODEC_H264,
          .is_hardware = true, .is_software_only = false, .supports_10bit = false,
          .max_width = 3840, .max_height = 2160 }
    };

    FakeFfmpegRegistry reg = {
        .has_h264_mc = true, .has_hevc_mc = true,
        .has_h264_sw = true, .has_hevc_sw = true,
        .has_dav1d = false, .has_av1 = true,
        .probe_hw_ok = true
    };

    DecoderSelectionEnv env = {
        .hw_codecs = codecs,
        .hw_codec_count = 4,
        .has_ffmpeg_decoder = fake_has_decoder,
        .probe_mediacodec_hw = fake_probe_hw,
        .userdata = &reg
    };

    DecoderStreamSpec spec = {
        .codec = VIDEO_CODEC_HEVC, .width = 1920, .height = 1080,
        .bit_depth = 8, .profile = -1, .prefer_hardware = true, .cpu_cores = 8
    };
    DecoderSelectionResult res;
    assert(decoder_select(&spec, &env, &res));
    assert(res.backend == DECODER_BACKEND_MEDIACODEC_HW);
    assert(strcmp(res.ffmpeg_decoder_name, "hevc_mediacodec") == 0);
    assert(strcmp(res.mediacodec_name, "c2.mtk.hevc.decoder") == 0);
    assert(!res.fallback_used);

    /* 2. 10-bit HEVC falls back to SW hevc when HW only supports 8-bit */
    spec.bit_depth = 10;
    assert(decoder_select(&spec, &env, &res));
    assert(res.backend == DECODER_BACKEND_FFMPEG_SW);
    assert(strcmp(res.ffmpeg_decoder_name, "hevc") == 0);
    assert(res.fallback_used);

    /* 3. Resolution exceeding HW limits falls back cleanly to SW */
    spec.bit_depth = 8;
    spec.width = 7680;
    spec.height = 4320;
    assert(decoder_select(&spec, &env, &res));
    assert(res.backend == DECODER_BACKEND_FFMPEG_SW);
    assert(strcmp(res.ffmpeg_decoder_name, "hevc") == 0);
    assert(res.fallback_used);

    /* 4. Runtime HW probe failure triggers SW H.264 fallback */
    spec.codec = VIDEO_CODEC_H264;
    spec.width = 1280;
    spec.height = 720;
    reg.probe_hw_ok = false;
    assert(decoder_select(&spec, &env, &res));
    assert(res.backend == DECODER_BACKEND_FFMPEG_SW);
    assert(strcmp(res.ffmpeg_decoder_name, "h264") == 0);
    assert(res.fallback_used);

    /* 5. Blacklisted HW falls back to SW */
    reg.probe_hw_ok = true;
    env.hw_blacklisted[VIDEO_CODEC_H264] = true;
    assert(decoder_select(&spec, &env, &res));
    assert(res.backend == DECODER_BACKEND_FFMPEG_SW);

    /* 6. Alternate SW decoder fallback for AV1 (libdav1d missing -> av1) */
    spec.codec = VIDEO_CODEC_AV1;
    assert(decoder_select(&spec, &env, &res));
    assert(res.backend == DECODER_BACKEND_FFMPEG_SW);
    assert(strcmp(res.ffmpeg_decoder_name, "av1") == 0);
    assert(res.fallback_used);

    /* 7. No HW and no SW available returns false with actionable diagnostic */
    reg.has_h264_sw = false;
    reg.has_h264_mc = false;
    spec.codec = VIDEO_CODEC_H264;
    diag_clear_last_error();
    assert(!decoder_select(&spec, &env, &res));
    assert(res.backend == DECODER_BACKEND_NONE);
    assert(strlen(diag_get_last_error()) > 0);

    printf("test_decoder_selector: ALL PASSED\n");
    return 0;
}

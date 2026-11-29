#include "diag_log.h"
#include "gl_video_renderer.h"
#include "mock_gl.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void test_gpu_capability_matrix(void) {
    GlApi gl;
    MockGlState *state = NULL;
    GlCapabilities caps;

    mock_gl_init(MOCK_GPU_MALI_G57_ES3, &gl, &state);
    assert(gpu_caps_detect(&gl, &caps));
    assert(caps.family == GPU_FAMILY_MALI);
    assert(caps.gles_major == 3);
    assert(caps.has_texture_rg);
    assert(caps.has_pbo);
    assert(caps.preferred_path == UPLOAD_PATH_GLES3_PBO_RG);

    mock_gl_init(MOCK_GPU_MALI_400_ES2, &gl, &state);
    assert(gpu_caps_detect(&gl, &caps));
    assert(caps.family == GPU_FAMILY_MALI);
    assert(caps.gles_major == 2);
    assert(!caps.has_texture_rg);
    assert(!caps.has_pbo);
    assert(!caps.has_fragment_highp);
    assert(caps.preferred_path == UPLOAD_PATH_GLES2_LUMINANCE);

    mock_gl_init(MOCK_GPU_ADRENO_650_ES3, &gl, &state);
    assert(gpu_caps_detect(&gl, &caps));
    assert(caps.family == GPU_FAMILY_ADRENO);
    assert(caps.has_oes_external);

    mock_gl_init(MOCK_GPU_IMMORTALIS_G715, &gl, &state);
    assert(gpu_caps_detect(&gl, &caps));
    assert(caps.family == GPU_FAMILY_IMMORTALIS);
    assert(caps.preferred_path == UPLOAD_PATH_GLES3_PBO_RG);
}

static void test_planar_uploads_and_texture_reuse(void) {
    GlApi gl;
    MockGlState *state = NULL;
    mock_gl_init(MOCK_GPU_MALI_G57_ES3, &gl, &state);

    GlVideoRenderer r;
    assert(gl_renderer_init(&r, &gl));

    /* Non-4-aligned width & padded stride (common in MediaCodec / Mali) */
    const int w = 426, h = 240;
    const int y_stride = 448;
    const int c_stride = 224;
    uint8_t *y = (uint8_t *)calloc((size_t)y_stride * (size_t)h, 1);
    uint8_t *u = (uint8_t *)calloc((size_t)c_stride * (size_t)(h / 2), 1);
    uint8_t *v = (uint8_t *)calloc((size_t)c_stride * (size_t)(h / 2), 1);
    uint8_t *uv = (uint8_t *)calloc((size_t)y_stride * (size_t)(h / 2), 1);
    uint8_t *rgba = (uint8_t *)calloc((size_t)w * 4 * (size_t)h, 1);
    assert(y && u && v && uv && rgba);

    VideoFrameData f_yuv = {
        .width = w, .height = h,
        .format = VIDEO_PIX_FMT_YUV420P,
        .color_space = COLOR_SPACE_BT709_LIMITED,
        .planes = { y, u, v },
        .strides = { y_stride, c_stride, c_stride }
    };

    /* Render 120 frames: textures must be allocated ONCE, drawn 120 times, GL state restored */
    for (int i = 0; i < 120; i++) {
        assert(gl_renderer_upload_and_draw(&r, &f_yuv));
    }
    assert(r.stats.frames_drawn == 120);
    assert(r.stats.texture_reallocs == 1);
    assert(state->teximage_calls == 3); /* Y, U, V once */
    assert(state->unpack_alignment == 4);
    assert(state->unpack_row_length == 0);

    /* Switch formats: NV12, NV21, RGBA */
    VideoFrameData f_nv12 = {
        .width = w, .height = h, .format = VIDEO_PIX_FMT_NV12,
        .color_space = COLOR_SPACE_BT601_LIMITED,
        .planes = { y, uv, NULL }, .strides = { y_stride, y_stride, 0 }
    };
    assert(gl_renderer_upload_and_draw(&r, &f_nv12));

    VideoFrameData f_nv21 = {
        .width = w, .height = h, .format = VIDEO_PIX_FMT_NV21,
        .color_space = COLOR_SPACE_BT601_FULL,
        .planes = { y, uv, NULL }, .strides = { y_stride, y_stride, 0 }
    };
    assert(gl_renderer_upload_and_draw(&r, &f_nv21));

    VideoFrameData f_rgba = {
        .width = w, .height = h, .format = VIDEO_PIX_FMT_RGBA,
        .color_space = COLOR_SPACE_BT709_FULL,
        .planes = { rgba, NULL, NULL }, .strides = { w * 4, 0, 0 }
    };
    assert(gl_renderer_upload_and_draw(&r, &f_rgba));

    /* Context loss & recovery: OS destroys old GL context resources */
    gl_renderer_on_context_lost(&r);
    state->active_programs = 0;
    state->active_textures = 0;
    state->active_buffers = 0;
    state->active_syncs = 0;
    assert(!r.resources_ready);
    assert(gl_renderer_upload_and_draw(&r, &f_yuv));
    assert(r.resources_ready);

    gl_renderer_destroy(&r);
    /* Verify no leaked active GL handles from renderer lifecycle */
    assert(state->active_programs == 0);
    assert(state->active_textures == 0);
    assert(state->active_buffers == 0);
    assert(state->active_syncs == 0);

    free(y); free(u); free(v); free(uv); free(rgba);
}

static void test_fallbacks_and_error_handling(void) {
    GlApi gl;
    MockGlState *state = NULL;
    GlVideoRenderer r;

    /* 1. PowerVR PBO glMapBufferRange returning NULL degrades cleanly to direct upload */
    mock_gl_init(MOCK_GPU_POWERVR_PBO_FAIL, &gl, &state);
    assert(gl_renderer_init(&r, &gl));
    assert(r.active_path == UPLOAD_PATH_GLES3_PBO_RG);

    uint8_t y[64 * 64] = {0}, u[32 * 32] = {0}, v[32 * 32] = {0};
    VideoFrameData f = {
        .width = 64, .height = 64, .format = VIDEO_PIX_FMT_YUV420P,
        .color_space = COLOR_SPACE_BT601_LIMITED,
        .planes = { y, u, v }, .strides = { 64, 32, 32 }
    };
    assert(gl_renderer_upload_and_draw(&r, &f));
    assert(r.active_path == UPLOAD_PATH_GLES3_DIRECT_RG);
    assert(r.stats.pbo_fallbacks >= 1);
    gl_renderer_destroy(&r);

    /* 2. ES 3.00 shader compile failure degrades cleanly to ES 1.00 portable shader */
    mock_gl_init(MOCK_GPU_ES3_SHADER_FAIL, &gl, &state);
    assert(gl_renderer_init(&r, &gl));
    assert(gl_renderer_upload_and_draw(&r, &f));
    assert(r.caps.gles_major == 2);
    gl_renderer_destroy(&r);

    /* 3. Mali-400 ES 2.0 padded stride triggers tight row packing */
    mock_gl_init(MOCK_GPU_MALI_400_ES2, &gl, &state);
    assert(gl_renderer_init(&r, &gl));
    uint8_t y_pad[96 * 64] = {0};
    VideoFrameData f_pad = {
        .width = 64, .height = 64, .format = VIDEO_PIX_FMT_YUV420P,
        .color_space = COLOR_SPACE_BT601_LIMITED,
        .planes = { y_pad, u, v }, .strides = { 96, 32, 32 }
    };
    assert(gl_renderer_upload_and_draw(&r, &f_pad));
    assert(r.pack_buf != NULL);
    gl_renderer_destroy(&r);

    /* 4. OOM error is NOT hidden */
    mock_gl_init(MOCK_GPU_MALI_G57_ES3, &gl, &state);
    assert(gl_renderer_init(&r, &gl));
    state->inject_oom_on_teximage = true;
    diag_clear_last_error();
    assert(!gl_renderer_upload_and_draw(&r, &f));
    assert(r.stats.gl_errors >= 1);
    assert(strstr(diag_get_last_error(), "0x0505") != NULL);
    gl_renderer_destroy(&r);
}

int main(void) {
    test_gpu_capability_matrix();
    test_planar_uploads_and_texture_reuse();
    test_fallbacks_and_error_handling();
    printf("test_gpu_and_renderer: ALL PASSED\n");
    return 0;
}

#ifndef FFMPEG_PLUGIN_GL_VIDEO_RENDERER_H
#define FFMPEG_PLUGIN_GL_VIDEO_RENDERER_H

#include "gl_api.h"
#include "gpu_caps.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum VideoPixelFormat {
    VIDEO_PIX_FMT_NONE    = 0,
    VIDEO_PIX_FMT_YUV420P = 1,
    VIDEO_PIX_FMT_NV12    = 2,
    VIDEO_PIX_FMT_NV21    = 3,
    VIDEO_PIX_FMT_RGBA    = 4
} VideoPixelFormat;

typedef enum VideoColorSpace {
    COLOR_SPACE_BT601_LIMITED = 0,
    COLOR_SPACE_BT709_LIMITED = 1,
    COLOR_SPACE_BT601_FULL    = 2,
    COLOR_SPACE_BT709_FULL    = 3
} VideoColorSpace;

typedef struct VideoFrameData {
    int width;
    int height;
    VideoPixelFormat format;
    VideoColorSpace color_space;
    const uint8_t *planes[3];
    int strides[3];
} VideoFrameData;

typedef struct GlRendererStats {
    uint64_t frames_uploaded;
    uint64_t frames_drawn;
    uint64_t texture_reallocs;
    uint64_t pbo_fallbacks;
    uint64_t gl_errors;
} GlRendererStats;

typedef struct GlVideoRenderer {
    GlApi gl;
    GlCapabilities caps;
    RenderUploadPath active_path;
    bool initialized;
    bool resources_ready;

    int tex_width;
    int tex_height;
    VideoPixelFormat tex_format;

    GLuint_t program;
    GLint_t uni_tex[3];
    GLint_t uni_yuv_matrix;
    GLint_t uni_yuv_offset;
    GLuint_t textures[3];
    GLuint_t vbo;

    GLuint_t pbos[2];
    GLsync_t pbo_fences[2];
    size_t pbo_size;
    int pbo_index;

    uint8_t *pack_buf;
    size_t pack_buf_cap;

    GlRendererStats stats;
} GlVideoRenderer;

const char *pixel_format_name(VideoPixelFormat fmt);

bool gl_renderer_init(GlVideoRenderer *r, const GlApi *gl);
void gl_renderer_on_context_lost(GlVideoRenderer *r);
void gl_renderer_destroy(GlVideoRenderer *r);

bool gl_renderer_upload_frame(GlVideoRenderer *r, const VideoFrameData *frame);
bool gl_renderer_draw(GlVideoRenderer *r, VideoColorSpace color_space);
bool gl_renderer_upload_and_draw(GlVideoRenderer *r, const VideoFrameData *frame);

#ifdef __cplusplus
}
#endif

#endif /* FFMPEG_PLUGIN_GL_VIDEO_RENDERER_H */

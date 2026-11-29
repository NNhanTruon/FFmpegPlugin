#ifndef FFMPEG_PLUGIN_GPU_CAPS_H
#define FFMPEG_PLUGIN_GPU_CAPS_H

#include "gl_api.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum GpuVendorFamily {
    GPU_FAMILY_GENERIC    = 0,
    GPU_FAMILY_MALI       = 1,
    GPU_FAMILY_IMMORTALIS = 2,
    GPU_FAMILY_ADRENO     = 3,
    GPU_FAMILY_POWERVR    = 4,
    GPU_FAMILY_SOFTWARE   = 5
} GpuVendorFamily;

typedef enum RenderUploadPath {
    UPLOAD_PATH_NONE            = 0,
    UPLOAD_PATH_GLES3_PBO_RG    = 1, /* ES 3.0+ with R8/RG8, PBO ring, fence sync */
    UPLOAD_PATH_GLES3_DIRECT_RG = 2, /* ES 3.0+ or EXT_texture_rg direct glTexSubImage2D */
    UPLOAD_PATH_GLES2_LUMINANCE = 3, /* Portable ES 2.0 LUMINANCE + LUMINANCE_ALPHA */
    UPLOAD_PATH_RGBA_FALLBACK   = 4  /* Ultimate portable RGBA8 fallback */
} RenderUploadPath;

typedef struct GlCapabilities {
    char vendor[128];
    char renderer[128];
    char version[128];
    char glsl_version[128];
    GpuVendorFamily family;

    int gles_major;
    int gles_minor;
    int max_texture_size;

    bool has_texture_rg;
    bool has_unpack_row_length;
    bool has_pbo;
    bool has_fence_sync;
    bool has_oes_external;
    bool has_npot;
    bool has_fragment_highp;

    bool quirk_avoid_unpack_row_length;
    bool quirk_avoid_pbo_map;

    RenderUploadPath preferred_path;
} GlCapabilities;

const char *gpu_family_name(GpuVendorFamily family);
const char *upload_path_name(RenderUploadPath path);

/* Probes current OpenGL ES context capabilities using runtime GL strings/extensions/limits.
 * Does NOT assume capabilities solely from device model names.
 */
bool gpu_caps_detect(const GlApi *gl, GlCapabilities *out_caps);

/* Re-evaluates preferred_path from current flags (used when runtime quirks trigger a fallback). */
RenderUploadPath gpu_caps_select_upload_path(const GlCapabilities *caps);

#ifdef __cplusplus
}
#endif

#endif /* FFMPEG_PLUGIN_GPU_CAPS_H */

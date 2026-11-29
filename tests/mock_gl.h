#ifndef FFMPEG_PLUGIN_MOCK_GL_H
#define FFMPEG_PLUGIN_MOCK_GL_H

#include "gl_api.h"
#include <stdbool.h>

typedef enum MockGpuProfile {
    MOCK_GPU_MALI_G57_ES3 = 0,
    MOCK_GPU_MALI_400_ES2 = 1,
    MOCK_GPU_ADRENO_650_ES3 = 2,
    MOCK_GPU_POWERVR_PBO_FAIL = 3,
    MOCK_GPU_IMMORTALIS_G715 = 4,
    MOCK_GPU_ES3_SHADER_FAIL = 5
} MockGpuProfile;

typedef struct MockGlState {
    MockGpuProfile profile;
    GLenum_t injected_error;
    bool inject_oom_on_teximage;
    bool inject_pbo_map_null;
    bool inject_es3_shader_fail;

    int unpack_alignment;
    int unpack_row_length;
    int teximage_calls;
    int texsubimage_calls;
    int draw_calls;
    int active_textures;
    int active_programs;
    int active_buffers;
    int active_syncs;
    int last_tex_w;
    int last_tex_h;
} MockGlState;

void mock_gl_init(MockGpuProfile profile, GlApi *out_api, MockGlState **out_state);
void mock_gl_reset_counters(void);

#endif /* FFMPEG_PLUGIN_MOCK_GL_H */

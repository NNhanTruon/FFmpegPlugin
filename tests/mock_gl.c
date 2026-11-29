#include "mock_gl.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static MockGlState g_mock;
static uint8_t g_pbo_scratch[16 * 1024 * 1024];
static GLuint_t g_next_id = 1;

static const unsigned char *m_glGetString(GLenum_t name) {
    switch (g_mock.profile) {
        case MOCK_GPU_MALI_G57_ES3:
            if (name == GL_VENDOR_VAL) return (const unsigned char *)"ARM";
            if (name == GL_RENDERER_VAL) return (const unsigned char *)"Mali-G57 MC2";
            if (name == GL_VERSION_VAL) return (const unsigned char *)"OpenGL ES 3.2 v1.r32p1";
            if (name == GL_SHADING_LANGUAGE_VERSION_VAL) return (const unsigned char *)"OpenGL ES GLSL ES 3.20";
            if (name == GL_EXTENSIONS_VAL) return (const unsigned char *)"GL_EXT_texture_rg GL_OES_EGL_image_external GL_OES_EGL_image_external_essl3";
            break;
        case MOCK_GPU_MALI_400_ES2:
            if (name == GL_VENDOR_VAL) return (const unsigned char *)"ARM";
            if (name == GL_RENDERER_VAL) return (const unsigned char *)"Mali-400 MP";
            if (name == GL_VERSION_VAL) return (const unsigned char *)"OpenGL ES 2.0";
            if (name == GL_SHADING_LANGUAGE_VERSION_VAL) return (const unsigned char *)"OpenGL ES GLSL ES 1.00";
            if (name == GL_EXTENSIONS_VAL) return (const unsigned char *)"GL_OES_texture_npot GL_OES_EGL_image_external";
            break;
        case MOCK_GPU_ADRENO_650_ES3:
            if (name == GL_VENDOR_VAL) return (const unsigned char *)"Qualcomm";
            if (name == GL_RENDERER_VAL) return (const unsigned char *)"Adreno (TM) 650";
            if (name == GL_VERSION_VAL) return (const unsigned char *)"OpenGL ES 3.2 V@0530.0";
            if (name == GL_SHADING_LANGUAGE_VERSION_VAL) return (const unsigned char *)"OpenGL ES GLSL ES 3.20";
            if (name == GL_EXTENSIONS_VAL) return (const unsigned char *)"GL_EXT_texture_rg GL_OES_EGL_image_external_essl3";
            break;
        case MOCK_GPU_POWERVR_PBO_FAIL:
            if (name == GL_VENDOR_VAL) return (const unsigned char *)"Imagination Technologies";
            if (name == GL_RENDERER_VAL) return (const unsigned char *)"PowerVR Rogue GE8320";
            if (name == GL_VERSION_VAL) return (const unsigned char *)"OpenGL ES 3.2 build 1.13";
            if (name == GL_SHADING_LANGUAGE_VERSION_VAL) return (const unsigned char *)"OpenGL ES GLSL ES 3.20";
            if (name == GL_EXTENSIONS_VAL) return (const unsigned char *)"GL_EXT_texture_rg";
            break;
        case MOCK_GPU_IMMORTALIS_G715:
            if (name == GL_VENDOR_VAL) return (const unsigned char *)"ARM";
            if (name == GL_RENDERER_VAL) return (const unsigned char *)"Immortalis-G715 MC11";
            if (name == GL_VERSION_VAL) return (const unsigned char *)"OpenGL ES 3.2 v1.r44p0";
            if (name == GL_SHADING_LANGUAGE_VERSION_VAL) return (const unsigned char *)"OpenGL ES GLSL ES 3.20";
            if (name == GL_EXTENSIONS_VAL) return (const unsigned char *)"GL_EXT_texture_rg GL_OES_EGL_image_external_essl3";
            break;
        case MOCK_GPU_ES3_SHADER_FAIL:
            if (name == GL_VENDOR_VAL) return (const unsigned char *)"ARM";
            if (name == GL_RENDERER_VAL) return (const unsigned char *)"Mali-T880";
            if (name == GL_VERSION_VAL) return (const unsigned char *)"OpenGL ES 3.1 v1.r12p0";
            if (name == GL_SHADING_LANGUAGE_VERSION_VAL) return (const unsigned char *)"OpenGL ES GLSL ES 3.10";
            if (name == GL_EXTENSIONS_VAL) return (const unsigned char *)"GL_EXT_texture_rg";
            break;
    }
    return NULL;
}

static const unsigned char *m_glGetStringi(GLenum_t name, GLuint_t index) {
    (void)name;
    (void)index;
    return NULL;
}

static void m_glGetIntegerv(GLenum_t pname, GLint_t *data) {
    if (!data) return;
    if (pname == GL_MAX_TEXTURE_SIZE_VAL) {
        *data = (g_mock.profile == MOCK_GPU_MALI_400_ES2) ? 4096 : 16384;
    } else if (pname == GL_NUM_EXTENSIONS_VAL) {
        *data = 0;
    } else {
        *data = 0;
    }
}

static GLenum_t m_glGetError(void) {
    GLenum_t err = g_mock.injected_error;
    g_mock.injected_error = GL_NO_ERROR_VAL;
    return err;
}

static void m_glGetShaderPrecisionFormat(GLenum_t shadertype, GLenum_t precisiontype,
                                         GLint_t *range, GLint_t *precision) {
    (void)shadertype;
    (void)precisiontype;
    if (g_mock.profile == MOCK_GPU_MALI_400_ES2) {
        range[0] = 0; range[1] = 0; *precision = 0;
    } else {
        range[0] = 127; range[1] = 127; *precision = 23;
    }
}

typedef struct MockShader {
    GLenum_t type;
    bool is_es3;
    bool compiled;
} MockShader;
static MockShader g_shaders[64];

static GLuint_t m_glCreateShader(GLenum_t type) {
    GLuint_t id = g_next_id++;
    g_shaders[id % 64].type = type;
    g_shaders[id % 64].is_es3 = false;
    g_shaders[id % 64].compiled = false;
    return id;
}

static void m_glShaderSource(GLuint_t shader, GLsizei_t count, const char *const *string, const GLint_t *length) {
    (void)count;
    (void)length;
    if (string && string[0] && strstr(string[0], "#version 300 es")) {
        g_shaders[shader % 64].is_es3 = true;
    }
}

static void m_glCompileShader(GLuint_t shader) {
    MockShader *s = &g_shaders[shader % 64];
    if (g_mock.inject_es3_shader_fail && s->is_es3) {
        s->compiled = false;
    } else {
        s->compiled = true;
    }
}

static void m_glGetShaderiv(GLuint_t shader, GLenum_t pname, GLint_t *params) {
    if (pname == GL_COMPILE_STATUS_VAL) {
        *params = g_shaders[shader % 64].compiled ? 1 : 0;
    }
}

static void m_glGetShaderInfoLog(GLuint_t shader, GLsizei_t bufSize, GLsizei_t *length, char *infoLog) {
    (void)shader;
    if (infoLog && bufSize > 0) {
        snprintf(infoLog, (size_t)bufSize, "Mock shader compile diagnostic");
        if (length) *length = (GLsizei_t)strlen(infoLog);
    }
}

static void m_glDeleteShader(GLuint_t shader) { (void)shader; }

static GLuint_t m_glCreateProgram(void) {
    g_mock.active_programs++;
    return g_next_id++;
}
static void m_glAttachShader(GLuint_t program, GLuint_t shader) { (void)program; (void)shader; }
static void m_glBindAttribLocation(GLuint_t program, GLuint_t index, const char *name) {
    (void)program; (void)index; (void)name;
}
static void m_glLinkProgram(GLuint_t program) { (void)program; }
static void m_glGetProgramiv(GLuint_t program, GLenum_t pname, GLint_t *params) {
    (void)program;
    if (pname == GL_LINK_STATUS_VAL) *params = 1;
}
static void m_glGetProgramInfoLog(GLuint_t program, GLsizei_t bufSize, GLsizei_t *length, char *infoLog) {
    (void)program; (void)bufSize;
    if (length) *length = 0;
    if (infoLog && bufSize > 0) infoLog[0] = '\0';
}
static void m_glUseProgram(GLuint_t program) { (void)program; }
static void m_glDeleteProgram(GLuint_t program) {
    if (program && g_mock.active_programs > 0) g_mock.active_programs--;
}
static GLint_t m_glGetUniformLocation(GLuint_t program, const char *name) {
    (void)program; (void)name;
    return 1;
}
static void m_glUniform1i(GLint_t location, GLint_t v0) { (void)location; (void)v0; }
static void m_glUniformMatrix3fv(GLint_t location, GLsizei_t count, GLboolean_t transpose, const float *value) {
    (void)location; (void)count; (void)transpose; (void)value;
}
static void m_glUniform3fv(GLint_t location, GLsizei_t count, const float *value) {
    (void)location; (void)count; (void)value;
}

static void m_glGenTextures(GLsizei_t n, GLuint_t *textures) {
    for (GLsizei_t i = 0; i < n; i++) {
        textures[i] = g_next_id++;
        g_mock.active_textures++;
    }
}
static void m_glDeleteTextures(GLsizei_t n, const GLuint_t *textures) {
    for (GLsizei_t i = 0; i < n; i++) {
        if (textures[i] && g_mock.active_textures > 0) g_mock.active_textures--;
    }
}
static void m_glActiveTexture(GLenum_t texture) { (void)texture; }
static void m_glBindTexture(GLenum_t target, GLuint_t texture) { (void)target; (void)texture; }
static void m_glTexParameteri(GLenum_t target, GLenum_t pname, GLint_t param) {
    (void)target; (void)pname; (void)param;
}
static void m_glPixelStorei(GLenum_t pname, GLint_t param) {
    if (pname == GL_UNPACK_ALIGNMENT_VAL) g_mock.unpack_alignment = param;
    if (pname == GL_UNPACK_ROW_LENGTH_VAL) g_mock.unpack_row_length = param;
}
static void m_glTexImage2D(GLenum_t target, GLint_t level, GLint_t internalformat,
                           GLsizei_t width, GLsizei_t height, GLint_t border,
                           GLenum_t format, GLenum_t type, const void *pixels) {
    (void)target; (void)level; (void)internalformat; (void)border;
    (void)format; (void)type; (void)pixels;
    g_mock.teximage_calls++;
    g_mock.last_tex_w = width;
    g_mock.last_tex_h = height;
    if (g_mock.inject_oom_on_teximage) {
        g_mock.injected_error = GL_OUT_OF_MEMORY_VAL;
    }
}
static void m_glTexSubImage2D(GLenum_t target, GLint_t level, GLint_t xoffset, GLint_t yoffset,
                              GLsizei_t width, GLsizei_t height, GLenum_t format,
                              GLenum_t type, const void *pixels) {
    (void)target; (void)level; (void)xoffset; (void)yoffset;
    (void)width; (void)height; (void)format; (void)type; (void)pixels;
    g_mock.texsubimage_calls++;
}

static void m_glGenBuffers(GLsizei_t n, GLuint_t *buffers) {
    for (GLsizei_t i = 0; i < n; i++) {
        buffers[i] = g_next_id++;
        g_mock.active_buffers++;
    }
}
static void m_glDeleteBuffers(GLsizei_t n, const GLuint_t *buffers) {
    for (GLsizei_t i = 0; i < n; i++) {
        if (buffers[i] && g_mock.active_buffers > 0) g_mock.active_buffers--;
    }
}
static void m_glBindBuffer(GLenum_t target, GLuint_t buffer) { (void)target; (void)buffer; }
static void m_glBufferData(GLenum_t target, GLsizeiptr_t size, const void *data, GLenum_t usage) {
    (void)target; (void)size; (void)data; (void)usage;
}
static void *m_glMapBufferRange(GLenum_t target, GLintptr_t offset, GLsizeiptr_t length, GLbitfield_t access) {
    (void)target; (void)offset; (void)access;
    if (g_mock.inject_pbo_map_null || (size_t)length > sizeof(g_pbo_scratch)) return NULL;
    return g_pbo_scratch;
}
static GLboolean_t m_glUnmapBuffer(GLenum_t target) { (void)target; return 1; }
static void m_glEnableVertexAttribArray(GLuint_t index) { (void)index; }
static void m_glDisableVertexAttribArray(GLuint_t index) { (void)index; }
static void m_glVertexAttribPointer(GLuint_t index, GLint_t size, GLenum_t type,
                                    GLboolean_t normalized, GLsizei_t stride, const void *pointer) {
    (void)index; (void)size; (void)type; (void)normalized; (void)stride; (void)pointer;
}
static void m_glDrawArrays(GLenum_t mode, GLint_t first, GLsizei_t count) {
    (void)mode; (void)first; (void)count;
    g_mock.draw_calls++;
}
static GLsync_t m_glFenceSync(GLenum_t condition, GLbitfield_t flags) {
    (void)condition; (void)flags;
    g_mock.active_syncs++;
    return (GLsync_t)(uintptr_t)1;
}
static GLenum_t m_glClientWaitSync(GLsync_t sync, GLbitfield_t flags, GLuint64_t timeout) {
    (void)sync; (void)flags; (void)timeout;
    return GL_ALREADY_SIGNALED_VAL;
}
static void m_glDeleteSync(GLsync_t sync) {
    if (sync && g_mock.active_syncs > 0) g_mock.active_syncs--;
}

void mock_gl_init(MockGpuProfile profile, GlApi *out_api, MockGlState **out_state) {
    memset(&g_mock, 0, sizeof(g_mock));
    g_mock.profile = profile;
    g_mock.unpack_alignment = 4;
    g_mock.unpack_row_length = 0;
    g_mock.inject_pbo_map_null = (profile == MOCK_GPU_POWERVR_PBO_FAIL);
    g_mock.inject_es3_shader_fail = (profile == MOCK_GPU_ES3_SHADER_FAIL);

    memset(out_api, 0, sizeof(*out_api));
    out_api->glGetString = m_glGetString;
    out_api->glGetStringi = m_glGetStringi;
    out_api->glGetIntegerv = m_glGetIntegerv;
    out_api->glGetError = m_glGetError;
    out_api->glGetShaderPrecisionFormat = m_glGetShaderPrecisionFormat;
    out_api->glCreateShader = m_glCreateShader;
    out_api->glShaderSource = m_glShaderSource;
    out_api->glCompileShader = m_glCompileShader;
    out_api->glGetShaderiv = m_glGetShaderiv;
    out_api->glGetShaderInfoLog = m_glGetShaderInfoLog;
    out_api->glDeleteShader = m_glDeleteShader;
    out_api->glCreateProgram = m_glCreateProgram;
    out_api->glAttachShader = m_glAttachShader;
    out_api->glBindAttribLocation = m_glBindAttribLocation;
    out_api->glLinkProgram = m_glLinkProgram;
    out_api->glGetProgramiv = m_glGetProgramiv;
    out_api->glGetProgramInfoLog = m_glGetProgramInfoLog;
    out_api->glUseProgram = m_glUseProgram;
    out_api->glDeleteProgram = m_glDeleteProgram;
    out_api->glGetUniformLocation = m_glGetUniformLocation;
    out_api->glUniform1i = m_glUniform1i;
    out_api->glUniformMatrix3fv = m_glUniformMatrix3fv;
    out_api->glUniform3fv = m_glUniform3fv;
    out_api->glGenTextures = m_glGenTextures;
    out_api->glDeleteTextures = m_glDeleteTextures;
    out_api->glActiveTexture = m_glActiveTexture;
    out_api->glBindTexture = m_glBindTexture;
    out_api->glTexParameteri = m_glTexParameteri;
    out_api->glPixelStorei = m_glPixelStorei;
    out_api->glTexImage2D = m_glTexImage2D;
    out_api->glTexSubImage2D = m_glTexSubImage2D;
    out_api->glGenBuffers = m_glGenBuffers;
    out_api->glDeleteBuffers = m_glDeleteBuffers;
    out_api->glBindBuffer = m_glBindBuffer;
    out_api->glBufferData = m_glBufferData;
    out_api->glMapBufferRange = m_glMapBufferRange;
    out_api->glUnmapBuffer = m_glUnmapBuffer;
    out_api->glEnableVertexAttribArray = m_glEnableVertexAttribArray;
    out_api->glDisableVertexAttribArray = m_glDisableVertexAttribArray;
    out_api->glVertexAttribPointer = m_glVertexAttribPointer;
    out_api->glDrawArrays = m_glDrawArrays;
    out_api->glFenceSync = m_glFenceSync;
    out_api->glClientWaitSync = m_glClientWaitSync;
    out_api->glDeleteSync = m_glDeleteSync;

    if (out_state) *out_state = &g_mock;
}

void mock_gl_reset_counters(void) {
    g_mock.teximage_calls = 0;
    g_mock.texsubimage_calls = 0;
    g_mock.draw_calls = 0;
}

#ifndef FFMPEG_PLUGIN_GL_API_H
#define FFMPEG_PLUGIN_GL_API_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef unsigned int GLenum_t;
typedef unsigned int GLuint_t;
typedef int GLint_t;
typedef int GLsizei_t;
typedef unsigned char GLboolean_t;
typedef unsigned int GLbitfield_t;
typedef ptrdiff_t GLsizeiptr_t;
typedef ptrdiff_t GLintptr_t;
typedef uint64_t GLuint64_t;
typedef void *GLsync_t;

/* Core GLES2 / GLES3 constants used across gpu_caps and gl_video_renderer */
#define GL_NO_ERROR_VAL                   0x0000
#define GL_OUT_OF_MEMORY_VAL              0x0505
#define GL_VENDOR_VAL                     0x1F00
#define GL_RENDERER_VAL                   0x1F01
#define GL_VERSION_VAL                    0x1F02
#define GL_EXTENSIONS_VAL                 0x1F03
#define GL_SHADING_LANGUAGE_VERSION_VAL   0x8B8C
#define GL_MAX_TEXTURE_SIZE_VAL           0x0D33
#define GL_NUM_EXTENSIONS_VAL             0x821D

#define GL_TEXTURE_2D_VAL                 0x0DE1
#define GL_TEXTURE0_VAL                   0x84C0
#define GL_TEXTURE_MIN_FILTER_VAL         0x2801
#define GL_TEXTURE_MAG_FILTER_VAL         0x2800
#define GL_TEXTURE_WRAP_S_VAL             0x2802
#define GL_TEXTURE_WRAP_T_VAL             0x2803
#define GL_LINEAR_VAL                     0x2601
#define GL_CLAMP_TO_EDGE_VAL              0x812F

#define GL_UNPACK_ALIGNMENT_VAL           0x0CF5
#define GL_UNPACK_ROW_LENGTH_VAL          0x0CF2
#define GL_UNSIGNED_BYTE_VAL              0x1401
#define GL_FLOAT_VAL                      0x1406
#define GL_RGBA_VAL                       0x1908
#define GL_LUMINANCE_VAL                  0x1909
#define GL_LUMINANCE_ALPHA_VAL            0x190A
#define GL_RED_VAL                        0x1903
#define GL_RG_VAL                         0x8227
#define GL_R8_VAL                         0x8229
#define GL_RG8_VAL                        0x822B
#define GL_RGBA8_VAL                      0x8058

#define GL_VERTEX_SHADER_VAL              0x8B31
#define GL_FRAGMENT_SHADER_VAL            0x8B30
#define GL_COMPILE_STATUS_VAL             0x8B81
#define GL_LINK_STATUS_VAL                0x8B82
#define GL_HIGH_FLOAT_VAL                 0x8DF2
#define GL_MEDIUM_FLOAT_VAL               0x8DF1

#define GL_ARRAY_BUFFER_VAL               0x8892
#define GL_PIXEL_UNPACK_BUFFER_VAL        0x88EC
#define GL_PIXEL_UNPACK_BUFFER_BINDING_VAL 0x88EF
#define GL_STREAM_DRAW_VAL                0x88E0
#define GL_STATIC_DRAW_VAL                0x88E4
#define GL_TRIANGLE_STRIP_VAL             0x0005

#define GL_MAP_WRITE_BIT_VAL              0x0002
#define GL_MAP_INVALIDATE_BUFFER_BIT_VAL  0x0008

#define GL_SYNC_GPU_COMMANDS_COMPLETE_VAL 0x9117
#define GL_SYNC_FLUSH_COMMANDS_BIT_VAL    0x0001
#define GL_ALREADY_SIGNALED_VAL           0x911A
#define GL_CONDITION_SATISFIED_VAL        0x911C

typedef struct GlApi {
    const unsigned char *(*glGetString)(GLenum_t name);
    const unsigned char *(*glGetStringi)(GLenum_t name, GLuint_t index);
    void (*glGetIntegerv)(GLenum_t pname, GLint_t *data);
    GLenum_t (*glGetError)(void);
    void (*glGetShaderPrecisionFormat)(GLenum_t shadertype, GLenum_t precisiontype,
                                       GLint_t *range, GLint_t *precision);

    GLuint_t (*glCreateShader)(GLenum_t type);
    void (*glShaderSource)(GLuint_t shader, GLsizei_t count, const char *const *string,
                           const GLint_t *length);
    void (*glCompileShader)(GLuint_t shader);
    void (*glGetShaderiv)(GLuint_t shader, GLenum_t pname, GLint_t *params);
    void (*glGetShaderInfoLog)(GLuint_t shader, GLsizei_t bufSize, GLsizei_t *length, char *infoLog);
    void (*glDeleteShader)(GLuint_t shader);

    GLuint_t (*glCreateProgram)(void);
    void (*glAttachShader)(GLuint_t program, GLuint_t shader);
    void (*glBindAttribLocation)(GLuint_t program, GLuint_t index, const char *name);
    void (*glLinkProgram)(GLuint_t program);
    void (*glGetProgramiv)(GLuint_t program, GLenum_t pname, GLint_t *params);
    void (*glGetProgramInfoLog)(GLuint_t program, GLsizei_t bufSize, GLsizei_t *length, char *infoLog);
    void (*glUseProgram)(GLuint_t program);
    void (*glDeleteProgram)(GLuint_t program);
    GLint_t (*glGetUniformLocation)(GLuint_t program, const char *name);
    void (*glUniform1i)(GLint_t location, GLint_t v0);
    void (*glUniformMatrix3fv)(GLint_t location, GLsizei_t count, GLboolean_t transpose, const float *value);
    void (*glUniform3fv)(GLint_t location, GLsizei_t count, const float *value);

    void (*glGenTextures)(GLsizei_t n, GLuint_t *textures);
    void (*glDeleteTextures)(GLsizei_t n, const GLuint_t *textures);
    void (*glActiveTexture)(GLenum_t texture);
    void (*glBindTexture)(GLenum_t target, GLuint_t texture);
    void (*glTexParameteri)(GLenum_t target, GLenum_t pname, GLint_t param);
    void (*glPixelStorei)(GLenum_t pname, GLint_t param);
    void (*glTexImage2D)(GLenum_t target, GLint_t level, GLint_t internalformat,
                         GLsizei_t width, GLsizei_t height, GLint_t border,
                         GLenum_t format, GLenum_t type, const void *pixels);
    void (*glTexSubImage2D)(GLenum_t target, GLint_t level, GLint_t xoffset, GLint_t yoffset,
                            GLsizei_t width, GLsizei_t height, GLenum_t format,
                            GLenum_t type, const void *pixels);

    void (*glGenBuffers)(GLsizei_t n, GLuint_t *buffers);
    void (*glDeleteBuffers)(GLsizei_t n, const GLuint_t *buffers);
    void (*glBindBuffer)(GLenum_t target, GLuint_t buffer);
    void (*glBufferData)(GLenum_t target, GLsizeiptr_t size, const void *data, GLenum_t usage);
    void *(*glMapBufferRange)(GLenum_t target, GLintptr_t offset, GLsizeiptr_t length, GLbitfield_t access);
    GLboolean_t (*glUnmapBuffer)(GLenum_t target);

    void (*glEnableVertexAttribArray)(GLuint_t index);
    void (*glDisableVertexAttribArray)(GLuint_t index);
    void (*glVertexAttribPointer)(GLuint_t index, GLint_t size, GLenum_t type,
                                  GLboolean_t normalized, GLsizei_t stride, const void *pointer);
    void (*glDrawArrays)(GLenum_t mode, GLint_t first, GLsizei_t count);

    GLsync_t (*glFenceSync)(GLenum_t condition, GLbitfield_t flags);
    GLenum_t (*glClientWaitSync)(GLsync_t sync, GLbitfield_t flags, GLuint64_t timeout);
    void (*glDeleteSync)(GLsync_t sync);
} GlApi;

#ifdef __ANDROID__
/* Populates GlApi from libGLESv2 / libGLESv3 and eglGetProcAddress on the active GLES context. */
int gl_api_init_android(GlApi *api);
#endif

#ifdef __cplusplus
}
#endif

#endif /* FFMPEG_PLUGIN_GL_API_H */

#include "gl_video_renderer.h"
#include "diag_log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *pixel_format_name(VideoPixelFormat fmt) {
    switch (fmt) {
        case VIDEO_PIX_FMT_YUV420P: return "YUV420P";
        case VIDEO_PIX_FMT_NV12:    return "NV12";
        case VIDEO_PIX_FMT_NV21:    return "NV21";
        case VIDEO_PIX_FMT_RGBA:    return "RGBA";
        default:                    return "NONE";
    }
}

static bool check_gl_err(GlVideoRenderer *r, const char *op) {
    if (!r->gl.glGetError) return true;
    GLenum_t err = r->gl.glGetError();
    if (err != GL_NO_ERROR_VAL) {
        r->stats.gl_errors++;
        diag_set_last_error("GLES", "%s failed with GL error 0x%04x", op, err);
        return false;
    }
    return true;
}

static void release_gl_objects(GlVideoRenderer *r) {
    if (!r->initialized) return;

    for (int i = 0; i < 2; i++) {
        if (r->pbo_fences[i] && r->gl.glDeleteSync) {
            r->gl.glDeleteSync(r->pbo_fences[i]);
        }
        r->pbo_fences[i] = NULL;
    }
    if ((r->pbos[0] || r->pbos[1]) && r->gl.glDeleteBuffers) {
        r->gl.glDeleteBuffers(2, r->pbos);
    }
    r->pbos[0] = 0;
    r->pbos[1] = 0;
    r->pbo_size = 0;

    if (r->vbo && r->gl.glDeleteBuffers) {
        r->gl.glDeleteBuffers(1, &r->vbo);
    }
    r->vbo = 0;

    if ((r->textures[0] || r->textures[1] || r->textures[2]) && r->gl.glDeleteTextures) {
        r->gl.glDeleteTextures(3, r->textures);
    }
    memset(r->textures, 0, sizeof(r->textures));

    if (r->program && r->gl.glDeleteProgram) {
        r->gl.glDeleteProgram(r->program);
    }
    r->program = 0;
    r->resources_ready = false;
    r->tex_width = 0;
    r->tex_height = 0;
    r->tex_format = VIDEO_PIX_FMT_NONE;
}

static GLuint_t compile_shader(GlVideoRenderer *r, GLenum_t type, const char *src) {
    GLuint_t sh = r->gl.glCreateShader(type);
    if (!sh) {
        diag_set_last_error("GLES", "glCreateShader(0x%x) returned 0", type);
        return 0;
    }
    r->gl.glShaderSource(sh, 1, &src, NULL);
    r->gl.glCompileShader(sh);

    GLint_t ok = 0;
    r->gl.glGetShaderiv(sh, GL_COMPILE_STATUS_VAL, &ok);
    if (!ok) {
        char log[512] = {0};
        if (r->gl.glGetShaderInfoLog) {
            r->gl.glGetShaderInfoLog(sh, sizeof(log), NULL, log);
        }
        diag_set_last_error("GLES", "Shader compile failed (type=0x%x): %s", type, log);
        r->gl.glDeleteShader(sh);
        return 0;
    }
    return sh;
}

static bool build_program(GlVideoRenderer *r, VideoPixelFormat fmt, bool use_es3) {
    char vsrc[512];
    char fsrc[1280];
    const char *prec = r->caps.has_fragment_highp ? "highp" : "mediump";

    if (use_es3) {
        snprintf(vsrc, sizeof(vsrc),
                 "#version 300 es\n"
                 "in vec2 aPos;\n"
                 "in vec2 aTex;\n"
                 "out vec2 vTex;\n"
                 "void main() {\n"
                 "  gl_Position = vec4(aPos, 0.0, 1.0);\n"
                 "  vTex = aTex;\n"
                 "}\n");
    } else {
        snprintf(vsrc, sizeof(vsrc),
                 "#version 100\n"
                 "attribute vec2 aPos;\n"
                 "attribute vec2 aTex;\n"
                 "varying vec2 vTex;\n"
                 "void main() {\n"
                 "  gl_Position = vec4(aPos, 0.0, 1.0);\n"
                 "  vTex = aTex;\n"
                 "}\n");
    }

    const char *in_kw = use_es3 ? "in" : "varying";
    const char *out_decl = use_es3 ? "out vec4 fragColor;\n" : "";
    const char *out_var = use_es3 ? "fragColor" : "gl_FragColor";
    const char *tex_fn = use_es3 ? "texture" : "texture2D";
    const char *ver_hdr = use_es3 ? "#version 300 es\n" : "#version 100\n";

    if (fmt == VIDEO_PIX_FMT_RGBA) {
        snprintf(fsrc, sizeof(fsrc),
                 "%s"
                 "precision %s float;\n"
                 "%s vec2 vTex;\n"
                 "%s"
                 "uniform sampler2D uTex0;\n"
                 "void main() {\n"
                 "  %s = %s(uTex0, vTex);\n"
                 "}\n",
                 ver_hdr, prec, in_kw, out_decl, out_var, tex_fn);
    } else if (fmt == VIDEO_PIX_FMT_YUV420P) {
        snprintf(fsrc, sizeof(fsrc),
                 "%s"
                 "precision %s float;\n"
                 "%s vec2 vTex;\n"
                 "%s"
                 "uniform sampler2D uTex0;\n"
                 "uniform sampler2D uTex1;\n"
                 "uniform sampler2D uTex2;\n"
                 "uniform mat3 uYuvMat;\n"
                 "uniform vec3 uYuvOffset;\n"
                 "void main() {\n"
                 "  float y = %s(uTex0, vTex).r;\n"
                 "  float u = %s(uTex1, vTex).r;\n"
                 "  float v = %s(uTex2, vTex).r;\n"
                 "  vec3 rgb = uYuvMat * (vec3(y, u, v) + uYuvOffset);\n"
                 "  %s = vec4(clamp(rgb, 0.0, 1.0), 1.0);\n"
                 "}\n",
                 ver_hdr, prec, in_kw, out_decl, tex_fn, tex_fn, tex_fn, out_var);
    } else {
        /* NV12 (u=rg.r, v=rg.g/a) or NV21 (v=rg.r, u=rg.g/a).
         * With GL_RG8 / GL_RG: components are (r, g).
         * With GL_LUMINANCE_ALPHA (ES2 fallback): components are (r=L, a=A) -> swizzle handled via uChromaSwizzle or .ra vs .rg!
         * Using .rg for RG8 and .ra for LUMINANCE_ALPHA ensures exact sampling across Mali/Adreno/PowerVR.
         */
        const bool is_rg = (r->active_path == UPLOAD_PATH_GLES3_PBO_RG ||
                            r->active_path == UPLOAD_PATH_GLES3_DIRECT_RG);
        const char *c2 = is_rg ? "g" : "a";
        const char *order = (fmt == VIDEO_PIX_FMT_NV12) ? "vec2(uv.r, uv." : "vec2(uv.";
        if (fmt == VIDEO_PIX_FMT_NV12) {
            snprintf(fsrc, sizeof(fsrc),
                     "%s"
                     "precision %s float;\n"
                     "%s vec2 vTex;\n"
                     "%s"
                     "uniform sampler2D uTex0;\n"
                     "uniform sampler2D uTex1;\n"
                     "uniform mat3 uYuvMat;\n"
                     "uniform vec3 uYuvOffset;\n"
                     "void main() {\n"
                     "  float y = %s(uTex0, vTex).r;\n"
                     "  vec4 uv = %s(uTex1, vTex);\n"
                     "  vec3 yuv = vec3(y, %s%s));\n"
                     "  vec3 rgb = uYuvMat * (yuv + uYuvOffset);\n"
                     "  %s = vec4(clamp(rgb, 0.0, 1.0), 1.0);\n"
                     "}\n",
                     ver_hdr, prec, in_kw, out_decl, tex_fn, tex_fn, order, c2, out_var);
        } else {
            snprintf(fsrc, sizeof(fsrc),
                     "%s"
                     "precision %s float;\n"
                     "%s vec2 vTex;\n"
                     "%s"
                     "uniform sampler2D uTex0;\n"
                     "uniform sampler2D uTex1;\n"
                     "uniform mat3 uYuvMat;\n"
                     "uniform vec3 uYuvOffset;\n"
                     "void main() {\n"
                     "  float y = %s(uTex0, vTex).r;\n"
                     "  vec4 vu = %s(uTex1, vTex);\n"
                     "  vec3 yuv = vec3(y, vu.%s, vu.r);\n"
                     "  vec3 rgb = uYuvMat * (yuv + uYuvOffset);\n"
                     "  %s = vec4(clamp(rgb, 0.0, 1.0), 1.0);\n"
                     "}\n",
                     ver_hdr, prec, in_kw, out_decl, tex_fn, tex_fn, c2, out_var);
        }
    }

    GLuint_t vs = compile_shader(r, GL_VERTEX_SHADER_VAL, vsrc);
    if (!vs) return false;
    GLuint_t fs = compile_shader(r, GL_FRAGMENT_SHADER_VAL, fsrc);
    if (!fs) {
        r->gl.glDeleteShader(vs);
        return false;
    }

    GLuint_t prog = r->gl.glCreateProgram();
    if (!prog) {
        r->gl.glDeleteShader(vs);
        r->gl.glDeleteShader(fs);
        diag_set_last_error("GLES", "glCreateProgram returned 0");
        return false;
    }

    r->gl.glAttachShader(prog, vs);
    r->gl.glAttachShader(prog, fs);
    r->gl.glBindAttribLocation(prog, 0, "aPos");
    r->gl.glBindAttribLocation(prog, 1, "aTex");
    r->gl.glLinkProgram(prog);
    r->gl.glDeleteShader(vs);
    r->gl.glDeleteShader(fs);

    GLint_t linked = 0;
    r->gl.glGetProgramiv(prog, GL_LINK_STATUS_VAL, &linked);
    if (!linked) {
        char log[512] = {0};
        if (r->gl.glGetProgramInfoLog) {
            r->gl.glGetProgramInfoLog(prog, sizeof(log), NULL, log);
        }
        diag_set_last_error("GLES", "Program link failed: %s", log);
        r->gl.glDeleteProgram(prog);
        return false;
    }

    if (r->program) {
        r->gl.glDeleteProgram(r->program);
    }
    r->program = prog;
    r->uni_tex[0] = r->gl.glGetUniformLocation(prog, "uTex0");
    r->uni_tex[1] = r->gl.glGetUniformLocation(prog, "uTex1");
    r->uni_tex[2] = r->gl.glGetUniformLocation(prog, "uTex2");
    r->uni_yuv_matrix = r->gl.glGetUniformLocation(prog, "uYuvMat");
    r->uni_yuv_offset = r->gl.glGetUniformLocation(prog, "uYuvOffset");
    return true;
}

static bool ensure_vbo(GlVideoRenderer *r) {
    if (r->vbo) return true;
    static const float quad_verts[] = {
        /* pos(x,y)   tex(u,v) */
        -1.0f, -1.0f, 0.0f, 1.0f,
         1.0f, -1.0f, 1.0f, 1.0f,
        -1.0f,  1.0f, 0.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 0.0f
    };
    r->gl.glGenBuffers(1, &r->vbo);
    if (!r->vbo) {
        diag_set_last_error("GLES", "glGenBuffers failed for quad VBO");
        return false;
    }
    r->gl.glBindBuffer(GL_ARRAY_BUFFER_VAL, r->vbo);
    r->gl.glBufferData(GL_ARRAY_BUFFER_VAL, (GLsizeiptr_t)sizeof(quad_verts),
                       quad_verts, GL_STATIC_DRAW_VAL);
    r->gl.glBindBuffer(GL_ARRAY_BUFFER_VAL, 0);
    return check_gl_err(r, "VBO creation");
}

static void get_plane_dims(VideoPixelFormat fmt, int w, int h, int plane,
                           int *out_w, int *out_h, int *out_bpp) {
    if (fmt == VIDEO_PIX_FMT_RGBA) {
        *out_w = w;
        *out_h = h;
        *out_bpp = 4;
    } else if (fmt == VIDEO_PIX_FMT_YUV420P) {
        if (plane == 0) {
            *out_w = w;
            *out_h = h;
        } else {
            *out_w = (w + 1) / 2;
            *out_h = (h + 1) / 2;
        }
        *out_bpp = 1;
    } else { /* NV12 / NV21 */
        if (plane == 0) {
            *out_w = w;
            *out_h = h;
            *out_bpp = 1;
        } else {
            *out_w = (w + 1) / 2;
            *out_h = (h + 1) / 2;
            *out_bpp = 2;
        }
    }
}

static int plane_count_for(VideoPixelFormat fmt) {
    switch (fmt) {
        case VIDEO_PIX_FMT_YUV420P: return 3;
        case VIDEO_PIX_FMT_NV12:
        case VIDEO_PIX_FMT_NV21:    return 2;
        case VIDEO_PIX_FMT_RGBA:    return 1;
        default:                    return 0;
    }
}

static void get_gl_formats(RenderUploadPath path, VideoPixelFormat fmt, int plane,
                           GLint_t *out_internal, GLenum_t *out_format) {
    if (fmt == VIDEO_PIX_FMT_RGBA) {
        *out_internal = (path == UPLOAD_PATH_GLES3_PBO_RG || path == UPLOAD_PATH_GLES3_DIRECT_RG)
                            ? GL_RGBA8_VAL
                            : GL_RGBA_VAL;
        *out_format = GL_RGBA_VAL;
        return;
    }

    const bool use_rg = (path == UPLOAD_PATH_GLES3_PBO_RG || path == UPLOAD_PATH_GLES3_DIRECT_RG);
    if (fmt == VIDEO_PIX_FMT_YUV420P || plane == 0) {
        *out_internal = use_rg ? GL_R8_VAL : GL_LUMINANCE_VAL;
        *out_format = use_rg ? GL_RED_VAL : GL_LUMINANCE_VAL;
    } else {
        *out_internal = use_rg ? GL_RG8_VAL : GL_LUMINANCE_ALPHA_VAL;
        *out_format = use_rg ? GL_RG_VAL : GL_LUMINANCE_ALPHA_VAL;
    }
}

static bool ensure_resources(GlVideoRenderer *r, int w, int h, VideoPixelFormat fmt) {
    if (r->resources_ready && r->tex_width == w && r->tex_height == h && r->tex_format == fmt) {
        return true;
    }

    if (!r->program || r->tex_format != fmt) {
        bool try_es3 = (r->caps.gles_major >= 3);
        if (!build_program(r, fmt, try_es3)) {
            if (try_es3) {
                diag_log(DIAG_LEVEL_WARN, "GLES",
                         "ES 3.00 shader build failed, falling back to ES 1.00 portable shader");
                r->caps.gles_major = 2;
                r->caps.has_pbo = false;
                r->active_path = gpu_caps_select_upload_path(&r->caps);
                if (!build_program(r, fmt, false)) {
                    return false;
                }
            } else {
                return false;
            }
        }
    }

    if (!ensure_vbo(r)) {
        return false;
    }

    int nplanes = plane_count_for(fmt);
    if (!r->textures[0]) {
        r->gl.glGenTextures(3, r->textures);
        if (!r->textures[0]) {
            diag_set_last_error("GLES", "glGenTextures returned 0");
            return false;
        }
    }

    r->gl.glPixelStorei(GL_UNPACK_ALIGNMENT_VAL, 1);
    for (int i = 0; i < nplanes; i++) {
        int pw = 0, ph = 0, bpp = 1;
        get_plane_dims(fmt, w, h, i, &pw, &ph, &bpp);
        GLint_t internal_fmt = 0;
        GLenum_t gl_fmt = 0;
        get_gl_formats(r->active_path, fmt, i, &internal_fmt, &gl_fmt);

        r->gl.glBindTexture(GL_TEXTURE_2D_VAL, r->textures[i]);
        r->gl.glTexParameteri(GL_TEXTURE_2D_VAL, GL_TEXTURE_MIN_FILTER_VAL, GL_LINEAR_VAL);
        r->gl.glTexParameteri(GL_TEXTURE_2D_VAL, GL_TEXTURE_MAG_FILTER_VAL, GL_LINEAR_VAL);
        r->gl.glTexParameteri(GL_TEXTURE_2D_VAL, GL_TEXTURE_WRAP_S_VAL, GL_CLAMP_TO_EDGE_VAL);
        r->gl.glTexParameteri(GL_TEXTURE_2D_VAL, GL_TEXTURE_WRAP_T_VAL, GL_CLAMP_TO_EDGE_VAL);
        r->gl.glTexImage2D(GL_TEXTURE_2D_VAL, 0, internal_fmt, pw, ph, 0,
                           gl_fmt, GL_UNSIGNED_BYTE_VAL, NULL);
        if (!check_gl_err(r, "glTexImage2D")) {
            r->gl.glPixelStorei(GL_UNPACK_ALIGNMENT_VAL, 4);
            return false;
        }
    }
    r->gl.glBindTexture(GL_TEXTURE_2D_VAL, 0);
    r->gl.glPixelStorei(GL_UNPACK_ALIGNMENT_VAL, 4);

    if (r->active_path == UPLOAD_PATH_GLES3_PBO_RG) {
        size_t total = 0;
        for (int i = 0; i < nplanes; i++) {
            int pw = 0, ph = 0, bpp = 1;
            get_plane_dims(fmt, w, h, i, &pw, &ph, &bpp);
            total += (size_t)pw * (size_t)ph * (size_t)bpp;
        }
        if (!r->pbos[0]) {
            r->gl.glGenBuffers(2, r->pbos);
        }
        if (!r->pbos[0] || !r->pbos[1]) {
            diag_log(DIAG_LEVEL_WARN, "GLES", "glGenBuffers failed for PBOs; downgrading to direct upload");
            r->caps.quirk_avoid_pbo_map = true;
            r->active_path = gpu_caps_select_upload_path(&r->caps);
            r->stats.pbo_fallbacks++;
        } else if (total != r->pbo_size) {
            for (int i = 0; i < 2; i++) {
                r->gl.glBindBuffer(GL_PIXEL_UNPACK_BUFFER_VAL, r->pbos[i]);
                r->gl.glBufferData(GL_PIXEL_UNPACK_BUFFER_VAL, (GLsizeiptr_t)total, NULL, GL_STREAM_DRAW_VAL);
            }
            r->gl.glBindBuffer(GL_PIXEL_UNPACK_BUFFER_VAL, 0);
            r->pbo_size = total;
            if (!check_gl_err(r, "PBO allocation")) {
                r->caps.quirk_avoid_pbo_map = true;
                r->active_path = gpu_caps_select_upload_path(&r->caps);
                r->stats.pbo_fallbacks++;
            }
        }
    }

    r->tex_width = w;
    r->tex_height = h;
    r->tex_format = fmt;
    r->resources_ready = true;
    r->stats.texture_reallocs++;
    return true;
}

static const uint8_t *pack_plane_tight(GlVideoRenderer *r, const uint8_t *src, int src_stride,
                                       int row_bytes, int rows) {
    if (src_stride == row_bytes) {
        return src;
    }
    size_t needed = (size_t)row_bytes * (size_t)rows;
    if (needed > r->pack_buf_cap) {
        uint8_t *nb = (uint8_t *)realloc(r->pack_buf, needed);
        if (!nb) {
            diag_set_last_error("MEM", "Failed to allocate %zu-byte plane pack buffer", needed);
            return NULL;
        }
        r->pack_buf = nb;
        r->pack_buf_cap = needed;
    }
    for (int y = 0; y < rows; y++) {
        memcpy(r->pack_buf + (size_t)y * (size_t)row_bytes,
               src + (size_t)y * (size_t)src_stride,
               (size_t)row_bytes);
    }
    return r->pack_buf;
}

static bool upload_via_pbo(GlVideoRenderer *r, const VideoFrameData *frame) {
    int nplanes = plane_count_for(frame->format);
    int idx = r->pbo_index & 1;

    if (r->pbo_fences[idx] && r->caps.has_fence_sync) {
        r->gl.glClientWaitSync(r->pbo_fences[idx], GL_SYNC_FLUSH_COMMANDS_BIT_VAL, 5000000ULL);
        r->gl.glDeleteSync(r->pbo_fences[idx]);
        r->pbo_fences[idx] = NULL;
    }

    r->gl.glBindBuffer(GL_PIXEL_UNPACK_BUFFER_VAL, r->pbos[idx]);
    uint8_t *mapped = (uint8_t *)r->gl.glMapBufferRange(
        GL_PIXEL_UNPACK_BUFFER_VAL, 0, (GLsizeiptr_t)r->pbo_size,
        GL_MAP_WRITE_BIT_VAL | GL_MAP_INVALIDATE_BUFFER_BIT_VAL);
    if (!mapped) {
        r->gl.glBindBuffer(GL_PIXEL_UNPACK_BUFFER_VAL, 0);
        if (r->gl.glGetError) (void)r->gl.glGetError();
        diag_log(DIAG_LEVEL_WARN, "GLES",
                 "glMapBufferRange returned NULL on %s; falling back to direct texture upload",
                 r->caps.renderer);
        r->caps.quirk_avoid_pbo_map = true;
        r->active_path = gpu_caps_select_upload_path(&r->caps);
        r->stats.pbo_fallbacks++;
        return false;
    }

    size_t offsets[3] = {0, 0, 0};
    size_t cursor = 0;
    for (int i = 0; i < nplanes; i++) {
        int pw = 0, ph = 0, bpp = 1;
        get_plane_dims(frame->format, frame->width, frame->height, i, &pw, &ph, &bpp);
        int row_bytes = pw * bpp;
        offsets[i] = cursor;
        for (int y = 0; y < ph; y++) {
            memcpy(mapped + cursor + (size_t)y * (size_t)row_bytes,
                   frame->planes[i] + (size_t)y * (size_t)frame->strides[i],
                   (size_t)row_bytes);
        }
        cursor += (size_t)row_bytes * (size_t)ph;
    }

    r->gl.glUnmapBuffer(GL_PIXEL_UNPACK_BUFFER_VAL);
    r->gl.glPixelStorei(GL_UNPACK_ALIGNMENT_VAL, 1);

    for (int i = 0; i < nplanes; i++) {
        int pw = 0, ph = 0, bpp = 1;
        get_plane_dims(frame->format, frame->width, frame->height, i, &pw, &ph, &bpp);
        GLint_t internal_fmt = 0;
        GLenum_t gl_fmt = 0;
        get_gl_formats(r->active_path, frame->format, i, &internal_fmt, &gl_fmt);

        r->gl.glBindTexture(GL_TEXTURE_2D_VAL, r->textures[i]);
        r->gl.glTexSubImage2D(GL_TEXTURE_2D_VAL, 0, 0, 0, pw, ph, gl_fmt,
                               GL_UNSIGNED_BYTE_VAL, (const void *)(uintptr_t)offsets[i]);
    }

    r->gl.glBindTexture(GL_TEXTURE_2D_VAL, 0);
    r->gl.glBindBuffer(GL_PIXEL_UNPACK_BUFFER_VAL, 0);
    r->gl.glPixelStorei(GL_UNPACK_ALIGNMENT_VAL, 4);

    if (r->caps.has_fence_sync) {
        r->pbo_fences[idx] = r->gl.glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE_VAL, 0);
    }
    r->pbo_index = idx ^ 1;
    return check_gl_err(r, "PBO glTexSubImage2D");
}

static bool upload_direct(GlVideoRenderer *r, const VideoFrameData *frame) {
    int nplanes = plane_count_for(frame->format);
    r->gl.glPixelStorei(GL_UNPACK_ALIGNMENT_VAL, 1);

    for (int i = 0; i < nplanes; i++) {
        int pw = 0, ph = 0, bpp = 1;
        get_plane_dims(frame->format, frame->width, frame->height, i, &pw, &ph, &bpp);
        int row_bytes = pw * bpp;
        int stride = frame->strides[i];
        GLint_t internal_fmt = 0;
        GLenum_t gl_fmt = 0;
        get_gl_formats(r->active_path, frame->format, i, &internal_fmt, &gl_fmt);

        r->gl.glBindTexture(GL_TEXTURE_2D_VAL, r->textures[i]);

        bool used_row_len = false;
        const uint8_t *pixels = frame->planes[i];

        if (stride != row_bytes) {
            if (r->caps.has_unpack_row_length && !r->caps.quirk_avoid_unpack_row_length &&
                (stride % bpp) == 0) {
                r->gl.glPixelStorei(GL_UNPACK_ROW_LENGTH_VAL, stride / bpp);
                used_row_len = true;
            } else {
                pixels = pack_plane_tight(r, frame->planes[i], stride, row_bytes, ph);
                if (!pixels) {
                    r->gl.glPixelStorei(GL_UNPACK_ALIGNMENT_VAL, 4);
                    return false;
                }
            }
        }

        r->gl.glTexSubImage2D(GL_TEXTURE_2D_VAL, 0, 0, 0, pw, ph, gl_fmt,
                               GL_UNSIGNED_BYTE_VAL, pixels);

        if (used_row_len) {
            r->gl.glPixelStorei(GL_UNPACK_ROW_LENGTH_VAL, 0);
        }
        if (!check_gl_err(r, "Direct glTexSubImage2D")) {
            r->gl.glBindTexture(GL_TEXTURE_2D_VAL, 0);
            r->gl.glPixelStorei(GL_UNPACK_ALIGNMENT_VAL, 4);
            return false;
        }
    }

    r->gl.glBindTexture(GL_TEXTURE_2D_VAL, 0);
    r->gl.glPixelStorei(GL_UNPACK_ALIGNMENT_VAL, 4);
    return true;
}

bool gl_renderer_init(GlVideoRenderer *r, const GlApi *gl) {
    if (!r || !gl) {
        diag_set_last_error("GLES", "Null renderer or GlApi passed to gl_renderer_init");
        return false;
    }
    memset(r, 0, sizeof(*r));
    r->gl = *gl;
    if (!gpu_caps_detect(&r->gl, &r->caps)) {
        return false;
    }
    r->active_path = r->caps.preferred_path;
    r->initialized = true;
    return true;
}

void gl_renderer_on_context_lost(GlVideoRenderer *r) {
    if (!r) return;
    diag_log(DIAG_LEVEL_WARN, "GLES", "OpenGL ES context lost; clearing stale GPU handles");
    r->program = 0;
    memset(r->textures, 0, sizeof(r->textures));
    r->vbo = 0;
    r->pbos[0] = 0;
    r->pbos[1] = 0;
    r->pbo_fences[0] = NULL;
    r->pbo_fences[1] = NULL;
    r->pbo_size = 0;
    r->resources_ready = false;
    r->tex_width = 0;
    r->tex_height = 0;
}

void gl_renderer_destroy(GlVideoRenderer *r) {
    if (!r) return;
    release_gl_objects(r);
    free(r->pack_buf);
    r->pack_buf = NULL;
    r->pack_buf_cap = 0;
    r->initialized = false;
}

bool gl_renderer_upload_frame(GlVideoRenderer *r, const VideoFrameData *frame) {
    if (!r || !r->initialized || !frame) {
        diag_set_last_error("GLES", "Renderer not initialized or frame is NULL");
        return false;
    }
    if (frame->width <= 0 || frame->height <= 0) {
        diag_set_last_error("GLES", "Invalid frame dimensions %dx%d", frame->width, frame->height);
        return false;
    }
    if (frame->width > r->caps.max_texture_size || frame->height > r->caps.max_texture_size) {
        diag_set_last_error("GLES", "Frame %dx%d exceeds GL_MAX_TEXTURE_SIZE (%d)",
                            frame->width, frame->height, r->caps.max_texture_size);
        return false;
    }

    int nplanes = plane_count_for(frame->format);
    if (nplanes == 0) {
        diag_set_last_error("GLES", "Unsupported pixel format %d", frame->format);
        return false;
    }
    for (int i = 0; i < nplanes; i++) {
        int pw = 0, ph = 0, bpp = 1;
        get_plane_dims(frame->format, frame->width, frame->height, i, &pw, &ph, &bpp);
        if (!frame->planes[i] || frame->strides[i] < pw * bpp) {
            diag_set_last_error("GLES", "Invalid plane %d pointer or stride (%d < %d)",
                                i, frame->strides[i], pw * bpp);
            return false;
        }
    }

    if (!ensure_resources(r, frame->width, frame->height, frame->format)) {
        return false;
    }

    if (r->active_path == UPLOAD_PATH_GLES3_PBO_RG) {
        if (upload_via_pbo(r, frame)) {
            r->stats.frames_uploaded++;
            return true;
        }
        /* PBO map failed and degraded active_path; fall through cleanly to direct upload */
        r->resources_ready = false;
        if (!ensure_resources(r, frame->width, frame->height, frame->format)) {
            return false;
        }
    }

    if (!upload_direct(r, frame)) {
        return false;
    }

    r->stats.frames_uploaded++;
    return true;
}

static void get_color_matrix(VideoColorSpace cs, float out_mat3[9], float out_offset[3]) {
    /* Column-major 3x3 for OpenGL ES glUniformMatrix3fv(..., transpose=0) */
    const bool full = (cs == COLOR_SPACE_BT601_FULL || cs == COLOR_SPACE_BT709_FULL);
    const bool bt709 = (cs == COLOR_SPACE_BT709_LIMITED || cs == COLOR_SPACE_BT709_FULL);

    if (full) {
        out_offset[0] = 0.0f;
        out_offset[1] = -0.5f;
        out_offset[2] = -0.5f;
    } else {
        out_offset[0] = -16.0f / 255.0f;
        out_offset[1] = -128.0f / 255.0f;
        out_offset[2] = -128.0f / 255.0f;
    }

    if (bt709) {
        if (full) {
            float m[9] = {
                1.0f,    1.0f,    1.0f,
                0.0f,   -0.1873f, 1.8556f,
                1.5748f,-0.4681f, 0.0f
            };
            memcpy(out_mat3, m, sizeof(m));
        } else {
            float m[9] = {
                1.1644f,  1.1644f, 1.1644f,
                0.0f,    -0.2132f, 2.1124f,
                1.7927f, -0.5329f, 0.0f
            };
            memcpy(out_mat3, m, sizeof(m));
        }
    } else {
        if (full) {
            float m[9] = {
                1.0f,    1.0f,    1.0f,
                0.0f,   -0.3441f, 1.7720f,
                1.4020f,-0.7141f, 0.0f
            };
            memcpy(out_mat3, m, sizeof(m));
        } else {
            float m[9] = {
                1.1644f,  1.1644f, 1.1644f,
                0.0f,    -0.3918f, 2.0172f,
                1.5960f, -0.8130f, 0.0f
            };
            memcpy(out_mat3, m, sizeof(m));
        }
    }
}

bool gl_renderer_draw(GlVideoRenderer *r, VideoColorSpace color_space) {
    if (!r || !r->initialized || !r->resources_ready) {
        diag_set_last_error("GLES", "Cannot draw before a valid frame is uploaded");
        return false;
    }

    r->gl.glUseProgram(r->program);

    int nplanes = plane_count_for(r->tex_format);
    for (int i = 0; i < nplanes; i++) {
        r->gl.glActiveTexture(GL_TEXTURE0_VAL + (GLenum_t)i);
        r->gl.glBindTexture(GL_TEXTURE_2D_VAL, r->textures[i]);
        if (r->uni_tex[i] >= 0) {
            r->gl.glUniform1i(r->uni_tex[i], i);
        }
    }

    if (r->tex_format != VIDEO_PIX_FMT_RGBA) {
        float mat[9];
        float off[3];
        get_color_matrix(color_space, mat, off);
        if (r->uni_yuv_matrix >= 0 && r->gl.glUniformMatrix3fv) {
            r->gl.glUniformMatrix3fv(r->uni_yuv_matrix, 1, 0, mat);
        }
        if (r->uni_yuv_offset >= 0 && r->gl.glUniform3fv) {
            r->gl.glUniform3fv(r->uni_yuv_offset, 1, off);
        }
    }

    r->gl.glBindBuffer(GL_ARRAY_BUFFER_VAL, r->vbo);
    r->gl.glEnableVertexAttribArray(0);
    r->gl.glEnableVertexAttribArray(1);
    r->gl.glVertexAttribPointer(0, 2, GL_FLOAT_VAL, 0, (GLsizei_t)(4 * sizeof(float)), (const void *)0);
    r->gl.glVertexAttribPointer(1, 2, GL_FLOAT_VAL, 0, (GLsizei_t)(4 * sizeof(float)),
                                (const void *)(uintptr_t)(2 * sizeof(float)));

    r->gl.glDrawArrays(GL_TRIANGLE_STRIP_VAL, 0, 4);

    r->gl.glDisableVertexAttribArray(0);
    r->gl.glDisableVertexAttribArray(1);
    r->gl.glBindBuffer(GL_ARRAY_BUFFER_VAL, 0);
    r->gl.glActiveTexture(GL_TEXTURE0_VAL);
    r->gl.glBindTexture(GL_TEXTURE_2D_VAL, 0);
    r->gl.glUseProgram(0);

    if (!check_gl_err(r, "glDrawArrays")) {
        return false;
    }

    r->stats.frames_drawn++;
    return true;
}

bool gl_renderer_upload_and_draw(GlVideoRenderer *r, const VideoFrameData *frame) {
    if (!gl_renderer_upload_frame(r, frame)) {
        return false;
    }
    return gl_renderer_draw(r, frame->color_space);
}

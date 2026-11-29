#include "gpu_caps.h"
#include "diag_log.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

#ifdef __ANDROID__
#include <EGL/egl.h>
#include <dlfcn.h>
#endif

static bool icontains(const char *haystack, const char *needle) {
    if (!haystack || !needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    for (const char *p = haystack; *p; p++) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) return true;
    }
    return false;
}

static bool has_gl_extension(const GlApi *gl, const char *ext_list, int gles_major, const char *ext) {
    if (!ext || !ext[0]) return false;
    if (ext_list) {
        size_t len = strlen(ext);
        const char *p = ext_list;
        while ((p = strstr(p, ext)) != NULL) {
            bool left_ok = (p == ext_list || p[-1] == ' ');
            bool right_ok = (p[len] == '\0' || p[len] == ' ');
            if (left_ok && right_ok) return true;
            p += len;
        }
    }
    if (gles_major >= 3 && gl->glGetStringi && gl->glGetIntegerv) {
        GLint_t num_ext = 0;
        gl->glGetIntegerv(GL_NUM_EXTENSIONS_VAL, &num_ext);
        for (GLint_t i = 0; i < num_ext; i++) {
            const char *item = (const char *)gl->glGetStringi(GL_EXTENSIONS_VAL, (GLuint_t)i);
            if (item && strcmp(item, ext) == 0) {
                return true;
            }
        }
    }
    return false;
}

static void parse_gles_version(const char *version_str, int *out_major, int *out_minor) {
    *out_major = 2;
    *out_minor = 0;
    if (!version_str) return;

    int maj = 0, min = 0;
    const char *p = strstr(version_str, "OpenGL ES ");
    if (p) {
        p += strlen("OpenGL ES ");
        while (*p && !isdigit((unsigned char)*p)) p++;
        if (sscanf(p, "%d.%d", &maj, &min) >= 1 && maj >= 2) {
            *out_major = maj;
            *out_minor = min;
            return;
        }
    }
    if (sscanf(version_str, "%d.%d", &maj, &min) >= 1 && maj >= 2) {
        *out_major = maj;
        *out_minor = min;
    }
}

static GpuVendorFamily classify_gpu_family(const char *vendor, const char *renderer) {
    if (icontains(renderer, "immortalis")) return GPU_FAMILY_IMMORTALIS;
    if (icontains(renderer, "mali"))       return GPU_FAMILY_MALI;
    if (icontains(renderer, "adreno"))     return GPU_FAMILY_ADRENO;
    if (icontains(renderer, "powervr") || icontains(vendor, "imagination"))
        return GPU_FAMILY_POWERVR;
    if (icontains(renderer, "swiftshader") || icontains(renderer, "llvmpipe") ||
        icontains(renderer, "softpipe") || icontains(vendor, "google"))
        return GPU_FAMILY_SOFTWARE;
    if (icontains(vendor, "arm"))          return GPU_FAMILY_MALI;
    if (icontains(vendor, "qualcomm"))     return GPU_FAMILY_ADRENO;
    return GPU_FAMILY_GENERIC;
}

const char *gpu_family_name(GpuVendorFamily family) {
    switch (family) {
        case GPU_FAMILY_MALI:       return "ARM Mali";
        case GPU_FAMILY_IMMORTALIS: return "ARM Immortalis";
        case GPU_FAMILY_ADRENO:     return "Qualcomm Adreno";
        case GPU_FAMILY_POWERVR:    return "Imagination PowerVR";
        case GPU_FAMILY_SOFTWARE:   return "Software/Emulated GL";
        default:                    return "Generic OpenGL ES";
    }
}

const char *upload_path_name(RenderUploadPath path) {
    switch (path) {
        case UPLOAD_PATH_GLES3_PBO_RG:    return "GLES3_PBO_R8_RG8";
        case UPLOAD_PATH_GLES3_DIRECT_RG: return "GLES3_DIRECT_R8_RG8";
        case UPLOAD_PATH_GLES2_LUMINANCE: return "GLES2_LUMINANCE_ALPHA";
        case UPLOAD_PATH_RGBA_FALLBACK:   return "RGBA8_PORTABLE_FALLBACK";
        default:                          return "NONE";
    }
}

RenderUploadPath gpu_caps_select_upload_path(const GlCapabilities *caps) {
    if (!caps) return UPLOAD_PATH_RGBA_FALLBACK;

    if (caps->gles_major >= 3 && caps->has_texture_rg &&
        caps->has_pbo && !caps->quirk_avoid_pbo_map) {
        return UPLOAD_PATH_GLES3_PBO_RG;
    }
    if (caps->has_texture_rg) {
        return UPLOAD_PATH_GLES3_DIRECT_RG;
    }
    if (caps->gles_major >= 2) {
        return UPLOAD_PATH_GLES2_LUMINANCE;
    }
    return UPLOAD_PATH_RGBA_FALLBACK;
}

bool gpu_caps_detect(const GlApi *gl, GlCapabilities *out_caps) {
    if (!gl || !out_caps || !gl->glGetString || !gl->glGetIntegerv) {
        diag_set_last_error("GPU_CAPS", "Missing GlApi function pointers for GPU capability probe");
        return false;
    }

    memset(out_caps, 0, sizeof(*out_caps));
    if (gl->glGetError) {
        while (gl->glGetError() != GL_NO_ERROR_VAL) {}
    }

    const char *vendor = (const char *)gl->glGetString(GL_VENDOR_VAL);
    const char *renderer = (const char *)gl->glGetString(GL_RENDERER_VAL);
    const char *version = (const char *)gl->glGetString(GL_VERSION_VAL);
    const char *glsl = (const char *)gl->glGetString(GL_SHADING_LANGUAGE_VERSION_VAL);
    const char *exts = (const char *)gl->glGetString(GL_EXTENSIONS_VAL);

    if (!version || !renderer) {
        diag_set_last_error("GPU_CAPS", "No active OpenGL ES context (glGetString returned NULL)");
        return false;
    }

    snprintf(out_caps->vendor, sizeof(out_caps->vendor), "%s", vendor ? vendor : "Unknown");
    snprintf(out_caps->renderer, sizeof(out_caps->renderer), "%s", renderer ? renderer : "Unknown");
    snprintf(out_caps->version, sizeof(out_caps->version), "%s", version);
    snprintf(out_caps->glsl_version, sizeof(out_caps->glsl_version), "%s", glsl ? glsl : "Unknown");

    out_caps->family = classify_gpu_family(out_caps->vendor, out_caps->renderer);
    parse_gles_version(out_caps->version, &out_caps->gles_major, &out_caps->gles_minor);

    GLint_t max_tex = 0;
    gl->glGetIntegerv(GL_MAX_TEXTURE_SIZE_VAL, &max_tex);
    out_caps->max_texture_size = (max_tex > 0) ? (int)max_tex : 2048;

    out_caps->has_texture_rg =
        (out_caps->gles_major >= 3) ||
        has_gl_extension(gl, exts, out_caps->gles_major, "GL_EXT_texture_rg");

    out_caps->has_unpack_row_length =
        (out_caps->gles_major >= 3) ||
        has_gl_extension(gl, exts, out_caps->gles_major, "GL_EXT_unpack_subimage");

    out_caps->has_pbo =
        (out_caps->gles_major >= 3) &&
        gl->glGenBuffers != NULL &&
        gl->glDeleteBuffers != NULL &&
        gl->glBindBuffer != NULL &&
        gl->glBufferData != NULL &&
        gl->glMapBufferRange != NULL &&
        gl->glUnmapBuffer != NULL;

    out_caps->has_fence_sync =
        ((out_caps->gles_major >= 3) ||
         has_gl_extension(gl, exts, out_caps->gles_major, "GL_OES_EGL_sync")) &&
        gl->glFenceSync != NULL &&
        gl->glClientWaitSync != NULL &&
        gl->glDeleteSync != NULL;

    out_caps->has_oes_external =
        has_gl_extension(gl, exts, out_caps->gles_major, "GL_OES_EGL_image_external") ||
        has_gl_extension(gl, exts, out_caps->gles_major, "GL_OES_EGL_image_external_essl3");

    out_caps->has_npot =
        (out_caps->gles_major >= 3) ||
        has_gl_extension(gl, exts, out_caps->gles_major, "GL_OES_texture_npot") ||
        has_gl_extension(gl, exts, out_caps->gles_major, "GL_ARB_texture_non_power_of_two");

    if (gl->glGetShaderPrecisionFormat) {
        GLint_t range[2] = {0, 0};
        GLint_t prec = 0;
        gl->glGetShaderPrecisionFormat(GL_FRAGMENT_SHADER_VAL, GL_HIGH_FLOAT_VAL, range, &prec);
        out_caps->has_fragment_highp = (prec > 0);
        if (gl->glGetError) {
            (void)gl->glGetError(); /* clear any GL_INVALID_ENUM on non-standard drivers */
        }
    } else {
        out_caps->has_fragment_highp = (out_caps->gles_major >= 3);
    }

    /* GLES 2.0 drivers or wrappers (such as GL4ES) may advertise EXT_unpack_subimage imperfectly;
     * keep row-length direct upload limited to native GLES 3.0+ unless explicitly verified.
     */
    out_caps->quirk_avoid_unpack_row_length = !out_caps->has_unpack_row_length || (out_caps->gles_major < 3);

    /* PowerVR Rogue / older Mali Utgard/Midgard ES2 drivers sometimes fail glMapBufferRange on PBOs */
    out_caps->quirk_avoid_pbo_map = !out_caps->has_pbo;

    out_caps->preferred_path = gpu_caps_select_upload_path(out_caps);

    diag_log(DIAG_LEVEL_INFO, "GPU_CAPS",
             "Detected %s (%s | %s) GLES %d.%d maxTex=%d RG=%d unpackRow=%d PBO=%d sync=%d OES=%d highp=%d -> path=%s",
             gpu_family_name(out_caps->family),
             out_caps->vendor, out_caps->renderer,
             out_caps->gles_major, out_caps->gles_minor,
             out_caps->max_texture_size,
             out_caps->has_texture_rg, out_caps->has_unpack_row_length,
             out_caps->has_pbo, out_caps->has_fence_sync,
             out_caps->has_oes_external, out_caps->has_fragment_highp,
             upload_path_name(out_caps->preferred_path));
    return true;
}

#ifdef __ANDROID__
int gl_api_init_android(GlApi *api) {
    if (!api) return -1;
    memset(api, 0, sizeof(*api));

    void *gles = dlopen("libGLESv3.so", RTLD_LAZY | RTLD_LOCAL);
    if (!gles) {
        gles = dlopen("libGLESv2.so", RTLD_LAZY | RTLD_LOCAL);
    }
    if (!gles) {
        diag_set_last_error("GLES", "Failed to dlopen libGLESv3.so or libGLESv2.so: %s", dlerror());
        return -1;
    }

#define LOAD_GL(fn)                                                          \
    do {                                                                     \
        void *sym = dlsym(gles, #fn);                                        \
        if (!sym) sym = (void *)eglGetProcAddress(#fn);                      \
        *(void **)(&api->fn) = sym;                                          \
    } while (0)

    LOAD_GL(glGetString);
    LOAD_GL(glGetStringi);
    LOAD_GL(glGetIntegerv);
    LOAD_GL(glGetError);
    LOAD_GL(glGetShaderPrecisionFormat);

    LOAD_GL(glCreateShader);
    LOAD_GL(glShaderSource);
    LOAD_GL(glCompileShader);
    LOAD_GL(glGetShaderiv);
    LOAD_GL(glGetShaderInfoLog);
    LOAD_GL(glDeleteShader);

    LOAD_GL(glCreateProgram);
    LOAD_GL(glAttachShader);
    LOAD_GL(glBindAttribLocation);
    LOAD_GL(glLinkProgram);
    LOAD_GL(glGetProgramiv);
    LOAD_GL(glGetProgramInfoLog);
    LOAD_GL(glUseProgram);
    LOAD_GL(glDeleteProgram);
    LOAD_GL(glGetUniformLocation);
    LOAD_GL(glUniform1i);
    LOAD_GL(glUniformMatrix3fv);
    LOAD_GL(glUniform3fv);

    LOAD_GL(glGenTextures);
    LOAD_GL(glDeleteTextures);
    LOAD_GL(glActiveTexture);
    LOAD_GL(glBindTexture);
    LOAD_GL(glTexParameteri);
    LOAD_GL(glPixelStorei);
    LOAD_GL(glTexImage2D);
    LOAD_GL(glTexSubImage2D);

    LOAD_GL(glGenBuffers);
    LOAD_GL(glDeleteBuffers);
    LOAD_GL(glBindBuffer);
    LOAD_GL(glBufferData);
    LOAD_GL(glMapBufferRange);
    LOAD_GL(glUnmapBuffer);

    LOAD_GL(glEnableVertexAttribArray);
    LOAD_GL(glDisableVertexAttribArray);
    LOAD_GL(glVertexAttribPointer);
    LOAD_GL(glDrawArrays);

    LOAD_GL(glFenceSync);
    LOAD_GL(glClientWaitSync);
    LOAD_GL(glDeleteSync);
#undef LOAD_GL

    if (!api->glGetString || !api->glGenTextures || !api->glTexSubImage2D ||
        !api->glCreateProgram || !api->glCreateShader) {
        diag_set_last_error("GLES", "Essential OpenGL ES entry points missing");
        return -1;
    }
    return 0;
}
#endif

#include "decoder_selector.h"
#include "diag_log.h"
#include "ffmpeg_runtime.h"
#include "frame_pacer.h"
#include "gl_video_renderer.h"
#include "gpu_caps.h"

#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <jni.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int64_t now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000LL + (int64_t)(ts.tv_nsec / 1000LL);
}

static jstring make_jstring(JNIEnv *env, const char *str) {
    return (*env)->NewStringUTF(env, str ? str : "");
}

JNIEXPORT jstring JNICALL
Java_net_kdt_pojavlaunch_ffmpeg_FFmpegBridge_nativeProbeFFmpeg(
    JNIEnv *env, jclass clazz, jstring nativeLibDir) {
    (void)clazz;
    const char *dir = nativeLibDir ? (*env)->GetStringUTFChars(env, nativeLibDir, NULL) : NULL;
    FfmpegRuntimeInfo info;
    bool ok = ffmpeg_runtime_probe(dir, &info);
    if (dir) {
        (*env)->ReleaseStringUTFChars(env, nativeLibDir, dir);
    }

    char out[768];
    snprintf(out, sizeof(out),
             "ok=%s\ncompiledWithFFmpeg=%s\nruntimeLibsLoaded=%s\n"
             "avutilVersion=%u\navcodecVersion=%u\n"
             "h264Sw=%s\nhevcSw=%s\nh264MediaCodec=%s\nhevcMediaCodec=%s\n"
             "vp9Sw=%s\nav1Sw=%s\ndetail=%s\nlastError=%s",
             ok ? "true" : "false",
             info.compiled_with_ffmpeg ? "true" : "false",
             info.runtime_libs_loaded ? "true" : "false",
             info.avutil_version, info.avcodec_version,
             info.has_h264_sw ? "true" : "false",
             info.has_hevc_sw ? "true" : "false",
             info.has_h264_mediacodec ? "true" : "false",
             info.has_hevc_mediacodec ? "true" : "false",
             info.has_vp9_sw ? "true" : "false",
             info.has_av1_sw ? "true" : "false",
             info.detail,
             ok ? "" : diag_get_last_error());
    return make_jstring(env, out);
}

JNIEXPORT jstring JNICALL
Java_net_kdt_pojavlaunch_ffmpeg_FFmpegBridge_nativeProbeNdkMediaCodecs(
    JNIEnv *env, jclass clazz) {
    (void)clazz;
    MediaCodecDescriptor list[8];
    size_t count = decoder_probe_ndk_mediacodecs(list, 8);
    char buf[1024];
    size_t pos = 0;
    pos += (size_t)snprintf(buf + pos, sizeof(buf) - pos, "ndkProbeCount=%zu\n", count);
    for (size_t i = 0; i < count && pos + 96 < sizeof(buf); i++) {
        pos += (size_t)snprintf(buf + pos, sizeof(buf) - pos,
                                "codec=%s name=%s hw=%s\n",
                                video_codec_name(list[i].codec),
                                list[i].name,
                                list[i].is_hardware ? "true" : "false");
    }
    return make_jstring(env, buf);
}

JNIEXPORT jstring JNICALL
Java_net_kdt_pojavlaunch_ffmpeg_FFmpegBridge_nativeSelectDecoder(
    JNIEnv *env, jclass clazz,
    jint codecId, jint width, jint height, jint bitDepth, jboolean preferHw,
    jobjectArray codecNames, jintArray codecInfoPacked) {
    (void)clazz;
    MediaCodecDescriptor descs[32];
    size_t desc_count = 0;

    if (codecNames && codecInfoPacked) {
        jsize n_names = (*env)->GetArrayLength(env, codecNames);
        jsize n_packed = (*env)->GetArrayLength(env, codecInfoPacked);
        jint *packed = (*env)->GetIntArrayElements(env, codecInfoPacked, NULL);
        if (packed) {
            for (jsize i = 0; i < n_names && (i * 4 + 3) < n_packed && desc_count < 32; i++) {
                jstring jname = (jstring)(*env)->GetObjectArrayElement(env, codecNames, i);
                if (!jname) continue;
                const char *cname = (*env)->GetStringUTFChars(env, jname, NULL);
                MediaCodecDescriptor *d = &descs[desc_count++];
                memset(d, 0, sizeof(*d));
                if (cname) {
                    snprintf(d->name, sizeof(d->name), "%s", cname);
                    (*env)->ReleaseStringUTFChars(env, jname, cname);
                }
                (*env)->DeleteLocalRef(env, jname);

                jint flags = packed[i * 4 + 0];
                d->codec = (VideoCodecId)packed[i * 4 + 1];
                d->max_width = packed[i * 4 + 2];
                d->max_height = packed[i * 4 + 3];
                d->is_hardware = (flags & 1) != 0;
                d->is_software_only = (flags & 2) != 0;
                d->supports_10bit = (flags & 4) != 0;
                d->supports_yuv420 = true;
            }
            (*env)->ReleaseIntArrayElements(env, codecInfoPacked, packed, JNI_ABORT);
        }
        if ((*env)->ExceptionCheck(env)) {
            (*env)->ExceptionClear(env);
        }
    }

    DecoderStreamSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.codec = (VideoCodecId)codecId;
    spec.width = width;
    spec.height = height;
    spec.bit_depth = bitDepth;
    spec.profile = -1;
    spec.prefer_hardware = (preferHw == JNI_TRUE);

    DecoderSelectionEnv sel_env;
    memset(&sel_env, 0, sizeof(sel_env));
    sel_env.hw_codecs = descs;
    sel_env.hw_codec_count = desc_count;

    DecoderSelectionResult res;
    bool ok = decoder_select(&spec, &sel_env, &res);
    char out[512];
    snprintf(out, sizeof(out),
             "ok=%s\nbackend=%d\nffmpegDecoder=%s\nmediaCodec=%s\nthreads=%d\nfallback=%s\nreason=%s",
             ok ? "true" : "false",
             (int)res.backend,
             res.ffmpeg_decoder_name,
             res.mediacodec_name,
             res.recommended_threads,
             res.fallback_used ? "true" : "false",
             res.reason);
    return make_jstring(env, out);
}

JNIEXPORT jstring JNICALL
Java_net_kdt_pojavlaunch_ffmpeg_FFmpegBridge_nativeRunGpuSelfTest(
    JNIEnv *env, jclass clazz, jint width, jint height, jint frameCount) {
    (void)clazz;
    if (width <= 0) width = 1280;
    if (height <= 0) height = 720;
    if (frameCount <= 0) frameCount = 30;

    EGLDisplay dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (dpy == EGL_NO_DISPLAY) {
        return make_jstring(env, "ok=false\nerror=eglGetDisplay(EGL_DEFAULT_DISPLAY) failed");
    }

    EGLint maj = 0, min = 0;
    if (!eglInitialize(dpy, &maj, &min)) {
        return make_jstring(env, "ok=false\nerror=eglInitialize failed");
    }

    const EGLint cfg_attrs[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLConfig cfg = NULL;
    EGLint num_cfg = 0;
    if (!eglChooseConfig(dpy, cfg_attrs, &cfg, 1, &num_cfg) || num_cfg == 0) {
        eglTerminate(dpy);
        return make_jstring(env, "ok=false\nerror=eglChooseConfig(PBUFFER, ES2) failed");
    }

    const EGLint pbuf_attrs[] = {
        EGL_WIDTH, 64,
        EGL_HEIGHT, 64,
        EGL_NONE
    };
    EGLSurface surf = eglCreatePbufferSurface(dpy, cfg, pbuf_attrs);
    if (surf == EGL_NO_SURFACE) {
        eglTerminate(dpy);
        return make_jstring(env, "ok=false\nerror=eglCreatePbufferSurface failed");
    }

    /* Try ES 3.0 context first, fall back to ES 2.0 */
    const EGLint ctx_es3[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    const EGLint ctx_es2[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLContext ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_es3);
    if (ctx == EGL_NO_CONTEXT) {
        ctx = eglCreateContext(dpy, cfg, EGL_NO_CONTEXT, ctx_es2);
    }
    if (ctx == EGL_NO_CONTEXT || !eglMakeCurrent(dpy, surf, surf, ctx)) {
        if (ctx != EGL_NO_CONTEXT) eglDestroyContext(dpy, ctx);
        eglDestroySurface(dpy, surf);
        eglTerminate(dpy);
        return make_jstring(env, "ok=false\nerror=eglCreateContext/eglMakeCurrent failed");
    }

    GlApi gl;
    if (gl_api_init_android(&gl) != 0) {
        eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(dpy, ctx);
        eglDestroySurface(dpy, surf);
        eglTerminate(dpy);
        return make_jstring(env, "ok=false\nerror=gl_api_init_android failed");
    }

    GlVideoRenderer renderer;
    if (!gl_renderer_init(&renderer, &gl)) {
        eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroyContext(dpy, ctx);
        eglDestroySurface(dpy, surf);
        eglTerminate(dpy);
        return make_jstring(env, diag_get_last_error());
    }

    /* Allocate synthetic test frames with non-tight stride (stride = width + 32) to test alignment fixes */
    int y_stride = width + 32;
    int cw = (width + 1) / 2;
    int ch = (height + 1) / 2;
    int c_stride = cw + 16;
    uint8_t *y_buf = (uint8_t *)malloc((size_t)y_stride * (size_t)height);
    uint8_t *u_buf = (uint8_t *)malloc((size_t)c_stride * (size_t)ch);
    uint8_t *v_buf = (uint8_t *)malloc((size_t)c_stride * (size_t)ch);
    uint8_t *uv_buf = (uint8_t *)malloc((size_t)(cw * 2 + 16) * (size_t)ch);
    uint8_t *rgba_buf = (uint8_t *)malloc((size_t)width * 4 * (size_t)height);

    bool all_ok = (y_buf && u_buf && v_buf && uv_buf && rgba_buf);
    int64_t t_start = 0, t_end = 0;

    if (all_ok) {
        memset(y_buf, 128, (size_t)y_stride * (size_t)height);
        memset(u_buf, 96, (size_t)c_stride * (size_t)ch);
        memset(v_buf, 160, (size_t)c_stride * (size_t)ch);
        memset(uv_buf, 128, (size_t)(cw * 2 + 16) * (size_t)ch);
        memset(rgba_buf, 200, (size_t)width * 4 * (size_t)height);

        VideoFrameData f_yuv = {
            .width = width, .height = height,
            .format = VIDEO_PIX_FMT_YUV420P,
            .color_space = COLOR_SPACE_BT709_LIMITED,
            .planes = { y_buf, u_buf, v_buf },
            .strides = { y_stride, c_stride, c_stride }
        };
        VideoFrameData f_nv12 = {
            .width = width, .height = height,
            .format = VIDEO_PIX_FMT_NV12,
            .color_space = COLOR_SPACE_BT601_LIMITED,
            .planes = { y_buf, uv_buf, NULL },
            .strides = { y_stride, cw * 2 + 16, 0 }
        };
        VideoFrameData f_nv21 = {
            .width = width, .height = height,
            .format = VIDEO_PIX_FMT_NV21,
            .color_space = COLOR_SPACE_BT601_LIMITED,
            .planes = { y_buf, uv_buf, NULL },
            .strides = { y_stride, cw * 2 + 16, 0 }
        };
        VideoFrameData f_rgba = {
            .width = width, .height = height,
            .format = VIDEO_PIX_FMT_RGBA,
            .color_space = COLOR_SPACE_BT709_FULL,
            .planes = { rgba_buf, NULL, NULL },
            .strides = { width * 4, 0, 0 }
        };

        all_ok = gl_renderer_upload_and_draw(&renderer, &f_nv12) &&
                 gl_renderer_upload_and_draw(&renderer, &f_nv21) &&
                 gl_renderer_upload_and_draw(&renderer, &f_rgba) &&
                 gl_renderer_upload_and_draw(&renderer, &f_yuv);

        t_start = now_us();
        for (int i = 0; i < frameCount && all_ok; i++) {
            y_buf[0] = (uint8_t)(i & 0xFF);
            all_ok = gl_renderer_upload_and_draw(&renderer, &f_yuv);
        }
        glFinish();
        t_end = now_us();
    }

    double elapsed_ms = (t_end > t_start) ? ((double)(t_end - t_start) / 1000.0) : 0.0;
    double fps = (elapsed_ms > 0.0) ? ((double)frameCount * 1000.0 / elapsed_ms) : 0.0;

    char report[1536];
    snprintf(report, sizeof(report),
             "ok=%s\nvendor=%s\nrenderer=%s\nfamily=%s\n"
             "glesVersion=%s\nglslVersion=%s\n"
             "glesMajor=%d\nglesMinor=%d\nmaxTextureSize=%d\n"
             "hasTextureRG=%s\nhasUnpackRowLength=%s\nhasPBO=%s\nhasFenceSync=%s\n"
             "hasOESExternal=%s\nhasFragmentHighp=%s\n"
             "activeUploadPath=%s\npboFallbacks=%llu\nglErrors=%llu\n"
             "benchmarkFrames=%d\nbenchmarkResolution=%dx%d\n"
             "benchmarkElapsedMs=%.2f\nbenchmarkUploadDrawFps=%.1f\nlastError=%s",
             all_ok ? "true" : "false",
             renderer.caps.vendor,
             renderer.caps.renderer,
             gpu_family_name(renderer.caps.family),
             renderer.caps.version,
             renderer.caps.glsl_version,
             renderer.caps.gles_major,
             renderer.caps.gles_minor,
             renderer.caps.max_texture_size,
             renderer.caps.has_texture_rg ? "true" : "false",
             renderer.caps.has_unpack_row_length ? "true" : "false",
             renderer.caps.has_pbo ? "true" : "false",
             renderer.caps.has_fence_sync ? "true" : "false",
             renderer.caps.has_oes_external ? "true" : "false",
             renderer.caps.has_fragment_highp ? "true" : "false",
             upload_path_name(renderer.active_path),
             (unsigned long long)renderer.stats.pbo_fallbacks,
             (unsigned long long)renderer.stats.gl_errors,
             frameCount, width, height,
             elapsed_ms, fps,
             all_ok ? "" : diag_get_last_error());

    free(y_buf);
    free(u_buf);
    free(v_buf);
    free(uv_buf);
    free(rgba_buf);

    gl_renderer_destroy(&renderer);
    eglMakeCurrent(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    eglDestroyContext(dpy, ctx);
    eglDestroySurface(dpy, surf);
    eglTerminate(dpy);

    return make_jstring(env, report);
}

JNIEXPORT jstring JNICALL
Java_net_kdt_pojavlaunch_ffmpeg_FFmpegBridge_nativeGetRecentLogs(
    JNIEnv *env, jclass clazz) {
    (void)clazz;
    char buf[4096];
    diag_copy_recent_logs(buf, sizeof(buf));
    return make_jstring(env, buf);
}

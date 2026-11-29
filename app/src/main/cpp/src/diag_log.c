#include "diag_log.h"

#include <pthread.h>
#include <stdio.h>
#include <string.h>

#ifdef __ANDROID__
#include <android/log.h>
#endif

#define DIAG_RING_CAPACITY 64
#define DIAG_LINE_MAX 384
#define DIAG_ERR_MAX 512

static pthread_mutex_t g_diag_mutex = PTHREAD_MUTEX_INITIALIZER;
static DiagLogSink g_custom_sink = NULL;
static void *g_custom_userdata = NULL;
static DiagLevel g_min_level = DIAG_LEVEL_INFO;

static char g_ring[DIAG_RING_CAPACITY][DIAG_LINE_MAX];
static size_t g_ring_head = 0;
static size_t g_ring_count = 0;
static char g_last_error[DIAG_ERR_MAX] = {0};

static const char *level_str(DiagLevel level) {
    switch (level) {
        case DIAG_LEVEL_DEBUG: return "DEBUG";
        case DIAG_LEVEL_INFO:  return "INFO";
        case DIAG_LEVEL_WARN:  return "WARN";
        case DIAG_LEVEL_ERROR: return "ERROR";
        default:               return "INFO";
    }
}

void diag_set_sink(DiagLogSink sink, void *userdata) {
    pthread_mutex_lock(&g_diag_mutex);
    g_custom_sink = sink;
    g_custom_userdata = userdata;
    pthread_mutex_unlock(&g_diag_mutex);
}

void diag_set_min_level(DiagLevel min_level) {
    pthread_mutex_lock(&g_diag_mutex);
    g_min_level = min_level;
    pthread_mutex_unlock(&g_diag_mutex);
}

void diag_log_v(DiagLevel level, const char *component, const char *fmt, va_list args) {
    char msg[300];
    char line[DIAG_LINE_MAX];
    const char *comp = (component && component[0]) ? component : "CORE";

    vsnprintf(msg, sizeof(msg), fmt ? fmt : "", args);
    snprintf(line, sizeof(line), "[%s][%.32s] %s", level_str(level), comp, msg);

    pthread_mutex_lock(&g_diag_mutex);
    if (level >= g_min_level) {
        memcpy(g_ring[g_ring_head], line, sizeof(line));
        g_ring[g_ring_head][DIAG_LINE_MAX - 1] = '\0';
        g_ring_head = (g_ring_head + 1) % DIAG_RING_CAPACITY;
        if (g_ring_count < DIAG_RING_CAPACITY) {
            g_ring_count++;
        }

        if (g_custom_sink) {
            g_custom_sink(level, comp, msg, g_custom_userdata);
        } else {
#ifdef __ANDROID__
            int prio = ANDROID_LOG_INFO;
            if (level == DIAG_LEVEL_DEBUG) prio = ANDROID_LOG_DEBUG;
            else if (level == DIAG_LEVEL_WARN) prio = ANDROID_LOG_WARN;
            else if (level == DIAG_LEVEL_ERROR) prio = ANDROID_LOG_ERROR;
            __android_log_print(prio, "FFmpegBridge", "[%s] %s", comp, msg);
#else
            if (level >= DIAG_LEVEL_WARN) {
                fprintf(stderr, "%s\n", line);
            }
#endif
        }
    }
    pthread_mutex_unlock(&g_diag_mutex);
}

void diag_log(DiagLevel level, const char *component, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    diag_log_v(level, component, fmt, args);
    va_end(args);
}

void diag_set_last_error(const char *component, const char *fmt, ...) {
    char msg[DIAG_ERR_MAX - 64];
    va_list args;
    const char *comp = (component && component[0]) ? component : "CORE";

    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt ? fmt : "", args);
    va_end(args);

    pthread_mutex_lock(&g_diag_mutex);
    snprintf(g_last_error, sizeof(g_last_error), "%s: %s", comp, msg);
    g_last_error[sizeof(g_last_error) - 1] = '\0';
    pthread_mutex_unlock(&g_diag_mutex);

    diag_log(DIAG_LEVEL_ERROR, comp, "%s", msg);
}

const char *diag_get_last_error(void) {
    return g_last_error;
}

void diag_clear_last_error(void) {
    pthread_mutex_lock(&g_diag_mutex);
    g_last_error[0] = '\0';
    pthread_mutex_unlock(&g_diag_mutex);
}

size_t diag_copy_recent_logs(char *out_buf, size_t out_size) {
    if (!out_buf || out_size == 0) {
        return 0;
    }

    pthread_mutex_lock(&g_diag_mutex);
    size_t written = 0;
    size_t start = (g_ring_head + DIAG_RING_CAPACITY - g_ring_count) % DIAG_RING_CAPACITY;
    for (size_t i = 0; i < g_ring_count; i++) {
        size_t idx = (start + i) % DIAG_RING_CAPACITY;
        size_t len = strlen(g_ring[idx]);
        if (written + len + 2 >= out_size) {
            break;
        }
        memcpy(out_buf + written, g_ring[idx], len);
        written += len;
        out_buf[written++] = '\n';
    }
    out_buf[written] = '\0';
    pthread_mutex_unlock(&g_diag_mutex);
    return written;
}

void diag_clear_logs(void) {
    pthread_mutex_lock(&g_diag_mutex);
    g_ring_head = 0;
    g_ring_count = 0;
    pthread_mutex_unlock(&g_diag_mutex);
}

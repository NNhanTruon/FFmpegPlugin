#ifndef FFMPEG_PLUGIN_DIAG_LOG_H
#define FFMPEG_PLUGIN_DIAG_LOG_H

#include <stdarg.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum DiagLevel {
    DIAG_LEVEL_DEBUG = 0,
    DIAG_LEVEL_INFO  = 1,
    DIAG_LEVEL_WARN  = 2,
    DIAG_LEVEL_ERROR = 3
} DiagLevel;

typedef void (*DiagLogSink)(DiagLevel level, const char *component, const char *message, void *userdata);

void diag_set_sink(DiagLogSink sink, void *userdata);
void diag_set_min_level(DiagLevel min_level);
void diag_log(DiagLevel level, const char *component, const char *fmt, ...);
void diag_log_v(DiagLevel level, const char *component, const char *fmt, va_list args);

void diag_set_last_error(const char *component, const char *fmt, ...);
const char *diag_get_last_error(void);
void diag_clear_last_error(void);

size_t diag_copy_recent_logs(char *out_buf, size_t out_size);
void diag_clear_logs(void);

#ifdef __cplusplus
}
#endif

#endif /* FFMPEG_PLUGIN_DIAG_LOG_H */

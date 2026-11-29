#ifndef FFMPEG_PLUGIN_FRAME_PACER_H
#define FFMPEG_PLUGIN_FRAME_PACER_H

#include "gl_video_renderer.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FRAME_PACER_MAX_SLOTS 8

typedef struct FrameSlot {
    bool in_use;
    int width;
    int height;
    VideoPixelFormat format;
    VideoColorSpace color_space;
    int64_t pts_us;
    uint8_t *buffer;
    size_t buffer_cap;
    size_t plane_offsets[3];
    int strides[3];
} FrameSlot;

typedef enum PacerDecision {
    PACER_DECISION_EMPTY   = 0,
    PACER_DECISION_WAIT    = 1,
    PACER_DECISION_DISPLAY = 2,
    PACER_DECISION_DROP    = 3
} PacerDecision;

typedef struct PlaybackMetrics {
    uint64_t decoder_init_us;
    uint64_t frames_decoded;
    uint64_t frames_rendered;
    uint64_t frames_dropped;
    uint64_t total_decode_us;
    uint64_t total_upload_us;
    uint64_t total_frame_us;
    size_t peak_buffer_bytes;
    double avg_fps;
    double avg_frame_ms;
    double avg_decode_ms;
    double avg_upload_ms;
} PlaybackMetrics;

typedef struct FramePacer {
    FrameSlot slots[FRAME_PACER_MAX_SLOTS];
    size_t capacity;
    size_t head;
    size_t tail;
    size_t count;

    int64_t media_start_pts_us;
    int64_t wall_start_us;
    bool clock_started;
    int64_t drop_threshold_us;

    PlaybackMetrics metrics;
    int64_t first_render_us;
    int64_t last_render_us;
} FramePacer;

bool frame_pacer_init(FramePacer *p, size_t queue_capacity, int64_t drop_threshold_us);
void frame_pacer_reset(FramePacer *p);
void frame_pacer_destroy(FramePacer *p);

/* Acquires a reusable writable slot (copies planes into slot buffer, growing only if needed).
 * If queue is full, drops the oldest unrendered slot cleanly and increments dropped count.
 */
bool frame_pacer_push(FramePacer *p, const VideoFrameData *frame, int64_t pts_us,
                      uint64_t decode_time_us);

/* Evaluates the head frame against current monotonic wall time (now_us). */
PacerDecision frame_pacer_evaluate(FramePacer *p, int64_t now_us, int64_t *out_wait_us);

/* Pops the head frame as a VideoFrameData view valid until next push/destroy on that slot,
 * or drops it if drop == true.
 */
bool frame_pacer_pop(FramePacer *p, VideoFrameData *out_frame, int64_t *out_pts_us);
bool frame_pacer_drop_head(FramePacer *p);

void frame_pacer_record_render(FramePacer *p, int64_t now_us, uint64_t upload_us, uint64_t frame_us);
void frame_pacer_finalize_metrics(FramePacer *p, PlaybackMetrics *out_metrics);

#ifdef __cplusplus
}
#endif

#endif /* FFMPEG_PLUGIN_FRAME_PACER_H */

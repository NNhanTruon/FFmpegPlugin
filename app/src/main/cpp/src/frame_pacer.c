#include "frame_pacer.h"
#include "diag_log.h"

#include <stdlib.h>
#include <string.h>

static size_t compute_total_bytes(const VideoFrameData *frame, size_t offsets[3], int strides[3]) {
    if (frame->format == VIDEO_PIX_FMT_RGBA) {
        strides[0] = frame->width * 4;
        strides[1] = 0;
        strides[2] = 0;
        offsets[0] = 0;
        offsets[1] = 0;
        offsets[2] = 0;
        return (size_t)strides[0] * (size_t)frame->height;
    }
    if (frame->format == VIDEO_PIX_FMT_YUV420P) {
        int cw = (frame->width + 1) / 2;
        int ch = (frame->height + 1) / 2;
        strides[0] = frame->width;
        strides[1] = cw;
        strides[2] = cw;
        offsets[0] = 0;
        offsets[1] = (size_t)strides[0] * (size_t)frame->height;
        offsets[2] = offsets[1] + (size_t)strides[1] * (size_t)ch;
        return offsets[2] + (size_t)strides[2] * (size_t)ch;
    }
    if (frame->format == VIDEO_PIX_FMT_NV12 || frame->format == VIDEO_PIX_FMT_NV21) {
        int ch = (frame->height + 1) / 2;
        int cw_bytes = ((frame->width + 1) / 2) * 2;
        strides[0] = frame->width;
        strides[1] = cw_bytes;
        strides[2] = 0;
        offsets[0] = 0;
        offsets[1] = (size_t)strides[0] * (size_t)frame->height;
        offsets[2] = 0;
        return offsets[1] + (size_t)strides[1] * (size_t)ch;
    }
    return 0;
}

bool frame_pacer_init(FramePacer *p, size_t queue_capacity, int64_t drop_threshold_us) {
    if (!p) return false;
    memset(p, 0, sizeof(*p));
    if (queue_capacity < 2) queue_capacity = 2;
    if (queue_capacity > FRAME_PACER_MAX_SLOTS) queue_capacity = FRAME_PACER_MAX_SLOTS;
    p->capacity = queue_capacity;
    p->drop_threshold_us = (drop_threshold_us > 0) ? drop_threshold_us : 40000; /* 40ms default */
    return true;
}

void frame_pacer_reset(FramePacer *p) {
    if (!p) return;
    for (size_t i = 0; i < p->capacity; i++) {
        p->slots[i].in_use = false;
    }
    p->head = 0;
    p->tail = 0;
    p->count = 0;
    p->clock_started = false;
    p->media_start_pts_us = 0;
    p->wall_start_us = 0;
}

void frame_pacer_destroy(FramePacer *p) {
    if (!p) return;
    for (size_t i = 0; i < FRAME_PACER_MAX_SLOTS; i++) {
        free(p->slots[i].buffer);
        p->slots[i].buffer = NULL;
        p->slots[i].buffer_cap = 0;
        p->slots[i].in_use = false;
    }
    p->count = 0;
}

bool frame_pacer_push(FramePacer *p, const VideoFrameData *frame, int64_t pts_us,
                      uint64_t decode_time_us) {
    if (!p || !frame || frame->width <= 0 || frame->height <= 0) {
        return false;
    }

    size_t offsets[3] = {0};
    int tight_strides[3] = {0};
    size_t needed = compute_total_bytes(frame, offsets, tight_strides);
    if (needed == 0) {
        diag_set_last_error("PACER", "Unsupported pixel format %d", frame->format);
        return false;
    }

    if (p->count == p->capacity) {
        /* Queue full: drop oldest frame so queue stays bounded without stalling decoder */
        p->slots[p->head].in_use = false;
        p->head = (p->head + 1) % p->capacity;
        p->count--;
        p->metrics.frames_dropped++;
    }

    FrameSlot *slot = &p->slots[p->tail];
    if (needed > slot->buffer_cap) {
        uint8_t *nb = (uint8_t *)realloc(slot->buffer, needed);
        if (!nb) {
            diag_set_last_error("MEM", "Failed to allocate %zu bytes for frame slot", needed);
            return false;
        }
        slot->buffer = nb;
        slot->buffer_cap = needed;
    }

    int nplanes = (frame->format == VIDEO_PIX_FMT_YUV420P) ? 3
                : (frame->format == VIDEO_PIX_FMT_RGBA) ? 1 : 2;
    for (int i = 0; i < nplanes; i++) {
        int rows = (i == 0) ? frame->height : (frame->height + 1) / 2;
        if (!frame->planes[i] || frame->strides[i] < tight_strides[i]) {
            diag_set_last_error("PACER", "Invalid source plane %d or stride %d < %d",
                                i, frame->strides[i], tight_strides[i]);
            return false;
        }
        uint8_t *dst = slot->buffer + offsets[i];
        if (frame->strides[i] == tight_strides[i]) {
            memcpy(dst, frame->planes[i], (size_t)tight_strides[i] * (size_t)rows);
        } else {
            for (int y = 0; y < rows; y++) {
                memcpy(dst + (size_t)y * (size_t)tight_strides[i],
                       frame->planes[i] + (size_t)y * (size_t)frame->strides[i],
                       (size_t)tight_strides[i]);
            }
        }
    }

    slot->in_use = true;
    slot->width = frame->width;
    slot->height = frame->height;
    slot->format = frame->format;
    slot->color_space = frame->color_space;
    slot->pts_us = pts_us;
    memcpy(slot->plane_offsets, offsets, sizeof(offsets));
    memcpy(slot->strides, tight_strides, sizeof(tight_strides));

    p->tail = (p->tail + 1) % p->capacity;
    p->count++;

    p->metrics.frames_decoded++;
    p->metrics.total_decode_us += decode_time_us;

    size_t total_pool_bytes = 0;
    for (size_t i = 0; i < p->capacity; i++) {
        total_pool_bytes += p->slots[i].buffer_cap;
    }
    if (total_pool_bytes > p->metrics.peak_buffer_bytes) {
        p->metrics.peak_buffer_bytes = total_pool_bytes;
    }
    return true;
}

PacerDecision frame_pacer_evaluate(FramePacer *p, int64_t now_us, int64_t *out_wait_us) {
    if (out_wait_us) *out_wait_us = 0;
    if (!p || p->count == 0) {
        return PACER_DECISION_EMPTY;
    }

    const FrameSlot *head = &p->slots[p->head];
    if (!p->clock_started) {
        p->clock_started = true;
        p->media_start_pts_us = head->pts_us;
        p->wall_start_us = now_us;
        return PACER_DECISION_DISPLAY;
    }

    int64_t media_elapsed = head->pts_us - p->media_start_pts_us;
    int64_t wall_elapsed = now_us - p->wall_start_us;
    int64_t delta = media_elapsed - wall_elapsed;

    if (delta > 2000) { /* more than 2ms early */
        if (out_wait_us) *out_wait_us = delta;
        return PACER_DECISION_WAIT;
    }

    /* Drop only if significantly late AND another frame is already queued behind it */
    if (-delta > p->drop_threshold_us && p->count > 1) {
        return PACER_DECISION_DROP;
    }

    return PACER_DECISION_DISPLAY;
}

bool frame_pacer_pop(FramePacer *p, VideoFrameData *out_frame, int64_t *out_pts_us) {
    if (!p || p->count == 0 || !out_frame) return false;
    FrameSlot *slot = &p->slots[p->head];

    memset(out_frame, 0, sizeof(*out_frame));
    out_frame->width = slot->width;
    out_frame->height = slot->height;
    out_frame->format = slot->format;
    out_frame->color_space = slot->color_space;

    int nplanes = (slot->format == VIDEO_PIX_FMT_YUV420P) ? 3
                : (slot->format == VIDEO_PIX_FMT_RGBA) ? 1 : 2;
    for (int i = 0; i < nplanes; i++) {
        out_frame->planes[i] = slot->buffer + slot->plane_offsets[i];
        out_frame->strides[i] = slot->strides[i];
    }
    if (out_pts_us) *out_pts_us = slot->pts_us;

    slot->in_use = false;
    p->head = (p->head + 1) % p->capacity;
    p->count--;
    return true;
}

bool frame_pacer_drop_head(FramePacer *p) {
    if (!p || p->count == 0) return false;
    p->slots[p->head].in_use = false;
    p->head = (p->head + 1) % p->capacity;
    p->count--;
    p->metrics.frames_dropped++;
    return true;
}

void frame_pacer_record_render(FramePacer *p, int64_t now_us, uint64_t upload_us, uint64_t frame_us) {
    if (!p) return;
    if (p->metrics.frames_rendered == 0) {
        p->first_render_us = now_us;
    }
    p->last_render_us = now_us;
    p->metrics.frames_rendered++;
    p->metrics.total_upload_us += upload_us;
    p->metrics.total_frame_us += frame_us;
}

void frame_pacer_finalize_metrics(FramePacer *p, PlaybackMetrics *out_metrics) {
    if (!p || !out_metrics) return;
    *out_metrics = p->metrics;

    if (out_metrics->frames_decoded > 0) {
        out_metrics->avg_decode_ms =
            ((double)out_metrics->total_decode_us / (double)out_metrics->frames_decoded) / 1000.0;
    }
    if (out_metrics->frames_rendered > 0) {
        out_metrics->avg_upload_ms =
            ((double)out_metrics->total_upload_us / (double)out_metrics->frames_rendered) / 1000.0;
        out_metrics->avg_frame_ms =
            ((double)out_metrics->total_frame_us / (double)out_metrics->frames_rendered) / 1000.0;
    }
    if (out_metrics->frames_rendered > 1 && p->last_render_us > p->first_render_us) {
        double secs = (double)(p->last_render_us - p->first_render_us) / 1000000.0;
        out_metrics->avg_fps = (double)(out_metrics->frames_rendered - 1) / secs;
    } else if (out_metrics->avg_frame_ms > 0.0) {
        out_metrics->avg_fps = 1000.0 / out_metrics->avg_frame_ms;
    }
}

#include "frame_pacer.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    FramePacer p;
    assert(frame_pacer_init(&p, 3, 40000)); /* capacity=3, 40ms drop threshold */

    uint8_t y[64 * 64], u[32 * 32], v[32 * 32];
    memset(y, 100, sizeof(y));
    memset(u, 128, sizeof(u));
    memset(v, 128, sizeof(v));

    VideoFrameData src = {
        .width = 64, .height = 64,
        .format = VIDEO_PIX_FMT_YUV420P,
        .color_space = COLOR_SPACE_BT709_LIMITED,
        .planes = { y, u, v },
        .strides = { 64, 32, 32 }
    };

    /* 1. Stable 60fps playback (16667 us/frame) -> zero drops */
    for (int i = 0; i < 10; i++) {
        assert(frame_pacer_push(&p, &src, (int64_t)i * 16667LL, 500));
        int64_t wait_us = 0;
        int64_t now = 1000000LL + (int64_t)i * 16667LL;
        PacerDecision d = frame_pacer_evaluate(&p, now, &wait_us);
        assert(d == PACER_DECISION_DISPLAY);
        VideoFrameData popped;
        int64_t pts = 0;
        assert(frame_pacer_pop(&p, &popped, &pts));
        assert(pts == (int64_t)i * 16667LL);
        frame_pacer_record_render(&p, now, 300, 800);
    }
    assert(p.metrics.frames_dropped == 0);
    assert(p.metrics.frames_rendered == 10);

    /* 2. Early frame returns WAIT */
    frame_pacer_reset(&p);
    assert(frame_pacer_push(&p, &src, 0, 200));
    assert(frame_pacer_evaluate(&p, 2000000LL, NULL) == PACER_DECISION_DISPLAY);
    VideoFrameData popped;
    assert(frame_pacer_pop(&p, &popped, NULL));

    assert(frame_pacer_push(&p, &src, 33333LL, 200));
    int64_t wait_us = 0;
    assert(frame_pacer_evaluate(&p, 2005000LL, &wait_us) == PACER_DECISION_WAIT);
    assert(wait_us > 20000);

    /* 3. Late frame with backlog returns DROP; single queued late frame still DISPLAYs */
    assert(frame_pacer_push(&p, &src, 66666LL, 200));
    assert(frame_pacer_evaluate(&p, 2150000LL, NULL) == PACER_DECISION_DROP);
    assert(frame_pacer_drop_head(&p));
    assert(p.count == 1);
    assert(frame_pacer_evaluate(&p, 2150000LL, NULL) == PACER_DECISION_DISPLAY);
    assert(frame_pacer_pop(&p, &popped, NULL));

    /* 4. Overflowing capacity drops oldest frame safely */
    assert(frame_pacer_push(&p, &src, 100000LL, 200));
    assert(frame_pacer_push(&p, &src, 133333LL, 200));
    assert(frame_pacer_push(&p, &src, 166666LL, 200));
    assert(frame_pacer_push(&p, &src, 200000LL, 200));
    assert(p.count == 3);

    PlaybackMetrics m;
    frame_pacer_finalize_metrics(&p, &m);
    assert(m.peak_buffer_bytes > 0);
    assert(m.avg_fps > 0.0);

    frame_pacer_destroy(&p);
    printf("test_frame_pacer: ALL PASSED\n");
    return 0;
}

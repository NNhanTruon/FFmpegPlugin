#!/bin/bash
set -euo pipefail

# Host-side FFmpeg CLI + real sample video test & benchmark matrix.
# Generates synthetic H.264 & H.265 test clips (varying resolutions, FPS, bitrates,
# pixel formats, and profiles), verifies decoding/pixel conversion, and optionally
# runs the C test_ffmpeg_pipeline binary if built with HAVE_FFMPEG_DEV.

FFMPEG_BIN="${FFMPEG_BIN:-$(command -v ffmpeg || true)}"
FFPROBE_BIN="${FFPROBE_BIN:-$(command -v ffprobe || true)}"
BUILD_DIR="${1:-/tmp/opencode/ffmpeg_plugin_test_build}"
SAMPLES_DIR="/tmp/opencode/ffmpeg_plugin_samples"

if [ -z "${FFMPEG_BIN}" ] || [ -z "${FFPROBE_BIN}" ]; then
    echo "ERROR: ffmpeg and ffprobe are required for CLI media tests"
    exit 1
fi

mkdir -p "${SAMPLES_DIR}"

echo "=== 1. Generating test video matrix ==="
# 1) H.264 Baseline 640x360 @ 30fps, yuv420p
"${FFMPEG_BIN}" -y -hide_banner -loglevel error \
    -f lavfi -i testsrc=size=640x360:rate=30 -t 1.0 \
    -c:v libx264 -profile:v baseline -b:v 800k -pix_fmt yuv420p \
    "${SAMPLES_DIR}/h264_360p_30_baseline.mp4"

# 2) H.264 High 1280x720 @ 60fps, yuv420p
"${FFMPEG_BIN}" -y -hide_banner -loglevel error \
    -f lavfi -i testsrc2=size=1280x720:rate=60 -t 1.0 \
    -c:v libx264 -profile:v high -b:v 2500k -pix_fmt yuv420p \
    "${SAMPLES_DIR}/h264_720p_60_high.mp4"

# 3) H.265/HEVC Main 1280x720 @ 30fps, yuv420p
"${FFMPEG_BIN}" -y -hide_banner -loglevel error \
    -f lavfi -i testsrc2=size=1280x720:rate=30 -t 1.0 \
    -c:v libx265 -tag:v hvc1 -b:v 1500k -pix_fmt yuv420p \
    "${SAMPLES_DIR}/hevc_720p_30_main.mp4"

# 4) H.265/HEVC Main10 1920x1080 @ 30fps, yuv420p10le
"${FFMPEG_BIN}" -y -hide_banner -loglevel error \
    -f lavfi -i testsrc=size=1920x1080:rate=30 -t 0.5 \
    -c:v libx265 -tag:v hvc1 -b:v 3000k -pix_fmt yuv420p10le \
    "${SAMPLES_DIR}/hevc_1080p_30_main10.mp4"

# 5) ReplayMod-style BGRA stdin -> H.264 & H.265 encoding smoke test
"${FFMPEG_BIN}" -y -hide_banner -loglevel error \
    -f lavfi -i testsrc=size=426x240:rate=30 -t 0.5 -pix_fmt bgra -f rawvideo - | \
"${FFMPEG_BIN}" -y -hide_banner -loglevel error \
    -f rawvideo -pix_fmt bgra -s 426x240 -r 30 -i - \
    -c:v libx264 -pix_fmt yuv420p "${SAMPLES_DIR}/replaymod_oddwidth_h264.mp4"

echo "=== 2. Verifying ffprobe metadata & decode pixel conversions ==="
for clip in "${SAMPLES_DIR}"/*.mp4; do
    info="$("${FFPROBE_BIN}" -v error -select_streams v:0 \
        -show_entries stream=codec_name,profile,width,height,pix_fmt,nb_frames \
        -of compact=p=0:nk=1 "${clip}")"
    echo "Verified $(basename "${clip}"): ${info}"

    # Verify decoding to YUV420P, NV12, NV21, RGBA
    for fmt in yuv420p nv12 nv21 rgba; do
        "${FFMPEG_BIN}" -hide_banner -loglevel error -i "${clip}" -pix_fmt "${fmt}" -f null -
    done
done

echo "=== 3. Host decode benchmark (H.264 vs H.265 720p) ==="
for label_file in \
    "H.264_720p60:${SAMPLES_DIR}/h264_720p_60_high.mp4" \
    "HEVC_720p30:${SAMPLES_DIR}/hevc_720p_30_main.mp4" \
    "HEVC_1080p_10bit:${SAMPLES_DIR}/hevc_1080p_30_main10.mp4"; do
    label="${label_file%%:*}"
    clip="${label_file#*:}"
    t0=$(date +%s%N)
    "${FFMPEG_BIN}" -hide_banner -loglevel error -threads 4 -i "${clip}" -f null -
    t1=$(date +%s%N)
    ms=$(( (t1 - t0) / 1000000 ))
    echo "CLI decode benchmark [${label}]: ${ms} ms"
done

if [ -x "${BUILD_DIR}/test_ffmpeg_pipeline" ]; then
    echo "=== 4. Running C libavcodec/libswscale/GlVideoRenderer pipeline test ==="
    "${BUILD_DIR}/test_ffmpeg_pipeline" \
        "${SAMPLES_DIR}/h264_720p_60_high.mp4" \
        "${SAMPLES_DIR}/hevc_720p_30_main.mp4" \
        "${SAMPLES_DIR}/hevc_1080p_30_main10.mp4"
fi

echo "CLI media test matrix PASSED."

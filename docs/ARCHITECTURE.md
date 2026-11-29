# Architecture Overview (Before vs. After)

## Before (`v1.1`)

```text
[PojavLauncher / ZalithLauncher]
   └── reads nativeLibraryDir of net.kdt.pojavlaunch.ffmpeg (hasCode=false)
         ├── libffmpeg.so  (no RUNPATH, 4KB align, --disable-mediacodec, --disable-zlib)
         ├── libffprobe.so (no RUNPATH, 4KB align)
         └── libav*.so     (SW-only H.264/H.265, no VP8/VP9/AV1, no MediaCodec)
```

## After (`v1.2.0`)

```text
[PojavLauncher / ZalithLauncher / FCL / MojoLauncher]
   └── reads nativeLibraryDir of net.kdt.pojavlaunch.ffmpeg
         ├── libffmpeg.so / libffprobe.so / libav*.so
         │     ├── DT_RUNPATH = $ORIGIN (self-contained linking without LD_LIBRARY_PATH)
         │     ├── 16 KB PT_LOAD alignment (-Wl,-z,max-page-size=16384)
         │     ├── NDK AMediaCodec HW accel (h264_mediacodec, hevc_mediacodec, vp8/vp9/av1)
         │     └── Full SW codecs (h264, hevc, libx264, libx265, libvpx, libdav1d, zlib)
         │
         └── libffmpeg_bridge.so + FFmpegBridge / DiagnosticActivity (JNI + C11 Core)
               ├── diag_log         : structured component logging & last-error capture
               ├── decoder_selector : HW MediaCodec probe + SW filter + SW fallback
               ├── gpu_caps         : runtime GLES 2.0/3.0 & extension probing
               ├── gl_video_renderer: YUV420P/NV12/NV21/RGBA + PBO/fence + ES2 fallback
               ├── frame_pacer      : reusable frame ring + PTS pacing + benchmarks
               └── ffmpeg_runtime   : zero-copy planar fast path + cached SwsContext
```

## Decoder Selection Flow

```text
Input Stream (codec, WxH, bit_depth)
   │
   ▼
[1] Hardware MediaCodec preferred & not blacklisted?
   ├── Filter out OMX.google.* / c2.android.* / *.sw.*
   ├── Check 10-bit profile & max_width/max_height
   ├── Runtime AMediaCodec probe / avcodec_open2(*_mediacodec)
   │      ├── OK  ──► DECODER_BACKEND_MEDIACODEC_HW
   │      └── ERR ──► Blacklist HW for codec in session ─┐
   ▼                                                   │
[2] FFmpeg Software Decoder                            ▼
   ├── h264 / hevc / vp8 / vp9 / libdav1d (1..8 threads, FRAME|SLICE)
   │      ├── OK  ──► DECODER_BACKEND_FFMPEG_SW
   │      └── ERR ──► Alternate SW (e.g., av1, libvpx)
   ▼
[3] Explicit diagnostic failure (never silent success)
```

## GPU Upload Path Selection Flow

```text
Runtime GLES Probe (Vendor, Renderer, Version, Extensions, Precision)
   │
   ├── ES >= 3.0 + R8/RG8 + PBO + map OK ──► UPLOAD_PATH_GLES3_PBO_RG (fence sync)
   │      └── (if glMapBufferRange returns NULL) ──► auto-downgrade ─┐
   ├── R8/RG8 or EXT_texture_rg ─────────► UPLOAD_PATH_GLES3_DIRECT_RG ◄┘
   ├── ES >= 2.0 ────────────────────────► UPLOAD_PATH_GLES2_LUMINANCE (mediump/highp)
   └── Minimal fallback ─────────────────► UPLOAD_PATH_RGBA_FALLBACK
```

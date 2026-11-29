# FFmpegPlugin (`net.kdt.pojavlaunch.ffmpeg`)

FFmpeg plugin and native multimedia/GLES diagnostic bridge for **PojavLauncher**, **Zalith Launcher**, **FoldCraftLauncher**, and compatible Android Minecraft launchers.

## Key Improvements

- **H.264 & H.265/HEVC Hardware + Software Decoding/Encoding**: Enables Android NDK `AMediaCodec` (`--enable-android-media-codec` for `h264_mediacodec`, `hevc_mediacodec`, `vp8_mediacodec`, `vp9_mediacodec`, `av1_mediacodec`) alongside software `h264`/`hevc`/`vp8`/`vp9`/`libx264`/`libx265`/`libdav1d` and `android-zlib`.
- **Self-Contained Linking & Android 15+ Support**: Sets `DT_RUNPATH=$ORIGIN` on `libffmpeg.so`, `libffprobe.so`, and all `libav*.so`/`libsw*.so` libraries, plus 16 KB ELF page alignment (`-Wl,-z,max-page-size=16384`).
- **Native Bridge (`libffmpeg_bridge.so`) & On-Device Diagnostics**: Includes intelligent HW/SW decoder selection, runtime Mali/Immortalis/Adreno/PowerVR OpenGL ES capability detection, portable YUV420P/NV12/NV21/RGBA texture upload with PBO/fence sync and ES 2.0 fallback, PTS frame pacing, and an in-app `DiagnosticActivity` self-test & benchmark tool.

See [`docs/TECHNICAL_DIAGNOSIS.md`](docs/TECHNICAL_DIAGNOSIS.md) and [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md) for the full root-cause analysis and architecture.

## How to Build

Linux is required for cross-compiling `ffmpeg-kit` with the Android NDK:

```bash
export ANDROID_SDK_ROOT=/path/to/android-sdk
export ANDROID_NDK_ROOT=/path/to/android-ndk

# Required tools: nasm yasm autogen automake autoconf libtool pkg-config meson ninja patchelf zip unzip
./scripts/setup_environ.sh
./scripts/build_libs.sh          # or FFMPEG_ABIS="arm64-v8a" ./scripts/build_libs.sh
./gradlew assembleDebug
```

## Host Tests & Media Matrix

```bash
cmake -S tests -B /tmp/ffmpeg_plugin_tests
cmake --build /tmp/ffmpeg_plugin_tests -j4
ctest --test-dir /tmp/ffmpeg_plugin_tests --output-on-failure
./tests/run_cli_media_tests.sh /tmp/ffmpeg_plugin_tests
```

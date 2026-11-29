# Technical Diagnosis: FFmpegPlugin (`net.kdt.pojavlaunch.ffmpeg`) on Android & Mali GPUs

## 1. Repository & Ecosystem Architecture Findings

Before modifying any code, the repository (`NNhanTruon/FFmpegPlugin`, forked from `PojavLauncherTeam/FFmpegPlugin`) and its upstream release `v1.1` (`FFmpeg_plugin.apk`) were inspected alongside PojavLauncher, ZalithLauncher2, FoldCraftLauncher, MojoLauncher, ReplayMod, and WATERMeDIA.

### How Launchers Actually Use `FFmpegPlugin`
1. `FFmpegPlugin` packages Android native binaries and shared libraries under package ID `net.kdt.pojavlaunch.ffmpeg` with `android:extractNativeLibs="true"`.
2. Launchers (PojavLauncher, ZalithLauncher, FoldCraftLauncher, MojoLauncher) query `PackageManager.getPackageInfo("net.kdt.pojavlaunch.ffmpeg", PackageManager.GET_SHARED_LIBRARY_FILES)` to locate `applicationInfo.nativeLibraryDir`.
3. At game launch, launchers export:
   - `POJAV_FFMPEG_PATH=<nativeLibraryDir>/libffmpeg.so`
   - `LD_LIBRARY_PATH=<nativeLibraryDir>:...` (and in ZalithLauncher2 / FCL, symlinks `ffmpeg -> libffmpeg.so` and `ffprobe -> libffprobe.so` in `PATH`).
4. In `java_exec_hooks.c`, `ProcessImpl.forkAndExec("ffmpeg")` is intercepted and rewritten to execute `POJAV_FFMPEG_PATH`.

### Architectural Boundary (Important for In-Game Video Rendering)
- **`FFmpegPlugin` is NOT injected into Minecraft's OpenGL/GLES context by existing launchers.**
- Mods that play video *inside* the Minecraft 3D world (e.g., WATERMeDIA, VideoPlayer, CinemaMod) bundle their own in-process decoders (such as JavaCPP FFmpeg) and submit textures through the launcher's OpenGL-to-GLES translator (GL4ES, Holy GL4ES, LTW, MobileGlues, or Zink) onto the device's GPU driver (Mali, Adreno, PowerVR, Immortalis).
- Therefore, an external APK plugin alone cannot directly intercept or patch a launcher's OpenGL translator without launcher/mod cooperation.
- **However**, `FFmpegPlugin` *does* directly cause playback/export failures when its FFmpeg binaries fail to link, lack MediaCodec/zlib/VP9/AV1 support, or omit 16 KB page alignment, AND `FFmpegPlugin` can also provide an embeddable native C/C++ + JNI + GLES bridge (`libffmpeg_bridge.so`) plus an on-device Mali/Adreno diagnostic activity.

---

## 2. Confirmed Root Causes in `v1.1` (`FFmpeg_plugin.apk`)

Direct inspection (`readelf -d`, `readelf -lW`, `strings`) of `PojavLauncherTeam/FFmpegPlugin` v1.1 (`lib/arm64-v8a/libffmpeg.so` and `libavcodec.so`) confirmed the following defects:

1. **Hardware MediaCodec Completely Disabled (`--disable-mediacodec`)**
   - `scripts/build_libs.sh` invoked `ffmpeg-kit/android.sh` without `--enable-android-media-codec`.
   - `libavcodec.so` was compiled with `--disable-mediacodec`, removing `h264_mediacodec`, `hevc_mediacodec`, `vp8_mediacodec`, `vp9_mediacodec`, and `av1_mediacodec`.
   - Note: FFmpeg `n6.0` (`mediacodecdec.c` / `mediacodecenc.c`) automatically activates NDK `AMediaCodec` (`use_ndk_codec = !av_jni_get_java_vm(avctx)`) when invoked headlessly from `libffmpeg.so` without a JVM, provided `--enable-android-media-codec` is enabled.

2. **Missing `DT_RUNPATH` (`$ORIGIN`) on `libffmpeg.so` and `libffprobe.so`**
   - `readelf -d libffmpeg.so` showed `NEEDED` entries for `libavdevice.so`, `libavfilter.so`, `libavformat.so`, `libavcodec.so`, `libswresample.so`, `libswscale.so`, `libavutil.so`, and `libc++_shared.so`, with **no `RUNPATH`/`RPATH`**.
   - Whenever `libffmpeg.so` or `libffprobe.so` is invoked via `PATH` or by a launcher/mod without `LD_LIBRARY_PATH` pointing to `nativeLibraryDir` (notably `ffprobe`, which PojavLauncher's `java_exec_hooks.c` does not hook), Android's dynamic linker fails immediately with `CANNOT LINK EXECUTABLE`.

3. **Missing `zlib` (`--disable-zlib`) and Modern Web/Video Codecs**
   - `v1.1` compiled with `--disable-zlib`, breaking PNG/APNG frames and compressed MP4 `moov` atoms (`cmov`), and omitted `libvpx` (VP8/VP9) and `dav1d` (AV1 software decode).

4. **4 KB ELF Segment Alignment (`Align 0x1000`)**
   - `readelf -lW` confirmed `0x1000` (4 KB) `PT_LOAD` alignment, incompatible with Android 15+ 16 KB page-size devices requiring `0x4000` (`-Wl,-z,max-page-size=16384`).

5. **No Native GPU Compatibility Layer or On-Device Diagnostics**
   - `android:hasCode="false"` offered zero ability for users on Mali/Adreno devices to test `libffmpeg.so` execution, probe hardware MediaCodec decoders, or validate GLES 2.0/3.0 YUV/NV12/NV21/RGBA texture uploads (`GL_UNPACK_ALIGNMENT=1`, `GL_UNPACK_ROW_LENGTH` vs row-pack fallback, shader precision `highp`/`mediump`, PBO `glMapBufferRange` fallback).

---

## 3. Implemented Remediation Summary

1. **Overhauled FFmpeg Native Build (`scripts/`)**:
   - Enabled `--enable-android-media-codec`, `--enable-android-zlib`, `--enable-libvpx`, `--enable-dav1d`, alongside `--enable-x264`, `--enable-x265`, `--enable-opus`, `--enable-libvorbis`, `--enable-libtheora`, `--enable-shine`, `--enable-twolame`.
   - Added 16 KB ELF page alignment (`-Wl,-z,max-page-size=16384`) and `patchelf --set-rpath '$ORIGIN'` across all packaged `.so` binaries.
   - Switched APK native packaging from `libraries.jar` zip hacks to standard Gradle `jniLibs` with `useLegacyPackaging = true` and `scripts/verify_native_libs.sh` ELF validation.

2. **Added Native Multimedia & GPU Compatibility Engine (`libffmpeg_bridge.so`)**:
   - `decoder_selector`: Probes `MediaCodecList` + NDK `AMediaCodec`, filters software wrappers (`OMX.google.*`, `c2.android.*`), checks 10-bit/resolution limits, falls back cleanly to multithreaded FFmpeg SW decoders (`h264`, `hevc`, `libdav1d`).
   - `gpu_caps` & `gl_video_renderer`: Runtime GLES 2.0/3.0 capability detection (Mali, Immortalis, Adreno, PowerVR) with `GL_UNPACK_ALIGNMENT=1`, `GL_UNPACK_ROW_LENGTH` / tight-row-packing fallback, PBO double buffering with `glFenceSync` & `glMapBufferRange == NULL` fallback, ES 3.00 -> ES 1.00 shader fallback, and context-loss recovery.
   - `frame_pacer`: Bounded pre-allocated frame pool with PTS pacing and smart late-frame dropping.
   - `DiagnosticActivity`: On-device self-test & FPS benchmark UI for Mali/Adreno phones.

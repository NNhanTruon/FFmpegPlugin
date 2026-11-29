package net.kdt.pojavlaunch.ffmpeg;

import android.content.Context;
import android.media.MediaCodecInfo;
import android.media.MediaCodecList;
import android.os.Build;

import java.io.BufferedReader;
import java.io.File;
import java.io.InputStreamReader;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

public final class FFmpegBridge {
    public static final int CODEC_UNKNOWN = 0;
    public static final int CODEC_H264 = 1;
    public static final int CODEC_HEVC = 2;
    public static final int CODEC_VP8 = 3;
    public static final int CODEC_VP9 = 4;
    public static final int CODEC_AV1 = 5;

    private static volatile boolean sLibraryLoaded = false;
    private static volatile String sLoadError = "";

    static {
        try {
            System.loadLibrary("ffmpeg_bridge");
            sLibraryLoaded = true;
        } catch (UnsatisfiedLinkError e) {
            sLoadError = e.getMessage() != null ? e.getMessage() : e.toString();
        }
    }

    public static final class CodecEntry {
        public final String name;
        public final int codecId;
        public final boolean isHardware;
        public final boolean isSoftwareOnly;
        public final boolean supports10Bit;
        public final int maxWidth;
        public final int maxHeight;

        public CodecEntry(String name, int codecId, boolean isHardware,
                          boolean isSoftwareOnly, boolean supports10Bit,
                          int maxWidth, int maxHeight) {
            this.name = name;
            this.codecId = codecId;
            this.isHardware = isHardware;
            this.isSoftwareOnly = isSoftwareOnly;
            this.supports10Bit = supports10Bit;
            this.maxWidth = maxWidth;
            this.maxHeight = maxHeight;
        }
    }

    private FFmpegBridge() {}

    public static boolean isNativeLoaded() {
        return sLibraryLoaded;
    }

    public static String getNativeLoadError() {
        return sLoadError;
    }

    public static boolean isLikelySoftwareCodecName(String name) {
        if (name == null || name.isEmpty()) return true;
        String lower = name.toLowerCase(Locale.ROOT);
        return lower.startsWith("omx.google.")
                || lower.startsWith("c2.android.")
                || lower.startsWith("omx.ffmpeg.")
                || lower.contains(".sw.")
                || lower.contains("swdec");
    }

    public static int mapMimeToCodecId(String mime) {
        if (mime == null) return CODEC_UNKNOWN;
        String m = mime.toLowerCase(Locale.ROOT);
        if ("video/avc".equals(m)) return CODEC_H264;
        if ("video/hevc".equals(m)) return CODEC_HEVC;
        if ("video/x-vnd.on2.vp8".equals(m)) return CODEC_VP8;
        if ("video/x-vnd.on2.vp9".equals(m)) return CODEC_VP9;
        if ("video/av01".equals(m)) return CODEC_AV1;
        return CODEC_UNKNOWN;
    }

    public static List<CodecEntry> enumerateDeviceVideoDecoders() {
        List<CodecEntry> out = new ArrayList<>();
        try {
            MediaCodecList list = new MediaCodecList(MediaCodecList.ALL_CODECS);
            MediaCodecInfo[] infos = list.getCodecInfos();
            if (infos == null) return out;

            for (MediaCodecInfo info : infos) {
                if (info.isEncoder()) continue;
                String[] types = info.getSupportedTypes();
                if (types == null) continue;

                for (String mime : types) {
                    int codecId = mapMimeToCodecId(mime);
                    if (codecId == CODEC_UNKNOWN) continue;

                    boolean swOnly = isLikelySoftwareCodecName(info.getName());
                    boolean isHw = !swOnly;
                    if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                        swOnly = info.isSoftwareOnly();
                        isHw = info.isHardwareAccelerated() && !swOnly;
                    }

                    int maxW = 1920;
                    int maxH = 1080;
                    boolean supports10Bit = false;
                    try {
                        MediaCodecInfo.CodecCapabilities caps = info.getCapabilitiesForType(mime);
                        if (caps != null) {
                            MediaCodecInfo.VideoCapabilities vc = caps.getVideoCapabilities();
                            if (vc != null) {
                                maxW = vc.getSupportedWidths().getUpper();
                                maxH = vc.getSupportedHeights().getUpper();
                            }
                            if (caps.profileLevels != null) {
                                for (MediaCodecInfo.CodecProfileLevel pl : caps.profileLevels) {
                                    if (codecId == CODEC_HEVC && (
                                            pl.profile == MediaCodecInfo.CodecProfileLevel.HEVCProfileMain10 ||
                                            pl.profile == MediaCodecInfo.CodecProfileLevel.HEVCProfileMain10HDR10 ||
                                            pl.profile == MediaCodecInfo.CodecProfileLevel.HEVCProfileMain10HDR10Plus)) {
                                        supports10Bit = true;
                                    } else if (codecId == CODEC_H264 &&
                                            pl.profile == MediaCodecInfo.CodecProfileLevel.AVCProfileHigh10) {
                                        supports10Bit = true;
                                    }
                                }
                            }
                        }
                    } catch (Throwable ignored) {
                    }

                    out.add(new CodecEntry(info.getName(), codecId, isHw, swOnly, supports10Bit, maxW, maxH));
                }
            }
        } catch (Throwable ignored) {
        }
        return out;
    }

    public static String selectDecoderForDevice(int codecId, int width, int height, int bitDepth, boolean preferHw) {
        if (!sLibraryLoaded) {
            return "ok=false\nreason=ffmpeg_bridge not loaded: " + sLoadError;
        }
        List<CodecEntry> entries = enumerateDeviceVideoDecoders();
        String[] names = new String[entries.size()];
        int[] packed = new int[entries.size() * 4];
        for (int i = 0; i < entries.size(); i++) {
            CodecEntry e = entries.get(i);
            names[i] = e.name;
            int flags = 0;
            if (e.isHardware) flags |= 1;
            if (e.isSoftwareOnly) flags |= 2;
            if (e.supports10Bit) flags |= 4;
            packed[i * 4] = flags;
            packed[i * 4 + 1] = e.codecId;
            packed[i * 4 + 2] = e.maxWidth;
            packed[i * 4 + 3] = e.maxHeight;
        }
        return nativeSelectDecoder(codecId, width, height, bitDepth, preferHw, names, packed);
    }

    public static String runCliSelfCheck(Context context) {
        String libDir = context.getApplicationInfo().nativeLibraryDir;
        File ffmpeg = new File(libDir, "libffmpeg.so");
        File ffprobe = new File(libDir, "libffprobe.so");
        StringBuilder sb = new StringBuilder();
        sb.append("nativeLibraryDir=").append(libDir).append('\n');
        sb.append("libffmpeg.so exists=").append(ffmpeg.exists())
                .append(" exec=").append(ffmpeg.canExecute()).append('\n');
        sb.append("libffprobe.so exists=").append(ffprobe.exists())
                .append(" exec=").append(ffprobe.canExecute()).append('\n');

        if (!ffmpeg.exists()) {
            sb.append("cliCheck=FAILED (libffmpeg.so missing)\n");
            return sb.toString();
        }

        sb.append(execSimple(ffmpeg.getAbsolutePath(), "-version"));
        sb.append(execSimple(ffmpeg.getAbsolutePath(), "-hwaccels"));
        sb.append(checkDecoders(ffmpeg.getAbsolutePath()));
        return sb.toString();
    }

    private static String execSimple(String bin, String arg) {
        StringBuilder sb = new StringBuilder();
        try {
            Process p = new ProcessBuilder(bin, arg).redirectErrorStream(true).start();
            try (BufferedReader br = new BufferedReader(new InputStreamReader(p.getInputStream()))) {
                String line;
                int lines = 0;
                while ((line = br.readLine()) != null && lines < 12) {
                    sb.append(arg).append(": ").append(line).append('\n');
                    lines++;
                }
            }
            int code = p.waitFor();
            sb.append(arg).append(" exitCode=").append(code).append('\n');
        } catch (Throwable t) {
            sb.append(arg).append(" error=").append(t.getMessage()).append('\n');
        }
        return sb.toString();
    }

    private static String checkDecoders(String bin) {
        boolean hasH264 = false, hasHevc = false, hasH264Mc = false, hasHevcMc = false,
                hasVpx = false, hasDav1d = false;
        try {
            Process p = new ProcessBuilder(bin, "-decoders").redirectErrorStream(true).start();
            try (BufferedReader br = new BufferedReader(new InputStreamReader(p.getInputStream()))) {
                String line;
                while ((line = br.readLine()) != null) {
                    if (line.contains(" h264 ")) hasH264 = true;
                    if (line.contains(" hevc ")) hasHevc = true;
                    if (line.contains(" h264_mediacodec ")) hasH264Mc = true;
                    if (line.contains(" hevc_mediacodec ")) hasHevcMc = true;
                    if (line.contains(" libvpx ")) hasVpx = true;
                    if (line.contains(" libdav1d ")) hasDav1d = true;
                }
            }
            p.waitFor();
        } catch (Throwable t) {
            return "decodersCheckError=" + t.getMessage() + "\n";
        }
        return String.format(Locale.US,
                "cliDecoders: h264=%s hevc=%s h264_mediacodec=%s hevc_mediacodec=%s libvpx=%s libdav1d=%s\n",
                hasH264, hasHevc, hasH264Mc, hasHevcMc, hasVpx, hasDav1d);
    }

    public static String buildFullDiagnosticReport(Context context) {
        StringBuilder sb = new StringBuilder();
        sb.append("=== Pojav FFmpeg Plugin Diagnostics ===\n");
        sb.append("ABI=").append(Build.SUPPORTED_ABIS.length > 0 ? Build.SUPPORTED_ABIS[0] : "unknown")
                .append(" Android=").append(Build.VERSION.RELEASE)
                .append(" (SDK ").append(Build.VERSION.SDK_INT).append(")\n");
        sb.append("Device=").append(Build.MANUFACTURER).append(' ').append(Build.MODEL).append('\n');
        sb.append("BridgeLoaded=").append(sLibraryLoaded).append('\n');
        if (!sLibraryLoaded) {
            sb.append("BridgeLoadError=").append(sLoadError).append('\n');
        }

        sb.append("\n--- 1. Native CLI Check ($ORIGIN RUNPATH) ---\n");
        sb.append(runCliSelfCheck(context));

        if (sLibraryLoaded) {
            sb.append("\n--- 2. FFmpeg Shared Library Probe ---\n");
            sb.append(nativeProbeFFmpeg(context.getApplicationInfo().nativeLibraryDir)).append('\n');

            sb.append("\n--- 3. Android MediaCodec Hardware Probe ---\n");
            List<CodecEntry> entries = enumerateDeviceVideoDecoders();
            sb.append("MediaCodecList video decoders=").append(entries.size()).append('\n');
            for (CodecEntry e : entries) {
                sb.append("  ").append(e.name)
                        .append(" codecId=").append(e.codecId)
                        .append(" hw=").append(e.isHardware)
                        .append(" swOnly=").append(e.isSoftwareOnly)
                        .append(" 10bit=").append(e.supports10Bit)
                        .append(" max=").append(e.maxWidth).append('x').append(e.maxHeight)
                        .append('\n');
            }
            sb.append(nativeProbeNdkMediaCodecs());
            sb.append("Select H.264 1080p:\n")
                    .append(selectDecoderForDevice(CODEC_H264, 1920, 1080, 8, true)).append('\n');
            sb.append("Select H.265 1080p:\n")
                    .append(selectDecoderForDevice(CODEC_HEVC, 1920, 1080, 8, true)).append('\n');

            sb.append("\n--- 4. GPU OpenGL ES Compatibility & Upload Benchmark ---\n");
            sb.append(nativeRunGpuSelfTest(1280, 720, 30)).append('\n');

            sb.append("\n--- 5. Native Bridge Recent Logs ---\n");
            sb.append(nativeGetRecentLogs());
        }
        return sb.toString();
    }

    public static native String nativeProbeFFmpeg(String nativeLibDir);
    public static native String nativeProbeNdkMediaCodecs();
    public static native String nativeSelectDecoder(int codecId, int width, int height,
                                                    int bitDepth, boolean preferHw,
                                                    String[] codecNames, int[] codecInfoPacked);
    public static native String nativeRunGpuSelfTest(int width, int height, int frameCount);
    public static native String nativeGetRecentLogs();
}

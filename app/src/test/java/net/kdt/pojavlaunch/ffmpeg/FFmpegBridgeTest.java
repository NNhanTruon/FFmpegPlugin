package net.kdt.pojavlaunch.ffmpeg;

import org.junit.Test;
import static org.junit.Assert.*;

public class FFmpegBridgeTest {
    @Test
    public void mapsStandardVideoMimeTypes() {
        assertEquals(FFmpegBridge.CODEC_H264, FFmpegBridge.mapMimeToCodecId("video/avc"));
        assertEquals(FFmpegBridge.CODEC_HEVC, FFmpegBridge.mapMimeToCodecId("video/hevc"));
        assertEquals(FFmpegBridge.CODEC_VP8, FFmpegBridge.mapMimeToCodecId("video/x-vnd.on2.vp8"));
        assertEquals(FFmpegBridge.CODEC_VP9, FFmpegBridge.mapMimeToCodecId("video/x-vnd.on2.vp9"));
        assertEquals(FFmpegBridge.CODEC_AV1, FFmpegBridge.mapMimeToCodecId("video/av01"));
        assertEquals(FFmpegBridge.CODEC_UNKNOWN, FFmpegBridge.mapMimeToCodecId("audio/mp4a-latm"));
        assertEquals(FFmpegBridge.CODEC_UNKNOWN, FFmpegBridge.mapMimeToCodecId(null));
    }

    @Test
    public void detectsSoftwareMediaCodecNames() {
        assertTrue(FFmpegBridge.isLikelySoftwareCodecName("OMX.google.h264.decoder"));
        assertTrue(FFmpegBridge.isLikelySoftwareCodecName("c2.android.hevc.decoder"));
        assertTrue(FFmpegBridge.isLikelySoftwareCodecName("OMX.SEC.avc.sw.dec"));
        assertFalse(FFmpegBridge.isLikelySoftwareCodecName("c2.mtk.hevc.decoder"));
        assertFalse(FFmpegBridge.isLikelySoftwareCodecName("c2.qti.avc.decoder"));
        assertFalse(FFmpegBridge.isLikelySoftwareCodecName("OMX.Exynos.hevc.dec"));
    }
}

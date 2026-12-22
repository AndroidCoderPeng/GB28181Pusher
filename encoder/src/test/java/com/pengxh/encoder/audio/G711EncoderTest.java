package com.pengxh.encoder.audio;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

import androidx.annotation.NonNull;

import org.junit.Test;

import java.util.ArrayList;
import java.util.List;

public class G711EncoderTest {

    private static final AudioEncoderConfig CONFIG_A = new AudioEncoderConfig.Builder().setCodecType(AudioCodecType.G711A).build();
    private static final AudioEncoderConfig CONFIG_U = new AudioEncoderConfig.Builder().setCodecType(AudioCodecType.G711U).build();

    private static final class Capture implements EncodedAudioCallback {
        final List<byte[]> frames = new ArrayList<>();
        final List<Long> pts = new ArrayList<>();

        @Override
        public void onFormatDefined(@NonNull byte[] csd0) {
            fail("G.711 不应触发 onFormatDefined");
        }

        @Override
        public void onEncodedFrame(@NonNull byte[] data, long ptsUs) {
            frames.add(data);
            pts.add(ptsUs);
        }

        @Override
        public void onError(@NonNull Exception e) {
            fail("onError: " + e);
        }
    }

    private static byte[] encode(AudioCodecType type, short[] pcm) {
        Capture c = new Capture();
        G711Encoder encoder = new G711Encoder(c);
        encoder.start(type == AudioCodecType.G711A ? CONFIG_A : CONFIG_U);
        encoder.encode(pcm, 0L);
        assertEquals("应恰好回调一帧", 1, c.frames.size());
        byte[] out = c.frames.get(0);
        assertEquals("每样本应编码为 1 字节", pcm.length, out.length);
        return out;
    }

    private static int encodeOne(AudioCodecType type, int pcm) {
        return encode(type, new short[]{(short) pcm})[0] & 0xFF;
    }

    private static int decode(AudioCodecType type, int code) {
        return type == AudioCodecType.G711A
                ? G711Reference.alawDecode(code)
                : G711Reference.ulawDecode(code);
    }

    @Test
    public void referenceDecoderMatchesItuTable() {
        assertEquals(0, G711Reference.ulawDecode(0xFF));
        assertEquals(-32124, G711Reference.ulawDecode(0x00));
        assertEquals(32124, G711Reference.ulawDecode(0x80));
        assertEquals(8, G711Reference.alawDecode(0xD5));
        assertEquals(-8, G711Reference.alawDecode(0x55));
        assertEquals(-5504, G711Reference.alawDecode(0x00));
        assertEquals(32256, G711Reference.alawDecode(0xAA));
    }

    @Test
    public void encodePropagatesPtsAndEmitsOneBytePerSample() {
        Capture c = new Capture();
        G711Encoder encoder = new G711Encoder(c);
        encoder.start(CONFIG_U);
        encoder.encode(new short[160], 1234567L);
        assertEquals(1, c.frames.size());
        assertEquals(160, c.frames.get(0).length);
        assertEquals(Long.valueOf(1234567L), c.pts.get(0));
    }

    @Test
    public void ulawSilenceEncodesTo0xFF() {
        // 当前实现: 0xFD（标准解码为 16，静音有直流偏移）
        assertEquals(0xFF, encodeOne(AudioCodecType.G711U, 0));
    }

    @Test
    public void alawSilenceEncodesToPositiveZero0xD5() {
        // 当前实现: 0x55（标准解码为 -8，符号位反了）
        assertEquals(0xD5, encodeOne(AudioCodecType.G711A, 0));
    }

    @Test
    public void ulawRoundTripWithinQuantizationTolerance() {
        assertRoundTrip(AudioCodecType.G711U);
    }

    @Test
    public void alawRoundTripWithinQuantizationTolerance() {
        assertRoundTrip(AudioCodecType.G711A);
    }

    private static void assertRoundTrip(AudioCodecType type) {
        short[] pcm = new short[65536];
        for (int i = 0; i < pcm.length; i++) {
            pcm[i] = (short) (i - 32768);
        }
        byte[] enc = encode(type, pcm);
        for (int i = 0; i < pcm.length; i++) {
            int in = pcm[i];
            int code = enc[i] & 0xFF;
            int dec = decode(type, code);
            int tol = Math.max(24, (int) (Math.abs(in) * 0.06));
            assertTrue(type + " pcm=" + in + " code=0x" + Integer.toHexString(code) + " decoded=" + dec + " 超出量化容差 ±" + tol, Math.abs(dec - in) <= tol);
            if (Math.abs(in) >= 8) {
                assertEquals(type + " pcm=" + in + " code=0x" + Integer.toHexString(code) + " decoded=" + dec + " 极性反了", Integer.signum(in), Integer.signum(dec));
            }
        }
    }

    @Test
    public void alawPreservesPolarity() {
        // 当前实现: +300 编成 0x4C -> 标准解码 -408，符号整体翻转
        for (int pcm : new int[]{300, 1000, 4000, 16000, 30000}) {
            int code = encodeOne(AudioCodecType.G711A, pcm);
            int dec = G711Reference.alawDecode(code);
            assertTrue("pcm=" + pcm + " code=0x" + Integer.toHexString(code)
                    + " decoded=" + dec + " 极性应与输入一致", dec > 0);
        }
    }

    @Test
    public void ulawFullScaleDoesNotWrapToSilence() {
        // 当前实现缺少削顶: 32767 -> 0xFD -> 标准解码 16
        int codePos = encodeOne(AudioCodecType.G711U, 32767);
        assertTrue("32767 code=0x" + Integer.toHexString(codePos) + " decoded=" + G711Reference.ulawDecode(codePos), G711Reference.ulawDecode(codePos) > 30000);
        int codeNeg = encodeOne(AudioCodecType.G711U, -32768);
        assertTrue("-32768 code=0x" + Integer.toHexString(codeNeg) + " decoded=" + G711Reference.ulawDecode(codeNeg), G711Reference.ulawDecode(codeNeg) < -30000);
    }

    @Test
    public void decodedStreamIsMonotonicInPcm() {
        // G.711 是分段对数量化，输出解码值必须随输入单调不降；
        // 当前 A-law 尾数移位错误会让段内/段间出现回退。
        for (AudioCodecType type : AudioCodecType.values()) {
            short[] pcm = new short[65536];
            for (int i = 0; i < pcm.length; i++) {
                pcm[i] = (short) (i - 32768);
            }
            byte[] enc = encode(type, pcm);
            int prev = Integer.MIN_VALUE;
            for (int i = 0; i < pcm.length; i++) {
                int code = enc[i] & 0xFF;
                int dec = decode(type, code);
                assertTrue(type + " pcm=" + pcm[i] + " code=0x" + Integer.toHexString(code) + " 解码值回退: " + prev + " -> " + dec, dec >= prev);
                prev = dec;
            }
        }
    }
}

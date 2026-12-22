package com.pengxh.encoder.audio;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;

import org.junit.Test;

import java.util.Arrays;

public class PcmResamplerTest {
    private static short[] sine(int samples, double freqHz, int sampleRate, double amp) {
        short[] s = new short[samples];
        for (int i = 0; i < samples; i++) {
            s[i] = (short) Math.round(amp * Math.sin(2 * Math.PI * freqHz * i / sampleRate));
        }
        return s;
    }

    private static double rms(short[] x, int from, int to) {
        double sum = 0;
        for (int i = from; i < to; i++) {
            sum += (double) x[i] * x[i];
        }
        return Math.sqrt(sum / (to - from));
    }

    @Test
    public void emptyInputProducesEmptyOutput() {
        PcmResampler r = new PcmResampler(48000, 8000);
        assertEquals(0, r.push(new short[0]).length);
    }

    @Test
    public void rejectsNonIntegerRatio() {
        try {
            new PcmResampler(44100, 8000);
            fail("44100/8000 非整数倍应抛异常");
        } catch (IllegalArgumentException expected) {
        }
        try {
            new PcmResampler(8000, 48000);
            fail("升采样不在支持范围内，应抛异常");
        } catch (IllegalArgumentException expected) {
        }
    }

    @Test
    public void oneSecond48kInputProducesAbout8kSamples() {
        PcmResampler r = new PcmResampler(48000, 8000);
        short[] chunk = new short[960];
        int total = 0;
        for (int i = 0; i < 50; i++) {
            short[] out = r.push(chunk);
            if (i == 0) {
                assertEquals("首帧预热应产出 153 样本", 153, out.length);
            } else {
                assertEquals("预热后每个 20ms chunk 应恰好产出 160 样本", 160, out.length);
            }
            total += out.length;
        }
        assertTrue("1 秒 48k 输入总输出=" + total + "，应接近 8000", total >= 7990 && total <= 8000);
    }

    @Test
    public void dcGainIsUnity() {
        PcmResampler r = new PcmResampler(48000, 8000);
        short[] chunk = new short[960];
        Arrays.fill(chunk, (short) 1000);
        short[] last = null;
        for (int i = 0; i < 10; i++) {
            last = r.push(chunk);
        }
        assertNotNull(last);
        assertEquals(160, last.length);
        for (short s : last) {
            assertTrue("DC 输出偏离 1000: " + s, Math.abs(s - 1000) <= 2);
        }
    }

    @Test
    public void passbandToneKeepsRmsAndPhase() {
        PcmResampler r = new PcmResampler(48000, 8000);
        double amp = 10000;
        double freq = 1000;
        short[] input = sine(48000, freq, 48000, amp);
        short[] out = r.push(input);
        assertTrue(out.length > 7900);

        // 输出第 k 个样本对应绝对输入位置 center = 24 + 6k（TAPS/2 线性相位延迟）
        double errSum = 0;
        int len = out.length - 16; // 跳过开头预热瞬态
        for (int k = 16; k < out.length; k++) {
            double t = (24.0 + 6.0 * k) / 48000.0;
            double ideal = amp * Math.sin(2 * Math.PI * freq * t);
            errSum += (out[k] - ideal) * (out[k] - ideal);
        }
        double errRms = Math.sqrt(errSum / len);
        double expectedRms = amp / Math.sqrt(2.0);
        assertTrue("误差 RMS=" + errRms + " 过大（期望 sine 幅度保持）", errRms < expectedRms * 0.15);
    }

    @Test
    public void stopbandToneIsAttenuated() {
        PcmResampler r = new PcmResampler(48000, 8000);
        // 10kHz 远高于输出奈奎斯特 4kHz，若不滤会混叠进 2kHz
        short[] input = sine(48000, 10000, 48000, 10000);
        short[] out = r.push(input);
        double outRms = rms(out, 16, out.length);
        double inRms = 10000 / Math.sqrt(2.0);
        assertTrue("混叠抑制不足: outRms=" + outRms + " inRms=" + inRms, outRms < inRms * 0.05);
    }
}

package com.pengxh.encoder.audio;

import androidx.annotation.NonNull;

import java.util.Arrays;

/**
 * PCM 整数倍抽取重采样器（抗混叠 FIR 低通 + 抽取）
 *
 * <p>用途：48000Hz 采集流 → 8000Hz G.711 分支（6:1 抽取）。
 * 滤波器为 Hamming 窗窗ed-sinc 低通（48 阶），截止频率取输出奈奎斯特频率的 90%，
 * 保证抽取后不产生可闻混叠；滤波器状态跨帧保持，避免帧边界产生咔哒声。</p>
 *
 * <p>非线程安全：仅在单一线程（采集调度线程）中调用。
 * 每次实例化即全新状态（AudioPipeline 每次 start 时重建）。</p>
 */
public final class PcmResampler {
    private static final int TAPS = 48;
    private static final short[] EMPTY = new short[0];

    private final int mDecimation;
    private final float[] mTaps;
    private final short[] mHistory = new short[TAPS - 1];
    private int mHistoryLen = 0;

    /**
     * 已输入的样本总数（绝对流位置基准）
     */
    private long mConsumed = 0L;
    /**
     * 下一个输出样本中心点的绝对流位置
     */
    private long mNextCenter = TAPS / 2;

    public PcmResampler(int inRate, int outRate) {
        if (inRate <= 0 || outRate <= 0 || inRate % outRate != 0) {
            throw new IllegalArgumentException("require inRate % outRate == 0, got " + inRate + "/" + outRate);
        }
        mDecimation = inRate / outRate;
        mTaps = designLowPass(inRate, outRate);
    }

    /**
     * 喂入一帧输入样本，返回本次产生的输出样本（可能为空数组）
     */
    @NonNull
    public short[] push(@NonNull short[] input) {
        if (input.length == 0) {
            return EMPTY;
        }

        int bufLen = mHistoryLen + input.length;
        short[] buf = new short[bufLen];
        System.arraycopy(mHistory, 0, buf, 0, mHistoryLen);
        System.arraycopy(input, 0, buf, mHistoryLen, input.length);
        long bufStart = mConsumed - mHistoryLen;


        // 安全上界：每产出一个输出至少消耗 decimation 个输入样本，+2 兜底
        int maxOut = bufLen / mDecimation + 2;
        short[] out = new short[maxOut];
        int produced = 0;

        while (true) {
            long center = mNextCenter - bufStart;
            // 输出窗口 [center - TAPS/2, center + TAPS/2 - 1] 必须完整落在 buf 内
            if (center + TAPS / 2 > bufLen) {
                break;
            }
            int start = (int) center - TAPS / 2;
            float acc = 0f;
            for (int k = 0; k < TAPS; k++) {
                acc += buf[start + k] * mTaps[k];
            }
            out[produced++] = clamp(acc);
            mNextCenter += mDecimation;
        }

        mConsumed += input.length;
        mHistoryLen = Math.min(TAPS - 1, bufLen);
        System.arraycopy(buf, bufLen - mHistoryLen, mHistory, 0, mHistoryLen);

        return produced == out.length ? out : Arrays.copyOf(out, produced);
    }

    /**
     * Hamming 窗窗ed-sinc 低通滤波器设计
     */
    private static float[] designLowPass(int inRate, int outRate) {
        // 截止频率 = 输出奈奎斯特的 90%，给过渡带留余量
        double fcNorm = 0.9 * outRate / 2.0 / inRate;
        float[] h = new float[TAPS];
        double sum = 0.0;
        double center = (TAPS - 1) / 2.0;
        for (int n = 0; n < TAPS; n++) {
            double x = n - center;
            double sinc = (x == 0) ? 2.0 * fcNorm : Math.sin(2.0 * Math.PI * fcNorm * x) / (Math.PI * x);
            double window = 0.54 - 0.46 * Math.cos(2.0 * Math.PI * n / (TAPS - 1));
            h[n] = (float) (sinc * window);
            sum += h[n];
        }
        // 归一化直流增益为 1，避免整体音量漂移
        for (int n = 0; n < TAPS; n++) {
            h[n] /= (float) sum;
        }
        return h;
    }

    private static short clamp(float v) {
        long r = Math.round(v);
        if (r > Short.MAX_VALUE) {
            return Short.MAX_VALUE;
        }
        if (r < Short.MIN_VALUE) {
            return Short.MIN_VALUE;
        }
        return (short) r;
    }
}

package com.pengxh.encoder.audio;

import androidx.annotation.NonNull;

/**
 * G.711 编码器（A 律 / μ 律）
 *
 * <p>纯同步逐样本查表，无内部状态，可直接在调用线程执行（8kHz 下 CPU 开销可忽略）。</p>
 *
 * <p>输入为 {@link PcmResampler} 重采样后的 8kHz PCM，
 * 由 {@link AudioPipeline} 保证每次喂入恰好 160 样本（20ms），
 * 输出 160 字节/帧，与 native 侧 {@code G711_FRAME_SIZE=160} 对齐。</p>
 */
public final class G711Encoder implements AudioEncoder {
    private final EncodedAudioCallback mCallback;
    private AudioCodecType mType;

    public G711Encoder(@NonNull EncodedAudioCallback callback) {
        mCallback = callback;
    }

    @Override
    public void start(@NonNull AudioEncoderConfig config) {
        mType = config.getCodecType();
    }

    @Override
    public void encode(@NonNull short[] pcm, long ptsUs) {
        byte[] out = new byte[pcm.length];
        if (mType == AudioCodecType.G711A) {
            for (int i = 0; i < pcm.length; i++) {
                out[i] = linearToAlaw(pcm[i]);
            }
        } else {
            for (int i = 0; i < pcm.length; i++) {
                out[i] = linearToUlaw(pcm[i]);
            }
        }
        mCallback.onEncodedFrame(out, ptsUs);
    }

    @Override
    public void stop() {
        // 无状态，无需释放
    }

    /**
     * 线性 PCM → G.711 A-law
     */
    private static byte linearToAlaw(short pcm) {
        int pcmVal = pcm >> 3;
        int mask;
        if (pcmVal >= 0) {
            mask = 0xD5;
        } else {
            mask = 0x55;
            pcmVal = -pcmVal - 1;
        }
        int exponent;
        if (pcmVal > 0x7FF) {
            exponent = 7;
        } else if (pcmVal > 0x3FF) {
            exponent = 6;
        } else if (pcmVal > 0x1FF) {
            exponent = 5;
        } else if (pcmVal > 0xFF) {
            exponent = 4;
        } else if (pcmVal > 0x7F) {
            exponent = 3;
        } else if (pcmVal > 0x3F) {
            exponent = 2;
        } else if (pcmVal > 0x1F) {
            exponent = 1;
        } else {
            exponent = 0;
        }
        int mantissa = (exponent < 2) ? (pcmVal >> 1) & 0x0F : (pcmVal >> exponent) & 0x0F;
        return (byte) (((exponent << 4) | mantissa) ^ mask);
    }

    /**
     * 线性 PCM → G.711 μ-law
     */
    private static byte linearToUlaw(short pcm) {
        int sign = (pcm >> 8) & 0x80;
        int magnitude = (sign != 0) ? -(int) pcm : (int) pcm;
        if (magnitude > 32635) {
            magnitude = 32635;
        }
        magnitude += 0x84;

        int exponent;
        if ((magnitude & 0x4000) != 0) {
            exponent = 7;
        } else if ((magnitude & 0x2000) != 0) {
            exponent = 6;
        } else if ((magnitude & 0x1000) != 0) {
            exponent = 5;
        } else if ((magnitude & 0x0800) != 0) {
            exponent = 4;
        } else if ((magnitude & 0x0400) != 0) {
            exponent = 3;
        } else if ((magnitude & 0x0200) != 0) {
            exponent = 2;
        } else if ((magnitude & 0x0100) != 0) {
            exponent = 1;
        } else {
            exponent = 0;
        }

        int mantissa = (exponent == 0) ? (magnitude >> 3) & 0x0F : (magnitude >> (exponent + 3)) & 0x0F;
        return (byte) ~(sign | (exponent << 4) | mantissa);
    }
}

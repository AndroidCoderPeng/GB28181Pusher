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
     * 线性 PCM → G.711 A-law（原 AudioEncoder 中实现，原样迁移）
     */
    private static byte linearToAlaw(short pcm) {
        int sign = (pcm >> 8) & 0x80;
        int magnitude;
        if (sign != 0) {
            magnitude = -((int) pcm);
        } else {
            magnitude = pcm;
        }
        if (magnitude > 32635) {
            magnitude = 32635;
        }
        magnitude >>= 1;

        int exponent;
        if ((magnitude & 0x2000) != 0) {
            exponent = 7;
        } else if ((magnitude & 0x1000) != 0) {
            exponent = 6;
        } else if ((magnitude & 0x0800) != 0) {
            exponent = 5;
        } else if ((magnitude & 0x0400) != 0) {
            exponent = 4;
        } else if ((magnitude & 0x0200) != 0) {
            exponent = 3;
        } else if ((magnitude & 0x0100) != 0) {
            exponent = 2;
        } else if ((magnitude & 0x0080) != 0) {
            exponent = 1;
        } else {
            exponent = 0;
        }

        int mantissa;
        if (exponent == 0) {
            mantissa = (magnitude >> 4) & 0x0F;
        } else {
            mantissa = (magnitude >> (exponent + 3)) & 0x0F;
        }

        int alaw = sign | (exponent << 4) | mantissa;
        return (byte) (alaw ^ 0x55);
    }

    /**
     * 线性 PCM → G.711 μ-law（原 AudioEncoder 中实现，原样迁移）
     */
    private static byte linearToUlaw(short pcm) {
        int sign = (pcm >> 8) & 0x80;
        int magnitude;
        if (sign != 0) {
            magnitude = -((int) pcm);
        } else {
            magnitude = pcm;
        }
        magnitude += 33;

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

        int mantissa;
        if (exponent == 0) {
            mantissa = (magnitude >> 4) & 0x0F;
        } else {
            mantissa = (magnitude >> (exponent + 3)) & 0x0F;
        }

        int ulaw = sign | (exponent << 4) | mantissa;
        return (byte) (~ulaw);
    }
}

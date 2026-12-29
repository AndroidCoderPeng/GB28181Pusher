package com.pengxh.encoder.audio;

import android.app.Activity;
import android.os.Handler;
import android.os.Looper;
import android.util.Log;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

/**
 * 音频管线门面：采集 + 扇出 + 编码
 *
 * <p>数据流：
 * <pre>
 * AudioCapturer(48k)
 *     ├── [G.711 分支] PcmResampler(48k→8k) → 帧对齐缓冲 → G711Encoder → 回调
 *     └── [AAC 分支]   AacEncoder(内部独立线程) → 回调
 * </pre>
 * 两条分支互不阻塞：G.711 同步算完立即返回；AAC 仅入队。任一分支未注册回调即不启用。
 * 运行期可通过 {@link #applyBranches(boolean, boolean)} 独立启停两条分支，采集与编码器不重启。
 * </p>
 */
public final class AudioPipeline implements AudioCapture.PcmListener {
    private static final String TAG = "AudioPipeline";

    /**
     * G.711 每帧 160 样本（20ms @ 8kHz），与 native 侧 G711_FRAME_SIZE 对齐
     */
    private static final int G711_FRAME_SAMPLES = 160;

    /**
     * G.711 单样本时长（微秒）：1_000_000 / 8000 = 125us
     */
    private static final long G711_SAMPLE_PERIOD_US = 1_000_000L / AudioEncoderConfig.G711_SAMPLE_RATE;

    /**
     * G.711 时间戳允许的最大偏差：15ms（小于 1 帧 20ms）。
     * 超过说明发生了采集丢帧、调度停顿或硬件时钟漂移，需要重锚以避免偏差永久累积。
     */
    private static final long G711_PTS_REANCHOR_THRESHOLD_US = 15_000L;

    private final AudioEncoderConfig mConfig;
    private final AudioCapture mCapture;
    private final Handler mMainHandler = new Handler(Looper.getMainLooper());

    private volatile EncodedAudioCallback mG711Callback;
    private volatile EncodedAudioCallback mAacCallback;

    private volatile G711Encoder mG711Encoder;
    private volatile AacEncoder mAacEncoder;
    private volatile PcmResampler mResampler;

    /**
     * G.711 帧对齐缓冲：重采样初期产出不足 160 样本的部分暂存于此
     */
    private short[] mG711Pending = new short[0];
    private long mG711PendingPtsUs = 0L;
    private boolean mStarted = false;
    private volatile boolean mAcceptFrames = false;

    /**
     * 运行期分支开关：G.711 随推流、AAC 随录制，切换时只停喂数据，不重启采集与编码器
     */
    private volatile boolean mG711BranchEnabled = true;
    private volatile boolean mAacBranchEnabled = true;

    /**
     * 关闭 G.711 分支后需清空帧对齐残量；由采集线程消费，避免跨线程竞争
     */
    private volatile boolean mResetG711Pending = false;

    public AudioPipeline(@NonNull Activity activity, @NonNull AudioEncoderConfig config) {
        mConfig = config;
        mCapture = new AudioCapture(activity, config, this);
    }

    /**
     * 采集调度线程回调：扇出到各已启用编码分支
     */
    @Override
    public void onPcmFrame(@NonNull short[] pcm, long ptsUs) {
        if (!mAcceptFrames) {
            return;
        }
        if (mG711BranchEnabled) {
            G711Encoder g711 = mG711Encoder;
            PcmResampler resampler = mResampler;
            if (g711 != null && resampler != null) {
                if (mResetG711Pending) {
                    mResetG711Pending = false;
                    mG711Pending = new short[0];
                }
                short[] resampled = resampler.push(pcm);
                emitG711Frames(resampled, ptsUs, g711);
            }
        }

        AacEncoder aac = mAacEncoder;
        if (mAacBranchEnabled && aac != null && mAcceptFrames) {
            aac.encode(pcm, ptsUs);
        }
    }

    /**
     * 攒够固定 160 样本才输出，保证 native 侧 G711_FRAME_SIZE 对齐。
     * 重采样初期因滤波器预热会少产出几个样本（首帧约 153 个），
     * 不足部分暂存 mG711Pending，预热完成后每帧恰好产出 160。
     */
    private void emitG711Frames(@NonNull short[] resampled, long ptsUs, @NonNull G711Encoder encoder) {
        if (resampled.length == 0) {
            return;
        }

        long pendingLen = mG711Pending.length;
        if (pendingLen == 0) {
            // pending 为空时，本 chunk 首样本就是下一帧的起点，锚定其采集时间
            mG711PendingPtsUs = ptsUs;
        } else {
            // 当前 chunk 首样本在合并流中的预期时刻 = pending 起点 + pending 样本时长
            long expectedChunkPtsUs = mG711PendingPtsUs + pendingLen * G711_SAMPLE_PERIOD_US;
            long driftUs = ptsUs - expectedChunkPtsUs;
            if (Math.abs(driftUs) > G711_PTS_REANCHOR_THRESHOLD_US) {
                // 采集丢帧/调度停顿/时钟漂移：pending 起点对齐到当前采集时间轴，避免偏差永久累积
                mG711PendingPtsUs = ptsUs - pendingLen * G711_SAMPLE_PERIOD_US;
                Log.w(TAG, "G.711 pts drifted " + driftUs + "us, re-anchor");
            }
        }

        short[] merged = new short[mG711Pending.length + resampled.length];
        System.arraycopy(mG711Pending, 0, merged, 0, mG711Pending.length);
        System.arraycopy(resampled, 0, merged, mG711Pending.length, resampled.length);

        int frames = merged.length / G711_FRAME_SAMPLES;
        long frameStepUs = G711_FRAME_SAMPLES * G711_SAMPLE_PERIOD_US; // 20ms
        for (int i = 0; i < frames; i++) {
            if (!mAcceptFrames) {
                return;
            }
            short[] frame = new short[G711_FRAME_SAMPLES];
            System.arraycopy(merged, i * G711_FRAME_SAMPLES, frame, 0, G711_FRAME_SAMPLES);
            encoder.encode(frame, mG711PendingPtsUs);
            mG711PendingPtsUs += frameStepUs;
        }

        int rest = merged.length - frames * G711_FRAME_SAMPLES;
        mG711Pending = new short[rest];
        System.arraycopy(merged, frames * G711_FRAME_SAMPLES, mG711Pending, 0, rest);
    }

    /**
     * 采集错误处理：停止接收后续帧、通知所有已启用分支回调，
     * 并切到主线程完成管线停止（避免在工作线程内同步 stop 等待自身）
     */
    @Override
    public void onError(@NonNull Exception e) {
        Log.e(TAG, "audio capture error", e);
        if (!mAcceptFrames) {
            return;
        }
        mAcceptFrames = false;
        mMainHandler.post(this::stop);
        EncodedAudioCallback g711 = mG711BranchEnabled ? mG711Callback : null;
        EncodedAudioCallback aac = mAacBranchEnabled ? mAacCallback : null;
        if (g711 != null) {
            g711.onError(e);
        }
        if (aac != null && aac != g711) {
            aac.onError(e);
        }
    }

    /**
     * 注册 G.711 输出回调（不注册则不启用 G.711 分支）
     */
    public void setG711Callback(@Nullable EncodedAudioCallback callback) {
        mG711Callback = callback;
    }

    /**
     * 注册 AAC 输出回调（不注册则不启用 AAC 分支）
     */
    public void setAacCallback(@Nullable EncodedAudioCallback callback) {
        mAacCallback = callback;
    }

    /**
     * 运行期独立启停两条编码分支；只停喂 PCM，采集与已启动的编码器不重启。
     * 关闭 G.711 时置位残量清理标记，由采集线程在下次启用前消费。
     */
    public void applyBranches(boolean g711, boolean aac) {
        mG711BranchEnabled = g711;
        mAacBranchEnabled = aac;
        if (!g711) {
            mResetG711Pending = true;
        }
    }

    /**
     * 启动音频管线
     *
     * @return true 启动成功（或已在运行）；false 采集初始化失败，编码器已回滚
     */
    public synchronized boolean start() {
        if (mStarted) {
            Log.w(TAG, "start: already started");
            return false;
        }

        // 分支启用条件：配置开关开启 且 已注册回调；两者缺一都不启用
        final boolean g711Enabled = mConfig.isG711Enabled() && mG711Callback != null;
        final boolean aacEnabled = mConfig.isAacEnabled() && mAacCallback != null;
        if (!g711Enabled && !aacEnabled) {
            throw new IllegalStateException("no encoder branch enabled (check callbacks and config flags)");
        }

        mG711Pending = new short[0];
        mG711PendingPtsUs = 0L;
        mG711BranchEnabled = g711Enabled;
        mAacBranchEnabled = aacEnabled;
        mResetG711Pending = false;

        G711Encoder g711 = null;
        AacEncoder aac = null;
        try {
            if (g711Enabled) {
                PcmResampler resampler = new PcmResampler(mConfig.getSampleRate(), AudioEncoderConfig.G711_SAMPLE_RATE);
                g711 = new G711Encoder(mG711Callback);
                g711.start(mConfig);
                mResampler = resampler;
                mG711Encoder = g711;
            }

            if (aacEnabled) {
                aac = new AacEncoder(mAacCallback);
                aac.start(mConfig);
                mAacEncoder = aac;
            }

            mAcceptFrames = true;
            if (!mCapture.start()) {
                rollbackEncoders(g711, aac);
                return false;
            }
            mStarted = true;
            Log.d(TAG, "start: " + mConfig);
            return true;
        } catch (RuntimeException | Error e) {
            stopCaptureQuietly();
            rollbackEncoders(g711, aac);
            throw e;
        }
    }

    private void rollbackEncoders(G711Encoder g711, AacEncoder aac) {
        mAcceptFrames = false;
        mG711Encoder = null;
        mAacEncoder = null;
        mResampler = null;
        mG711Pending = new short[0];
        mG711PendingPtsUs = 0L;
        mResetG711Pending = false;
        if (g711 != null) {
            try {
                g711.stop();
            } catch (Exception ignored) {
            }
        }
        if (aac != null) {
            try {
                aac.stop();
            } catch (Exception ignored) {
            }
        }
        mStarted = false;
    }

    private void stopCaptureQuietly() {
        try {
            mCapture.stop();
        } catch (Exception ignored) {
        }
    }

    public synchronized void stop() {
        if (!mStarted) {
            return;
        }
        mStarted = false;
        mAcceptFrames = false;

        // 先停采集（源头断流），再停编码器
        mCapture.stop();

        G711Encoder g711 = mG711Encoder;
        mG711Encoder = null;
        if (g711 != null) {
            g711.stop();
        }

        AacEncoder aac = mAacEncoder;
        mAacEncoder = null;
        if (aac != null) {
            aac.stop();
        }

        mResampler = null;
        mG711Pending = new short[0];
        mG711PendingPtsUs = 0L;
        mResetG711Pending = false;
        Log.d(TAG, "stop: released");
    }
}

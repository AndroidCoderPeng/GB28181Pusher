package com.pengxh.encoder.audio;

import android.Manifest;
import android.app.Activity;
import android.content.pm.PackageManager;
import android.media.AudioRecord;
import android.media.MediaRecorder;
import android.util.Log;

import androidx.annotation.NonNull;

import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.BlockingQueue;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;

/**
 * 音频采集 + G.711 编码引擎
 *
 * <p>数据流：AudioRecord 采集 PCM → G.711 编码 → 回调输出编码后数据</p>
 *
 * <p>架构：生产者-消费者模型
 * <ul>
 *   <li>生产者线程：阻塞读 {@link AudioRecord}，投递到有界队列</li>
 *   <li>消费者线程：从队列取出帧，编码后回调</li>
 * </ul>
 * 有界队列提供 1 秒缓冲，隔离采集与编码/推流的速率波动，避免阻塞采集线程。</p>
 */
public class AudioEncoder {
    /**
     * 队列元素：一帧 PCM 样本 + 采集时刻时间戳
     */
    private static final class PcmFrame {
        final short[] pcm;
        final long ptsUs;

        PcmFrame(short[] pcm, long ptsUs) {
            this.pcm = pcm;
            this.ptsUs = ptsUs;
        }
    }

    private static final String TAG = "AudioEncoder";

    private final AudioEncoderConfig mConfig;
    private final AudioDataCallback mAudioDataCallback;

    private AudioRecord mAudioRecord;
    private ExecutorService mExecutor;
    private BlockingQueue<PcmFrame> mQueue;

    private final Activity mActivity;
    private final AtomicBoolean mStarted = new AtomicBoolean(false);

    public AudioEncoder(Activity activity, @NonNull AudioEncoderConfig config, @NonNull AudioDataCallback callback) {
        mActivity = activity;
        mConfig = config;
        mAudioDataCallback = callback;
    }

    /**
     * 启动采集（需先确保已获得 RECORD_AUDIO 权限）
     */
    public synchronized void start() {
        if (mStarted.get()) {
            Log.w(TAG, "start: already started");
            return;
        }

        int minBufferSize = AudioRecord.getMinBufferSize(
                mConfig.getSampleRate(),
                mConfig.getChannelConfig(),
                mConfig.getAudioFormat()
        );
        if (minBufferSize <= 0) {
            notifyError(new IllegalStateException("AudioRecord.getMinBufferSize failed"));
            return;
        }

        if (mActivity.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            throw new SecurityException("Missing RECORD_AUDIO permission");
        }

        AudioRecord record = new AudioRecord(
                MediaRecorder.AudioSource.MIC,
                mConfig.getSampleRate(),
                mConfig.getChannelConfig(),
                mConfig.getAudioFormat(),
                2 * minBufferSize
        );
        if (record.getState() != AudioRecord.STATE_INITIALIZED) {
            record.release();
            notifyError(new IllegalStateException("AudioRecord init failed"));
            return;
        }
        mAudioRecord = record;

        // 1 秒缓冲：帧率 = sampleRate / frameSamples
        int frameRate = mConfig.getSampleRate() / mConfig.getFrameSamples();
        mQueue = new ArrayBlockingQueue<>(frameRate);

        // 两个线程：生产者 + 消费者
        mExecutor = Executors.newFixedThreadPool(2);
        mStarted.set(true);

        mExecutor.execute(this::produceLoop);
        mExecutor.execute(this::consumeLoop);

        Log.d(TAG, "start: " + mConfig);
    }

    /**
     * 生产者：阻塞读 AudioRecord，投递到队列
     */
    private void produceLoop() {
        AudioRecord record = mAudioRecord;
        if (record == null) {
            return;
        }

        short[] buffer = new short[mConfig.getFrameSamples()];
        try {
            record.startRecording();
            while (mStarted.get() && !Thread.currentThread().isInterrupted()) {
                int readSize = record.read(buffer, 0, buffer.length);
                if (readSize > 0) {
                    short[] pcm = new short[readSize];
                    System.arraycopy(buffer, 0, pcm, 0, readSize);

                    // 与视频 pts（SurfaceTexture/CLOCK_MONOTONIC）同一时间基准，单位 us
                    long ptsUs = System.nanoTime() / 1000L;

                    // 用有界队列背压：满则丢弃（音频允许丢帧，保证实时性）
                    if (!mQueue.offer(new PcmFrame(pcm, ptsUs))) {
                        Log.w(TAG, "queue full, dropping frame");
                    }
                } else if (readSize < 0) {
                    Log.w(TAG, "read error: " + readSize);
                }
            }
        } catch (Exception e) {
            notifyError(e);
        } finally {
            try {
                if (record.getRecordingState() == AudioRecord.RECORDSTATE_RECORDING) {
                    record.stop();
                }
            } catch (Exception ignored) {
            }
        }
        Log.d(TAG, "produceLoop exit");
    }

    /**
     * 消费者：取帧 → 编码 → 回调
     */
    private void consumeLoop() {
        try {
            while (mStarted.get() || !mQueue.isEmpty()) {
                PcmFrame frame = mQueue.poll(200, TimeUnit.MILLISECONDS);
                if (frame == null) {
                    continue;
                }
                byte[] encoded = encode(frame.pcm);
                mAudioDataCallback.onFrameEncoded(encoded, frame.ptsUs);
            }
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        } catch (Exception e) {
            notifyError(e);
        }
        Log.d(TAG, "consumeLoop exit");
    }

    private byte[] encode(short[] pcm) {
        byte[] out = new byte[pcm.length];
        switch (mConfig.getCodecType()) {
            case G711A:
                for (int i = 0; i < pcm.length; i++) {
                    out[i] = linearToAlaw(pcm[i]);
                }
                break;
            case G711U:
                for (int i = 0; i < pcm.length; i++) {
                    out[i] = linearToUlaw(pcm[i]);
                }
                break;
            default:
                throw new IllegalStateException("Unknown codec type");
        }
        return out;
    }

    private void notifyError(Exception e) {
        Log.e(TAG, "audio encoder error", e);
        mAudioDataCallback.onError(e);
    }

    /**
     * 停止采集并释放资源（幂等）
     */
    public synchronized void stop() {
        if (!mStarted.getAndSet(false)) {
            return;
        }

        AudioRecord record = mAudioRecord;
        mAudioRecord = null;

        if (record != null) {
            try {
                if (record.getRecordingState() == AudioRecord.RECORDSTATE_RECORDING) {
                    record.stop();
                }
            } catch (Exception e) {
                Log.w(TAG, "stop: record.stop failed", e);
            }
            try {
                record.release();
            } catch (Exception e) {
                Log.w(TAG, "stop: record.release failed", e);
            }
        }

        if (mExecutor != null) {
            mExecutor.shutdownNow();
            mExecutor = null;
        }
        if (mQueue != null) {
            mQueue.clear();
            mQueue = null;
        }
        Log.d(TAG, "stop: released");
    }

    /**
     * 线性 PCM → G.711 A-law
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
     * 线性 PCM → G.711 μ-law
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

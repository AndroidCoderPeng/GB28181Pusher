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
 * 音频采集引擎（只负责采集，编码由 {@link AudioEncoder} 实现类负责）
 *
 * <p>数据流：AudioRecord 采集 PCM → 有界队列 → 调度线程回调 PCM 帧</p>
 *
 * <p>架构：生产者-消费者模型
 * <ul>
 *   <li>生产者线程：阻塞读 {@link AudioRecord}，打上块首样本 pts 后投递到有界队列</li>
 *   <li>调度线程：从队列取出帧，回调给监听者（AudioPipeline）</li>
 * </ul>
 * 有界队列提供 5 帧（约 100ms）缓冲，隔离采集与下游编码的速率波动；队列满时丢弃最旧帧，
 * 保证端到端延迟有界且始终处理最新采集的音频。</p>
 */
public class AudioCapture {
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

    /**
     * PCM 帧监听
     */
    public interface PcmListener {
        /**
         * @param pcm   一帧 PCM 样本（16bit），监听者不得修改、不得跨帧持有引用
         * @param ptsUs 时间戳（微秒），严格单调递增
         */
        void onPcmFrame(@NonNull short[] pcm, long ptsUs);

        /**
         * 采集过程出错（初始化失败 / AudioRecord 读取异常等）
         */
        void onError(@NonNull Exception e);
    }

    private static final String TAG = "AudioCapture";
    private static final int QUEUE_CAPACITY_FRAMES = 5;

    private final AudioEncoderConfig mConfig;
    private final PcmListener mListener;

    private AudioRecord mAudioRecord;
    private ExecutorService mExecutor;
    private BlockingQueue<PcmFrame> mQueue;

    private final Activity mActivity;
    private final AtomicBoolean mStarted = new AtomicBoolean(false);
    private static final long WORKER_JOIN_TIMEOUT_MS = 1500L;

    public AudioCapture(Activity activity, @NonNull AudioEncoderConfig config, @NonNull PcmListener listener) {
        mActivity = activity;
        mConfig = config;
        mListener = listener;
    }

    /**
     * 启动采集
     *
     * @return true 启动成功；false 初始化失败（失败原因已通过 {@link PcmListener#onError} 通知）
     * @throws SecurityException 缺少 RECORD_AUDIO 权限
     */
    public synchronized boolean start() {
        if (mStarted.get()) {
            Log.w(TAG, "start: already started");
            return true;
        }

        int minBufferSize = AudioRecord.getMinBufferSize(
                mConfig.getSampleRate(),
                mConfig.getChannelConfig(),
                mConfig.getAudioFormat()
        );
        if (minBufferSize <= 0) {
            mListener.onError(new IllegalStateException("AudioRecord.getMinBufferSize failed"));
            return false;
        }

        if (mActivity.checkSelfPermission(Manifest.permission.RECORD_AUDIO) != PackageManager.PERMISSION_GRANTED) {
            throw new SecurityException("Missing RECORD_AUDIO permission");
        }

        AudioRecord record = null;
        try {
            record = new AudioRecord(
                    MediaRecorder.AudioSource.MIC,
                    mConfig.getSampleRate(),
                    mConfig.getChannelConfig(),
                    mConfig.getAudioFormat(),
                    2 * minBufferSize
            );
            if (record.getState() != AudioRecord.STATE_INITIALIZED) {
                record.release();
                record = null;
                mListener.onError(new IllegalStateException("AudioRecord init failed"));
                return false;
            }
            mAudioRecord = record;

            // 5 帧缓冲
            mQueue = new ArrayBlockingQueue<>(QUEUE_CAPACITY_FRAMES);

            // 两个线程：生产者 + 调度
            mExecutor = Executors.newFixedThreadPool(2);
            mStarted.set(true);
            mExecutor.execute(this::produceLoop);
            mExecutor.execute(this::dispatchLoop);

            Log.d(TAG, "start: " + mConfig);
            return true;
        } catch (RuntimeException | Error e) {
            // 启动过程任一步失败都要回滚，避免 AudioRecord/线程/队列残留
            mStarted.set(false);
            mAudioRecord = null;
            mQueue = null;
            if (mExecutor != null) {
                mExecutor.shutdownNow();
                mExecutor = null;
            }
            if (record != null) {
                try {
                    if (record.getRecordingState() == AudioRecord.RECORDSTATE_RECORDING) {
                        record.stop();
                    }
                } catch (Exception ignored) {
                }
                try {
                    record.release();
                } catch (Exception ignored) {
                }
            }
            throw e;
        }
    }

    /**
     * 生产者：阻塞读 AudioRecord，投递到队列
     */
    private void produceLoop() {
        AudioRecord record = mAudioRecord;
        BlockingQueue<PcmFrame> queue = mQueue;
        if (record == null || queue == null) {
            return;
        }

        short[] buffer = new short[mConfig.getFrameSamples()];
        long droppedFrames = 0L;
        long lastChunkPtsUs = Long.MIN_VALUE;
        try {
            record.startRecording();
            while (mStarted.get() && !Thread.currentThread().isInterrupted()) {
                int readSize = record.read(buffer, 0, buffer.length);
                if (readSize > 0) {
                    short[] pcm = new short[readSize];
                    System.arraycopy(buffer, 0, pcm, 0, readSize);

                    long chunkDurationUs = (long) readSize * 1_000_000L / mConfig.getSampleRate();
                    long ptsUs = System.nanoTime() / 1000L - chunkDurationUs;
                    if (ptsUs <= lastChunkPtsUs) {
                        ptsUs = lastChunkPtsUs + 1L;
                    }
                    lastChunkPtsUs = ptsUs;

                    // 队列满时丢最旧、保最新，避免下游卡顿时延迟累积
                    if (DropOldestQueue.offer(queue, new PcmFrame(pcm, ptsUs))) {
                        droppedFrames++;
                        if ((droppedFrames & 0x3F) == 1) {
                            Log.w(TAG, "queue full, dropped oldest frame (total=" + droppedFrames + ")");
                        }
                    }
                } else if (readSize < 0) {
                    Log.w(TAG, "read error: " + readSize);
                }
            }
        } catch (Exception e) {
            mListener.onError(e);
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
     * 调度者：取帧 → 打 pts → 回调（G.711 同步编码 + AAC 入队都在这条线程）
     */
    private void dispatchLoop() {
        BlockingQueue<PcmFrame> queue = mQueue;
        if (queue == null) {
            return;
        }
        try {
            while (mStarted.get() || !queue.isEmpty()) {
                PcmFrame frame = queue.poll(200, TimeUnit.MILLISECONDS);
                if (frame == null) {
                    continue;
                }
                if (!mStarted.get()) {
                    break; // stop 已开始，丢弃残留帧，不再向上回调
                }
                try {
                    mListener.onPcmFrame(frame.pcm, frame.ptsUs);
                } catch (Exception e) {
                    mListener.onError(e);
                }
            }
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        }
        Log.d(TAG, "dispatchLoop exit");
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
        BlockingQueue<PcmFrame> queue = mQueue;
        mQueue = null;

        // 先 record.stop() 解阻塞 produceLoop 的 read()；暂不 release，避免与 read() 并发
        if (record != null) {
            try {
                if (record.getRecordingState() == AudioRecord.RECORDSTATE_RECORDING) {
                    record.stop();
                }
            } catch (Exception e) {
                Log.w(TAG, "stop: record.stop failed", e);
            }
        }

        // 丢弃残留帧并中断工作线程，等待其退出，保证 stop 返回后不再有回调/读取
        if (queue != null) {
            queue.clear();
        }
        ExecutorService executor = mExecutor;
        mExecutor = null;
        if (executor != null) {
            executor.shutdownNow();
            try {
                if (!executor.awaitTermination(WORKER_JOIN_TIMEOUT_MS, TimeUnit.MILLISECONDS)) {
                    Log.w(TAG, "stop: worker threads not terminated within timeout");
                }
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
        }

        // 线程退出后再释放 record，避免 read()/release 并发
        if (record != null) {
            try {
                record.release();
            } catch (Exception e) {
                Log.w(TAG, "stop: record.release failed", e);
            }
        }
        Log.d(TAG, "stop: released");
    }
}

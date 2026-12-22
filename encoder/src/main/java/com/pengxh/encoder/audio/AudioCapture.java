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
    private boolean mStopping = false;
    private int mActiveWorkers = 0;
    private AudioRecord mDeferredRecord = null;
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
     * @throws IllegalStateException 上一次 stop 仍有工作线程未退出
     */
    public synchronized boolean start() {
        if (mStarted.get()) {
            Log.w(TAG, "start: already started");
            return true;
        }

        if (mStopping || mActiveWorkers > 0 || mDeferredRecord != null) {
            throw new IllegalStateException("previous capture workers are still alive, cannot restart");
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
            mExecutor.execute(this::runProduceLoop);
            mExecutor.execute(this::runDispatchLoop);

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
            releaseRecordQuietly(record);
            throw e;
        }
    }

    private void runProduceLoop() {
        synchronized (this) {
            mActiveWorkers++;
        }
        try {
            produceLoop();
        } finally {
            onWorkerExit();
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
            stopRecordQuietly(record);
        }
        Log.d(TAG, "produceLoop exit");
    }

    private void runDispatchLoop() {
        synchronized (this) {
            mActiveWorkers++;
        }
        try {
            dispatchLoop();
        } finally {
            onWorkerExit();
        }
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

    private void onWorkerExit() {
        AudioRecord deferred = null;
        synchronized (this) {
            mActiveWorkers--;
            if (mActiveWorkers == 0 && mDeferredRecord != null) {
                deferred = mDeferredRecord;
                mDeferredRecord = null;
            }
        }
        if (deferred != null) {
            releaseRecordQuietly(deferred);
            Log.d(TAG, "deferred record released after workers exit");
        }
    }

    /**
     * 停止采集并释放资源（幂等）。工作线程在超时内未退出时不释放 AudioRecord，
     * 交给最后一个退出的工作线程延迟释放，并拒绝在此之前重启。
     */
    public void stop() {
        final AudioRecord record;
        final BlockingQueue<PcmFrame> queue;
        final ExecutorService executor;
        synchronized (this) {
            if (!mStarted.getAndSet(false)) {
                return;
            }
            mStopping = true;
            record = mAudioRecord;
            mAudioRecord = null;
            queue = mQueue;
            mQueue = null;
            executor = mExecutor;
            mExecutor = null;
        }

        // 先 record.stop() 解阻塞 produceLoop 的 read()
        stopRecordQuietly(record);
        if (queue != null) {
            queue.clear();
        }

        boolean terminated = true;
        if (executor != null) {
            executor.shutdownNow();
            try {
                terminated = executor.awaitTermination(WORKER_JOIN_TIMEOUT_MS, TimeUnit.MILLISECONDS);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                terminated = false;
            }
        }

        boolean released = false;
        synchronized (this) {
            if (terminated || mActiveWorkers == 0) {
                released = true;
            } else {
                // 还有工作线程没退出：不能 release，交给最后一个退出的线程释放
                mDeferredRecord = record;
            }
            mStopping = false;
        }
        if (released) {
            releaseRecordQuietly(record);
        } else {
            Log.w(TAG, "stop: workers still alive, defer record release until exit");
        }
        Log.d(TAG, "stop: finished");
    }

    private void stopRecordQuietly(AudioRecord record) {
        if (record == null) {
            return;
        }
        try {
            if (record.getRecordingState() == AudioRecord.RECORDSTATE_RECORDING) {
                record.stop();
            }
        } catch (Exception e) {
            Log.w(TAG, "stopRecordQuietly failed", e);
        }
    }

    private void releaseRecordQuietly(AudioRecord record) {
        if (record == null) {
            return;
        }
        try {
            record.release();
        } catch (Exception e) {
            Log.w(TAG, "releaseRecordQuietly failed", e);
        }
    }
}

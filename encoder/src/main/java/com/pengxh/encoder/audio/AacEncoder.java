package com.pengxh.encoder.audio;

import android.media.MediaCodec;
import android.media.MediaCodecInfo;
import android.media.MediaFormat;
import android.util.Log;

import androidx.annotation.NonNull;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.concurrent.ArrayBlockingQueue;
import java.util.concurrent.BlockingQueue;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicLong;

/**
 * AAC 编码器（MediaCodec 同步模式 + 独立编码线程）
 *
 * <p>参数按常见 MP4 文件取值：AAC-LC，默认 48000Hz / 单声道 / 96kbps。</p>
 *
 * <ul>
 *   <li>MediaCodec 的 dequeue 是阻塞操作，不能跑在采集调度线程上，因此 {@link #encode} 仅把 PCM 入队，实际编码在独立线程完成</li>
 *   <li>MediaCodec AAC 每次吃一帧输入（AAC 标准固定 1024 样本），而采集按 20ms 给数，内部用累积缓冲攒满 1024 再喂</li>
 *   <li>pts 继承采集时间轴（与视频同基的 CLOCK_MONOTONIC）：输出帧 pts = 该帧首样本的采集时刻。累积缓冲每清空一次就重锚定一次，丢帧/停顿时 pts 随内容跳变，漂移有界，可直接写入 MP4，无需任何重定基</li>
 *   <li>首帧输出前 MediaCodec 会产出 BUFFER_FLAG_CODEC_CONFIG（csd-0，即AudioSpecificConfig），通过 {@link EncodedAudioCallback#onFormatDefined} 抛出，MP4 muxer 写音轨必需</li>
 * </ul>
 */
public final class AacEncoder implements AudioEncoder {
    private static final String TAG = "AacEncoder";

    /**
     * 队列元素：一帧 PCM 样本 + 采集时刻时间戳
     */
    private static final class PcmChunk {
        final short[] pcm;
        final long ptsUs;

        PcmChunk(short[] pcm, long ptsUs) {
            this.pcm = pcm;
            this.ptsUs = ptsUs;
        }
    }

    private static final String MIME = MediaFormat.MIMETYPE_AUDIO_AAC;
    // AAC 编码输入队列容量：5 个 20ms chunk ≈ 100ms，满时丢弃最旧 chunk
    private static final int ENCODE_QUEUE_CAPACITY_FRAMES = 5;
    // AAC 标准固定每帧 1024 样本
    private static final int AAC_FRAME_SAMPLES = 1024;
    // 相邻 chunk 时间戳允许的最大偏差：10ms（小于半个 chunk）。超过说明发生了丢帧/调度停顿
    private static final long AAC_CHUNK_GAP_THRESHOLD_US = 10_000L;

    private long mLastChunkPtsUs = -1L;
    private int mLastChunkSamples = 0;
    private final EncodedAudioCallback mCallback;
    private final MediaCodec.BufferInfo mBufferInfo = new MediaCodec.BufferInfo();
    private final AtomicBoolean mRunning = new AtomicBoolean(false);

    private Thread mThread;
    private volatile BlockingQueue<PcmChunk> mQueue;

    private AudioEncoderConfig mConfig;

    // 待喂入的 PCM 累积缓冲
    private short[] mAcc = new short[0];

    // 累积缓冲首个样本对应的采集时间戳
    private long mBufferHeadPtsUs = -1L;
    private boolean mFormatReported = false;
    private final AtomicLong mDroppedChunks = new AtomicLong();
    private static final long STOP_JOIN_TIMEOUT_MS = 1000L;

    public AacEncoder(@NonNull EncodedAudioCallback callback) {
        mCallback = callback;
    }

    @Override
    public synchronized void start(@NonNull AudioEncoderConfig config) {
        if (mRunning.get()) {
            Log.w(TAG, "start: already started");
            return;
        }
        if (mThread != null && mThread.isAlive()) {
            throw new IllegalStateException("previous encode thread is still alive, cannot restart");
        }
        mConfig = config;

        MediaCodec codec = null;
        try {
            MediaFormat format = initMediaFormat(config);
            codec = MediaCodec.createEncoderByType(MIME);
            codec.configure(format, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE);
            codec.start();
        } catch (Exception e) {
            releaseCodec(codec);
            throw new IllegalStateException("AacEncoder init failed", e);
        }

        mAcc = new short[0];
        mBufferHeadPtsUs = -1L;
        mFormatReported = false;
        mQueue = new ArrayBlockingQueue<>(ENCODE_QUEUE_CAPACITY_FRAMES);
        mDroppedChunks.set(0L);
        mRunning.set(true);
        mLastChunkPtsUs = -1L;
        mLastChunkSamples = 0;
        final MediaCodec workerCodec = codec;
        final BlockingQueue<PcmChunk> workerQueue = mQueue;
        mThread = new Thread(() -> encodeLoop(workerCodec, workerQueue), "AacEncoder");
        try {
            mThread.start();
        } catch (RuntimeException | Error e) {
            mThread = null;
            mQueue = null;
            mRunning.set(false);
            releaseCodec(codec);
            throw new IllegalStateException("AacEncoder thread start failed", e);
        }

        Log.d(TAG, "start: " + config);
    }

    @NonNull
    private static MediaFormat initMediaFormat(@NonNull AudioEncoderConfig config) {
        MediaFormat format = new MediaFormat();
        format.setString(MediaFormat.KEY_MIME, MIME);
        format.setInteger(MediaFormat.KEY_SAMPLE_RATE, config.getAacSampleRate());
        format.setInteger(MediaFormat.KEY_CHANNEL_COUNT, config.getChannelCount());
        format.setInteger(MediaFormat.KEY_BIT_RATE, config.getAacBitRate());
        format.setInteger(MediaFormat.KEY_AAC_PROFILE, MediaCodecInfo.CodecProfileLevel.AACObjectLC);
        format.setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, AAC_FRAME_SAMPLES * 2);
        return format;
    }

    @Override
    public void encode(@NonNull short[] pcm, long ptsUs) {
        if (!mRunning.get()) {
            return; // 已停止/未启动
        }
        BlockingQueue<PcmChunk> queue = mQueue;
        if (queue == null) {
            return;
        }
        PcmChunk chunk = new PcmChunk(pcm, ptsUs);
        if (DropOldestQueue.offer(queue, chunk)) {
            long dropped = mDroppedChunks.incrementAndGet();
            if ((dropped & 0x3FL) == 1) {
                Log.w(TAG, "encode queue full, dropped oldest chunk (total=" + dropped + ")");
            }
        }
    }

    /**
     * 停止并释放资源（幂等）。尾部不足 1024 样本的部分直接丢弃（约 21ms，可忽略）
     */
    @Override
    public synchronized void stop() {
        final boolean wasRunning = mRunning.getAndSet(false);
        Thread thread = mThread;
        if (!wasRunning && thread == null) {
            return;
        }
        if (thread != null) {
            thread.interrupt();
            try {
                thread.join(STOP_JOIN_TIMEOUT_MS);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
        }
        if (thread != null && thread.isAlive()) {
            // 线程仍卡在不可中断的下游回调中：不重置 mAcc/mQueue/mConfig，
            // 避免与旧线程并发；旧线程退出时在 finally 中释放自己的 codec。
            // 在此期间 encode() 会因 mRunning=false 直接丢弃，start() 会拒绝重启。
            Log.w(TAG, "stop: encode thread still alive after " + STOP_JOIN_TIMEOUT_MS + "ms, defer cleanup until it exits");
            return;
        }
        mThread = null;
        mQueue = null;
        mAcc = new short[0];
        mBufferHeadPtsUs = -1L;
        mLastChunkPtsUs = -1L;
        mLastChunkSamples = 0;
        Log.d(TAG, "stop: released");
    }

    private void encodeLoop(@NonNull MediaCodec codec, @NonNull BlockingQueue<PcmChunk> queue) {
        boolean fedAnyFrame = false;
        try {
            while (mRunning.get() || !queue.isEmpty()) {
                PcmChunk chunk = queue.poll(200, TimeUnit.MILLISECONDS);
                if (chunk == null) {
                    // 等待期间也把 codec 已就绪的输出取走，避免输出积压；
                    // 仅在本次会话已喂过帧且仍在运行态时排水，避免空编码器启动/停止阶段吐出 csd
                    if (fedAnyFrame && mRunning.get()) {
                        drainOutputs(codec);
                    }
                    continue;
                }
                accumulate(chunk);
                while (mAcc.length >= AAC_FRAME_SAMPLES) {
                    if (!feedOneFrame(codec)) {
                        // 输入缓冲暂满：先排水再等下一轮，已就绪的输出不积压
                        if (fedAnyFrame) {
                            drainOutputs(codec);
                        }
                        break;
                    }
                    fedAnyFrame = true;
                    drainOutputs(codec);
                }
            }
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
        } catch (Exception e) {
            // 编码线程异常退出：进入停止态拒绝后续入队，清理残留并通知上层
            mRunning.set(false);
            queue.clear();
            mCallback.onError(e);
        } finally {
            releaseCodec(codec);
        }
        Log.d(TAG, "encodeLoop exit");
    }

    private void accumulate(PcmChunk chunk) {
        final int sampleRate = mConfig.getAacSampleRate();
        if (mLastChunkPtsUs >= 0) {
            long expectedPtsUs = mLastChunkPtsUs + (long) mLastChunkSamples * 1_000_000L / sampleRate;
            long driftUs = chunk.ptsUs - expectedPtsUs;
            if (Math.abs(driftUs) > AAC_CHUNK_GAP_THRESHOLD_US) {
                if (mAcc.length > 0) {
                    Log.w(TAG, "input discontinuity, drop " + mAcc.length + " stale samples, drift=" + driftUs + "us");
                }
                mAcc = new short[0];
            }
        }

        if (mAcc.length == 0) {
            mBufferHeadPtsUs = chunk.ptsUs;
        }
        mLastChunkPtsUs = chunk.ptsUs;
        mLastChunkSamples = chunk.pcm.length;

        short[] merged = new short[mAcc.length + chunk.pcm.length];
        System.arraycopy(mAcc, 0, merged, 0, mAcc.length);
        System.arraycopy(chunk.pcm, 0, merged, mAcc.length, chunk.pcm.length);
        mAcc = merged;
    }

    /**
     * 喂入一帧（1024 样本）到编码器
     *
     * @return false 表示输入缓冲暂满，样本保留在累积缓冲
     */
    private boolean feedOneFrame(@NonNull MediaCodec codec) throws MediaCodec.CodecException {
        int index = codec.dequeueInputBuffer(10_000);
        if (index < 0) {
            return false;
        }
        ByteBuffer buffer = codec.getInputBuffer(index);
        if (buffer == null) {
            // 归还已 dequeue 的输入槽（size=0），避免槽位丢失导致后续 dequeueInputBuffer 永久失败
            codec.queueInputBuffer(index, 0, 0, 0L, 0);
            Log.w(TAG, "getInputBuffer returned null, input slot released");
            return false;
        }
        buffer.clear();
        buffer.order(ByteOrder.LITTLE_ENDIAN);
        for (int i = 0; i < AAC_FRAME_SAMPLES; i++) {
            buffer.putShort(mAcc[i]);
        }

        // 输出帧 pts = 该帧首样本的采集时刻（AAC-LC 输入输出样本数 1:1）
        long ptsUs = mBufferHeadPtsUs;
        codec.queueInputBuffer(index, 0, AAC_FRAME_SAMPLES * 2, ptsUs, 0);
        mBufferHeadPtsUs += AAC_FRAME_SAMPLES * 1_000_000L / mConfig.getAacSampleRate();

        short[] rest = new short[mAcc.length - AAC_FRAME_SAMPLES];
        System.arraycopy(mAcc, AAC_FRAME_SAMPLES, rest, 0, rest.length);
        mAcc = rest;
        return true;
    }

    private void drainOutputs(@NonNull MediaCodec codec) {
        while (true) {
            int index = codec.dequeueOutputBuffer(mBufferInfo, 0);
            if (index == MediaCodec.INFO_TRY_AGAIN_LATER) {
                return;
            }
            if (index == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                MediaFormat format = codec.getOutputFormat();
                ByteBuffer csd = format.getByteBuffer("csd-0");
                if (csd != null && !mFormatReported) {
                    byte[] data = new byte[csd.remaining()];
                    csd.get(data);
                    mFormatReported = true;
                    mCallback.onFormatDefined(data);
                }
                continue;
            }
            if (index < 0) {
                return;
            }

            // 少数机型会把 csd-0 作为带 CODEC_CONFIG 标志的输出 buffer 再吐一次（pts=0），
            // 不能当作音频帧回调；若此前还没上报过格式，则用它补报一次
            if ((mBufferInfo.flags & MediaCodec.BUFFER_FLAG_CODEC_CONFIG) != 0) {
                if (!mFormatReported && mBufferInfo.size > 0) {
                    ByteBuffer cfg = codec.getOutputBuffer(index);
                    if (cfg != null) {
                        cfg.position(mBufferInfo.offset);
                        cfg.limit(mBufferInfo.offset + mBufferInfo.size);
                        byte[] data = new byte[mBufferInfo.size];
                        cfg.get(data);
                        mFormatReported = true;
                        mCallback.onFormatDefined(data);
                    }
                }
                codec.releaseOutputBuffer(index, false);
                continue;
            }

            ByteBuffer out = codec.getOutputBuffer(index);
            if (out != null && mBufferInfo.size > 0) {
                out.position(mBufferInfo.offset);
                out.limit(mBufferInfo.offset + mBufferInfo.size);
                byte[] data = new byte[mBufferInfo.size];
                out.get(data);
                mCallback.onEncodedFrame(data, mBufferInfo.presentationTimeUs);
            }
            codec.releaseOutputBuffer(index, false);
        }
    }

    private static void releaseCodec(MediaCodec codec) {
        if (codec == null) {
            return;
        }
        try {
            codec.stop();
        } catch (Exception ignored) {
        }
        try {
            codec.release();
        } catch (Exception ignored) {
        }
    }
}

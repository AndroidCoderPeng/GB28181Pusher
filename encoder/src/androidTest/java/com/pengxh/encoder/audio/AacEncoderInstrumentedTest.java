package com.pengxh.encoder.audio;

import static com.pengxh.encoder.audio.AudioPipelineInstrumentedTest.isThreadAlive;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import androidx.annotation.NonNull;
import androidx.test.ext.junit.runners.AndroidJUnit4;

import org.junit.Test;
import org.junit.runner.RunWith;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.concurrent.atomic.AtomicReference;

@RunWith(AndroidJUnit4.class)
public class AacEncoderInstrumentedTest {
    @Test
    public void encodesFramesWithSingleFormatAnd21333usPtsStep() throws Exception {
        final List<byte[]> frames = Collections.synchronizedList(new ArrayList<>());
        final List<Long> pts = Collections.synchronizedList(new ArrayList<>());
        final AtomicInteger formatCount = new AtomicInteger();
        final AtomicReference<Throwable> error = new AtomicReference<>();

        AacEncoder encoder = new AacEncoder(new EncodedAudioCallback() {
            @Override
            public void onFormatDefined(@NonNull byte[] csd0) {
                assertTrue("csd-0 不应为空", csd0.length > 0);
                formatCount.incrementAndGet();
            }

            @Override
            public void onEncodedFrame(@NonNull byte[] data, long ptsUs) {
                if (formatCount.get() == 0) {
                    error.compareAndSet(null, new AssertionError("onFormatDefined 必须先于首帧"));
                }
                if (data.length == 0) {
                    error.compareAndSet(null, new AssertionError("空编码帧"));
                }
                frames.add(data);
                pts.add(ptsUs);
            }

            @Override
            public void onError(@NonNull Exception e) {
                error.compareAndSet(null, e);
            }
        });

        encoder.start(AudioEncoderConfig.createDefault());
        short[] chunk = new short[960]; // 20ms @ 48k
        long t = 1_000_000L;
        for (int i = 0; i < 50 && frames.size() < 20; i++) {
            encoder.encode(chunk, t);
            t += 20_000L;
            Thread.sleep(20);
        }
        encoder.stop();

        assertNull(String.valueOf(error.get()), error.get());
        assertEquals("csd-0 只应上报一次", 1, formatCount.get());
        assertFalse("应至少编码出 1 帧", frames.isEmpty());
        assertTrue("首帧 pts 不应为 0 等异常值: " + pts.get(0), pts.get(0) >= 1_000_000L);
        for (int i = 1; i < pts.size(); i++) {
            long delta = pts.get(i) - pts.get(i - 1);
            assertTrue("第 " + i + " 帧 pts 间隔异常: " + delta, delta >= 15_000L && delta <= 30_000L);
        }
        assertTrue(pts.size() >= 2);
        double avgDelta = (pts.get(pts.size() - 1) - pts.get(0)) / (double) (pts.size() - 1);
        assertEquals("平均帧间隔应约为 1024/48k", 21_333.0, avgDelta, 1_000.0);
    }

    @Test
    public void repeatedStartStopStressDoesNotThrow() throws Exception {
        for (int i = 0; i < 30; i++) {
            AacEncoder encoder = new AacEncoder(new EncodedAudioCallback() {
                @Override
                public void onFormatDefined(@NonNull byte[] csd0) {
                }

                @Override
                public void onEncodedFrame(@NonNull byte[] data, long ptsUs) {
                }

                @Override
                public void onError(@NonNull Exception e) {
                    throw new AssertionError("unexpected error", e);
                }
            });
            encoder.start(AudioEncoderConfig.createDefault());
            encoder.encode(new short[960], 1_000_000L);
            Thread.sleep(5);
            encoder.stop();
        }
    }

    @Test
    public void stopWhileCallbackBlockedDefersCleanupAndBlocksRestart() throws Exception {
        final AtomicBoolean blockCallback = new AtomicBoolean(true);
        final CountDownLatch entered = new CountDownLatch(1);
        final AtomicReference<Throwable> error = new AtomicReference<>();

        AacEncoder encoder = new AacEncoder(new EncodedAudioCallback() {
            @Override
            public void onFormatDefined(@NonNull byte[] csd0) {
            }

            @Override
            public void onEncodedFrame(@NonNull byte[] data, long ptsUs) {
                if (blockCallback.get()) {
                    entered.countDown();
                    // 忽略中断阻塞 1.5s，超过 stop 的 1s join 超时
                    long end = System.currentTimeMillis() + 1500;
                    while (System.currentTimeMillis() < end) {
                        try {
                            Thread.sleep(50);
                        } catch (InterruptedException ignored) {
                        }
                    }
                }
            }

            @Override
            public void onError(@NonNull Exception e) {
                error.compareAndSet(null, e);
            }
        });

        encoder.start(AudioEncoderConfig.createDefault());
        short[] chunk = new short[960];
        for (int i = 0; i < 30; i++) {
            encoder.encode(chunk, 1_000_000L + i * 20_000L);
            Thread.sleep(10);
        }
        assertTrue("应进入帧回调", entered.await(2, TimeUnit.SECONDS));

        encoder.stop(); // join 超时，旧线程仍存活
        boolean rejected = false;
        try {
            encoder.start(AudioEncoderConfig.createDefault());
        } catch (IllegalStateException expected) {
            rejected = true;
        }
        assertTrue("旧线程存活期间 start 应被拒绝", rejected);

        blockCallback.set(false);
        long deadline = System.currentTimeMillis() + 3000;
        while (isThreadAlive("AacEncoder") && System.currentTimeMillis() < deadline) {
            Thread.sleep(20);
        }
        assertFalse("旧编码线程最终应退出", isThreadAlive("AacEncoder"));

        // 旧线程退出后可正常重启
        encoder.start(AudioEncoderConfig.createDefault());
        encoder.stop();
        assertNull("运行期不应收到错误: " + error.get(), error.get());
    }

    @Test
    public void inputGapResetsAccumulatorAndReanchorsPts() throws Exception {
        final List<Long> pts = Collections.synchronizedList(new ArrayList<>());
        final AtomicInteger formats = new AtomicInteger();
        final AtomicReference<Throwable> error = new AtomicReference<>();

        AacEncoder encoder = new AacEncoder(new EncodedAudioCallback() {
            @Override
            public void onFormatDefined(@NonNull byte[] csd0) {
                formats.incrementAndGet();
            }

            @Override
            public void onEncodedFrame(@NonNull byte[] data, long ptsUs) {
                pts.add(ptsUs);
            }

            @Override
            public void onError(@NonNull Exception e) {
                error.compareAndSet(null, e);
            }
        });
        encoder.start(AudioEncoderConfig.createDefault());

        short[] chunk = new short[960];
        long base = 1_000_000L;
        // 前 12 个 chunk 正常：11520 样本 → 11 帧，累积缓冲残 256 样本
        for (int i = 0; i < 12; i++) {
            encoder.encode(chunk, base + i * 20_000L);
            Thread.sleep(20);
        }
        // 跳过 i=12，制造 40ms 间隔（相对期望 20ms 漂移 20ms）
        for (int i = 13; i < 30; i++) {
            encoder.encode(chunk, base + i * 20_000L);
            Thread.sleep(20);
        }
        encoder.stop();

        assertNull(String.valueOf(error.get()), error.get());
        assertEquals(1, formats.get());
        assertFalse(pts.isEmpty());

        long expectedReanchorPts = base + 13 * 20_000L; // 1,260,000
        boolean reanchored = false;
        long prev = Long.MIN_VALUE;
        for (long p : pts) {
            assertTrue("pts 应严格递增: " + prev + " -> " + p, p > prev);
            prev = p;
            if (p == expectedReanchorPts) {
                reanchored = true;
            }
        }
        assertTrue("gap 后应丢弃残量并重锚定到 chunk13 的 pts=" + expectedReanchorPts + "，实际=" + pts, reanchored);
    }
}

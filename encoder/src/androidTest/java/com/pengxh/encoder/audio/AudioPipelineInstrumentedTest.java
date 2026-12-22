package com.pengxh.encoder.audio;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.Manifest;
import android.app.Activity;
import android.content.Intent;

import androidx.annotation.NonNull;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;
import androidx.test.rule.GrantPermissionRule;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.concurrent.atomic.AtomicInteger;

@RunWith(AndroidJUnit4.class)
public class AudioPipelineInstrumentedTest {
    @Rule
    public GrantPermissionRule permissionRule = GrantPermissionRule.grant(Manifest.permission.RECORD_AUDIO);

    @Test
    public void g711Emits160ByteFramesWith20msPtsSpacing() throws Exception {
        Intent intent = new Intent(ApplicationProvider.getApplicationContext(), TestHostActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        Activity activity = InstrumentationRegistry.getInstrumentation().startActivitySync(intent);

        final List<Long> pts = Collections.synchronizedList(new ArrayList<>());
        final List<Integer> lengths = Collections.synchronizedList(new ArrayList<>());
        final Throwable[] error = new Throwable[1];

        AudioEncoderConfig config = new AudioEncoderConfig.Builder()
                .setCodecType(AudioCodecType.G711U)
                .build();
        AudioPipeline pipeline = new AudioPipeline(activity, config);
        pipeline.setG711Callback(new EncodedAudioCallback() {
            @Override
            public void onFormatDefined(@NonNull byte[] csd0) {
            }

            @Override
            public void onEncodedFrame(@NonNull byte[] data, long ptsUs) {
                lengths.add(data.length);
                pts.add(ptsUs);
            }

            @Override
            public void onError(@NonNull Exception e) {
                error[0] = e;
            }
        });

        pipeline.start();
        long deadline = System.currentTimeMillis() + 3000;
        while (pts.size() < 60 && System.currentTimeMillis() < deadline) {
            Thread.sleep(20);
        }
        pipeline.stop();
        Thread.sleep(100);

        assertNull("采集错误: " + error[0], error[0]);
        assertTrue("应至少收到 50 帧，实际=" + pts.size(), pts.size() >= 50);
        for (int len : lengths) {
            assertEquals("G.711 帧应恒为 160 字节", 160, len);
        }
        for (int i = 1; i < pts.size(); i++) {
            assertEquals("第 " + i + " 帧 pts 间隔应为 20ms", 20_000L, pts.get(i) - pts.get(i - 1));
        }
    }

    @Test
    public void startFailureRollsBackEncodersAndAllowsRetry() throws Exception {
        Intent intent = new Intent(ApplicationProvider.getApplicationContext(), TestHostActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        TestHostActivity activity = (TestHostActivity) InstrumentationRegistry.getInstrumentation().startActivitySync(intent);
        activity.denyRecordPermission = true;

        final List<Long> g711Pts = Collections.synchronizedList(new ArrayList<>());
        final List<Long> aacPts = Collections.synchronizedList(new ArrayList<>());
        final AtomicInteger aacFormats = new AtomicInteger();
        final Throwable[] lastError = new Throwable[1];

        AudioPipeline pipeline = new AudioPipeline(activity, AudioEncoderConfig.createDefault());
        pipeline.setG711Callback(new EncodedAudioCallback() {
            @Override
            public void onFormatDefined(@NonNull byte[] csd0) {
            }

            @Override
            public void onEncodedFrame(@NonNull byte[] data, long ptsUs) {
                g711Pts.add(ptsUs);
            }

            @Override
            public void onError(@NonNull Exception e) {
                lastError[0] = e;
            }
        });
        pipeline.setAacCallback(new EncodedAudioCallback() {
            @Override
            public void onFormatDefined(@NonNull byte[] csd0) {
                aacFormats.incrementAndGet();
            }

            @Override
            public void onEncodedFrame(@NonNull byte[] data, long ptsUs) {
                aacPts.add(ptsUs);
            }

            @Override
            public void onError(@NonNull Exception e) {
                lastError[0] = e;
            }
        });

        boolean threw = false;
        try {
            pipeline.start();
        } catch (SecurityException expected) {
            threw = true;
        }
        assertTrue("缺权限时 start 应抛出 SecurityException", threw);

        // 回滚验证：AAC 线程与编码器不应残留
        assertFalse("start 失败后 AacEncoder 线程泄漏", isThreadAlive("AacEncoder"));
        Thread.sleep(300);
        assertTrue("start 失败后不应有 G.711 回调", g711Pts.isEmpty());
        assertTrue("start 失败后不应有 AAC 回调", aacPts.isEmpty());
        assertEquals("AAC 不应上报格式", 0, aacFormats.get());

        // 权限恢复后可正常重新启动
        activity.denyRecordPermission = false;
        pipeline.start();
        try {
            long deadline = System.currentTimeMillis() + 2000;
            while ((g711Pts.size() < 10 || aacPts.isEmpty()) && System.currentTimeMillis() < deadline) {
                Thread.sleep(20);
            }
        } finally {
            pipeline.stop();
        }
        assertTrue("重启后 G.711 应正常出帧", g711Pts.size() >= 10);
        assertFalse("重启后 AAC 应正常出帧", aacPts.isEmpty());
        assertNull("运行期不应收到错误: " + lastError[0], lastError[0]);
    }

    static boolean isThreadAlive(String name) {
        for (Thread t : Thread.getAllStackTraces().keySet()) {
            if (name.equals(t.getName()) && t.isAlive()) {
                return true;
            }
        }
        return false;
    }

    @Test
    public void noCallbacksAfterStopAndRapidRestartIsClean() throws Exception {
        Intent intent = new Intent(ApplicationProvider.getApplicationContext(), TestHostActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        TestHostActivity activity = (TestHostActivity) InstrumentationRegistry.getInstrumentation().startActivitySync(intent);

        final List<Long> g711Pts = Collections.synchronizedList(new ArrayList<>());
        final List<Long> aacPts = Collections.synchronizedList(new ArrayList<>());
        final Throwable[] lastError = new Throwable[1];

        AudioPipeline pipeline = new AudioPipeline(activity, AudioEncoderConfig.createDefault());
        pipeline.setG711Callback(new EncodedAudioCallback() {
            @Override
            public void onFormatDefined(@NonNull byte[] csd0) {
            }

            @Override
            public void onEncodedFrame(@NonNull byte[] data, long ptsUs) {
                g711Pts.add(ptsUs);
            }

            @Override
            public void onError(@NonNull Exception e) {
                lastError[0] = e;
            }
        });
        pipeline.setAacCallback(new EncodedAudioCallback() {
            @Override
            public void onFormatDefined(@NonNull byte[] csd0) {
            }

            @Override
            public void onEncodedFrame(@NonNull byte[] data, long ptsUs) {
                aacPts.add(ptsUs);
            }

            @Override
            public void onError(@NonNull Exception e) {
                lastError[0] = e;
            }
        });

        for (int cycle = 0; cycle < 10; cycle++) {
            pipeline.start();
            int base = g711Pts.size();
            long deadline = System.currentTimeMillis() + 1500;
            while (g711Pts.size() < base + 3 && System.currentTimeMillis() < deadline) {
                Thread.sleep(10);
            }
            assertTrue("第 " + cycle + " 轮未能正常出帧",
                    g711Pts.size() >= base + 3);

            pipeline.stop();
            int g711AfterStop = g711Pts.size();
            int aacAfterStop = aacPts.size();
            Thread.sleep(100);

            assertEquals("stop 返回后不应再有 G.711 回调 (cycle=" + cycle + ")", g711AfterStop, g711Pts.size());
            assertEquals("stop 返回后不应再有 AAC 回调 (cycle=" + cycle + ")", aacAfterStop, aacPts.size());
            assertFalse("stop 后不应残留 AacEncoder 线程 (cycle=" + cycle + ")", isThreadAlive("AacEncoder"));
        }
        assertNull("运行期不应收到错误: " + lastError[0], lastError[0]);
    }

    @Test
    public void captureErrorStopsPipelineAndAllowsRestart() throws Exception {
        Intent intent = new Intent(ApplicationProvider.getApplicationContext(), TestHostActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        Activity activity = InstrumentationRegistry.getInstrumentation().startActivitySync(intent);

        final List<Long> g711Pts = Collections.synchronizedList(new ArrayList<>());
        final List<Long> aacPts = Collections.synchronizedList(new ArrayList<>());
        final AtomicInteger errors = new AtomicInteger();

        AudioPipeline pipeline = new AudioPipeline(activity, AudioEncoderConfig.createDefault());
        pipeline.setG711Callback(new EncodedAudioCallback() {
            @Override
            public void onFormatDefined(@NonNull byte[] csd0) {
            }

            @Override
            public void onEncodedFrame(@NonNull byte[] data, long ptsUs) {
                g711Pts.add(ptsUs);
            }

            @Override
            public void onError(@NonNull Exception e) {
                errors.incrementAndGet();
            }
        });
        pipeline.setAacCallback(new EncodedAudioCallback() {
            @Override
            public void onFormatDefined(@NonNull byte[] csd0) {
            }

            @Override
            public void onEncodedFrame(@NonNull byte[] data, long ptsUs) {
                aacPts.add(ptsUs);
            }

            @Override
            public void onError(@NonNull Exception e) {
                errors.incrementAndGet();
            }
        });

        pipeline.start();
        try {
            long deadline = System.currentTimeMillis() + 2000;
            while ((g711Pts.size() < 5 || aacPts.isEmpty()) && System.currentTimeMillis() < deadline) {
                Thread.sleep(20);
            }
            assertTrue("启动后应正常出帧", g711Pts.size() >= 5 && !aacPts.isEmpty());

            // 模拟采集线程异常通知：走与 AudioCapture 出错相同的 onError 路径
            pipeline.onError(new IllegalStateException("simulated capture failure"));
            // onError 把 stop post 到主线程，等主线程执行完
            InstrumentationRegistry.getInstrumentation().waitForIdleSync();

            assertEquals("两个分支都应收到一次错误通知", 2, errors.get());
            assertFalse("出错停止后不应残留 AacEncoder 线程", isThreadAlive("AacEncoder"));

            int g711AfterError = g711Pts.size();
            int aacAfterError = aacPts.size();
            Thread.sleep(300);
            assertEquals("错误停止后不应再有 G.711 回调", g711AfterError, g711Pts.size());
            assertEquals("错误停止后不应再有 AAC 回调", aacAfterError, aacPts.size());

            // 管线已真正停止，可重新 start
            pipeline.start();
            int base = g711Pts.size();
            deadline = System.currentTimeMillis() + 2000;
            while (g711Pts.size() < base + 3 && System.currentTimeMillis() < deadline) {
                Thread.sleep(20);
            }
            assertTrue("错误停止后应可重新启动出帧", g711Pts.size() >= base + 3);
            assertEquals("重启后不应多出错误通知", 2, errors.get());
        } finally {
            pipeline.stop();
        }
    }

    @Test
    public void stopWhileCallbackBlockedDefersRecordReleaseAndBlocksRestart() throws Exception {
        Intent intent = new Intent(ApplicationProvider.getApplicationContext(), TestHostActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        Activity activity = InstrumentationRegistry.getInstrumentation().startActivitySync(intent);

        final AtomicBoolean blockCallback = new AtomicBoolean(true);
        final CountDownLatch entered = new CountDownLatch(1);
        final List<Long> g711Pts = Collections.synchronizedList(new ArrayList<>());
        final List<Long> aacPts = Collections.synchronizedList(new ArrayList<>());

        AudioPipeline pipeline = new AudioPipeline(activity, AudioEncoderConfig.createDefault());
        pipeline.setG711Callback(new EncodedAudioCallback() {
            @Override
            public void onFormatDefined(@NonNull byte[] csd0) {
            }

            @Override
            public void onEncodedFrame(@NonNull byte[] data, long ptsUs) {
                g711Pts.add(ptsUs);
                if (blockCallback.get()) {
                    entered.countDown();
                    long deadline = System.currentTimeMillis() + 3000;
                    while (blockCallback.get() && System.currentTimeMillis() < deadline) {
                        try {
                            Thread.sleep(20);
                        } catch (InterruptedException ignored) {
                        }
                    }
                }
            }

            @Override
            public void onError(@NonNull Exception e) {
            }
        });
        pipeline.setAacCallback(new EncodedAudioCallback() {
            @Override
            public void onFormatDefined(@NonNull byte[] csd0) {
            }

            @Override
            public void onEncodedFrame(@NonNull byte[] data, long ptsUs) {
                aacPts.add(ptsUs);
            }

            @Override
            public void onError(@NonNull Exception e) {
            }
        });

        pipeline.start();
        try {
            assertTrue("应进入 G.711 回调", entered.await(2, TimeUnit.SECONDS));

            // 回调阻塞超过 stop 的等待超时，stop 进入延迟释放分支
            pipeline.stop();

            boolean rejected = false;
            try {
                pipeline.start();
            } catch (IllegalStateException expected) {
                rejected = true;
            }
            assertTrue("stop 超时后旧工作线程未退出，start 应被拒绝", rejected);

            int g711AfterStop = g711Pts.size();
            int aacAfterStop = aacPts.size();
            blockCallback.set(false);
            Thread.sleep(300);
            assertEquals("旧回调恢复后不应再产生 G.711 回调", g711AfterStop, g711Pts.size());
            assertEquals("旧回调恢复后不应再产生 AAC 回调", aacAfterStop, aacPts.size());

            boolean restarted = false;
            long deadline = System.currentTimeMillis() + 3000;
            while (System.currentTimeMillis() < deadline) {
                try {
                    pipeline.start();
                    restarted = true;
                    break;
                } catch (IllegalStateException e) {
                    Thread.sleep(20);
                }
            }
            assertTrue("旧工作线程退出后应可重新启动", restarted);

            int base = g711Pts.size();
            deadline = System.currentTimeMillis() + 2000;
            while (g711Pts.size() < base + 3 && System.currentTimeMillis() < deadline) {
                Thread.sleep(20);
            }
            assertTrue("重启后应正常出帧", g711Pts.size() >= base + 3);
        } finally {
            blockCallback.set(false);
            pipeline.stop();
        }
    }
}

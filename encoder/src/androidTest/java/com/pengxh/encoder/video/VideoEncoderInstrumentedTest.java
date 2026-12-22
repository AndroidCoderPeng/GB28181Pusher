package com.pengxh.encoder.video;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;

import android.Manifest;
import android.content.Intent;
import android.hardware.camera2.CameraCharacteristics;
import android.media.MediaFormat;

import androidx.annotation.NonNull;
import androidx.test.core.app.ApplicationProvider;
import androidx.test.ext.junit.runners.AndroidJUnit4;
import androidx.test.platform.app.InstrumentationRegistry;
import androidx.test.rule.GrantPermissionRule;

import org.junit.Rule;
import org.junit.Test;
import org.junit.runner.RunWith;

import java.lang.reflect.Field;
import java.nio.ByteBuffer;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicReference;

@RunWith(AndroidJUnit4.class)
public class VideoEncoderInstrumentedTest {
    @Rule
    public GrantPermissionRule permissionRule = GrantPermissionRule.grant(Manifest.permission.CAMERA);

    @Test
    public void releaseReleasesCodecAndInputSurface() throws Exception {
        Intent intent = new Intent(ApplicationProvider.getApplicationContext(), VideoTestActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        VideoTestActivity activity = (VideoTestActivity) InstrumentationRegistry.getInstrumentation().startActivitySync(intent);

        long deadline = System.currentTimeMillis() + 3000;
        while (!activity.textureView.isAvailable() && System.currentTimeMillis() < deadline) {
            Thread.sleep(20);
        }
        assertTrue("TextureView 应已就绪", activity.textureView.isAvailable());

        final CountDownLatch frameLatch = new CountDownLatch(1);
        final AtomicReference<Exception> error = new AtomicReference<>();
        VideoEncoderConfig config = new VideoEncoderConfig.Builder()
                .setCameraFacing(CameraCharacteristics.LENS_FACING_BACK)
                .setWidth(720)
                .setHeight(1280)
                .setFrameRate(25)
                .setBitrate(2_000_000)
                .setIFrameInterval(1)
                .build();
        VideoEncoder encoder = new VideoEncoder(activity, config, activity.textureView, null, VideoCodecType.H264, new FrameDataCallback() {
            @Override
            public void onFrameEncoded(@NonNull ByteBuffer buffer, int size, long ptsUs, boolean isKeyFrame) {
                frameLatch.countDown();
            }

            @Override
            public void onVideoOutputFormatChanged(@NonNull MediaFormat format) {
            }

            @Override
            public void onEncoderError(@NonNull Exception e) {
                error.compareAndSet(null, e);
            }
        });

        try {
            InstrumentationRegistry.getInstrumentation().runOnMainSync(encoder::start);
            deadline = System.currentTimeMillis() + 5000;
            while (getField(encoder, "mSession") == null && System.currentTimeMillis() < deadline) {
                Thread.sleep(20);
            }
            assertNotNull("相机预览会话应已建立", getField(encoder, "mSession"));

            InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> encoder.setEncodingEnable(true));
            deadline = System.currentTimeMillis() + 5000;
            while (encoder.getEncoderState() != EncoderState.ENCODING && System.currentTimeMillis() < deadline) {
                Thread.sleep(20);
            }
            assertEquals("编码器应进入 ENCODING 状态", EncoderState.ENCODING, encoder.getEncoderState());
            assertTrue("应正常输出编码帧", frameLatch.await(3, TimeUnit.SECONDS));
            assertNull("运行期不应收到编码错误: " + error.get(), error.get());

            Object codecBefore = getField(encoder, "mCodec");
            Object surfaceBefore = getField(encoder, "mCodecSurface");
            assertNotNull("编码前 mCodec 不应为空", codecBefore);
            assertNotNull("编码前 mCodecSurface 不应为空", surfaceBefore);

            InstrumentationRegistry.getInstrumentation().runOnMainSync(encoder::release);

            assertNull("release 后 mCodec 应释放并置空", getField(encoder, "mCodec"));
            assertNull("release 后 mCodecSurface 应释放并置空", getField(encoder, "mCodecSurface"));
        } finally {
            InstrumentationRegistry.getInstrumentation().runOnMainSync(encoder::release);
        }
    }

    @Test
    public void rapidEncodingToggleKeepsStateAndReleasesCodec() throws Exception {
        Intent intent = new Intent(ApplicationProvider.getApplicationContext(), VideoTestActivity.class);
        intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        VideoTestActivity activity = (VideoTestActivity) InstrumentationRegistry.getInstrumentation().startActivitySync(intent);

        long deadline = System.currentTimeMillis() + 3000;
        while (!activity.textureView.isAvailable() && System.currentTimeMillis() < deadline) {
            Thread.sleep(20);
        }
        assertTrue("TextureView 应已就绪", activity.textureView.isAvailable());

        final CountDownLatch frameLatch = new CountDownLatch(1);
        final AtomicReference<Exception> error = new AtomicReference<>();
        VideoEncoderConfig config = new VideoEncoderConfig.Builder()
                .setCameraFacing(CameraCharacteristics.LENS_FACING_BACK)
                .setWidth(720)
                .setHeight(1280)
                .setFrameRate(25)
                .setBitrate(2_000_000)
                .setIFrameInterval(1)
                .build();
        VideoEncoder encoder = new VideoEncoder(activity, config, activity.textureView, null, VideoCodecType.H264, new FrameDataCallback() {
            @Override
            public void onFrameEncoded(@NonNull ByteBuffer buffer, int size, long ptsUs, boolean isKeyFrame) {
                frameLatch.countDown();
            }

            @Override
            public void onVideoOutputFormatChanged(@NonNull MediaFormat format) {
            }

            @Override
            public void onEncoderError(@NonNull Exception e) {
                error.compareAndSet(null, e);
            }
        });

        try {
            InstrumentationRegistry.getInstrumentation().runOnMainSync(encoder::start);
            deadline = System.currentTimeMillis() + 5000;
            while (getField(encoder, "mSession") == null && System.currentTimeMillis() < deadline) {
                Thread.sleep(20);
            }
            assertNotNull("相机预览会话应已建立", getField(encoder, "mSession"));

            InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> {
                for (int i = 0; i < 3; i++) {
                    encoder.setEncodingEnable(true);
                    encoder.setEncodingEnable(false);
                }
                encoder.setEncodingEnable(true);
            });

            deadline = System.currentTimeMillis() + 5000;
            while (encoder.getEncoderState() != EncoderState.ENCODING && System.currentTimeMillis() < deadline) {
                Thread.sleep(20);
            }
            assertEquals("快速启停后最终应进入 ENCODING", EncoderState.ENCODING, encoder.getEncoderState());
            assertTrue("快速启停后应能正常输出编码帧", frameLatch.await(3, TimeUnit.SECONDS));
            assertNull("快速启停过程不应回调错误: " + error.get(), error.get());

            InstrumentationRegistry.getInstrumentation().runOnMainSync(() -> encoder.setEncodingEnable(false));
            deadline = System.currentTimeMillis() + 3000;
            while (encoder.getEncoderState() != EncoderState.IDLE && System.currentTimeMillis() < deadline) {
                Thread.sleep(20);
            }
            assertEquals("停止后应回到 IDLE", EncoderState.IDLE, encoder.getEncoderState());
            assertNull("停止后 mCodec 应已释放", getField(encoder, "mCodec"));
            assertNull("停止后 mCodecSurface 应已释放", getField(encoder, "mCodecSurface"));
            assertNull("停止过程不应回调错误: " + error.get(), error.get());
        } finally {
            InstrumentationRegistry.getInstrumentation().runOnMainSync(encoder::release);
        }
    }

    private static Object getField(VideoEncoder encoder, String name) throws Exception {
        Field field = VideoEncoder.class.getDeclaredField(name);
        field.setAccessible(true);
        return field.get(encoder);
    }
}

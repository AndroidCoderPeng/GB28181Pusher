package com.pengxh.encoder.audio;

import static org.junit.Assert.assertEquals;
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
}

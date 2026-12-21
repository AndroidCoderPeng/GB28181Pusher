package com.pengxh.encoder.audio;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import android.media.AudioFormat;

import org.junit.Assert;
import org.junit.Test;

public class AudioEncoderConfigTest {

    @Test
    public void defaultsAreAsDocumented() {
        AudioEncoderConfig config = AudioEncoderConfig.createDefault();
        assertEquals(48000, config.getSampleRate());
        assertEquals(960, config.getFrameSamples());
        assertEquals(50, config.getFrameRate());
        assertEquals(1, config.getChannelCount());
        assertEquals(48000, config.getAacSampleRate());
        assertEquals(96000, config.getAacBitRate());
        Assert.assertEquals(AudioCodecType.G711U, config.getCodecType());
        assertEquals(AudioFormat.CHANNEL_IN_MONO, config.getChannelConfig());
        assertTrue(config.isG711Enabled());
        assertTrue(config.isAacEnabled());
    }

    @Test
    public void builderOverridesTakeEffect() {
        AudioEncoderConfig config = new AudioEncoderConfig.Builder()
                .setSampleRate(16000)
                .setCodecType(AudioCodecType.G711A)
                .setAacSampleRate(16000)
                .setAacBitRate(64000)
                .setAacEnabled(false)
                .build();
        assertEquals(16000, config.getSampleRate());
        assertEquals(320, config.getFrameSamples());
        assertEquals(AudioCodecType.G711A, config.getCodecType());
        assertEquals(16000, config.getAacSampleRate());
        assertEquals(64000, config.getAacBitRate());
        assertFalse(config.isAacEnabled());
    }
}
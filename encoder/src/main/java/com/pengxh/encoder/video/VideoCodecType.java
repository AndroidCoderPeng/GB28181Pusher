package com.pengxh.encoder.video;

import android.media.MediaFormat;

/**
 * 视频硬编码器类型
 */
public enum VideoCodecType {
    H264(MediaFormat.MIMETYPE_VIDEO_AVC),
    H265(MediaFormat.MIMETYPE_VIDEO_HEVC);

    private final String mMimeType;

    VideoCodecType(String mimeType) {
        mMimeType = mimeType;
    }

    public String getMimeType() {
        return mMimeType;
    }
}

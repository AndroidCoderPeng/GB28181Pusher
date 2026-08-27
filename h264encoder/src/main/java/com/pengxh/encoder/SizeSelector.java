package com.pengxh.encoder;

import android.util.Log;
import android.util.Pair;
import android.util.Size;

public class SizeSelector {
    private static final String TAG = "SizeSelector";

    /**
     * 根据 EncoderConfig 的目标宽高，选择相机最合适的输出尺寸，
     * 并固定预览 Surface 尺寸、同步编码器宽高
     * 返回值 Pair.first = 相机尺寸；Pair.second = 是否需宽高互换（true 时上层应宽高对调）
     */
    public static Pair<Size, Boolean> choosePreviewSize(Size[] sizes, int targetWidth, int targetHeight) {
        float targetRatio = (float) targetWidth / (float) targetHeight;
        Log.d(TAG, "targetSize: [" + targetWidth + ", " + targetHeight + "]" + ", w/h: " + targetRatio + ", h/w: " + (1f / targetRatio));

        // 精确匹配
        Size chosen = null;
        Boolean isReverse = null;
        long minDiff = Long.MAX_VALUE;

        for (Size size : sizes) {
            float sizeRatio = (float) size.getWidth() / (float) size.getHeight();
            boolean candidateReverse;
            float effectiveRatio;

            if (Math.abs(sizeRatio - targetRatio) <= 0.1f) {
                // 方向一致（比例直接匹配）
                candidateReverse = false;
                effectiveRatio = sizeRatio;
            } else if (Math.abs(1f / sizeRatio - targetRatio) <= 0.1f) {
                // 方向相反（宽高互换后匹配）
                candidateReverse = true;
                effectiveRatio = 1f / sizeRatio;
            } else {
                continue; // 比例不匹配
            }

            long areaDiff = Math.abs((long) size.getWidth() * size.getHeight() - (long) targetWidth * targetHeight);
            Log.d(TAG, "size: [" + size.getWidth() + "x" + size.getHeight() + "], effectiveRatio: " + effectiveRatio + ", isReverse: " + candidateReverse + ", areaDiff: " + areaDiff);

            if (areaDiff < minDiff) {
                minDiff = areaDiff;
                chosen = size;
                isReverse = candidateReverse;
            }
        }

        // 兜底：无任何比例匹配时，选面积最接近且尽量保持方向一致的
        if (chosen == null) {
            long targetArea = (long) targetWidth * targetHeight;
            long forwardMinDiff = Long.MAX_VALUE;
            long reverseMinDiff = Long.MAX_VALUE;
            Size forwardChosen = null;
            Size reverseChosen = null;

            for (Size size : sizes) {
                long diff = Math.abs((long) size.getWidth() * size.getHeight() - targetArea);
                boolean sameDirection =
                        (targetWidth > targetHeight) == (size.getWidth() > size.getHeight());
                if (sameDirection) {
                    if (diff < forwardMinDiff) {
                        forwardMinDiff = diff;
                        forwardChosen = size;
                    }
                } else {
                    if (diff < reverseMinDiff) {
                        reverseMinDiff = diff;
                        reverseChosen = size;
                    }
                }
            }

            if (forwardChosen != null) {
                chosen = forwardChosen;
                isReverse = false;
            } else {
                chosen = reverseChosen;
                isReverse = true;
            }
        }

        assert chosen != null;
        Log.d(TAG, "Capture size chosen: " + chosen.getWidth() + "x" + chosen.getHeight() + ", isReverse: " + isReverse);
        return Pair.create(chosen, isReverse);
    }
}

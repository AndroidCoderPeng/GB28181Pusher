package com.pengxh.encoder.audio;

import androidx.annotation.NonNull;

import java.util.concurrent.BlockingQueue;

/**
 * 实时音频队列辅助：有界队列满时丢弃最旧元素并投递最新元素（drop-oldest），
 * 保证端到端延迟有界且始终保留最新采集/编码的数据。
 */
public final class DropOldestQueue {
    private DropOldestQueue() {
    }

    /**
     * @return true 表示队列原本已满，发生了丢弃最旧元素的动作
     */
    public static <T> boolean offer(@NonNull BlockingQueue<T> queue, @NonNull T item) {
        if (queue.offer(item)) {
            return false;
        }
        queue.poll(); // 丢弃队头最旧元素
        if (!queue.offer(item)) {
            throw new IllegalStateException("Failed to enqueue item after dropping oldest");
        }
        return true;
    }
}

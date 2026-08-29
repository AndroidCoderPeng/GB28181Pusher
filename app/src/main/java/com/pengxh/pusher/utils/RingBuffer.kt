package com.pengxh.pusher.utils

import java.util.concurrent.atomic.AtomicLong

/**
 * 单生产者单消费者（SPSC）无锁环形缓冲。
 * 写满时丢弃最旧数据，保证实时性。
 */
class RingBuffer<T : Any>(private val capacity: Int) {

    private val buffer = arrayOfNulls<Any?>(capacity)

    // 下一个待读位置的序列号
    private val readSeq = AtomicLong(0)

    // 下一个待写位置的序列号
    private val writeSeq = AtomicLong(0)

    /**
     * 写入一个元素。写满时丢弃最旧元素（推进读序列），保证始终能写入最新数据。
     */
    fun offer(value: T) {
        val w = writeSeq.get()
        val r = readSeq.get()

        if (w - r >= capacity) {
            // 满：丢弃最旧，把读序列推进到「只剩 capacity - 1 个待消费」
            // CAS 循环，避免和消费者的读操作竞争时丢错位置
            var cur = readSeq.get()
            while (true) {
                val target = writeSeq.get() - (capacity - 1)
                if (target <= cur) break
                if (readSeq.compareAndSet(cur, target)) break
                cur = readSeq.get()
            }
        }

        buffer[(w % capacity).toInt()] = value
        writeSeq.lazySet(w + 1)
    }

    /**
     * 读取一个元素。缓冲为空时返回 null。
     */
    @Suppress("UNCHECKED_CAST")
    fun poll(): T? {
        val r = readSeq.get()
        if (r >= writeSeq.get()) {
            return null
        }

        val idx = (r % capacity).toInt()
        val v = buffer[idx] as T?
        buffer[idx] = null
        readSeq.lazySet(r + 1)
        return v
    }

    /**
     * 当前待消费元素个数
     * */
    val size: Int
        get() = (writeSeq.get() - readSeq.get()).coerceAtLeast(0).toInt()

    val isEmpty: Boolean
        get() = readSeq.get() >= writeSeq.get()

    /**
     * 清空：把读序列推进到写序列位置
     * */
    fun clear() {
        readSeq.set(writeSeq.get())
    }
}
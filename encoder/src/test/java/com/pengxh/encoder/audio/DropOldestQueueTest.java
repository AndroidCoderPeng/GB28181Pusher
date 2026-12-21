package com.pengxh.encoder.audio;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import org.junit.Test;

import java.util.concurrent.ArrayBlockingQueue;

public class DropOldestQueueTest {
    @Test
    public void fullQueueDropsOldestAndKeepsNewest() {
        ArrayBlockingQueue<Integer> q = new ArrayBlockingQueue<>(5);
        for (int i = 1; i <= 5; i++) {
            assertFalse("未满不应丢弃", DropOldestQueue.offer(q, i));
        }
        assertTrue("满队应丢弃最旧", DropOldestQueue.offer(q, 6));
        assertEquals(5, q.size());
        assertArrayEquals(new Integer[]{2, 3, 4, 5, 6}, q.toArray(new Integer[0]));
    }

    @Test
    public void singleSlotAlwaysKeepsLatest() {
        ArrayBlockingQueue<String> q = new ArrayBlockingQueue<>(1);
        assertFalse(DropOldestQueue.offer(q, "a"));
        assertTrue(DropOldestQueue.offer(q, "b"));
        assertEquals(1, q.size());
        assertEquals("b", q.peek());
    }
}

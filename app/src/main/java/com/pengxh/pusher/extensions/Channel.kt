package com.pengxh.pusher.extensions

import kotlinx.coroutines.channels.Channel

fun <T> Channel<T>.clear() {
    while (this.tryReceive().isSuccess) {
        // tryReceive每次移除一个元素，所以需要循环的移除元素
    }
}
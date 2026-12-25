package com.pengxh.media

import androidx.test.ext.junit.runners.AndroidJUnit4
import com.pengxh.media.sip.SipEventCallback
import com.pengxh.media.sip.SipParameter
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import java.nio.ByteBuffer
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicInteger

/**
 * JNI 门面在真机上的冒烟测试：验证 Java -> native 调用链不会崩溃，且异常参数能被正确上报。
 *
 * 注意：这些用例不依赖真实的 SIP 平台，参数一律使用非法值触发 native 侧参数校验失败
 * （init/nativeInit 阶段即被拒绝并上报 3005），因此不会向外部平台发起注册请求。
 */
@RunWith(AndroidJUnit4::class)
class GB28181PusherInstrumentedTest {

    /** 收集回调事件，便于断言 */
    private class RecordingCallback : SipEventCallback {
        val eventCodes = mutableListOf<Int>()
        val latch = CountDownLatch(1)

        override fun onEventReceived(code: Int, content: String?) {
            synchronized(eventCodes) { eventCodes.add(code) }
            latch.countDown()
        }

        override fun onAudioReceived(pcm: ShortArray) = Unit

        override fun onRawAudioReceived(g711: ByteArray, type: Int) = Unit
    }

    /** 构造一个必定校验失败的参数（serverPort 非法），native 侧会回报 3005 */
    private fun invalidParameter() = SipParameter(
        localHost = "127.0.0.1",
        serverHost = "127.0.0.1",
        serverPort = 0,
        serverCode = "",
        serverDomain = "",
        deviceCode = "",
        deviceName = "",
        password = "",
        longitude = 0.0,
        latitude = 0.0
    )

    /** 构造一个 AnnexB 帧：SPS + PPS + IDR */
    private fun annexBFrame(): ByteArray = byteArrayOf(
        0x00, 0x00, 0x00, 0x01, 0x67, 0x42, 0xE0.toByte(), 0x0A,
        0x00, 0x00, 0x00, 0x01, 0x68, 0xCE.toByte(), 0x3C, 0x80.toByte(),
        0x00, 0x00, 0x00, 0x01, 0x65, 0x88.toByte(), 0x84.toByte(), 0x00,
        0x00, 0x00, 0x01, 0x41, 0x9A.toByte(), 0x00
    )

    @Test
    fun registerFailureIsReportedThroughCallback() {
        val callback = RecordingCallback()
        // 参数解析提前到 init/nativeInit：非法参数在此被拒绝并上报 3005，不会构造 SipManager
        GB28181Pusher.init(invalidParameter(), callback)

        assertTrue(
            "参数校验失败时应通过回调上报错误，而不是崩溃或静默",
            callback.latch.await(10, TimeUnit.SECONDS)
        )
        synchronized(callback.eventCodes) {
            // 3005=配置参数无效；保留 3001（SIP上下文创建失败，如监听端口被占用）作为兜底
            assertTrue(
                "应上报注册失败错误码(3001/3005)，实际=${callback.eventCodes}",
                callback.eventCodes.any { it == 3001 || it == 3005 }
            )
        }

        GB28181Pusher.unregister()
    }

    @Test
    fun registerWithoutInitIsSafe() {
        // 未 init 或 init 失败时调用 register()：native 侧应安全返回，不崩溃、不回调
        GB28181Pusher.register()
    }

    @Test
    fun pushVideoFramesDoNotCrash() {
        GB28181Pusher.setVideoCodec("H264")
        GB28181Pusher.setVideoParameterSets(
            byteArrayOf(0x67, 0x42, 0xE0.toByte(), 0x0A),
            byteArrayOf(0x68, 0xCE.toByte(), 0x3C, 0x80.toByte())
        )

        // AnnexB 与 AVCC 两种格式都要能安全处理
        GB28181Pusher.pushVideoFrameBytes(annexBFrame(), 0L)
        GB28181Pusher.pushVideoFrameBytes(
            byteArrayOf(0x00, 0x00, 0x00, 0x04, 0x65, 0x88.toByte(), 0x84.toByte(), 0x00),
            33_000L
        )

        val direct = ByteBuffer.allocateDirect(1024)
        direct.put(annexBFrame())
        direct.position(0)
        GB28181Pusher.pushVideoFrameBuffer(direct, 30, 66_000L)
    }

    @Test
    fun pushVideoFrameBufferRejectsInvalidSize() {
        val direct = ByteBuffer.allocateDirect(64)
        // size 为 0、负数、超出容量的数据都必须被安全丢弃，不能崩溃或越界读
        GB28181Pusher.pushVideoFrameBuffer(direct, 0, 0L)
        GB28181Pusher.pushVideoFrameBuffer(direct, -1, 0L)
        GB28181Pusher.pushVideoFrameBuffer(direct, 4096, 0L)
        GB28181Pusher.pushVideoFrameBuffer(direct, 64, 0L)
    }

    @Test
    fun pushAudioFramesDoNotCrash() {
        GB28181Pusher.pushAudioOriginalFrame(ShortArray(160), 0L)
        GB28181Pusher.pushAudioEncodedFrame(ByteArray(160), 20_000L)
        GB28181Pusher.setAudioOutput(false)
        GB28181Pusher.setAudioOutput(true)
    }

    @Test
    fun repeatedRegisterAndUnregisterDoNotCrash() {
        val callback = RecordingCallback()
        val iterations = 20
        for (i in 0 until iterations) {
            // 非法参数在 init 阶段即被拒绝；register() 在未初始化时安全返回
            GB28181Pusher.init(invalidParameter(), callback)
            GB28181Pusher.register()
            GB28181Pusher.unregister()
        }
        assertTrue("重复注册注销不应崩溃", callback.eventCodes.isNotEmpty())
    }

    @Test
    fun unregisterAndShutdownAreIdempotent() {
        val callback = RecordingCallback()
        GB28181Pusher.init(invalidParameter(), callback)
        repeat(3) {
            GB28181Pusher.unregister()
            GB28181Pusher.shutdown()
        }
    }

    @Test
    fun releaseMuxerIsSafe() {
        GB28181Pusher.releaseMuxer()
        GB28181Pusher.releaseMuxer()
    }

    companion object {
        private val registered = AtomicInteger(0)

        init {
            // 记录用例数量，便于在测试报告中确认实际执行的用例数
            registered.incrementAndGet()
        }
    }
}

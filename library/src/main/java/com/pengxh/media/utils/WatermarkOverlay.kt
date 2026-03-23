package com.pengxh.media.utils

import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.PorterDuff
import android.graphics.Typeface
import androidx.core.graphics.createBitmap
import com.pengxh.media.GB28181Pusher

class WatermarkOverlay(private val width: Int, private val height: Int) {
    private val textPaint = Paint().apply {
        color = Color.WHITE
        textSize = 30f
        isAntiAlias = true
        typeface = Typeface.DEFAULT_BOLD
    }

    private val watermarkBitmap = createBitmap(width, height)
    private val textCanvas by lazy { Canvas(watermarkBitmap) }

    // 添加缓存控制
    private var lastUpdateTime = 0L
    private var lastCompany = ""
    private var lastTime = ""
    private var lastLocation = ""
    private val updateInterval = 200  // 200ms

    fun addWatermark(
        input: ByteArray,
        company: String,
        time: String,
        location: String,
        output: ByteArray
    ) {
        val now = System.currentTimeMillis()

        // 判断是否需要重绘
        val needRedraw = now - lastUpdateTime >= updateInterval ||
                company != lastCompany ||
                time != lastTime ||
                location != lastLocation

        if (needRedraw) {
            textCanvas.drawColor(Color.TRANSPARENT, PorterDuff.Mode.CLEAR)

            // 绘制文字（多行）
            val lines = listOf(company, time, location)
            var y = 50f

            lines.forEach { text ->
                textCanvas.drawText(text, 20f, y, textPaint)
                y += 45f
            }

            lastUpdateTime = now
            lastCompany = company
            lastTime = time
            lastLocation = location
        }
        GB28181Pusher.addOverlay(input, width, height, watermarkBitmap, 0, 0, output)
    }

    fun release() {
        watermarkBitmap.recycle()
    }
}
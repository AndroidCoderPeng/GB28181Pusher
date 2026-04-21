package com.pengxh.pusher.extensions

import android.hardware.Camera
import android.util.Log
import kotlin.math.abs

private val kTag = "ListExtensions"

@Suppress("DEPRECATION")
fun List<Camera.Size>.chooseOptimalSize(width: Int, height: Int): Camera.Size {
    if (height == 0) {
        throw IllegalArgumentException("Height cannot be zero")
    }

    val widthHeight = width.toDouble() / height.toDouble()
    val heightWidth = if (widthHeight > 1) widthHeight else 1.0 / widthHeight
    Log.d(kTag, "targetSize: [$width, $height], w/h: $widthHeight, h/w: $heightWidth")

    var optimalSize: Camera.Size? = null
    var minDiff = Double.MAX_VALUE

    // 遍历所有支持的尺寸，找到最匹配的
    forEach {
        val sizeRatio = it.width.toDouble() / it.height.toDouble()
        val adjustedRatio = if (sizeRatio > 1) sizeRatio else 1.0 / sizeRatio
        Log.d(kTag, "size: [${it.width}, ${it.height}], w/h: $sizeRatio, h/w: $adjustedRatio")

        // 如果宽高能满足要求，则返回该尺寸
        if (it.width == width && it.height == height || it.width == height && it.height == width) {
            optimalSize = it
            return@forEach
        }

        if (abs(adjustedRatio - heightWidth) < minDiff) {
            optimalSize = it
            minDiff = abs(adjustedRatio - heightWidth)
        }
    }
    val result = optimalSize ?: this[0]
    Log.d(kTag, "optimalSize: [${result.width}, ${result.height}]")
    return result
}

fun List<Byte>.formatHexString(): String {
    return joinToString(" ") { byte -> "%02X".format(byte) }
}
package com.pengxh.encoder.internal

import android.media.MediaCodec

/**
 * AnnexB 转换器：将 AVCC 格式的单帧数据拆分成多个 Annex B NALU
 */
class AnnexBConverter {
    fun toAnnexB(avcc: ByteArray, info: MediaCodec.BufferInfo): List<NALU> {
        val nalUnits = mutableListOf<NALU>()
        var offset = info.offset
        val limit = info.offset + info.size

        while (offset + 4 <= limit) {
            // 大端读取 4 字节长度
            val nalLength = ((avcc[offset].toInt() and 0xFF) shl 24) or
                    ((avcc[offset + 1].toInt() and 0xFF) shl 16) or
                    ((avcc[offset + 2].toInt() and 0xFF) shl 8) or
                    (avcc[offset + 3].toInt() and 0xFF)
            offset += 4

            if (nalLength == 0 || offset + nalLength > limit) {
                break
            }

            val nalType = avcc[offset].toInt() and 0x1F

            // 起始码：SPS(7), PPS(8), IDR(5) 用 4 字节，其余用 3 字节
            val startCode = if (nalType in intArrayOf(5, 7, 8)) {
                byteArrayOf(0, 0, 0, 1)
            } else {
                byteArrayOf(0, 0, 1)
            }

            val naluBytes = ByteArray(startCode.size + nalLength)
            System.arraycopy(startCode, 0, naluBytes, 0, startCode.size)
            System.arraycopy(avcc, offset, naluBytes, startCode.size, nalLength)

            nalUnits.add(NALU(naluBytes, nalType))
            offset += nalLength
        }
        return nalUnits
    }
}
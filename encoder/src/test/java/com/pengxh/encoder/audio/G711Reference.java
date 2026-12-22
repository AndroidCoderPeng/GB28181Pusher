package com.pengxh.encoder.audio;

/**
 * ITU-T G.711 标准解码参考实现（与 native 的 ulaw/alaw_decode_table 等价）
 */
public class G711Reference {
    private G711Reference() {
    }

    static int ulawDecode(int code) {
        int u = (~code) & 0xFF;
        int exp = (u >> 4) & 0x07;
        int mant = u & 0x0F;
        int mag = ((2 * mant + 33) << exp) - 33;
        return ((u & 0x80) != 0 ? -mag : mag) * 4;
    }

    static int alawDecode(int code) {
        int a = code ^ 0x55;
        int exp = (a >> 4) & 0x07;
        int mant = a & 0x0F;
        int t;
        if (exp == 0) {
            t = (mant << 4) + 8;
        } else if (exp == 1) {
            t = (mant << 4) + 0x108;
        } else {
            t = (mant << 4) + 0x108;
            t <<= (exp - 1);
        }
        return ((a & 0x80) != 0 ? t : -t);
    }
}

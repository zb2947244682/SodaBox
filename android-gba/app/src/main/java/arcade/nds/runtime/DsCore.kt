package com.jdjy.litebox

internal object DsCore {
    init { System.loadLibrary("litends") }
    external fun open(fd: Int, size: Long, save: ByteArray, gba: ByteArray? = null, gbaSave: ByteArray? = null): Long
    external fun frame(handle: Long, keys: Int, touch: Int, speed: Int, pixels: IntArray, pcm: ShortArray): Int
    external fun dump(handle: Long, state: Boolean): ByteArray?
    external fun restore(handle: Long, data: ByteArray?): Boolean
    external fun close(handle: Long)
}

internal object Engine {
    init { System.loadLibrary("litends") }
    external fun yuv(
        pixels: IntArray, width: Int, height: Int,
        y: java.nio.ByteBuffer, yr: Int, ys: Int,
        u: java.nio.ByteBuffer, ur: Int, us: Int,
        v: java.nio.ByteBuffer, vr: Int, vs: Int,
    ): Boolean
}

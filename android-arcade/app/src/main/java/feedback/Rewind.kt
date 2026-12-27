package com.jdjy.feedback

import java.util.zip.Deflater
import java.util.zip.Inflater
import kotlinx.coroutines.*

internal data class RewindPoint(val frame: Long, val picture: IntArray, val data: ByteArray, val length: Int) {
    val cost get() = data.size + picture.size * 4

    fun unpack(): ByteArray {
        val stream = Inflater()
        try {
            stream.setInput(data)
            val state = ByteArray(length)
            check(stream.inflate(state) == length && stream.finished()) { "倒带数据不完整" }
            return state
        } finally { stream.end() }
    }
}

internal fun compressPoint(frame: Long, picture: IntArray, state: ByteArray): RewindPoint {
    val stream = Deflater(Deflater.BEST_SPEED)
    try {
        stream.setInput(state)
        stream.finish()
        val output = ByteArray(state.size + state.size / 100 + 128)
        val used = stream.deflate(output)
        check(stream.finished())
        return RewindPoint(frame, picture, output.copyOf(used), state.size)
    } finally { stream.end() }
}

// One compression job maximum. Late results from a discarded timeline are ignored.
internal class Rewind(private val budget: Int = minOf(24 shl 20, (Runtime.getRuntime().maxMemory()/8).toInt())) {
    private val points = ArrayDeque<RewindPoint>()
    private var bytes = 0
    private var epoch = 0L
    private var running = false
    @Volatile var frame = 0L
        private set

    @Synchronized fun list() = points.toList()

    @Synchronized fun clear() {
        epoch++
        points.clear()
        frame = 0
        bytes = 0
    }

    @Synchronized fun branch(point: RewindPoint) {
        epoch++
        frame = point.frame
        while (points.isNotEmpty() && points.last().frame > frame) bytes -= points.removeLast().cost
    }

    @Synchronized internal fun append(point: RewindPoint) {
        points.addLast(point)
        bytes += point.cost
        while (points.isNotEmpty() && (bytes > budget || point.frame - points.first().frame >= 7200))
            bytes -= points.removeFirst().cost
    }

    fun tick(scope: CoroutineScope, pixels: IntArray, dump: () -> ByteArray?) {
        val stamp = ++frame
        if (stamp != 1L && stamp % 30 != 0L) return
        val generation = synchronized(this) {
            if (running) return
            epoch
        }
        val state = dump() ?: return
        val picture = if(pixels.size==256*384) IntArray(128*192){pixels[it/128*512+(it%128)*2]} else IntArray(120*80) { pixels[it / 120 * 480 + (it % 120) * 2] }
        synchronized(this) { running = true }
        scope.launch(Dispatchers.Default) {
            val result = runCatching { compressPoint(stamp, picture, state) }.getOrNull()
            synchronized(this@Rewind) {
                running = false
                if (epoch == generation && result != null) append(result)
            }
        }
    }
}

package com.jdjy.stream

import android.graphics.Bitmap
import android.os.SystemClock
import java.io.*
import java.net.Socket
import java.util.concurrent.*
import java.util.concurrent.atomic.*
import kotlin.concurrent.thread

internal const val FRAME = 1
internal const val SOUND = 2
internal const val MAX_JPEG = 2_000_000
internal data class Controls(val keys:Int=0, val touch:Int=-1, val x:Float=0f, val y:Float=0f,
                             val rx:Float=0f, val ry:Float=0f)

internal class GameLink(private val socket:Socket, private val ended:()->Unit) : Closeable {
    private val closed = AtomicBoolean()
    private val free = AtomicBoolean(true)
    private val pool = Executors.newSingleThreadExecutor()
    private val images = ArrayBlockingQueue<ByteArray>(1)
    private val sound = ArrayBlockingQueue<ByteArray>(8)
    private val wake = Semaphore(0)
    private var lastFrame = 0L
    private val sent = AtomicInteger()
    private val decoded = AtomicInteger()
    @Volatile private var quality = 90
    private var bitmap:Bitmap? = null
    private val pending = AtomicInteger()
    @Volatile private var input = Controls()
    @Volatile private var received = SystemClock.elapsedRealtime()
    @Volatile private var flushed = received
    val controls get() = if (SystemClock.elapsedRealtime()-received < 600) input else Controls()
    fun buttons():Int {
        val edge = pending.getAndSet(0)
        return if (SystemClock.elapsedRealtime()-received < 600) input.keys or edge else 0
    }

    fun start() {
        socket.soTimeout = 3500
        thread(name="Game controls",isDaemon=true) {
            try {
                val stream = DataInputStream(socket.inputStream.buffered())
                fun axis() = stream.readShort().toInt().coerceIn(-32767,32767)/32767f
                while (!closed.get()) {
                    val next = Controls(stream.readUnsignedShort(), stream.readInt().takeIf { it in 0 until 256*192 } ?: -1,
                        axis(),axis(),axis(),axis())
                    val ack = stream.readInt()
                    check(ack in decoded.get()..sent.get())
                    if (decoded.getAndSet(ack)!=ack && images.isNotEmpty()) wake.release()
                    val edge = next.keys and input.keys.inv()
                    pending.getAndUpdate { it or edge }
                    input = next
                    received = SystemClock.elapsedRealtime()
                    if (received-flushed>5000) break
                }
            } catch (_:Exception) {} finally { close() }
        }
        thread(name="Game packets",isDaemon=true) {
            try {
                val out = DataOutputStream(BufferedOutputStream(socket.outputStream,32768))
                fun packet(type:Int,data:ByteArray) {
                    out.writeByte(type); out.writeInt(data.size); out.write(data)
                }
                while (!closed.get()) {
                    if (!wake.tryAcquire(500,TimeUnit.MILLISECONDS)) out.writeByte(0)
                    wake.drainPermits()
                    repeat(8) { sound.poll()?.let { packet(SOUND,it) } }
                    // Don't allow TCP buffering to turn a slow link into seconds of input lag.
                    if (sent.get()-decoded.get()<2) images.poll()?.let {
                        sent.incrementAndGet()
                        val start=SystemClock.elapsedRealtime()
                        packet(FRAME,it)
                        out.flush()
                        val elapsed=SystemClock.elapsedRealtime()-start
                        quality=when {
                            elapsed>24 -> maxOf(64,quality-5)
                            elapsed<8 -> minOf(90,quality+1)
                            else -> quality
                        }
                    }
                    out.flush()
                    flushed = SystemClock.elapsedRealtime()
                }
            } catch (_:Exception) {} finally { close() }
        }
    }

    fun audio(samples:ShortArray, count:Int) {
        if (count <= 0 || count>samples.size || closed.get()) return
        val bytes = ByteArray(count*2)
        java.nio.ByteBuffer.wrap(bytes).order(java.nio.ByteOrder.LITTLE_ENDIAN).asShortBuffer().put(samples,0,count)
        if (!sound.offer(bytes)) { sound.poll(); sound.offer(bytes) }
        wake.release()
    }

    fun wantsFrame() = !closed.get() && free.get() && sent.get()-decoded.get()<2 &&
        SystemClock.elapsedRealtime()-lastFrame >= 15

    fun video(pixels:IntArray,w:Int,h:Int) {
        if (!wantsFrame()) return
        val frame = bitmap?.takeIf { it.width==w && it.height==h }
            ?: Bitmap.createBitmap(w,h,Bitmap.Config.ARGB_8888).also { bitmap=it }
        encode(frame) { frame.setPixels(pixels,0,w,0,0,w,h) }
    }

    fun encode(frame:Bitmap, copy:()->Unit) {
        if (!wantsFrame() || !free.compareAndSet(true,false)) return
        lastFrame = SystemClock.elapsedRealtime()
        try {
            copy()
            pool.execute {
                try {
                    val bytes = ByteArrayOutputStream(32768)
                    if (frame.compress(Bitmap.CompressFormat.JPEG,if(frame.width<=256) minOf(96,quality+6) else quality,bytes) && bytes.size() in 1..MAX_JPEG) {
                        images.poll()
                        images.offer(bytes.toByteArray())
                        wake.release()
                    }
                } finally { free.set(true) }
            }
        } catch (_:RejectedExecutionException) { free.set(true) }
    }

    override fun close() {
        if (!closed.compareAndSet(false,true)) return
        pool.shutdownNow()
        wake.release()
        thread(isDaemon=true) { runCatching { socket.close() } }
        ended()
    }
}

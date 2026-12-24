package com.jdjy.flashcast.core

import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.ArrayList
import java.util.HashMap

/**
 * 轻量 UDP 传输协议，与 PC 版 core/protocol.py 逐字节兼容。
 *
 * 每个 UDP 数据报:
 *   [4B magic 'FCS1'][1B type][4B frame_id][2B frag_index][2B frag_count][payload]
 * 全部大端序。接收端按 frame_id 重组，整帧丢片即丢弃（低延迟优先，关键帧间隔 1s 快速恢复）。
 */
object Protocol {
    const val MAGIC: String = "FCS1"
    const val HEADER_SIZE: Int = 13
    const val MTU: Int = 1200

    const val TYPE_KEYFRAME: Int = 0
    const val TYPE_VIDEO: Int = 1
    const val TYPE_AUDIO: Int = 2
    const val TYPE_CONTROL: Int = 3
    const val TYPE_PCM = 4
    const val PCM_BYTES = 960 // 48 kHz × 5 ms × 2 声道 × 2 字节

    private val MAGIC_BYTES = MAGIC.toByteArray(Charsets.US_ASCII)

    /** 每个分片可携带的最大载荷 */
    val PAYLOAD_PER_FRAGMENT: Int
        get() = MTU - HEADER_SIZE

    /** 帧头解析结果 */
    data class Header(
        val type: Int,
        val frameId: Int,
        val index: Int,
        val count: Int,
    )

    /** 重组完成的一帧 */
    data class Frame(
        val type: Int,
        val frameId: Int,
        val data: ByteArray,
    ) {
        override fun equals(other: Any?): Boolean =
            other is Frame && other.type == type && other.frameId == frameId && other.data.contentEquals(data)

        override fun hashCode(): Int = 31 * type + frameId
    }

    private fun packHeader(type: Int, frameId: Int, index: Int, count: Int): ByteBuffer {
        val buf = ByteBuffer.allocate(HEADER_SIZE).order(ByteOrder.BIG_ENDIAN)
        buf.put(MAGIC_BYTES)
        buf.put(type.toByte())
        buf.putInt(frameId)
        buf.putShort(index.toShort())
        buf.putShort(count.toShort())
        buf.flip()
        return buf
    }

    /** 把一帧拆成若干 UDP 数据报。空帧也会产生一个仅含头的分片，与 PC 版行为一致。 */
    fun makeFragments(payload: ByteArray, frameId: Int, type: Int, mtu: Int = MTU): List<ByteArray> {
        val capacity = mtu - HEADER_SIZE
        require(capacity > 0) { "mtu too small" }
        if (payload.isEmpty()) {
            return listOf(packHeader(type, frameId, 0, 1).array())
        }
        val count = (payload.size + capacity - 1) / capacity
        val out = ArrayList<ByteArray>(count)
        var offset = 0
        for (i in 0 until count) {
            val len = minOf(capacity, payload.size - offset)
            val header = packHeader(type, frameId, i, count)
            val packet = ByteArray(HEADER_SIZE + len)
            header.get(packet, 0, HEADER_SIZE)
            System.arraycopy(payload, offset, packet, HEADER_SIZE, len)
            offset += len
            out.add(packet)
        }
        return out
    }

    /** 解析数据报头部；非本协议的包返回 null */
    fun parseHeader(datagram: ByteArray): Header? {
        if (datagram.size < HEADER_SIZE) return null
        if (datagram[0] != MAGIC_BYTES[0] || datagram[1] != MAGIC_BYTES[1] ||
            datagram[2] != MAGIC_BYTES[2] || datagram[3] != MAGIC_BYTES[3]
        ) {
            return null
        }
        val buf = ByteBuffer.wrap(datagram).order(ByteOrder.BIG_ENDIAN)
        buf.position(4)
        val type = buf.get().toInt() and 0xFF
        val frameId = buf.int
        val index = buf.short.toInt() and 0xFFFF
        val count = buf.short.toInt() and 0xFFFF
        return Header(type, frameId, index, count)
    }

    /** 取出数据报中头部之后的载荷 */
    fun payloadOf(datagram: ByteArray): ByteArray {
        val len = datagram.size - HEADER_SIZE
        if (len <= 0) return ByteArray(0)
        return datagram.copyOfRange(HEADER_SIZE, datagram.size)
    }
}

/**
 * 按 frame_id 聚合分片，返回完整帧。规则与 PC 版 FrameReassembler 完全一致。
 *
 * frame_id 回退超过乱序容忍窗口（重组窗口 2 帧）时视为新会话并清空历史。
 * 阈值 3：既容忍 UDP 乱序，又让"5 秒超时前快速重连"的新会话立即恢复。
 */
class FrameReassembler {
    private class Slot(val count: Int, val type: Int) {
        val parts = HashMap<Int, ByteArray>()
    }

    private val frames = HashMap<Int, Slot>()
    private var lastId = 0L

    @Synchronized
    fun feed(header: Protocol.Header, payload: ByteArray): Protocol.Frame? {
        val fid = header.frameId
        if (header.count !in 1..8192 || header.index !in 0 until header.count) return null
        // Windows 的心跳有独立序号。不能让它重置或抢占正在重组的视频帧。
        if (header.type == Protocol.TYPE_CONTROL) {
            return if (header.count == 1 && payload.isEmpty()) Protocol.Frame(header.type, fid, payload) else null
        }
        if (header.type == Protocol.TYPE_PCM) {
            if (header.count != 1 || payload.size != Protocol.PCM_BYTES) return null
        } else if (header.type !in Protocol.TYPE_KEYFRAME..Protocol.TYPE_AUDIO) return null
        if (fid < lastId && lastId - fid > 3 && header.type != Protocol.TYPE_VIDEO) {
            frames.clear()
            lastId = 0
        }
        if (fid <= lastId) return null

        // 即使连续丢片、没有完整帧，也只保留最近三帧。
        if (frames.isNotEmpty()) {
            val newest = maxOf(fid, frames.keys.max())
            if (fid < newest - 2) return null
            frames.keys.removeAll { it < newest - 2 }
        }
        val slot = frames.getOrPut(fid) { Slot(header.count, header.type) }
        if (slot.count != header.count || slot.type != header.type) return null
        slot.parts[header.index] = payload
        if (slot.parts.size < slot.count) return null

        // 帧完整
        frames.remove(fid)
        // 清理过期帧
        frames.keys.removeAll { it <= fid }
        lastId = fid.toLong()

        val data = ByteArray(slot.parts.values.sumOf { it.size })
        var pos = 0
        for (i in 0 until slot.count) {
            val part = slot.parts[i] ?: return null
            System.arraycopy(part, 0, data, pos, part.size)
            pos += part.size
        }
        return Protocol.Frame(slot.type, fid, data)
    }

    /** 新会话开始时重置，否则新连接较小的 frame_id 会被全部丢弃 */
    @Synchronized
    fun reset() {
        frames.clear()
        lastId = 0
    }
}

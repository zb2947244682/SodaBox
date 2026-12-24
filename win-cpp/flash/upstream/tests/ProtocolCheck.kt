// Compile with the Android project's actual Protocol.kt. No SDK or device is required.
import com.jdjy.flashcast.core.Protocol
import com.jdjy.flashcast.core.FrameReassembler
import java.io.File

fun main(args: Array<String>) {
    val reassembler = FrameReassembler()
    val tag = "0123456789abcdef0123456789abcdef".toByteArray()
    val input = File(args[0]).readLines()
    var frames = 0
    File(args[1]).printWriter().use { output ->
        for (line in input) {
            val packet = line.chunked(2).map { it.toInt(16).toByte() }.toByteArray()
            check(packet.takeLast(32).toByteArray().contentEquals(tag))
            val body = packet.copyOf(packet.size - 32)
            val header = checkNotNull(Protocol.parseHeader(body))
            val frame = reassembler.feed(header, Protocol.payloadOf(body)) ?: continue
            if (frame.type == Protocol.TYPE_PCM) check(frame.data.size == 960)
            else check(frame.type == Protocol.TYPE_KEYFRAME && frame.data.size == 8500)
            // Force a different fragment boundary and order on the return path.
            val parts = Protocol.makeFragments(frame.data, frame.frameId, frame.type, 1024)
            for (part in parts.reversed()) {
                output.println((part + tag).joinToString("") { "%02x".format(it) })
            }
            frames++
        }
    }
    check(frames == 2)
    println("Android Protocol.kt accepted both Windows frames")
}

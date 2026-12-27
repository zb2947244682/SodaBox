package com.jdjy.rapidgba

import android.content.ContentResolver
import android.net.Uri
import android.provider.DocumentsContract as Docs
import java.io.DataInputStream
import java.net.InetAddress
import java.net.InetSocketAddress
import java.net.Socket
import java.security.MessageDigest
import kotlinx.coroutines.currentCoroutineContext
import kotlinx.coroutines.ensureActive

private val offerPattern =
    Regex("""litegba://(\d{1,3}(?:\.\d{1,3}){3}):(\d{1,5})/([a-f0-9]{32})/([a-f0-9]{64})(?:/(both|saves)/([a-f0-9]{64}))?""")

internal class ReceiveFailure(val reason: String) : Exception(reason)

internal class RomConflict : Exception()

internal data class RoomInvite(val address: String, val offer: String, val size: Long, val hash: String)

internal fun parseInvite(code: String): RoomInvite? {
    if (code.startsWith(onlineScheme)) {
        val (id, size, hash) = Regex("""([1-9][0-9]{8})[?]size=([0-9]{1,8})&hash=([0-9a-f]{64})""")
            .matchEntire(code.removePrefix(onlineScheme))?.destructured ?: return null
        if (!supportedRomSize(size.toLong())) return null
        return RoomInvite(id, "", size.toLong(), hash)
    }
    if (!code.startsWith("litegba-link://")) return null
    val address = code.removePrefix("litegba-link://").substringBefore('?')
    val parts = address.split(':')
    if (parts.size != 3 || parts[1].toIntOrNull() !in 1..65535 ||
        parts[2].toIntOrNull() !in 100000..999999) return null
    val octets = parts[0].split('.')
    if (octets.size != 4 || octets.any { it.length !in 1..3 || it.toIntOrNull() !in 0..255 }) return null
    if (!InetAddress.getByAddress(octets.map { it.toInt().toByte() }.toByteArray()).isSiteLocalAddress) return null
    if ('?' !in code) return RoomInvite(address, "", 0, "")
    val size = code.substringAfter("?size=", "").substringBefore('&').toLongOrNull() ?: return null
    val offer = code.substringAfter("&offer=", "")
    val fields = offerPattern.matchEntire(offer)?.groupValues ?: return null
    if (!supportedRomSize(size) || fields[1] != parts[0] || fields[5] == "saves") return null
    return RoomInvite(address, offer, size, fields[4])
}

internal suspend fun findRoomGame(resolver: ContentResolver, games: List<Cartridge>, room: RoomInvite): Cartridge? {
    val sha = MessageDigest.getInstance("SHA-256")
    val buffer = ByteArray(65536)
    for (game in games) {
        if (game.bytes >= 0 && game.bytes != room.size) continue
        currentCoroutineContext().ensureActive()
        sha.reset()
        try {
            resolver.openInputStream(game.uri)?.use { input ->
                var total = 0L
                while (total <= room.size) {
                    val n = input.read(buffer)
                    if (n < 0) break
                    sha.update(buffer, 0, n)
                    total += n
                }
                if (total == room.size && sha.digest().joinToString("") { "%02x".format(it) } == room.hash)
                    return game
            }
        } catch (_: java.io.IOException) { continue }
    }
    return null
}

internal suspend fun receiveRom(
    resolver: ContentResolver, tree: Uri, code: String,
    overwrite: suspend (String) -> Boolean = { false },
    confirmSaves: suspend (String) -> Boolean = { false },
    room: RoomInvite? = null,
    local: Cartridge? = null,
    importSaves: Boolean = true,
    progress: ((String) -> Unit)? = null,
    received: (Uri) -> Unit = {},
): String {
    val (ip, port, token, checksum, mode, saveChecksum) = offerPattern.matchEntire(code.trim())?.destructured
        ?: throw ReceiveFailure("二维码无效，请扫描电脑或手机的游戏分享码。")
    val address = InetAddress.getByAddress(ip.split('.').map {
        it.toInt().also { value -> require(value in 0..255) }.toByte()
    }.toByteArray())
    require(address.isSiteLocalAddress && port.toInt() in 1024..65535)
    return Socket().use { socket ->
        try {
            socket.connect(InetSocketAddress(address, port.toInt()), 10000)
        } catch (_: SecurityException) {
            throw ReceiveFailure("系统阻止了连接，请在应用权限中允许访问局域网。")
        } catch (_: java.net.ConnectException) {
            throw ReceiveFailure(if (room == null) "对方拒绝连接，请重新分享并扫描新二维码。"
                else "文件传输已结束或房间已过期，请让房主重新建房。")
        } catch (_: java.io.IOException) {
            throw ReceiveFailure("无法连接 $ip，请检查同一 Wi-Fi、电脑防火墙和路由器设备隔离设置。")
        }
        socket.soTimeout = 12000
        val savesOnly = mode == "saves" || local != null
        socket.getOutputStream().write(token.toByteArray())
        if (room != null) socket.getOutputStream().write(if (savesOnly) 1 else 0)
        val input = DataInputStream(socket.getInputStream().buffered())
        importRoom(socket, input, resolver, tree, checksum, mode, saveChecksum, savesOnly, room, local, overwrite, confirmSaves, received, importSaves = importSaves, progress = progress)
    }
}

internal suspend fun downloadRoom(url: String, info: LobbyRoom, pass: String, saves: Boolean,
    resolver: ContentResolver, tree: Uri, local: Cartridge?, confirm: suspend (String) -> Boolean) {
    Socket().use { raw -> openRelay(raw, url).use { peer ->
        peer.soTimeout = 30000
        peer.getOutputStream().write(((if (saves) "LBS1" else "LBD1") + info.id + roomPassword(pass)).toByteArray())
        val input = DataInputStream(peer.getInputStream().buffered())
        if (input.readUnsignedByte() != 1 || input.roomInfo(info.id) != info)
            throw ReceiveFailure("无法下载，请刷新大厅并检查密码或存档授权。")
        importRoom(peer, input, resolver, tree, info.hash, if (saves) "both" else "", info.saves,
            false, info.invite, local, { false }, confirm, {}, info)
    } }
}

private suspend fun importRoom(socket: Socket, input: DataInputStream, resolver: ContentResolver, tree: Uri,
    checksum: String, mode: String, saveChecksum: String, savesOnly: Boolean, room: RoomInvite?, local: Cartridge?,
    overwrite: suspend (String) -> Boolean, confirmSaves: suspend (String) -> Boolean, received: (Uri) -> Unit,
    online: LobbyRoom? = null, importSaves: Boolean = true, progress: ((String) -> Unit)? = null): String {
        val length = online?.name?.toByteArray()?.size ?: input.readInt()
        val size = online?.size ?: input.readInt()
        require(length in 1..1024 && (if (savesOnly) size == 0 else fitsRomStorage(size.toLong())))
        val remoteName = online?.name ?: ByteArray(length).also { input.readFully(it) }.decodeToString(throwOnInvalidSequence = true)
        val name = local?.name ?: remoteName
        if (room != null && ((!savesOnly && size.toLong() != room.size) || checksum != room.hash))
            throw ReceiveFailure("房间游戏信息已变更，请重新扫码。")
        gameBase(name)
        require(':' !in name && name.toByteArray().size <= 255)
        val rom = ByteArray(size)
        val started = android.os.SystemClock.elapsedRealtime()
        val meter = progress?.takeIf { size > 0 }?.let {
            com.jdjy.updates.TransferMeter(size.toLong(), "正在接收", "正在校验", it)
        }
        meter?.report(0)
        var offset = 0
        while (offset < size) {
            currentCoroutineContext().ensureActive()
            check(android.os.SystemClock.elapsedRealtime() - started < 240000)
            val count = input.read(rom, offset, size - offset)
            check(count > 0)
            offset += count
            meter?.report(offset.toLong())
        }
        val sha = MessageDigest.getInstance("SHA-256")
        fun hex(bytes: ByteArray) = bytes.joinToString("") { "%02x".format(it) }
        val digest = sha.digest(rom)
        if (!savesOnly && hex(digest) != checksum)
            throw ReceiveFailure("传输校验失败，请重新分享游戏。")
        val saves = linkedMapOf<Int, ByteArray>()
        if (mode.isNotEmpty()) {
            val bytes = input.readInt()
            require(bytes in 1..(5 * 1024 * 1024))
            val payload = ByteArray(bytes)
            val savesMeter = progress?.let {
                com.jdjy.updates.TransferMeter(bytes.toLong(), "正在接收存档", "正在校验", it)
            }
            savesMeter?.report(0)
            var done = 0
            while (done < bytes) {
                currentCoroutineContext().ensureActive()
                val n = input.read(payload, done, bytes - done)
                check(n > 0)
                done += n
                savesMeter?.report(done.toLong())
            }
            if (hex(sha.digest(payload)) != saveChecksum) throw ReceiveFailure("存档校验失败")
            val records = DataInputStream(payload.inputStream())
            while (records.available() > 0) {
                val number = records.readUnsignedByte()
                val count = records.readInt()
                require(number in 0..9 && number !in saves && count in 0..records.available())
                saves[number] = ByteArray(count).also { records.readFully(it) }
            }
        }
        val root = Docs.getTreeDocumentId(tree)
        fun match() = children(resolver, tree, root).singleOrNull {
            !it.second && it.first.name.equals(name, true)
        }?.first
        val existing = match()
        if (room != null && existing != null) {
            val data = requireNotNull(resolver.openInputStream(existing.uri)).limited(GBA_ROM_LIMIT)
            if (hex(sha.digest(data)) != checksum)
                throw ReceiveFailure("同名 ROM 内容不一致，未修改手机游戏或存档。")
        }
        if (!importSaves) saves.clear()
        val saved = when {
            savesOnly -> existing?.name ?: name
            room != null && existing != null -> existing.name
            else -> saveReceivedRom(resolver, tree, name, rom, digest, overwrite)
        }
        val file = match()
        if (room != null) requireNotNull(file)
        if (saves.isNotEmpty()) {
            val base = gameBase(saved)
            val folder = GameFolder(resolver, tree, base)
            val writes = saves.entries.associate { (slot, data) ->
                (if (slot == 0) "$base.sav" else "$base.slot-$slot.state") to data
            }
            val previous = folder.findAll(writes.keys)
            val localFiles = if (room == null) previous else folder.findAll(
                (1..com.jdjy.feedback.SLOT_COUNT).map { "$base.slot-$it.state" }.toSet() + "$base.sav"
            )
            if (localFiles.isNotEmpty() && !confirmSaves("$saved · ${localFiles.size} 个本地存档")) {
                if (room == null) throw ReceiveFailure("已取消导入，手机存档保持不变。")
                if (online == null) runCatching { socket.getOutputStream().write(1) }
                file?.let { received(it.uri) }
                return saved
            }
            val backups = previous.mapValues { folder.read(it.value, 4194304) }
            for ((key, data) in backups) folder.writeState("$key.before-pc", data)
            currentCoroutineContext().ensureActive()
            val completed = mutableListOf<String>()
            try {
                for ((key, data) in writes) {
                    currentCoroutineContext().ensureActive()
                    folder.writeState(key, data)
                    completed.add(key)
                }
                if (0 in saves) folder.finishSaveImport(base, saves.size > 1)
            } catch (error: Exception) {
                for (key in completed.asReversed()) runCatching {
                    val old = backups[key]
                    if (old != null) folder.writeState(key, old)
                    else folder.find(key)?.let { folder.remove(it) }
                }
                throw ReceiveFailure("存档写入失败，请检查空间。原有同名文件已备份为 .before-pc。")
            }
        }
        if (online == null) runCatching { socket.getOutputStream().write(1) }
        file?.let { received(it.uri) }
        return if (saves.isEmpty()) saved else "$saved · ${saves.size} 个存档"
}

internal suspend fun saveReceivedRom(
    resolver: ContentResolver, tree: Uri, requested: String, rom: ByteArray, digest: ByteArray,
    overwrite: suspend (String) -> Boolean,
): String {
    val root = Docs.getTreeDocumentId(tree)
    val parent = Docs.buildDocumentUriUsingTree(tree, root)
    val entries = children(resolver, tree, root)
    val matches = entries.filter { it.first.name.equals(requested, true) }
    if (matches.size > 1 || matches.any { it.second }) throw RomConflict()
    val old = matches.singleOrNull()?.first
    val name = old?.name ?: requested
    val base = gameBase(name)
    if (entries.any { it.first.name.equals(base, true) && (!it.second || it.first.name != base) })
        throw RomConflict()
    if (old != null && !overwrite(name)) throw ReceiveFailure("已取消覆盖，原游戏已保留。")
    currentCoroutineContext().ensureActive()
    GameFolder(resolver, tree, base)
    val size = rom.size
    val sha = MessageDigest.getInstance("SHA-256")
    val temp = if (old == null) name else "transfer-" + java.util.UUID.randomUUID() + ".part"
    var uri = try {
        requireNotNull(Docs.createDocument(resolver, parent, "application/octet-stream", temp))
    } catch (_: Exception) {
        throw ReceiveFailure("无法创建游戏文件，请检查目录写入权限和剩余空间。")
    }
    var cleanUp = true
    try {
        fun storedName() = children(resolver, tree, root).single { it.first.uri == uri }.first.name
        if (old == null) {
            if (storedName() == "$name.bin") uri = requireNotNull(Docs.renameDocument(resolver, uri, name))
            if (storedName() != name) throw ReceiveFailure("目录不支持原文件名或已有同名文件，请更换目录。")
        }
        requireNotNull(resolver.openOutputStream(uri, "wt")).use { it.write(rom) }
        requireNotNull(resolver.openInputStream(uri)).use { saved ->
            val buffer = ByteArray(65536)
            var total = 0L
            while (true) {
                val n = saved.read(buffer)
                if (n < 0) break
                total += n
                check(total <= size)
                sha.update(buffer, 0, n)
            }
            check(total == size.toLong() && sha.digest().contentEquals(digest))
        }
        currentCoroutineContext().ensureActive()
        if (old != null) {
            val backup = requireNotNull(Docs.renameDocument(resolver, old.uri, "$temp.bak"))
            try {
                uri = requireNotNull(Docs.renameDocument(resolver, uri, name))
                check(storedName() == name)
            } catch (failure: Exception) {
                cleanUp = false
                runCatching { Docs.deleteDocument(resolver, uri) }
                val restored = runCatching { Docs.renameDocument(resolver, backup, name) }.getOrNull()
                if (restored == null) throw ReceiveFailure("替换失败，原文件已保留为 $temp.bak")
                throw failure
            }
            runCatching { Docs.deleteDocument(resolver, backup) }
        }
        return name
    } catch (e: Exception) {
        if (cleanUp) runCatching { Docs.deleteDocument(resolver, uri) }
        if (e is ReceiveFailure || e is kotlinx.coroutines.CancellationException) throw e
        throw ReceiveFailure("游戏文件写入或校验失败，请检查目录权限和可用空间。")
    }
}

// Only a scan initiated from the APK action can reach this receiver.
internal suspend fun receiveApk(ctx: android.content.Context, code: String, progress: (String) -> Unit = {}) =
    com.jdjy.updates.receivePackage(ctx, code, progress) { ReceiveFailure(it) }

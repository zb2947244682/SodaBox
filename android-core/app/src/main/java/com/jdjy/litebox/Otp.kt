package com.jdjy.litebox

import android.content.*
import android.net.Uri
import android.security.keystore.*
import android.view.WindowManager
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts.*
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.journeyapps.barcodescanner.*
import com.zui.compose.*
import java.io.*
import java.nio.ByteBuffer
import java.security.*
import javax.crypto.*
import javax.crypto.spec.*
import kotlinx.coroutines.*
import org.json.*

private fun vaultKey(): SecretKey {
    val store = KeyStore.getInstance("AndroidKeyStore").apply { load(null) }
    (store.getKey("litebox.otp", null) as? SecretKey)?.let {
        return it
    }
    return KeyGenerator.getInstance("AES", "AndroidKeyStore")
        .apply {
            init(
                KeyGenParameterSpec.Builder(
                        "litebox.otp",
                        KeyProperties.PURPOSE_ENCRYPT or KeyProperties.PURPOSE_DECRYPT,
                    )
                    .setBlockModes("GCM")
                    .setEncryptionPaddings("NoPadding")
                    .build()
            )
        }
        .generateKey()
}

internal fun vault(data: ByteArray, seal: Boolean): ByteArray {
    val cipher = Cipher.getInstance("AES/GCM/NoPadding")
    if (seal) {
        cipher.init(Cipher.ENCRYPT_MODE, vaultKey())
        return cipher.iv + cipher.doFinal(data)
    }
    cipher.init(Cipher.DECRYPT_MODE, vaultKey(), GCMParameterSpec(128, data, 0, 12))
    return cipher.doFinal(data, 12, data.size - 12)
}

internal fun backup(data: ByteArray, password: String, seal: Boolean): ByteArray {
    require(password.isNotBlank())
    val header =
        if (seal)
            ByteBuffer.allocate(37)
                .put("TSBK".toByteArray())
                .put(1)
                .putInt(600000)
                .put(ByteArray(28).also { SecureRandom().nextBytes(it) })
                .array()
        else data.copyOfRange(0, 37)
    require(header[4].toInt() == 1)
    val rounds = ByteBuffer.wrap(header, 5, 4).int
    require(rounds in 100000..5000000)
    val spec = PBEKeySpec(password.toCharArray(), header.copyOfRange(9, 25), rounds, 256)
    val raw = SecretKeyFactory.getInstance("PBKDF2WithHmacSHA256").generateSecret(spec).encoded
    spec.clearPassword()
    val cipher = Cipher.getInstance("AES/GCM/NoPadding")
    cipher.init(
        if (seal) Cipher.ENCRYPT_MODE else Cipher.DECRYPT_MODE,
        SecretKeySpec(raw, "AES"),
        GCMParameterSpec(128, header, 25, 12),
    )
    raw.fill(0)
    return if (seal) header + cipher.doFinal(data) else cipher.doFinal(data, 37, data.size - 37)
}

internal fun otpCode(a: JSONObject, now: Long): String {
    val raw = ByteArrayOutputStream()
    var acc = 0
    var bits = 0
    val secret =
        a.getString("secret").uppercase().filterNot { it.isWhitespace() || it == '-' }.trimEnd('=')
    require(secret.length in 2..2048)
    for (c in secret) {
        val n = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567".indexOf(c)
        require(n >= 0)
        acc = (acc shl 5) or n
        bits += 5
        if (bits >= 8) {
            bits -= 8
            raw.write(acc ushr bits)
        }
    }
    require(bits < 5 && (acc and ((1 shl bits) - 1)) == 0)
    val alg = a.optString("algorithm", "SHA1").uppercase().replace("-", "")
    require(alg in listOf("SHA1", "SHA256", "SHA512"))
    val period = a.optInt("period", 30)
    val digits = a.optInt("digits", 6)
    val type = a.optString("type", "TOTP").uppercase()
    require(period in 1..86400 && type in listOf("TOTP", "HOTP", "STEAM"))
    val counter = if (type == "HOTP") a.optLong("counter", 0) else now / period
    require(counter >= 0)
    val mac = Mac.getInstance("Hmac" + alg)
    mac.init(SecretKeySpec(raw.toByteArray(), mac.algorithm))
    val bytes = mac.doFinal(ByteBuffer.allocate(8).putLong(counter).array())
    var value = ByteBuffer.wrap(bytes, bytes.last().toInt() and 15, 4).int and Int.MAX_VALUE
    if (type == "STEAM")
        return buildString {
            repeat(5) {
                append("23456789BCDFGHJKMNPQRTVWXY"[value % 26])
                value /= 26
            }
        }
    require(digits in 6..8)
    return value.toString().padStart(digits, '0').takeLast(digits)
}

internal fun parseOtp(text: String): List<JSONObject> {
    val s = text.trim().removePrefix("\uFEFF")
    if (s.startsWith("otpauth://"))
        return s.lines()
            .filter { it.isNotBlank() }
            .map {
                val u = Uri.parse(it)
                val label = u.lastPathSegment.orEmpty()
                val a =
                    JSONObject()
                        .put("type", u.host!!.uppercase())
                        .put("issuer", label.substringBefore(':', ""))
                        .put("accountName", label.substringAfter(':'))
                for (k in listOf("issuer", "secret", "algorithm", "digits", "period", "counter")) u
                    .getQueryParameter(k)
                    ?.let { v ->
                        a.put(k, if (k in listOf("digits", "period", "counter")) v.toLong() else v)
                    }
                a
            }
    val root = if (s.startsWith("[")) null else JSONObject(s)
    val db = root?.optJSONObject("db")
    val arr = db?.getJSONArray("entries") ?: root?.getJSONArray("accounts") ?: JSONArray(s)
    require(arr.length() <= 2000)
    return List(arr.length()) { arr.getJSONObject(it) }
        .filterNot { it.optBoolean("deleted") }
        .map { a ->
            if (db != null) {
                val info = a.getJSONObject("info")
                a.put("accountName", a.optString("name")).put("starred", a.optBoolean("favorite"))
                for (k in listOf("secret", "algorithm", "digits", "period", "counter")) if (
                    info.has(k)
                )
                    a.put(k, info.get(k))
                if (info.has("algo")) a.put("algorithm", info.getString("algo"))
                a.remove("info")
            }
            require(a.opt("secret") is String)
            a.put(
                "secret",
                a.getString("secret")
                    .uppercase()
                    .filterNot { it.isWhitespace() || it == '-' }
                    .trimEnd('='),
            )
            a.put("type", a.optString("type", "TOTP").uppercase())
            if (a.optString("type") == "STEAM")
                a.put("period", 30).put("algorithm", "SHA1").put("digits", 5)
            a
        }
}

internal fun payload(accounts: List<JSONObject>) =
    JSONObject()
        .put("format", "tokenshield")
        .put("version", 1)
        .put("exportedAt", System.currentTimeMillis())
        .put("accounts", JSONArray(accounts))
        .toString()
        .toByteArray()

private enum class OtpMenu {
    Actions,
    Rename,
    Delete,
}

@Composable
internal fun OtpRow(a: JSONObject, now: Long, copy: (String) -> Unit, manage: () -> Unit) {
    val period = a.optInt("period", 30)
    val hotp = a.optString("type").equals("HOTP", true)
    val code = remember(a, if (hotp) 0L else now / period) { otpCode(a, now) }
    val account = a.optString("accountName")
    val service = a.optString("issuer")
    val left = period - now % period
    val tint = if (!hotp && left <= 5) Color(0xffffbf81) else Color(0xff76e6d3)
    Column(
        Modifier.fillMaxWidth()
            .clip(RoundedCornerShape(16.dp))
            .background(panel)
            .combinedClickable(
                onClickLabel = "复制验证码",
                onLongClickLabel = "管理账号",
                onClick = { copy(otpCode(a, System.currentTimeMillis() / 1000)) },
                onLongClick = manage,
            )
    ) {
        Row(
            Modifier.fillMaxWidth().padding(horizontal = 15.dp, vertical = 14.dp),
            verticalAlignment = Alignment.CenterVertically,
            horizontalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            Column(Modifier.weight(1f), verticalArrangement = Arrangement.spacedBy(3.dp)) {
                Row(
                    verticalAlignment = Alignment.CenterVertically,
                    horizontalArrangement = Arrangement.spacedBy(4.dp),
                ) {
                    if (a.optBoolean("starred"))
                        ZuiIcon(Lucide.Star, "已置顶", size = 15.dp, tint = Color(0xffffcc78))
                    ZuiText(
                        service.ifBlank { account.ifBlank { "未命名账号" } },
                        style = TextStyle(fontSize = 16.sp, fontWeight = FontWeight.Bold),
                        color = ink,
                        maxLines = 1,
                    )
                }
                if (account.isNotBlank() && service.isNotBlank())
                    ZuiText(account, style = TextStyle(fontSize = 13.sp), color = sub, maxLines = 2)
            }
            ZuiText(
                code,
                style =
                    TextStyle(
                        fontSize = if (code.length > 6) 22.sp else 26.sp,
                        fontWeight = FontWeight.Bold,
                        letterSpacing = 1.sp,
                        fontFeatureSettings = "tnum",
                    ),
                color = tint,
                maxLines = 1,
            )
        }
        if (!hotp)
            Box(Modifier.fillMaxWidth().height(3.dp).background(sub.copy(.09f))) {
                Spacer(
                    Modifier.fillMaxWidth(left.toFloat() / period)
                        .fillMaxHeight()
                        .background(tint.copy(.68f))
                )
            }
    }
}

@Composable
fun OtpPage(back: () -> Unit) {
    val ctx = requireNotNull(androidx.activity.compose.LocalActivity.current)
    DisposableEffect(Unit) {
        ctx.window.addFlags(WindowManager.LayoutParams.FLAG_SECURE)
        onDispose { ctx.window.clearFlags(WindowManager.LayoutParams.FLAG_SECURE) }
    }
    val file = File(ctx.filesDir, "otp.bin")
    var list by remember { mutableStateOf(emptyList<JSONObject>()) }
    var available by remember { mutableStateOf(false) }
    var busy by remember { mutableStateOf(false) }
    var message by remember { mutableStateOf("") }
    var name by remember { mutableStateOf("") }
    var key by remember { mutableStateOf("") }
    var pwd by remember { mutableStateOf("") }
    var query by remember { mutableStateOf("") }
    var now by remember { mutableLongStateOf(System.currentTimeMillis() / 1000) }
    var tab by remember { mutableIntStateOf(0) }
    var edit by remember { mutableStateOf<JSONObject?>(null) }
    var issuer by remember { mutableStateOf("") }
    var kind by remember { mutableStateOf("TOTP") }
    var alg by remember { mutableStateOf("SHA1") }
    var digits by remember { mutableIntStateOf(6) }
    var period by remember { mutableStateOf("30") }
    var counter by remember { mutableStateOf("0") }
    val scope = rememberCoroutineScope()
    LaunchedEffect(Unit) {
        try {
            list =
                withContext(Dispatchers.IO) {
                    if (file.exists()) parseOtp(vault(file.readBytes(), false).decodeToString())
                    else emptyList()
                }
            available = true
        } catch (e: Exception) {
            message = "无法解密本机数据，已禁止覆盖"
        }
        while (true) {
            delay(1000)
            now = System.currentTimeMillis() / 1000
        }
    }
    fun runTask(work: () -> String) {
        if (busy || !available) return
        busy = true
        scope.launch {
            message =
                try {
                    withContext(Dispatchers.IO) { work() }
                } catch (e: Exception) {
                    "操作失败，请检查密钥、文件或备份密码"
                }
            busy = false
        }
    }
    fun save(rows: List<JSONObject>) {
        require(rows.size <= 2000)
        val data = payload(rows)
        require(data.size <= 4194304)
        file.atomic(vault(data, true))
        list = rows
    }
    fun merge(rows: List<JSONObject>): String {
        require(rows.isNotEmpty())
        rows.forEach { otpCode(it, now) }
        val all =
            (list + rows).distinctBy {
                listOf(
                    it.optString("issuer"),
                    it.optString("accountName"),
                    it.getString("secret"),
                    it.optString("type", "TOTP"),
                )
            }
        val added = all.size - list.size
        save(all)
        name = ""
        key = ""
        pwd = ""
        issuer = ""
        tab = 0
        return "新增 " + added + " 个账号，已跳过重复项"
    }
    val scan =
        rememberLauncherForActivityResult(ScanContract()) { result ->
            result.contents?.let { code -> runTask { merge(parseOtp(code)) } }
        }
    val read =
        rememberLauncherForActivityResult(OpenDocument()) { uri ->
            if (uri != null)
                runTask {
                    val data = ctx.contentResolver.openInputStream(uri)!!.limited(4194400)
                    val raw =
                        if (data.take(4).toByteArray().decodeToString() == "TSBK")
                            backup(data, pwd, false)
                        else data
                    merge(parseOtp(raw.decodeToString()))
                }
        }
    val write =
        rememberLauncherForActivityResult(CreateDocument("application/octet-stream")) { uri ->
            if (uri != null)
                runTask {
                    val data = backup(payload(list), pwd, true)
                    ctx.contentResolver.openOutputStream(uri, "wt")!!.use { it.write(data) }
                    pwd = ""
                    "加密备份已保存"
                }
        }
    var menu by remember { mutableStateOf(OtpMenu.Actions) }
    var more by remember { mutableStateOf(false) }
    fun closeForm() {
        tab = 0
        name = ""
        issuer = ""
        key = ""
        pwd = ""
        message = ""
    }
    BackHandler(tab != 0) { closeForm() }
    ToolHeader(
        when (tab) {
            1 -> "添加账号"
            2 -> "迁移与备份"
            else -> "令盾验证码"
        },
        { if (tab == 0) back() else closeForm() },
    ) {
        if (tab == 0)
            ZuiButton(
                { more = true },
                variant = ButtonVariant.Ghost,
                enabled = available && !busy,
                iconOnly = true,
            ) {
                ZuiIcon(Lucide.Ellipsis, "更多操作")
            }
    }
    ZuiBottomSheet(more, { more = false }) {
        SheetAction(Lucide.Plus, "添加账号") {
            more = false
            name = ""
            issuer = ""
            tab = 1
            message = ""
        }
        SheetAction(Lucide.Folder, "导入与加密备份") {
            more = false
            tab = 2
            message = ""
        }
    }
    edit?.let { a ->
        val title =
            (a.optString("issuer") + "  " + a.optString("accountName")).trim().ifBlank { "未命名账号" }
        fun update(field: String, value: Any, success: String) {
            edit = null
            runTask {
                save(list.map { if (it === a) JSONObject(a.toString()).put(field, value) else it })
                success
            }
        }
        ZuiBottomSheet(true, { edit = null }) {
            Label(title, 17, ink, true)
            when (menu) {
                OtpMenu.Actions -> {
                    if (a.optString("type").equals("HOTP", true))
                        SheetAction(Lucide.ArrowRight, "下一条验证码") {
                            update("counter", a.optLong("counter") + 1, "计数已更新")
                        }
                    val pinned = a.optBoolean("starred")
                    SheetAction(Lucide.Star, if (pinned) "取消置顶" else "置顶") {
                        update("starred", !pinned, "已更新排序")
                    }
                    SheetAction(Lucide.Pencil, "重命名") {
                        name = a.optString("accountName")
                        issuer = a.optString("issuer")
                        menu = OtpMenu.Rename
                    }
                    SheetAction(Lucide.Trash2, "删除账号", true) { menu = OtpMenu.Delete }
                }
                OtpMenu.Rename -> {
                    ZuiInput(
                        issuer,
                        { issuer = it.take(128) },
                        Modifier.fillMaxWidth(),
                        placeholder = "服务名称",
                    )
                    ZuiInput(
                        name,
                        { name = it.take(128) },
                        Modifier.fillMaxWidth(),
                        placeholder = "账号名称",
                    )
                    ZuiWrap {
                        Action("取消") { edit = null }
                        Action("保存", true) {
                            val renamed =
                                JSONObject(a.toString())
                                    .put("issuer", issuer.trim())
                                    .put("accountName", name.trim())
                            edit = null
                            runTask {
                                save(list.map { if (it === a) renamed else it })
                                "修改成功"
                            }
                        }
                    }
                }
                OtpMenu.Delete -> {
                    Label("删除后将无法再为此账号生成验证码，请先确认已有备份。", 14, sub)
                    ZuiWrap {
                        Action("取消") { edit = null }
                        ZuiButton(
                            {
                                edit = null
                                runTask {
                                    save(list - a)
                                    "已删除"
                                }
                            },
                            variant = ButtonVariant.Destructive,
                        ) {
                            ZuiText("确认删除")
                        }
                    }
                }
            }
        }
    }
    Column(
        Modifier.fillMaxSize().padding(horizontal = 16.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp),
    ) {
        if (busy || message.isNotBlank()) Label(if (busy) "处理中…" else message, 14, accent)
        if (tab == 0) {
            if (list.isEmpty() && available)
                CardBox {
                    Glyph(3)
                    Label("还没有验证码", 19, ink, true)
                    Label("扫码绑定新账号，或从电脑导入已有备份。", 14, sub)
                    Action("扫码添加", true) {
                        scan.launch(
                            ScanOptions()
                                .setDesiredBarcodeFormats(ScanOptions.QR_CODE)
                                .setBeepEnabled(false)
                        )
                    }
                }
            if (list.isNotEmpty())
                ZuiInput(query, { query = it }, Modifier.fillMaxWidth(), placeholder = "搜索账号")
            val visible =
                remember(list, query) {
                    list
                        .filter {
                            (it.optString("issuer") + "  " + it.optString("accountName")).contains(
                                query,
                                true,
                            )
                        }
                        .sortedByDescending { it.optBoolean("starred") }
                }
            if (list.isNotEmpty()) Label("${visible.size} 个账号  ·  点击复制验证码，长按管理账号", 12, sub)
            if (list.isNotEmpty() && visible.isEmpty()) Label("未找到匹配的账号", 14, sub)
            LazyColumn(
                verticalArrangement = Arrangement.spacedBy(9.dp),
                contentPadding = PaddingValues(bottom = 18.dp),
            ) {
                items(visible) { a ->
                    OtpRow(
                        a,
                        now,
                        copy = { code ->
                            val clip = ClipData.newPlainText("OTP", code)
                            clip.description.extras =
                                android.os.PersistableBundle().apply {
                                    putBoolean(ClipDescription.EXTRA_IS_SENSITIVE, true)
                                }
                            ctx.getSystemService(ClipboardManager::class.java).setPrimaryClip(clip)
                        },
                        manage = {
                            if (!busy) {
                                menu = OtpMenu.Actions
                                edit = a
                            }
                        },
                    )
                }
            }
        } else
            Stack {
                if (tab == 1)
                    CardBox {
                        Label("添加账号", 17, ink, true)
                        ZuiInput(
                            issuer,
                            { issuer = it.take(128) },
                            Modifier.fillMaxWidth(),
                            placeholder = "服务名称",
                        )
                        ZuiInput(
                            name,
                            { name = it.take(128) },
                            Modifier.fillMaxWidth(),
                            placeholder = "账号名称",
                        )
                        ZuiInput(
                            key,
                            { key = it.take(2048) },
                            Modifier.fillMaxWidth(),
                            placeholder = "密钥或 otpauth 链接",
                            transformation = PasswordVisualTransformation(),
                        )
                        if (!key.startsWith("otpauth://")) {
                            ZuiWrap {
                                listOf("TOTP", "HOTP", "STEAM").forEach {
                                    Action(it, kind == it) { kind = it }
                                }
                            }
                            if (kind != "STEAM") {
                                ZuiWrap {
                                    listOf("SHA1", "SHA256", "SHA512").forEach {
                                        Action(it, alg == it) { alg = it }
                                    }
                                }
                                ZuiWrap {
                                    for (i in 6..8) Action(i.toString() + " 位", digits == i) {
                                        digits = i
                                    }
                                }
                                if (kind == "TOTP")
                                    ZuiInput(
                                        period,
                                        { period = it.filter(Char::isDigit).take(4) },
                                        Modifier.fillMaxWidth(),
                                        placeholder = "周期（秒）",
                                    )
                                else
                                    ZuiInput(
                                        counter,
                                        { counter = it.filter(Char::isDigit).take(15) },
                                        Modifier.fillMaxWidth(),
                                        placeholder = "起始计数",
                                    )
                            }
                        }
                        ZuiWrap {
                            Action("添加", true) {
                                runTask {
                                    merge(
                                        if (key.startsWith("otpauth://")) parseOtp(key)
                                        else
                                            parseOtp(
                                                JSONArray()
                                                    .put(
                                                        JSONObject()
                                                            .put("issuer", issuer)
                                                            .put("accountName", name)
                                                            .put("secret", key.trim())
                                                            .put("type", kind)
                                                            .put("algorithm", alg)
                                                            .put("digits", digits)
                                                            .put(
                                                                "period",
                                                                if (kind == "TOTP") period.toInt()
                                                                else 30,
                                                            )
                                                            .put(
                                                                "counter",
                                                                if (kind == "HOTP") counter.toLong()
                                                                else 0,
                                                            )
                                                    )
                                                    .toString()
                                            )
                                    )
                                }
                            }
                            Action("扫码添加") {
                                scan.launch(
                                    ScanOptions()
                                        .setDesiredBarcodeFormats(ScanOptions.QR_CODE)
                                        .setBeepEnabled(false)
                                )
                            }
                        }
                    }
                else
                    CardBox {
                        Label("迁移与备份", 17, ink, true)
                        Label("支持旧版 JSON、Aegis 明文 JSON、令盾加密备份和 otpauth 文本。导出使用加密格式。", 13, sub)
                        ZuiInput(
                            pwd,
                            { pwd = it },
                            Modifier.fillMaxWidth(),
                            placeholder = "备份密码（导入明文可留空）",
                            transformation = PasswordVisualTransformation(),
                        )
                        ZuiWrap {
                            Action("导入") { read.launch(arrayOf("*/*")) }
                            Action("加密导出") {
                                if (pwd.isBlank() || list.isEmpty()) message = "请添加账号并填写备份密码"
                                else write.launch("LiteBox.tsbk")
                            }
                        }
                    }
            }
    }
}

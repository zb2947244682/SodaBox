package com.jdjy.litebox

import com.jdjy.transfer.forScan
import com.jdjy.updates.Receipt
import com.jdjy.updates.ReceiveSheet
import com.jdjy.transfer.DataKind
import com.jdjy.transfer.dataKind

import android.content.Intent
import android.widget.Toast
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import android.net.Uri
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.*
import androidx.compose.ui.window.Dialog
import java.io.File
import java.net.Socket
import kotlinx.coroutines.*

internal const val SCAN_DATA = "扫码接收数据"
internal data class GameTicket(val host:String, val pin:String, val console:Console, val zip:Boolean, val receiving:Boolean)

internal fun gameTicket(raw:String):GameTicket? {
    val parts = Regex("""sodagame://(?:v2/)?([0-9.]{7,15})/([0-9]{8})/([a-z0-9]+)(-zip)?/(get|put)""")
        .matchEntire(raw)?.groupValues ?: return null
    val octets = parts[1].split('.')
    if (octets.size != 4 || octets.any { it.length !in 1..3 || it.toIntOrNull() !in 0..255 }) return null
    val console = consoles.firstOrNull { it.id == parts[3] } ?: return null
    return GameTicket(parts[1],parts[2],console,parts[4].isNotEmpty(),parts[5]=="get")
}

@Composable internal fun NdsActivity.PcLink(onReceived:()->Unit) {
    var raw by remember { mutableStateOf("") }
    val scanner = androidx.activity.compose.rememberLauncherForActivityResult(
        com.journeyapps.barcodescanner.ScanContract()
    ) { result -> raw = result.contents.orEmpty() }
    fun scan() {
        scanner.launch(com.journeyapps.barcodescanner.ScanOptions()
            .setDesiredBarcodeFormats(com.journeyapps.barcodescanner.ScanOptions.QR_CODE)
            .setBeepEnabled(false).setPrompt(com.jdjy.feedback.uiText(SCAN_DATA)))
    }
    LaunchedEffect(receiveRequest) {
        if (receiveRequest != null && !intent.hasExtra("dataCode")) {
            receiveRequest = null
            if (raw.isEmpty()) scan()
        }
    }

    if(raw.isEmpty())return
    val ticket=remember(raw){gameTicket(raw)}
    if(ticket==null) {
        LaunchedEffect(raw) {
            val code=raw
            raw=""
            val kind=dataKind(code)
            val nds=kind == DataKind.NDS || kind == DataKind.NDS_VIDEO
            val intent=when {
                kind == DataKind.APK -> Intent(this@PcLink,ApkReceiveActivity::class.java)
                nds -> Intent(this@PcLink,NdsActivity::class.java).setAction(RECEIVE_ROM_ACTION)
                else -> null
            }
            if(intent==null) android.widget.Toast.makeText(this@PcLink,com.jdjy.feedback.uiText("无法识别数据码，请重新扫码"),android.widget.Toast.LENGTH_LONG).show()
            else if(kind != DataKind.APK && lanTree(consoles.first())==null)
                android.widget.Toast.makeText(this@PcLink,com.jdjy.feedback.uiText("请先在「设置」页授权游戏根目录后重新扫码"),android.widget.Toast.LENGTH_LONG).show()
            else startActivity(intent.putExtra("dataCode",code.replaceFirst("ndsvid://","litevideo://")).forScan())
        }
        return
    }
    val ip=ticket.host
    var pin by remember(raw){mutableStateOf(ticket.pin)}
    val platform=ticket.console
    val bundle=ticket.zip
    var games by remember { mutableStateOf<List<Cartridge>?>(null) }
    var status by remember { mutableStateOf("") }
    var socket by remember { mutableStateOf<Socket?>(null) }
    val scope=rememberCoroutineScope()
    DisposableEffect(Unit){onDispose { socket?.close() }}
    fun go(send:Cartridge?) {
        val client=Socket()
        socket=client
        games=null
        status="连接中…"
        val c=platform
        scope.launch {
            try {
                val zip=bundle
                val item=if(zip && send!=null) {
                    status="正在打包游戏与存档…"
                    withContext(Dispatchers.IO){zipForTransfer(c,send)}
                } else send
                try {
                    pcTransfer(client,ip,pin,if(zip)c.zipChannel() else c,item){status=it}
                } finally {
                    if(zip && item?.uri?.scheme=="file")File(requireNotNull(item.uri.path)).delete()
                }
                status=c.title+if(send==null)" 已接收" else " 已发送"
                if(send==null) onReceived()
                pin=""
            } catch(e:Exception) { status=e.message?:"连接失败，请检查防火墙和局域网" }
            finally { client.close(); socket=null }
        }
    }
    if (ticket.receiving) {
        val needsTree = remember(platform) { lanTree(platform) == null }
        val stage = when {
            socket != null -> Receipt.BUSY
            pin.isEmpty() -> Receipt.DONE
            needsTree || status.isNotEmpty() -> Receipt.ERROR
            else -> Receipt.CONFIRM
        }
        val kind = platform.title + if (bundle) " · ZIP" else " · ROM"
        val description = when {
            needsTree -> "请先在「设置」页授权游戏根目录"
            stage == Receipt.CONFIRM -> "电脑 · $ip"
            stage == Receipt.DONE -> kind
            else -> status
        }
        NetworkAccess { access ->
            ReceiveSheet(kind, stage, description, { com.jdjy.feedback.uiText(it) },
                close = { socket?.close(); raw = "" }, primary = "接收",
                action = when {
                    stage == Receipt.CONFIRM -> ({ access { go(null) } })
                    else -> null
                }, cancellable = !status.contains("  100%\n"))
        }
        return
    }
    Dialog(onDismissRequest={if(socket==null)raw=""}) {
        Column(Modifier.background(panel,RoundedCornerShape(20.dp)).padding(18.dp)
            .verticalScroll(rememberScrollState()),verticalArrangement=Arrangement.spacedBy(9.dp)) {
            val c=platform
            val tree=c.id=="nds"
            val kind=if(bundle)"ZIP · 游戏与存档" else "ROM"
            Label("发送 "+c.title+" · "+kind,18,ink,true)
            Label("电脑 · $ip",14,sub)
            if(status.isNotBlank()) Label(status,14,accent)
            when {
                socket!=null -> MenuAction("取消传输"){ socket?.close() }
                games!=null -> {
                    games?.forEach { game -> MenuAction(game.name){go(game)} }
                    MenuAction("返回"){ games=null }
                }
                else -> NetworkAccess { access ->
                    if(pin.isNotEmpty()) {
                        if(tree && lanTree(c)==null)Label("请先在「设置」页授权游戏根目录")
                        else MenuAction("选择游戏发给电脑",true) {
                            access {
                                scope.launch {
                                    runCatching { withContext(Dispatchers.IO) {
                                        run {
                                            val root=requireNotNull(lanTree(c))
                                            children(contentResolver,root,directoryId(root))
                                                .filter { !it.second && c.accepts(it.first.name) }.map { it.first }
                                        }
                                    } }.onSuccess {
                                        if(it.isEmpty())status="该平台暂无游戏" else games=it
                                    }.onFailure {status="无法读取游戏库"}
                                }
                            }
                        }
                    }
                    MenuAction("关闭"){raw=""}
                }
            }
        }
    }
}

@Composable internal fun NetworkAccess(content:@Composable ((()->Unit)->Unit)->Unit) {
    val ctx=androidx.compose.ui.platform.LocalContext.current
    var pending by remember {mutableStateOf<(() -> Unit)?>(null)}
    val request=rememberLauncherForActivityResult(ActivityResultContracts.RequestPermission()) { ok ->
        if(ok)pending?.invoke() else Toast.makeText(ctx,com.jdjy.feedback.uiText("请允许访问局域网"),Toast.LENGTH_SHORT).show()
        pending=null
    }
    content { action ->
        if(android.os.Build.VERSION.SDK_INT>=37 &&
            ctx.checkSelfPermission(android.Manifest.permission.ACCESS_LOCAL_NETWORK)!=android.content.pm.PackageManager.PERMISSION_GRANTED) {
            pending=action
            request.launch(android.Manifest.permission.ACCESS_LOCAL_NETWORK)
        } else action()
    }
}

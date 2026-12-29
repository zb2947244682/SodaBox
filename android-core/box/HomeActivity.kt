package com.jdjy.litebox

import com.jdjy.transfer.takeScan
import android.content.Intent
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.runtime.*
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.ui.*
import androidx.compose.ui.geometry.*
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.*
import androidx.compose.ui.graphics.drawscope.*
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.*
import com.jdjy.flashcast.MainActivity
import com.jdjy.flashcast.ui.theme.FlashCastTheme
import com.zui.compose.*

class HomeActivity : ComponentActivity() {
    internal val updates by lazy { com.jdjy.updates.LatestApk(this) }

    override fun onResume() {
        super.onResume()
        updates.resume()
    }

    override fun onPause() {
        updates.pause()
        super.onPause()
    }

    private var forwarded by mutableStateOf<Intent?>(null)

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        if (intent.action == Intent.ACTION_SEND || intent.receiveAction() != null) {
            setIntent(intent)
            forwarded = intent
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent {
            FlashCastTheme {
                val share = remember {
                    if (intent.action == Intent.ACTION_SEND)
                        intent.getStringExtra(Intent.EXTRA_TEXT)?.take(4096)
                    else null
                }
                var page by rememberSaveable { mutableIntStateOf(if (share == null) -1 else 0) }
                var shared by rememberSaveable { mutableStateOf(share.orEmpty()) }
                var busy by remember { mutableStateOf(false) }
                var receive by remember { mutableStateOf<Intent?>(null) }
                LaunchedEffect(forwarded) {
                    val request = forwarded ?: if (savedInstanceState == null) intent else null
                    if (request?.receiveAction() != null && request.takeScan()) {
                        if (busy) android.widget.Toast.makeText(this@HomeActivity,
                            "请先完成下载", android.widget.Toast.LENGTH_SHORT).show()
                        else {
                            receive = request
                            page = 1
                        }
                    } else if (request?.action == Intent.ACTION_SEND && forwarded != null) {
                        if (!busy) {
                            shared = request.getStringExtra(Intent.EXTRA_TEXT)?.take(4096).orEmpty()
                            page = 0
                        } else android.widget.Toast.makeText(this@HomeActivity,
                            "请先结束当前下载，再分享链接", android.widget.Toast.LENGTH_LONG).show()
                    }
                }
                fun back() {
                    if (busy)
                        android.widget.Toast.makeText(
                                this@HomeActivity,
                                "请先取消下载或等待完成",
                                android.widget.Toast.LENGTH_SHORT,
                            )
                            .show()
                    else {
                        page = -1
                        shared = ""
                    }
                }
                BackHandler(page >= 0) { back() }
                Column(
                    Modifier.fillMaxSize()
                        .background(
                            Brush.verticalGradient(
                                listOf(Color(0xff132442), Color(0xff0b1220), Color(0xff0b1220))
                            )
                        )
                        .safeDrawingPadding().imePadding()
                ) {
                    if (page < 0)
                        Stack {
                            Spacer(Modifier.height(12.dp))
                            Row(
                                verticalAlignment = Alignment.CenterVertically,
                                horizontalArrangement = Arrangement.spacedBy(12.dp),
                            ) {
                                Image(
                                    androidx.compose.ui.res.painterResource(
                                        com.jdjy.flashcast.R.drawable.ic_brand
                                    ),
                                    null,
                                    Modifier.size(44.dp),
                                )
                                Label("汽水盒子", 23, ink, true)
                                Spacer(Modifier.weight(1f))
                            }
                            var support by remember { mutableStateOf(false) }
                            if (support) androidx.compose.ui.window.Dialog({ support = false }) {
                                Column(Modifier.verticalScroll(rememberScrollState())) {
                                    CardBox {
                                        Label("请作者喝杯咖啡", 19, ink, true)
                                        var wechat by remember { mutableStateOf(false) }
                                        Label("如果你喜欢这款软件，欢迎请我喝杯咖啡。谢谢你的支持！", 15, accent, true)
                                        Label(if (wechat) "微信支付" else "支付宝", 16, accent, true)
                                        androidx.compose.foundation.Image(
                                            painter = androidx.compose.ui.res.painterResource(
                                                if (wechat) com.jdjy.flashcast.R.drawable.support_wechat
                                                else com.jdjy.flashcast.R.drawable.support_alipay
                                            ),
                                            contentDescription = if (wechat) "微信支付收款码" else "支付宝收款码",
                                            modifier = Modifier.size(240.dp).align(androidx.compose.ui.Alignment.CenterHorizontally),
                                        )
                                        Action(if (wechat) "切换到支付宝" else "切换到微信支付") { wechat = !wechat }
                                        Label("打赏完全自愿，不影响任何功能。可截图后在支付应用中识别，付款前请核对收款人。", 13, sub)
                                        Action("关闭") { support = false }
                                    }
                                }
                            }
                            var about by rememberSaveable { mutableStateOf(false) }

                            if (about) androidx.compose.ui.window.Dialog({ about = false }) {
                                Column(Modifier.verticalScroll(rememberScrollState())) {
                                    CardBox {
                                        val version = remember {
                                            packageManager.getPackageInfo(packageName, 0).versionName
                                        }
                                        Label("关于汽水盒子 · v$version", 20, accent, true)
                                        Label("制作日期 · "+com.jdjy.flashcast.BuildConfig.MADE_ON, 14, sub)
                                        Label("汽水盒子是一款个人工具箱，提供视频下载、远程协助、投屏、文件管理和验证码管理。")
                                        Label("作者    苏打汽水\n邮箱    2947244682@qq.com")
                                        Action(updates.caption.value, true) { updates.start() }
                                        SupportButton { support = true }
                                        Label("使用声明", 16, accent, true)
                                        Label("本软件仅供个人使用，禁止商业用途。")
                                        Label("本软件与哔哩哔哩无隶属关系。请遵守平台规则，仅下载自有或获准下载的内容。未经授权，请勿转载、传播视频。")
                                        Label("请遵守适用法律法规，使用者应依法承担自身行为产生的责任。", 14, sub)
                                        Action("关闭", true) { about = false }
                                    }
                                }
                            }
                            Label("全部工具", 15, sub, true)
                            val order = listOf(listOf(0, 2), listOf(1, 3), listOf(6), listOf(4, 5))
                            for (row in order) {
                                Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                                    for (i in row) {
                                        if (i == 6) {
                                            Row(Modifier.weight(1f).clip(RoundedCornerShape(22.dp))
                                                .background(Brush.linearGradient(listOf(hues[i].copy(.15f), panel)))
                                                .border(1.dp, hues[i].copy(.16f), RoundedCornerShape(22.dp))
                                                .clickable { startActivity(Intent(this@HomeActivity, FilesActivity::class.java)) }
                                                .padding(16.dp),
                                                verticalAlignment = Alignment.CenterVertically,
                                                horizontalArrangement = Arrangement.spacedBy(14.dp)) {
                                                Glyph(i)
                                                Column(Modifier.weight(1f)) {
                                                    Label(tools[i], 17, ink, true)
                                                    Label(desc[i], 12, sub)
                                                }
                                                Label("↗", 20, hues[i])
                                            }
                                            continue
                                        }
                                        Column(
                                            Modifier.weight(1f).aspectRatio(1f)
                                                .background(
                                                    Brush.linearGradient(
                                                        listOf(hues[i].copy(.15f), panel)
                                                    ),
                                                    RoundedCornerShape(22.dp),
                                                )
                                                .border(
                                                    1.dp,
                                                    hues[i].copy(.16f),
                                                    RoundedCornerShape(22.dp),
                                                )
                                                .clickable {
                                                    when (i) {
                                                        2 -> startActivity(Intent(this@HomeActivity, MainActivity::class.java))
                                                        4 -> support = true
                                                        5 -> about = true
                                                        else -> page = i
                                                    }
                                                }
                                                .padding(16.dp),
                                            verticalArrangement = Arrangement.spacedBy(6.dp),
                                        ) {
                                            Row(
                                                Modifier.fillMaxWidth(),
                                                horizontalArrangement = Arrangement.SpaceBetween,
                                            ) {
                                                Glyph(i)
                                                Label("↗", 20, hues[i])
                                            }
                                            Spacer(Modifier.weight(1f))
                                            Label(tools[i], 17, ink, true)
                                            Label(desc[i], 12, sub)
                                        }
                                    }
                                }
                            }
                            val videos = getSharedPreferences("videos", 0)
                            val last = videos.getString("last", null)
                            if (last != null) {
                                Label("最近使用", 15, sub, true)
                                CardBox {
                                        Action("播放上次下载") {
                                            runCatching {
                                                    startActivity(
                                                        Intent(Intent.ACTION_VIEW)
                                                            .setDataAndType(
                                                                android.net.Uri.parse(last),
                                                                "video/mp4",
                                                            )
                                                            .addFlags(
                                                                Intent
                                                                    .FLAG_GRANT_READ_URI_PERMISSION
                                                            )
                                                    )
                                                }
                                                .onFailure {
                                                    android.widget.Toast.makeText(
                                                            this@HomeActivity,
                                                            "文件已移动或无法打开",
                                                            android.widget.Toast.LENGTH_SHORT,
                                                        )
                                                        .show()
                                                }
                                        }
                                }
                            }
                        }
                    else if (page == 0) BiliPage(shared, ::back) { busy = it }
                    else if (page == 1) RemotePage(::back, receive) { receive = null }
                    else if (page == 3) OtpPage(::back)
                }
            }
        }
    }
}

@Composable
private fun SupportButton(open: () -> Unit) {
    val shape = RoundedCornerShape(24.dp)
    val width = with(androidx.compose.ui.platform.LocalDensity.current) { maxOf(104.dp, 76.sp.toDp()) }
    Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
        Box(
            Modifier.width(width).heightIn(min = 48.dp).clip(shape).background(Color(0xff502138))
                .clickable(role = androidx.compose.ui.semantics.Role.Button, onClick = open),
            contentAlignment = Alignment.Center,
        ) {
            Label("♥  打赏", 15, Color(0xffff8296), true)
        }
    }
}

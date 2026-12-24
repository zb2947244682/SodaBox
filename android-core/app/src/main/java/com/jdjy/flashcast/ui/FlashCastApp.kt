package com.jdjy.flashcast.ui

import android.Manifest
import android.content.pm.PackageManager
import android.os.Build
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.unit.dp
import androidx.core.content.ContextCompat
import com.jdjy.flashcast.BuildConfig
import com.jdjy.flashcast.R
import com.jdjy.flashcast.ui.components.AccentCyan
import com.jdjy.flashcast.ui.components.CastGlyph
import com.jdjy.flashcast.ui.components.CastIcon
import com.jdjy.flashcast.ui.components.FullscreenButton
import com.jdjy.flashcast.ui.components.IconAction
import com.jdjy.flashcast.ui.components.StatusDot
import com.jdjy.flashcast.ui.components.formatBitrate
import com.jdjy.flashcast.ui.screens.ReceiverScreen
import com.jdjy.flashcast.ui.screens.SenderScreen
import com.jdjy.flashcast.ui.theme.FlashCastTheme
import com.zui.compose.ZuiAlertDialog
import com.zui.compose.ZuiSegmentedTabs
import com.zui.compose.ZuiText
import com.zui.compose.ZuiTheme
import kotlinx.coroutines.delay

/**
 * 应用主界面：顶部角色切换 + 当前页面 + 底部状态栏。
 * 对应 PC 版 MainWindow 的整体布局。
 *
 * 全屏接收在**本界面内部**完成（而非另开 Activity）：全屏时隐藏顶栏、页面与状态栏，
 * 让画面舞台占满屏幕。这样解码会话与其 SurfaceView 始终是同一个实例，
 * 切换全屏不会中断画面。
 *
 * @param isFullscreen 当前是否处于全屏接收
 * @param onEnterFullscreen 请求进入全屏
 * @param onExitFullscreen 请求退出全屏（参数为 true 表示用户主动退出）
 */
@Composable
fun FlashCastApp(
    viewModel: CastViewModel,
    onRequestCast: () -> Unit,
    isFullscreen: Boolean,
    onEnterFullscreen: () -> Unit,
    onExitFullscreen: (byUser: Boolean) -> Unit,
) {
    val toast by viewModel.toast.collectAsState()
    val appContext = androidx.compose.ui.platform.LocalContext.current
    androidx.compose.runtime.LaunchedEffect(toast) {
        toast?.let {
            android.widget.Toast.makeText(appContext, it, android.widget.Toast.LENGTH_LONG).show()
            viewModel.consumeToast()
        }
    }
    val incoming by viewModel.incoming.collectAsState()
    val role by viewModel.role.collectAsState()
    val message by viewModel.message.collectAsState()
    val receiverState by viewModel.receiverState.collectAsState()
    val senderState by viewModel.senderState.collectAsState()

    val paused by viewModel.paused.collectAsState()
    val linkStatus by viewModel.linkStatus.collectAsState()
    val streaming = receiverState == ReceiverState.CONNECTED || senderState == SenderState.STREAMING && !paused

    BackHandler(enabled = isFullscreen) { onExitFullscreen(true) }
    LaunchedEffect(isFullscreen, receiverState, role) {
        if (isFullscreen && (role != Role.RECEIVER || receiverState != ReceiverState.CONNECTED)) {
            onExitFullscreen(false)
        }
    }

    // ---- 本地网络权限（Android 17 / SDK 37 起强制）----
    // 未授权时局域网内的 UDP 收发会被系统拒绝，因此进入界面即检查：没有就申请，有了才启动接收。
    val context = LocalContext.current
    val localNetworkLauncher = rememberLauncherForActivityResult(
        ActivityResultContracts.RequestPermission(),
    ) { granted ->
        viewModel.refreshLocalNetworkPermission(granted)
    }
    LaunchedEffect(Unit) {
        val granted = if (Build.VERSION.SDK_INT >= 37) {
            ContextCompat.checkSelfPermission(
                context, Manifest.permission.ACCESS_LOCAL_NETWORK,
            ) == PackageManager.PERMISSION_GRANTED
        } else {
            // 旧版本系统没有这项限制，视为已授权
            true
        }
        viewModel.refreshLocalNetworkPermission(granted)
        if (!granted && Build.VERSION.SDK_INT >= 37) {
            localNetworkLauncher.launch(Manifest.permission.ACCESS_LOCAL_NETWORK)
        }
    }

    FlashCastTheme {
        ZuiAlertDialog(
            open = incoming.isNotBlank(),
            onDismissRequest = { viewModel.decide(false) },
            title = "允许这次投屏？",
            message = incoming + "\n仅接受你认识的设备。",
            confirm = "允许",
            cancel = "拒绝",
            onConfirm = { viewModel.decide(true) },
        )
        Box(Modifier.fillMaxSize().background(ZuiTheme.colors.background)) {
            // ================= 普通模式 =================
            Column(
                modifier = if (role == Role.SENDER) Modifier.fillMaxSize().imePadding()
                else Modifier.fillMaxSize(),
            ) {
                if (!isFullscreen) {
                    // ---- 顶部：标题 + 状态 ----
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .statusBarsPadding()
                            .padding(horizontal = 16.dp, vertical = 10.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        Image(
                            painter = painterResource(R.drawable.ic_brand),
                            contentDescription = null,
                            modifier = Modifier.size(26.dp),
                        )
                        Spacer(Modifier.width(8.dp))
                        ZuiText(text = "投屏器", style = ZuiTheme.typography.h2)
                        Spacer(Modifier.width(12.dp))
                        ZuiText(
                            text = "局域网投屏",
                            style = ZuiTheme.typography.caption,
                            color = ZuiTheme.colors.mutedForeground,
                        )
                        Spacer(Modifier.weight(1f))
                        StatusDot(color = if (streaming) AccentCyan else Color(0xFF64748B))
                        Spacer(Modifier.width(6.dp))
                        ZuiText(
                            text = when {
                                senderState == SenderState.CONNECTING -> linkStatus.substringBefore(" · ")
                                senderState == SenderState.STREAMING && paused -> "已暂停"
                                streaming -> "传输中"
                                else -> "就绪"
                            },
                            style = ZuiTheme.typography.caption,
                            color = ZuiTheme.colors.mutedForeground,
                        )
                    }

                    val roles = listOf(Role.RECEIVER, Role.SENDER)
                    ZuiSegmentedTabs(
                        labels = listOf("接收端", "投屏端"),
                        selected = roles.indexOf(role),
                        onSelect = { viewModel.switchRole(roles[it]) },
                        modifier = Modifier.padding(horizontal = 16.dp),
                    ) { index, tint ->
                        CastGlyph(if (roles[index] == Role.RECEIVER) CastIcon.Receive else CastIcon.Cast, tint)
                    }
                    Spacer(Modifier.height(6.dp))

                }

                // 全屏时只改变约束，保持 AndroidView 的父节点和组合位置不变。
                Box(modifier = Modifier.weight(1f).fillMaxWidth()) {
                    if (role == Role.SENDER) {
                        SenderScreen(viewModel = viewModel, onRequestCast = onRequestCast)
                    } else {
                        ReceiverScreen(
                            viewModel = viewModel,
                            fullscreen = isFullscreen,
                            onEnterFullscreen = onEnterFullscreen,
                        )
                    }
                }

                if (!isFullscreen) {
                    // ---- 底部状态栏 ----
                    Row(
                        modifier = Modifier
                            .fillMaxWidth()
                            .background(ZuiTheme.colors.background)
                            .navigationBarsPadding()
                            .padding(horizontal = 16.dp, vertical = 8.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        ZuiText(
                            text = message.text,
                            maxLines = 1,
                            style = ZuiTheme.typography.caption,
                            color = ZuiTheme.colors.mutedForeground,
                            modifier = Modifier.weight(1f),
                        )
                        Spacer(Modifier.width(12.dp))
                        ZuiText(
                            // 从构建信息读取，避免与 build.gradle.kts 里的 versionName 两处维护、改一处忘另一处
                            text = "v${BuildConfig.VERSION_NAME}",
                            style = ZuiTheme.typography.caption,
                            color = ZuiTheme.colors.mutedForeground,
                        )
                    }
                }
            }

            // ================= 全屏接收模式 =================
            if (isFullscreen) {
                // 控制栏可见性：进入时先显示，3 秒无操作后自动隐藏
                var controlsVisible by remember { mutableStateOf(true) }
                LaunchedEffect(controlsVisible) {
                    if (!controlsVisible) return@LaunchedEffect
                    delay(3000)
                    controlsVisible = false
                }

                // 透明点击层：点击画面切换控制栏
                Box(
                    modifier = Modifier
                        .fillMaxSize()
                        .pointerInput(Unit) {
                            detectTapGestures { controlsVisible = !controlsVisible }
                        },
                )

                // 控制层（位于点击层之上，因此自身可被点击）
                if (controlsVisible) {
                    // 顶部信息条
                    val stats by viewModel.recvStats.collectAsState()
                    Row(
                        modifier = Modifier
                            .align(Alignment.TopStart)
                            .fillMaxWidth()
                            .background(Color(0xB3000000))
                            .statusBarsPadding()
                            .padding(horizontal = 20.dp, vertical = 12.dp),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        ZuiText(
                            text = if (receiverState == ReceiverState.CONNECTED) "投屏器 · 接收中" else "投屏器 · 等待连接",
                            style = ZuiTheme.typography.body,
                            color = Color.White,
                        )
                        Spacer(Modifier.weight(1f))
                        ZuiText(
                            text = if (stats.width == 0) "" else "${stats.width}×${stats.height} · ${stats.fps} fps · ${formatBitrate(stats.bitrate)}",
                            style = ZuiTheme.typography.caption,
                            color = Color.White,
                        )
                    }

                    // 底部操作栏
                    val muted by viewModel.muted.collectAsState()
                    Row(
                        modifier = Modifier
                            .align(Alignment.BottomCenter)
                            .fillMaxWidth()
                            .background(Color(0xB3000000))
                            .navigationBarsPadding()
                            .padding(horizontal = 20.dp, vertical = 12.dp),
                        horizontalArrangement = Arrangement.spacedBy(12.dp, Alignment.End),
                        verticalAlignment = Alignment.CenterVertically,
                    ) {
                        IconAction(
                            icon = if (muted) CastIcon.Muted else CastIcon.Sound,
                            tint = Color.White,
                            label = if (muted) "取消静音" else "静音",
                            onClick = { viewModel.setMuted(!muted) },
                        )
                        FullscreenButton(fullscreen = true, onClick = { onExitFullscreen(true) })
                    }
                }
            }
        }
    }
}

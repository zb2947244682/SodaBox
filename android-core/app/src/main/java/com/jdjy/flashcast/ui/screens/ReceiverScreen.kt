package com.jdjy.flashcast.ui.screens

import android.view.SurfaceHolder
import android.view.SurfaceView
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.compose.ui.zIndex
import com.jdjy.flashcast.core.StreamStats
import com.jdjy.flashcast.ui.CastViewModel
import com.jdjy.flashcast.ui.ReceiverState
import com.jdjy.flashcast.ui.components.BrandBlue
import com.jdjy.flashcast.ui.components.CastAction
import com.jdjy.flashcast.ui.components.CastGlyph
import com.jdjy.flashcast.ui.components.CastIcon
import com.jdjy.flashcast.ui.components.FullscreenButton
import com.jdjy.flashcast.ui.components.SectionCard
import com.jdjy.flashcast.ui.components.StatRow
import com.jdjy.flashcast.ui.components.StatusDot
import com.jdjy.flashcast.ui.components.SwitchRow
import com.jdjy.flashcast.ui.components.formatBitrate
import com.zui.compose.ZuiSeparator
import com.zui.compose.ZuiText
import com.zui.compose.ZuiTheme

/**
 * 接收端页面：等待并显示来自局域网内其他设备的投屏画面。
 * 对应 PC 版的接收端标签页。
 *
 * @param fullscreen 是否处于全屏接收模式。全屏时画面铺满，隐藏其余卡片。
 */
@Composable
fun ReceiverScreen(
    viewModel: CastViewModel,
    fullscreen: Boolean,
    onEnterFullscreen: () -> Unit,
) {
    val receiverState by viewModel.receiverState.collectAsState()
    val stats by viewModel.recvStats.collectAsState()
    val muted by viewModel.muted.collectAsState()
    val autoFullscreen by viewModel.autoFullscreen.collectAsState()
    val unattended by viewModel.unattended.collectAsState()
    val peer by viewModel.peer.collectAsState()
    val addresses by viewModel.addresses.collectAsState()

    // 自动全屏：勾选开关且收到画面时自动进入（用户手动退出过则本次连接内不再自动进入）
    LaunchedEffect(receiverState, autoFullscreen) {
        if (autoFullscreen && receiverState == ReceiverState.CONNECTED && !viewModel.suppressAutoFullscreen) {
            onEnterFullscreen()
        }
    }

    val scroll = rememberScrollState()
    Column(
        modifier = if (fullscreen) Modifier.fillMaxSize().background(Color.Black)
        else Modifier.fillMaxSize().verticalScroll(scroll).padding(horizontal = 16.dp, vertical = 12.dp),
        verticalArrangement = Arrangement.spacedBy(14.dp),
    ) {
        // ---- 画面舞台 ----
        Column stage@{
            // 舞台圆角：SurfaceView 是独立于 Compose 的原生图层，直接对它 clip 会触发
            // 离屏渲染并裁切同层的提示文字。因此仅在"未连接"（无画面）时启用圆角裁切，
            // 收到画面后改用直角，避免与原生图层冲突。
            val stageShape = RoundedCornerShape(14.dp)
            Box(
                contentAlignment = Alignment.Center,
                modifier = if (fullscreen) Modifier.fillMaxSize().background(Color.Black)
                else Modifier.fillMaxWidth().aspectRatio(16f / 9f)
                    .then(if (receiverState == ReceiverState.CONNECTED) Modifier else Modifier.clip(stageShape))
                    .background(Color.Black, stageShape),
            ) {
                // 始终创建 SurfaceView：接收端的启动依赖它的就绪回调
                val aspect = if (stats.width > 0 && stats.height > 0) {
                    stats.width.toFloat() / stats.height
                } else 16f / 9f
                SurfaceStage(viewModel, Modifier.aspectRatio(aspect))
                if (!fullscreen && receiverState == ReceiverState.CONNECTED) {
                    FullscreenButton(
                        fullscreen = false,
                        onClick = onEnterFullscreen,
                        modifier = Modifier.align(Alignment.BottomEnd).padding(6.dp),
                    )
                }

                // 未连接时覆盖提示。 SurfaceView 的 z 序低于 Compose 内容，
                // 这里用 zIndex 明确叠放顺序，避免被原生图层遮挡。
                if (receiverState != ReceiverState.CONNECTED) {
                    Box(
                        modifier = Modifier
                            .fillMaxSize()
                            .background(Color.Black)
                            .zIndex(1f),
                    ) {
                        WaitingOverlay(
                            state = receiverState,
                            name = viewModel.deviceName,
                            ip = addresses.firstOrNull()?.address ?: "--",
                        )
                    }
                }
            }

            if (fullscreen) return@stage
            Spacer(Modifier.height(8.dp))

            ZuiText(
                text = if (receiverState == ReceiverState.CONNECTED && stats.width > 0) {
                    "${stats.width}×${stats.height} · ${stats.fps} fps · ${formatBitrate(stats.bitrate)}"
                } else if (receiverState == ReceiverState.CONNECTED) "正在接收画面" else "在投屏端选择本机或输入 IP",
                style = ZuiTheme.typography.caption,
                color = ZuiTheme.colors.mutedForeground,
            )
        }

        if (fullscreen) return@Column
        // ---- 接收服务 ----
        SectionCard(title = "接收服务", subtitle = peer) {
            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                StatusDot(
                    color = when (receiverState) {
                        ReceiverState.LISTENING -> Color(0xFF22C55E)
                        ReceiverState.CONNECTED -> BrandBlue
                        ReceiverState.PORT_BUSY, ReceiverState.WAITING_NETWORK -> Color(0xFFF59E0B)
                        ReceiverState.IDLE -> Color(0xFF64748B)
                    },
                )
                Spacer(Modifier.width(8.dp))
                Column(modifier = Modifier.weight(1f)) {
                    ZuiText(text = if (receiverState == ReceiverState.LISTENING && unattended) "自动接受投屏" else receiverStatusText(receiverState))
                }
                when (receiverState) {
                    // 等待网络时无需按钮：网络就绪后会自动开始侦听
                    ReceiverState.WAITING_NETWORK -> Unit
                    ReceiverState.IDLE, ReceiverState.PORT_BUSY ->
                        CastAction(CastIcon.Receive, "开启接收", onClick = { viewModel.startReceiver() })
                    ReceiverState.CONNECTED -> CastAction(CastIcon.Disconnect, "断开投屏", onClick = viewModel::disconnectPeer)
                    else -> CastAction(CastIcon.Stop, "停止接收", onClick = { viewModel.toggleReceiver() })
                }
            }
            SwitchRow(
                icon = CastIcon.Auto,
                text = "自动接受投屏",
                subtitle = "自动接受局域网投屏，仅在可信网络开启",
                checked = unattended,
                onCheckedChange = viewModel::changeUnattended,
            )
        }

        // ---- 播放与统计 ----
        SectionCard(title = "高级设置 · 播放与状态") {
            SwitchRow(
                icon = CastIcon.Expand,
                text = "收到画面自动全屏",
                subtitle = "投屏端断开时自动退出；手动退出后本次连接内不再自动全屏",
                checked = autoFullscreen,
                onCheckedChange = { viewModel.setAutoFullscreen(it) },
            )
            SwitchRow(
                icon = CastIcon.Sound,
                text = "播放投屏声音",
                subtitle = "关闭后本机只显示画面，不影响投屏端",
                checked = !muted,
                onCheckedChange = { viewModel.setMuted(!it) },
            )
            if (receiverState == ReceiverState.CONNECTED) {
                ZuiSeparator()
                Spacer(Modifier.height(8.dp))
                StatsBlock(stats)
            }
        }
    }
}

/**
 * 画面渲染层：内嵌一个 [SurfaceView] 作为解码器的渲染目标。
 * Surface 的创建与销毁由系统回调驱动：就绪时通知 ViewModel 开始接收，销毁时停止。
 *
 * 普通与全屏模式共用同一个 SurfaceView，按实际视频宽高比居中。
 */
@Composable
private fun SurfaceStage(viewModel: CastViewModel, modifier: Modifier) {
    AndroidView(
        factory = { context ->
            SurfaceView(context).apply {
                holder.addCallback(object : SurfaceHolder.Callback {
                    override fun surfaceCreated(holder: SurfaceHolder) {
                        viewModel.attachReceiverSurface(holder.surface)
                    }

                    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
                        // 尺寸变化不影响解码，解码器会自行适配显示比例
                    }

                    override fun surfaceDestroyed(holder: SurfaceHolder) {
                        viewModel.detachReceiverSurface(holder.surface)
                    }
                })
            }
        },
        modifier = modifier,
    )
}

/** 未收到画面时的覆盖提示，突出显示本机 IP */
@Composable
private fun WaitingOverlay(state: ReceiverState, ip: String, name: String) {
    val context = androidx.compose.ui.platform.LocalContext.current
    Box(
        modifier = Modifier
            .fillMaxSize()
            // 四周留足内边距，文字不会被舞台边界裁切
            .padding(horizontal = 20.dp, vertical = 16.dp),
        contentAlignment = Alignment.Center,
    ) {
        Column(
            horizontalAlignment = Alignment.CenterHorizontally,
            // 统一用 spacedBy 控制间距，避免元素挤在一起
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            ZuiText(
                text = name,
                style = ZuiTheme.typography.h2,
                color = Color(0xFF97BFFF),
            )
            ZuiText(
                text = if (state == ReceiverState.PORT_BUSY) "端口被占用" else "等待投屏端连接",
                style = ZuiTheme.typography.body,
                align = TextAlign.Center,
            )
            ZuiText(
                text = "本机 IP · 点按复制",
                style = ZuiTheme.typography.caption,
                color = ZuiTheme.colors.mutedForeground,
                align = TextAlign.Center,
            )
            Row(
                verticalAlignment = Alignment.CenterVertically,
                modifier = Modifier.clickable(enabled = ip != "--", onClickLabel = "复制本机 IP") {
                    context.getSystemService(android.content.ClipboardManager::class.java)
                        .setPrimaryClip(android.content.ClipData.newPlainText("IP", ip))
                    android.widget.Toast.makeText(context, "已复制 IP", android.widget.Toast.LENGTH_SHORT).show()
                },
            ) {
                ZuiText(ip, style = ZuiTheme.typography.h2, color = Color(0xFFA8CAFF))
                Spacer(Modifier.width(8.dp))
                CastGlyph(CastIcon.Copy, Color(0xFFA8CAFF))
            }
        }
    }
}

/** 本机地址列表：Wi-Fi 优先，并标注网络类型 */
@Composable
internal fun AddressList(addresses: List<com.jdjy.flashcast.core.LocalAddress>) {
    if (addresses.isEmpty()) {
        ZuiText(
            text = "未检测到局域网 IP，请检查 Wi-Fi 是否已连接",
            style = ZuiTheme.typography.caption,
            color = ZuiTheme.colors.mutedForeground,
        )
        return
    }
    addresses.forEach { local ->
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(vertical = 4.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            ZuiText(
                text = if (local.isWifi) "Wi-Fi" else "以太网",
                style = ZuiTheme.typography.caption,
                color = Color(0xFF97BFFF),
            )
            Spacer(Modifier.width(10.dp))
            ZuiText(text = local.address, style = ZuiTheme.typography.label)
        }
    }
}

/** 把接收状态翻译成用户可读的文字 */
internal fun receiverStatusText(state: ReceiverState): String = when (state) {
    ReceiverState.IDLE -> "接收已停止"
    ReceiverState.WAITING_NETWORK -> "等待网络 · 请连接 Wi-Fi"
    ReceiverState.LISTENING -> "等待投屏连接"
    ReceiverState.CONNECTED -> "正在接收投屏"
    ReceiverState.PORT_BUSY -> "视频端口被占用，本机可能已有实例在接收"
}

/** 四项实时统计：分辨率、帧率、码率、编码 */
@Composable
internal fun StatsBlock(stats: StreamStats) {
    StatRow("分辨率", if (stats.width > 0) "${stats.width}×${stats.height}" else "—")
    StatRow("帧率", if (stats.fps > 0) "${stats.fps} fps" else "—")
    // 静止画面下编码器不产出，瞬时码率会归零；此时退回平均码率，避免显示 "—"
    StatRow("码率", formatBitrate(if (stats.bitrate > 0) stats.bitrate else stats.averageBitrate))
    StatRow("编码", stats.codec.ifEmpty { "—" })
}

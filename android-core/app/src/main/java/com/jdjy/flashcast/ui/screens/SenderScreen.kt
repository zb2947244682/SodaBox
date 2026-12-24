package com.jdjy.flashcast.ui.screens

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import com.jdjy.flashcast.core.CaptureBitrate
import com.jdjy.flashcast.core.CaptureFrameRate
import com.jdjy.flashcast.core.CaptureResolution
import com.jdjy.flashcast.core.DiscoveredDevice
import com.jdjy.flashcast.core.StreamStats
import com.jdjy.flashcast.ui.CastViewModel
import com.jdjy.flashcast.ui.SenderState
import com.jdjy.flashcast.ui.components.AccentCyan
import com.jdjy.flashcast.ui.components.ActionStyle
import com.jdjy.flashcast.ui.components.BrandBlue
import com.jdjy.flashcast.ui.components.CastAction
import com.jdjy.flashcast.ui.components.CastGlyph
import com.jdjy.flashcast.ui.components.CastIcon
import com.jdjy.flashcast.ui.components.IconAction
import com.jdjy.flashcast.ui.components.SectionCard
import com.jdjy.flashcast.ui.components.StatusDot
import com.jdjy.flashcast.ui.components.SwitchRow
import com.journeyapps.barcodescanner.ScanContract
import com.journeyapps.barcodescanner.ScanOptions
import com.zui.compose.ButtonVariant
import com.zui.compose.ZuiActionSheet
import com.zui.compose.ZuiButton
import com.zui.compose.ZuiChoiceGroup
import com.zui.compose.ZuiDialog
import com.zui.compose.ZuiHeading
import com.zui.compose.ZuiInput
import com.zui.compose.ZuiSeparator
import com.zui.compose.ZuiText
import com.zui.compose.ZuiTheme
import com.zui.compose.ZuiWrap

/**
 * 投屏端页面：把本机屏幕分享到局域网内的接收端。
 * 对应 PC 版的投屏端标签页。
 *
 * @param onRequestCast 点击"一键投屏"时触发；界面层负责拉起系统屏幕采集授权
 */
@Composable
fun SenderScreen(
    viewModel: CastViewModel,
    onRequestCast: () -> Unit,
) {
    val senderState by viewModel.senderState.collectAsState()
    val devices by viewModel.devices.collectAsState()
    val scanning by viewModel.scanning.collectAsState()
    val targetHost by viewModel.targetHost.collectAsState()
    var settings by remember { mutableStateOf(false) }
    var editing by remember { mutableStateOf<DiscoveredDevice?>(null) }
    val paused by viewModel.paused.collectAsState()
    val status by viewModel.linkStatus.collectAsState()
    val context = androidx.compose.ui.platform.LocalContext.current
    val scanner = androidx.activity.compose.rememberLauncherForActivityResult(ScanContract()) { result ->
        val code = result.contents ?: return@rememberLauncherForActivityResult
        val ip = code.removePrefix("flashcast://")
        if (code.startsWith("flashcast://") && ip.split('.').size == 4 &&
            ip.split('.').all { it.length in 1..3 && it.all(Char::isDigit) && it.toIntOrNull() in 0..255 }) {
            viewModel.setTargetHost(ip)
            onRequestCast()
        } else android.widget.Toast.makeText(context, "请扫描电脑接收页面的二维码", android.widget.Toast.LENGTH_SHORT).show()
    }
    editing?.let { d ->
        var alias by remember(d) { mutableStateOf(d.alias) }
        ZuiDialog(open = true, onDismissRequest = { editing = null }) {
            ZuiHeading("设备备注")
            ZuiInput(alias, { alias = it.take(28) }, Modifier.fillMaxWidth(), placeholder = d.name, label = "设备备注")
            ZuiWrap {
                ZuiButton({ editing = null }, variant = ButtonVariant.Outline) { ZuiText("取消") }
                ZuiButton({
                    viewModel.saveDevice(d, alias, d.favorite)
                    editing = null
                }) { ZuiText("保存") }
            }
        }
    }
    val resolution by viewModel.resolution.collectAsState()
    val frameRate by viewModel.frameRate.collectAsState()
    val bitrate by viewModel.bitrate.collectAsState()
    val lowLatency by viewModel.lowLatency.collectAsState()
    val withAudio by viewModel.withAudio.collectAsState()
    val useMic by viewModel.useMic.collectAsState()
    val stats by viewModel.sendStats.collectAsState()
    val addresses by viewModel.addresses.collectAsState()

    val casting = senderState != SenderState.IDLE
    val granted by viewModel.localNetworkGranted.collectAsState()
    androidx.compose.runtime.LaunchedEffect(addresses, granted) {
        if (granted && addresses.isNotEmpty() && !casting) viewModel.scanDevices()
    }

    Column(Modifier.fillMaxSize()) {
        Column(
            modifier = Modifier.weight(1f).fillMaxWidth()
                .verticalScroll(rememberScrollState())
                .padding(horizontal = 16.dp, vertical = 12.dp),
            verticalArrangement = Arrangement.spacedBy(14.dp),
        ) {
            if (casting) {
                CastingCard(status, targetHost, stats)
                CastAction(if (paused) CastIcon.Play else CastIcon.Pause, if (paused) "继续投屏" else "暂停画面和声音", viewModel::togglePause,
                    Modifier.fillMaxWidth(), enabled = senderState == SenderState.STREAMING || paused)
            }

            // ---- 发现接收端（投屏中收起：此时更换目标没有意义）----
            if (!casting) SectionCard(title = "发现接收端") {
                Row(
                    modifier = Modifier.fillMaxWidth(),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    ZuiText(
                        text = if (scanning) "正在扫描…" else "同一局域网内的设备会显示在这里",
                        style = ZuiTheme.typography.caption,
                        color = ZuiTheme.colors.mutedForeground,
                        modifier = Modifier.weight(1f),
                    )
                    IconAction(
                        icon = CastIcon.Refresh,
                        label = if (scanning) "扫描中" else "重新扫描",
                        onClick = { viewModel.scanDevices() },
                        enabled = !scanning,
                    )
                }
                Spacer(Modifier.height(6.dp))
                if (devices.isEmpty()) {
                    if (!scanning) {
                        ZuiText(
                            text = "未发现接收端，可在下方手动输入 IP",
                            style = ZuiTheme.typography.caption,
                            color = ZuiTheme.colors.mutedForeground,
                        )
                    }
                } else {
                    devices.forEach { device ->
                        DeviceRow(
                            device = device,
                            selected = device.address == targetHost,
                            star = { viewModel.saveDevice(device, device.alias, !device.favorite) },
                            rename = { editing = device },
                            onClick = { viewModel.pickDevice(device) },
                        )
                    }
                }
            }

            // ---- 接收端 IP ----
            if (!casting) SectionCard(title = "连接接收端") {
                CastAction(
                    icon = CastIcon.Scan,
                    text = "扫码连接电脑",
                    modifier = Modifier.fillMaxWidth().height(48.dp),
                    onClick = {
                        scanner.launch(
                            ScanOptions()
                                .setDesiredBarcodeFormats(ScanOptions.QR_CODE)
                                .setOrientationLocked(false)
                                .setBeepEnabled(false)
                                .setPrompt("扫描电脑接收页面的二维码"),
                        )
                    },
                )
                Spacer(Modifier.height(16.dp))
                ZuiSeparator()
                Spacer(Modifier.height(16.dp))
                ZuiText("手动输入 IP", style = ZuiTheme.typography.label)
                Spacer(Modifier.height(8.dp))
                val prefix = addresses.firstOrNull()?.address?.split(".")?.take(3)?.joinToString(".")?.plus(".") ?: ""
                ZuiInput(
                    value = targetHost,
                    onValueChange = viewModel::setTargetHost,
                    placeholder = "例如 192.168.1.20 或直接输入 20",
                    label = "手动输入 IP",
                    keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Ascii, imeAction = ImeAction.Done),
                    modifier = Modifier.fillMaxWidth(),
                )
                if (prefix.isNotEmpty()) {
                    ZuiText("当前网段 $prefix" + "XXX", style = ZuiTheme.typography.caption, color = ZuiTheme.colors.mutedForeground)
                }
            }

            SectionCard(title = "投屏设置", subtitle = listOf(resolution.label, frameRate.label, bitrate.label,
                if (!withAudio) "无声" else if (useMic) "麦克风" else "系统声音").joinToString(" · ")) {
                CastAction(CastIcon.Tune, if (casting) "调整画质" else "画质与声音", { settings = true }, Modifier.fillMaxWidth())
            }
            if (settings) {
                var res by remember { mutableStateOf(resolution) }
                var fps by remember { mutableStateOf(frameRate) }
                var rate by remember { mutableStateOf(bitrate) }
                var low by remember { mutableStateOf(lowLatency) }
                var auto by remember { mutableStateOf(viewModel.adaptive.value) }
                ZuiActionSheet(
                    open = true,
                    onDismissRequest = { settings = false },
                    footer = {
                        CastAction(CastIcon.Check, "应用设置", {
                            viewModel.applyQuality(res, fps, rate, low, auto)
                            settings = false
                        }, Modifier.fillMaxWidth(), style = ActionStyle.Primary)
                    },
                ) {
                    ZuiText("画质预设", style = ZuiTheme.typography.body)
                    ZuiChoiceGroup(
                        items = listOf("流畅", "均衡", "高清", "原画"),
                        isSelected = { it == when (Triple(res, fps, rate)) {
                            Triple(CaptureResolution.HD, CaptureFrameRate.FPS_20, CaptureBitrate.LOW) -> "流畅"
                            Triple(CaptureResolution.FULL_HD, CaptureFrameRate.FPS_30, CaptureBitrate.MEDIUM) -> "均衡"
                            Triple(CaptureResolution.FULL_HD, CaptureFrameRate.FPS_30, CaptureBitrate.ULTRA) -> "高清"
                            Triple(CaptureResolution.NATIVE, CaptureFrameRate.FPS_30, CaptureBitrate.MAX) -> "原画"
                            else -> ""
                        } },
                        labelOf = { it },
                        onSelect = {
                            fps = if (it == "流畅") CaptureFrameRate.FPS_20 else CaptureFrameRate.FPS_30
                            res = when (it) {
                                "流畅" -> CaptureResolution.HD
                                "原画" -> CaptureResolution.NATIVE
                                else -> CaptureResolution.FULL_HD
                            }
                            rate = when (it) {
                                "流畅" -> CaptureBitrate.LOW
                                "高清" -> CaptureBitrate.ULTRA
                                "原画" -> CaptureBitrate.MAX
                                else -> CaptureBitrate.MEDIUM
                            }
                        },
                    )
                    if (!casting) {
                        SwitchRow(
                            icon = CastIcon.Sound,
                            text = "传输声音",
                            subtitle = when {
                                useMic -> "发送麦克风声音，请使用耳机避免回声"
                                else -> "发送允许录制的媒体和游戏声音，需要录音权限"
                            },
                            checked = withAudio,
                            onCheckedChange = { viewModel.setWithAudio(it) },
                            enabled = true,
                        )
                        SwitchRow(
                            icon = CastIcon.Mic,
                            text = "使用麦克风",
                            subtitle = "关闭时采集系统内部播放的声音",
                            checked = useMic,
                            onCheckedChange = {
                                viewModel.setUseMic(it)
                            },
                            enabled = withAudio,
                        )
                        ZuiSeparator()
                    }
                    ZuiText(text = "分辨率", style = ZuiTheme.typography.label)
                    ZuiChoiceGroup(
                        items = CaptureResolution.entries.toList(),
                        isSelected = { it == res },
                        labelOf = { it.label },
                        onSelect = { res = it },
                    )
                    ZuiText(
                        text = "按屏幕比例采集，最高为原生尺寸。设备不支持时自动降低规格。",
                        style = ZuiTheme.typography.caption,
                        color = ZuiTheme.colors.mutedForeground,
                    )

                    ZuiText(text = "帧率", style = ZuiTheme.typography.label)
                    ZuiChoiceGroup(
                        items = CaptureFrameRate.entries.toList(),
                        isSelected = { it == fps },
                        labelOf = { it.label },
                        onSelect = { fps = it },
                    )

                    ZuiText(text = "码率", style = ZuiTheme.typography.label)
                    ZuiChoiceGroup(
                        items = CaptureBitrate.entries.toList(),
                        isSelected = { it == rate },
                        labelOf = { "${it.label}" },
                        onSelect = { rate = it },
                    )
                    ZuiText(
                        text = rate.hint,
                        style = ZuiTheme.typography.caption,
                        color = ZuiTheme.colors.mutedForeground,
                    )
                    SwitchRow(
                        icon = CastIcon.Fast,
                        text = "优先低延迟",
                        subtitle = "优先实时编码，减少帧重排并保持所选码率",
                        checked = low,
                        onCheckedChange = { low = it },
                    )
                    SwitchRow(CastIcon.Adaptive, text = "自适应码率", subtitle = "连接不稳时降低码率，恢复后回到所选值",
                        checked = auto, onCheckedChange = { auto = it })
                }
            }
        }

        // 操作栏独立占位，滚动到最后一项时也不会遮住设置。
        ZuiSeparator()
        Box(Modifier.fillMaxWidth().padding(start = 16.dp, end = 16.dp, top = 10.dp)) {
            if (casting) {
                CastAction(
                    icon = CastIcon.Stop,
                    style = ActionStyle.Danger,
                    text = "停止投屏",
                    onClick = { viewModel.stopSender() },
                    modifier = Modifier.fillMaxWidth(),
                )
            } else {
                CastAction(
                    icon = CastIcon.Cast,
                    style = ActionStyle.Primary,
                    text = "一键投屏",
                    onClick = onRequestCast,
                    modifier = Modifier.fillMaxWidth().height(48.dp),
                    enabled = targetHost.isNotBlank() && addresses.isNotEmpty(),
                )
            }
        }
    }
}

/** 投屏状态、目标设备与实时数据。 */
@Composable
private fun CastingCard(
    status: String,
    targetHost: String,
    stats: StreamStats,
) {
    SectionCard(title = "投屏状态") {
        Row(
            modifier = Modifier.fillMaxWidth(),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            StatusDot(color = AccentCyan)
            Spacer(Modifier.width(8.dp))
            ZuiText(
                text = status,
                style = ZuiTheme.typography.label,
            )
        }
        Spacer(Modifier.height(6.dp))
        ZuiText(
            text = "投屏到 $targetHost",
            style = ZuiTheme.typography.caption,
            color = ZuiTheme.colors.mutedForeground,
        )
        Spacer(Modifier.height(12.dp))
        ZuiSeparator()
        Spacer(Modifier.height(12.dp))
        if (stats.width > 0 && stats.averageBitrate > 0) StatsBlock(stats)
    }
}

/** 发现列表中的一台设备 */
@Composable
private fun DeviceRow(
    device: DiscoveredDevice,
    selected: Boolean,
    star: () -> Unit,
    rename: () -> Unit,
    onClick: () -> Unit,
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(vertical = 2.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Row(
            Modifier.weight(1f).clip(RoundedCornerShape(12.dp))
                .background(if (selected) BrandBlue.copy(alpha = 0.2f) else Color.Transparent)
                .clickable(role = androidx.compose.ui.semantics.Role.Button, onClick = onClick)
                .padding(horizontal = 8.dp, vertical = 10.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            val type = if (device.name.startsWith("Android")) CastIcon.Phone else CastIcon.Monitor
            CastGlyph(if (selected) CastIcon.Check else type,
                if (device.online) AccentCyan else Color(0xFF8493A9))
            Spacer(Modifier.width(10.dp))
            Column(Modifier.weight(1f)) {
                ZuiText(device.alias.ifEmpty { device.name }, style = ZuiTheme.typography.label, maxLines = 1)
                ZuiText(device.address + if (device.online) "" else " · 离线",
                    style = ZuiTheme.typography.caption, color = ZuiTheme.colors.mutedForeground)
            }
        }
        val name = device.alias.ifEmpty { device.name }
        IconAction(CastIcon.Star, if (device.favorite) "取消收藏 $name" else "收藏 $name", star,
            tint = if (device.favorite) Color(0xFFFFC857) else Color(0xFF94A3B8), selected = device.favorite)
        IconAction(CastIcon.Edit, "编辑 $name 的备注", rename)
    }
}

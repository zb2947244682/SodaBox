package com.jdjy.rapidgba

import androidx.compose.foundation.background
import androidx.compose.foundation.selection.toggleable
import androidx.compose.ui.semantics.Role
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.unit.dp

internal enum class RecordingChoice { VIDEO, ZIP, CANCEL }

@Composable
internal fun RecordingDialog(onChoice: (RecordingChoice) -> Unit) {
    ConsoleDialog(onDismissRequest = { onChoice(RecordingChoice.CANCEL) }) {
        Box(Modifier.fillMaxWidth()) {
            Column(Modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(14.dp)) {
                Label("录像已保存，是否分享？", 18, ink, true)
                Label("ZIP 包含 ROM、存档、截图和全部录像。", 13, sub)
                ActionList {
                    MenuAction("分享视频", true) { onChoice(RecordingChoice.VIDEO) }
                    MenuAction("分享 ZIP") { onChoice(RecordingChoice.ZIP) }
                    MenuAction("取消") { onChoice(RecordingChoice.CANCEL) }
                }
            }
        }
    }
}

@Composable
internal fun StartRecordingDialog(
    denied: Boolean,
    fullScreen: Boolean,
    onFullScreen: (Boolean) -> Unit,
    showInputs: Boolean,
    onInputs: (Boolean) -> Unit,
    onStart: (Boolean) -> Unit,
    shareZip: (() -> Unit)?,
    screenshot: (Boolean) -> Unit,
    cancel: () -> Unit,
) {
    var withVoice by remember(denied) { mutableStateOf(false) }
    RecordingSheet(cancel, shareZip, screenshot, false, actions = {
        MenuRow {
            MenuTile("取消", false, cancel)
            MenuTile("开始录制", true) { onStart(withVoice) }
        }
    }) {
        Label("录像设置", 17, ink, true)
        Label(
            if (denied) "未获得麦克风权限，可取消勾选后仅录游戏原声。"
            else "默认仅录游戏原声。勾选麦克风后，还会录入人声和环境声。",
            13, sub,
        )
        ActionList {
            GameCheckBox("全屏录制", fullScreen, onFullScreen)
            GameCheckBox("按钮操作", showInputs, onInputs)
            GameCheckBox("录制麦克风", withVoice) { withVoice = it }
        }
    }
}

// Both cores share the same portrait sheet and wide two-column layout.
@Composable
internal fun RecordingSheet(
    cancel: () -> Unit, shareZip: (() -> Unit)?, screenshot: (Boolean) -> Unit,
    recording: Boolean, actions: @Composable () -> Unit, controls: @Composable () -> Unit,
) {
    ConsoleDialog(onDismissRequest = cancel, scrollContent = false) {
        @Composable fun sharing() {
            Label("分享", 17, ink, true)
            MenuRow {
                MenuTile("截屏分享") { screenshot(false) }
                MenuTile("带壳截屏分享") { screenshot(true) }
            }
            if (shareZip != null) MenuAction(if(recording) "停止并分享 ZIP" else "分享 ZIP", onClick = shareZip)
        }
        BoxWithConstraints(Modifier.fillMaxWidth()) {
            val wide = maxWidth >= 540.dp && maxWidth > maxHeight
            val spacing = Arrangement.spacedBy(if(wide) 8.dp else 12.dp)
            val scroll = Modifier.fillMaxWidth().verticalScroll(rememberScrollState())
            if (wide) {
                Row(scroll, horizontalArrangement = Arrangement.spacedBy(20.dp)) {
                    Column(Modifier.weight(.56f), verticalArrangement = spacing) { controls() }
                    Column(Modifier.weight(.44f), verticalArrangement = spacing) { actions(); sharing() }
                }
            } else {
                Column(scroll, verticalArrangement = spacing) {
                    controls()
                    actions()
                    Spacer(Modifier.fillMaxWidth().height(2.dp).background(palette.edge))
                    sharing()
                }
            }
        }
    }
}

@Composable
internal fun GameCheckBox(label: String, checked: Boolean, change: (Boolean) -> Unit) {
    Row(
        Modifier.fillMaxWidth().toggleable(checked, role = Role.Checkbox, onValueChange = change)
            .heightIn(min = 42.dp).padding(horizontal = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
        horizontalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        val shape = RoundedCornerShape(5.dp)
        Box(
            Modifier.size(21.dp).border(1.dp, accent, shape)
                .background(if (checked) accent else Color.Transparent, shape),
            contentAlignment = Alignment.Center,
        ) {
            if (checked && !com.jdjy.theme.Art("check",Modifier.size(19.dp))) Label("✓", 14, panel, true)
        }
        Label(label, 15, ink, true)
    }
}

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
    ConsoleDialog(onDismissRequest = cancel, scrollContent = false) {
        @Composable
        fun screenshots() {
            Label("分享", 17, ink, true)
            if (shareZip != null) MenuAction("分享 ZIP", onClick = shareZip)
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                MenuTile("截屏分享") { screenshot(false) }
                MenuTile("带壳截屏分享") { screenshot(true) }
            }
        }
        @Composable
        fun recording() {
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
            Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(10.dp)) {
                MenuTile("取消", false, cancel)
                MenuTile("开始录制", true) { onStart(withVoice) }
            }
        }
        BoxWithConstraints(Modifier.fillMaxWidth()) {
            val spacing = Arrangement.spacedBy(12.dp)
            if (maxWidth >= 540.dp && maxWidth > maxHeight) {
                Row(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()),
                    horizontalArrangement = Arrangement.spacedBy(24.dp)) {
                    Column(Modifier.weight(.42f), verticalArrangement = spacing) { screenshots() }
                    Column(Modifier.weight(.58f), verticalArrangement = spacing) { recording() }
                }
            } else {
                Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()), verticalArrangement = spacing) {
                    screenshots()
                    Spacer(Modifier.fillMaxWidth().height(1.dp).background(sub.copy(alpha = .3f)))
                    recording()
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
            if (checked) Label("✓", 14, panel, true)
        }
        Label(label, 15, ink, true)
    }
}

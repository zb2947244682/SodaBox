package com.jdjy.scan

import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.layout.*
import androidx.compose.ui.unit.dp
import android.content.Context
import android.net.Uri
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import com.jdjy.litebox.*

internal const val scanPlatform = "NDS"
internal val ink @Composable get() = com.jdjy.litebox.ink
internal val sub @Composable get() = com.jdjy.litebox.sub
internal val accent @Composable get() = com.jdjy.litebox.accent
internal val danger @Composable get() = Color(0xffffb4ab)
@Composable internal fun Label(t: String, size: Int = 15, c: Color = ink, bold: Boolean = false,
    m: Modifier = Modifier, literal: Boolean = false) = com.jdjy.litebox.Label(t, size, c, bold, m, literal)
@Composable internal fun ConsoleDialog(onDismissRequest: () -> Unit, content: @Composable () -> Unit) =
    com.jdjy.litebox.ConsoleDialog(onDismissRequest) { content() }
@Composable internal fun ConsolePanel(content: @Composable () -> Unit) =
    com.jdjy.litebox.ConsolePanel { content() }
@Composable internal fun MenuAction(label: String, active: Boolean = false, click: () -> Unit) =
    com.jdjy.litebox.MenuAction(label, active, click)
@Composable internal fun ConsoleAction(label: String, active: Boolean = false, click: () -> Unit) =
    com.jdjy.litebox.ConsoleAction(label, active, click)
internal fun Context.clientTrees(destination: Uri) = listOf(destination)

internal suspend fun Context.installScanned(destination: Uri, source: Uri, confirm: suspend (String) -> Boolean) {
    importDsFile(destination, source, confirm = confirm)
}

@Composable
internal fun GameCheckBox(label: String, checked: Boolean, change: (Boolean) -> Unit) {
    Row(Modifier.fillMaxWidth().toggleable(checked, role = androidx.compose.ui.semantics.Role.Checkbox,
        onValueChange = change).padding(vertical = 10.dp)) {
        Label(if (checked) "☑" else "☐", 19, accent, m = Modifier.width(34.dp))
        Label(label, 15, ink, true)
    }
}

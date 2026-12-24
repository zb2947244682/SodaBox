package com.jdjy.scan

import android.content.Context
import android.net.Uri
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import com.jdjy.rapidgba.*

internal const val scanPlatform = "GBA"
internal val ink @Composable get() = com.jdjy.rapidgba.ink
internal val sub @Composable get() = com.jdjy.rapidgba.sub
internal val accent @Composable get() = com.jdjy.rapidgba.accent
internal val danger @Composable get() = palette.danger
@Composable internal fun Label(t: String, size: Int = 15, c: Color = ink, bold: Boolean = false,
    m: Modifier = Modifier, literal: Boolean = false) = com.jdjy.rapidgba.Label(t, size, c, bold, m, literal)
@Composable internal fun ConsoleDialog(onDismissRequest: () -> Unit, content: @Composable () -> Unit) =
    com.jdjy.rapidgba.ConsoleDialog(onDismissRequest) { content() }
@Composable internal fun ConsolePanel(content: @Composable () -> Unit) =
    com.jdjy.rapidgba.ConsolePanel { content() }
@Composable internal fun MenuAction(label: String, active: Boolean = false, click: () -> Unit) =
    com.jdjy.rapidgba.MenuAction(label, active, click)
@Composable internal fun ConsoleAction(label: String, active: Boolean = false, click: () -> Unit) =
    com.jdjy.rapidgba.ConsoleAction(label, active, click)
@Composable internal fun GameCheckBox(label: String, checked: Boolean, change: (Boolean) -> Unit) =
    com.jdjy.rapidgba.GameCheckBox(label, checked, change)

internal fun Context.clientTrees(destination: Uri): List<Uri> = listOfNotNull(destination,
    getSharedPreferences("library", 0).getString("tree", null)?.let(Uri::parse)).distinct()

internal suspend fun Context.installScanned(destination: Uri, source: Uri, confirm: suspend (String) -> Boolean) {
    importLibraryFile(this, destination, source, confirm) { name ->
        val existing = children(contentResolver, destination, android.provider.DocumentsContract.getTreeDocumentId(destination))
        if (existing.any { it.first.name.equals(name, true) || it.first.name.equals(gameBase(name), true) }
            && !confirm(name)) throw ReceiveFailure("已跳过")
        false
    }
}

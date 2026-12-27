package com.jdjy.download

import com.jdjy.feedback.LocalGameColors
import androidx.compose.foundation.selection.toggleable
import androidx.compose.foundation.text.BasicText
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.graphics.Color
import kotlinx.coroutines.*
import android.net.Uri
import java.io.File

import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.unit.*

private var nameGeneration by mutableIntStateOf(0)
@Composable internal fun gameAlias(key:String,original:String):String {
    val ctx=LocalContext.current
    return remember(key,original,nameGeneration) {
        ctx.getSharedPreferences("displayNames",0).getString(key,null)?:original
    }
}

@Composable internal fun RenameGame(platform: String, tree: Uri?, key: String, name: String,
    cache: File? = null, action: @Composable (String, Boolean, () -> Unit) -> Unit, done: () -> Unit) {
    val ctx = LocalContext.current
    val original = name.substringBeforeLast('.')
    val title = gameAlias(key, original)
    val scope = rememberCoroutineScope()
    var editing by remember(key) { mutableStateOf(false) }
    var sync by remember(key) { mutableStateOf(false) }
    var saving by remember(key) { mutableStateOf(false) }
    var error by remember(key) { mutableStateOf("") }
    var text by remember(key) { mutableStateOf(title) }
    if (!editing) {
        action("自定义显示名", false) { editing = true }
        return
    }
    val style = TextStyle(color = (LocalGameColors.current?.text ?: Color(0xfff1f5ff)), fontSize = 16.sp)
    BasicText(com.jdjy.feedback.uiText("自定义显示名 · 留空恢复原名"), style = style)
    BasicTextField(text, { text = it; error = "" },
        Modifier.fillMaxWidth().background((LocalGameColors.current?.raised ?: Color(0xff162237))).padding(14.dp),
        enabled = !saving, textStyle = style, cursorBrush = SolidColor((LocalGameColors.current?.accent ?: Color(0xff9cb8ff))), singleLine = true)
    BasicText((if (sync) "☑  " else "☐  ") + com.jdjy.feedback.uiText("同步修改ROM名称"),
        Modifier.fillMaxWidth().toggleable(sync, enabled = !saving, role = Role.Checkbox) {
            sync = it
            error = ""
        }.padding(vertical = 14.dp), style = style)
    if (sync) BasicText(com.jdjy.feedback.uiText("同时修改同名目录和关联文件，自动保留扩展名"), style = style.copy(fontSize = 13.sp))
    if (error.isNotEmpty()) BasicText(com.jdjy.feedback.uiText(error), style = style.copy(color = (LocalGameColors.current?.danger ?: Color(0xffff9999))))
    action(if (saving) "正在保存…" else "保存名称", true) {
        if (!saving) {
            saving = true
            val value = text.trim()
            scope.launch {
                try {
                    withContext(NonCancellable + Dispatchers.IO) {
                        val id = if (sync) ctx.renameRom(platform, tree, key, name,
                            value.removeSuffix("." + name.substringAfterLast('.')), cache) else key
                        ctx.getSharedPreferences("displayNames", 0).edit().remove(key)
                            .putString(id, value.takeUnless { sync || it.isEmpty() || it == original }).apply()
                    }
                    nameGeneration++
                    done()
                } catch (e: Exception) {
                    error = e.message ?: "无法保存名称"
                } finally { saving = false }
            }
        }
    }
}

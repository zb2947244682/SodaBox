package com.jdjy.litebox

import android.content.Context
import com.jdjy.download.*
import androidx.compose.runtime.saveable.rememberSaveable
import android.net.Uri
import android.provider.DocumentsContract as D
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import java.io.File
import java.util.UUID
import kotlinx.coroutines.*

internal const val DEFAULT_GAME_ROOT = GAME_ROOT

// A direct GBA/NDS shortcut can reach the directory picker before the hub.
internal suspend fun Context.platformGrant(selected: Uri, platform: String): Uri =
    withContext(Dispatchers.IO) {
        contentResolver.takePersistableUriPermission(selected, treeAccess)
        check(contentResolver.hasGameDirectory(selected))
        if (D.getTreeDocumentId(selected) != "primary:$DEFAULT_GAME_ROOT") return@withContext selected
        directory(D.buildDocumentUriUsingTree(selected,D.getTreeDocumentId(selected)),platform.uppercase())
    }

private fun Context.itemsAt(folder:Uri)=children(contentResolver,folder,directoryId(folder))
private fun Context.directory(parent:Uri,name:String):Uri {
    val found=itemsAt(parent).firstOrNull {it.first.name.equals(name,true)}
    if(found!=null) {
        check(found.second){"同名文件阻止创建目录 "+name}
        return found.first.uri
    }
    return requireNotNull(D.createDocument(contentResolver,parent,D.Document.MIME_TYPE_DIR,name))
}

package com.jdjy.rapidgba

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import android.util.AtomicFile
import androidx.compose.foundation.Image
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.DataInputStream
import java.io.File
import java.security.MessageDigest

// A preview is optional. Never change state bytes or display a stale picture after import.
internal class SlotPreview(ctx:Context, game:Uri, number:Int) {
    private fun digest(data:ByteArray)=MessageDigest.getInstance("SHA-256").digest(data)
    private val key=digest(game.toString().toByteArray()).joinToString("") { "%02x".format(it) }
    private val file=AtomicFile(File(ctx.noBackupFilesDir,"slot-images/$key-$number.png.bin"))

    fun save(state:ByteArray, pixels:IntArray, width:Int, height:Int) {
        runCatching {
            val bitmap=Bitmap.createBitmap(pixels,width,height,Bitmap.Config.ARGB_8888)
            try {
                val stream=file.startWrite()
                try {
                    stream.write(digest(state))
                    check(bitmap.compress(Bitmap.CompressFormat.PNG,100,stream))
                    file.finishWrite(stream)
                } catch(e:Exception) { file.failWrite(stream) }
            } finally { bitmap.recycle() }
        }
    }

    fun load(read:()->ByteArray?):Bitmap? = runCatching {
        DataInputStream(file.openRead()).use { input ->
            val expected=ByteArray(32)
            input.readFully(expected)
            val bytes=read() ?: return null
            if(!expected.contentEquals(digest(bytes))) return null
            BitmapFactory.decodeStream(input)
        }
    }.getOrNull()
}

@Composable
internal fun SlotImage(game:Uri, number:Int, revision:Int, label:String, read:()->ByteArray?) {
    val ctx=LocalContext.current
    key(game,number,revision) {
        var image by remember { mutableStateOf<Bitmap?>(null) }
        var loaded by remember { mutableStateOf(false) }
        LaunchedEffect(Unit) {
            image=withContext(Dispatchers.IO) { SlotPreview(ctx,game,number).load(read) }
            loaded=true
        }
        image?.let {
            Image(it.asImageBitmap(),label,Modifier.fillMaxWidth().height(if(it.height>it.width) 154.dp else 108.dp))
        } ?: Label(if(loaded) "$label · 暂无快照" else "正在加载快照…",13,sub)
    }
}

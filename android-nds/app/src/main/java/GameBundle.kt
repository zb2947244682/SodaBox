package com.jdjy.litebox

import android.content.Context
import android.content.Intent
import android.net.Uri
import java.io.*
import java.util.UUID
import java.util.zip.*

internal fun Console.zipChannel()=copy(id=id+"-zip",title=title+" ZIP",formats="zip")

internal suspend fun Context.zipForTransfer(c:Console,game:Cartridge):Cartridge {
    require(c.id=="nds")
    val uri=run {
            val chooser=dsZip(game)
            val send=checkNotNull(chooser.getParcelableExtra<Intent>(Intent.EXTRA_INTENT))
            checkNotNull(send.getParcelableExtra<Uri>(Intent.EXTRA_STREAM))
        }
    return Cartridge(uri,displayName(uri),contentResolver.openFileDescriptor(uri,"r")!!.use {it.statSize})
}

internal suspend fun Context.importBundle(c:Console,file:File) {
    require(c.id=="nds")
    dsImport(requireNotNull(lanTree(c)),lanUri(file),true)
}

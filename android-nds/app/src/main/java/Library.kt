package com.jdjy.litebox

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import java.io.File
import java.io.FileOutputStream
import java.nio.file.Files
import java.nio.file.StandardCopyOption.ATOMIC_MOVE
import java.security.MessageDigest
import java.util.zip.ZipInputStream

internal data class Console(
    val id: String, val title: String, val core: String, val engine: String, val formats: String, val hue: Long
)
internal val consoles = listOf(
    Console("nds","NDS","melon","melonDS","nds",0xff60e3c5),
)

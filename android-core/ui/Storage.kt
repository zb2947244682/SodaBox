package com.jdjy.litebox

import java.io.*
import android.util.AtomicFile

fun File.atomic(bytes: ByteArray) {
    val target = AtomicFile(this)
    val stream = target.startWrite()
    try {
        stream.write(bytes)
        target.finishWrite(stream)
    } catch (e: Exception) {
        target.failWrite(stream)
        throw e
    }
}

fun InputStream.limited(max: Int): ByteArray = use {
    val out = ByteArrayOutputStream()
    val buf = ByteArray(32768)
    while (true) {
        val n = read(buf)
        if (n < 0) break
        require(n <= max - out.size())
        out.write(buf, 0, n)
    }
    out.toByteArray()
}


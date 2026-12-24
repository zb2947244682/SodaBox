package com.jdjy.litebox

import android.database.MatrixCursor
import android.os.CancellationSignal
import android.os.ParcelFileDescriptor
import android.provider.DocumentsContract.Document
import android.provider.DocumentsProvider
import java.io.File

// Instrumentation-only SAF directory. No picker roots or access outside the fixture.
class TestGameDocuments : DocumentsProvider() {
    private val root get() = File(requireNotNull(context).cacheDir, "test-games").apply { mkdirs() }
    private fun file(id: String): File {
        if (id == "root") return root
        require(id.split('/').all { it.isNotBlank() && it != "." && it != ".." })
        return File(root, id)
    }

    override fun onCreate() = true
    override fun queryRoots(projection: Array<out String>?) = MatrixCursor(projection ?: emptyArray())
    override fun isChildDocument(parent: String, child: String) = file(child).toPath().startsWith(file(parent).toPath())

    private fun rows(files: List<File>, projection: Array<out String>?) =
        MatrixCursor(projection ?: romColumns).apply {
            for (item in files) {
                val row = newRow()
                for (column in columnNames) row.add(when (column) {
                    Document.COLUMN_DISPLAY_NAME -> item.name
                    Document.COLUMN_DOCUMENT_ID -> item.relativeTo(root).path
                    Document.COLUMN_SIZE -> item.length()
                    Document.COLUMN_LAST_MODIFIED -> item.lastModified()
                    Document.COLUMN_MIME_TYPE -> if (item.isDirectory) Document.MIME_TYPE_DIR else "application/octet-stream"
                    else -> null
                })
            }
        }

    override fun queryDocument(id: String, projection: Array<out String>?) =
        rows(listOf(file(id)), projection)
    override fun queryChildDocuments(id: String, projection: Array<out String>?, sort: String?) =
        rows(file(id).listFiles().orEmpty().toList(), projection)
    override fun openDocument(id: String, mode: String, signal: CancellationSignal?) =
        ParcelFileDescriptor.open(file(id), ParcelFileDescriptor.parseMode(mode))
    override fun createDocument(parent: String, mime: String, name: String): String {
        require('/' !in name && name != "." && name != "..")
        val child = File(file(parent), name)
        check(if (mime == Document.MIME_TYPE_DIR) child.mkdir() else child.createNewFile())
        return child.relativeTo(root).path
    }
    override fun renameDocument(id: String, name: String): String {
        if (id.endsWith(".part") && File(root, "$name.reject").exists()) error("Simulated rename failure")
        val old = file(id)
        val next = File(old.parentFile, name)
        check(next.parentFile == old.parentFile && !next.exists() && old.renameTo(next))
        return next.relativeTo(root).path
    }
    override fun deleteDocument(id: String) {
        check(id != "root" && file(id).delete())
    }
}

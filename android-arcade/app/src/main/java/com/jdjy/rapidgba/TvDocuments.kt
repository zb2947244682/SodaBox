package com.jdjy.rapidgba

import android.database.MatrixCursor
import android.os.CancellationSignal
import android.os.ParcelFileDescriptor
import android.provider.DocumentsContract.Document
import android.provider.DocumentsProvider
import java.io.File
import com.jdjy.arcade.*

// Only the app uses this tree. No public root, chooser, or broad storage grant.
class ArcadeDocuments : TvDocuments()

open class TvDocuments : DocumentsProvider() {
    private val root by lazy {
        File(requireNotNull(context).noBackupFilesDir, "tv-library").apply { mkdirs() }.canonicalFile
    }

    override fun onCreate() = true
    override fun queryRoots(projection: Array<out String>?) =
        MatrixCursor(projection ?: arrayOf(android.provider.DocumentsContract.Root.COLUMN_ROOT_ID))

    private fun file(id: String): File {
        if (this is ArcadeDocuments) {
            val folder = requireNotNull(context).platformRoot(id.substringBefore('/'))
            if ('/' !in id) return folder
            val path = File(folder,id.substringAfter('/')).canonicalFile
            require(path != folder && path.toPath().startsWith(folder.toPath()))
            return path
        }
        if (id == "games") return root
        require(id.startsWith("games/"))
        val path = File(root, id.substringAfter('/')).canonicalFile
        require(path.toPath().startsWith(root.toPath()) && path != root)
        return path
    }

    private fun id(f: File): String {
        if (this !is ArcadeDocuments) return if (f == root) "games" else "games/" + f.relativeTo(root).path
        val ctx = requireNotNull(context)
        val relative = f.relativeTo(requireNotNull(ctx.arcadeRoot()))
        val name = relative.toPath().first().toString().lowercase()
        val suffix = f.relativeTo(ctx.platformRoot(name)).path
        return if (suffix.isEmpty()) name else "$name/$suffix"
    }
    override fun isChildDocument(parentDocumentId: String, documentId: String) =
        file(documentId).toPath().startsWith(file(parentDocumentId).toPath())

    private fun rows(files: List<File>, columns: Array<out String>?) =
        MatrixCursor(columns ?: romColumns).apply {
            for (f in files) {
                val row = newRow()
                for (col in columnNames) row.add(when (col) {
                    Document.COLUMN_DOCUMENT_ID -> id(f)
                    Document.COLUMN_DISPLAY_NAME -> f.name
                    Document.COLUMN_SIZE -> f.length()
                    Document.COLUMN_LAST_MODIFIED -> f.lastModified()
                    Document.COLUMN_MIME_TYPE -> if (f.isDirectory) Document.MIME_TYPE_DIR else "application/octet-stream"
                    Document.COLUMN_FLAGS -> if (f.isDirectory) Document.FLAG_DIR_SUPPORTS_CREATE
                        else Document.FLAG_SUPPORTS_WRITE or Document.FLAG_SUPPORTS_DELETE or Document.FLAG_SUPPORTS_RENAME
                    else -> null
                })
            }
        }

    override fun queryDocument(documentId: String, projection: Array<out String>?) =
        rows(listOf(file(documentId)).filter { it.exists() }, projection)

    override fun queryChildDocuments(parentDocumentId: String, projection: Array<out String>?, sortOrder: String?) =
        rows(requireNotNull(file(parentDocumentId).listFiles()).toList(), projection)

    override fun openDocument(documentId: String, mode: String, signal: CancellationSignal?) =
        ParcelFileDescriptor.open(file(documentId), ParcelFileDescriptor.parseMode(mode))

    private fun target(parent: File, name: String): File {
        require(name.isNotBlank() && '/' !in name && '\\' !in name && name != "." && name != "..")
        return File(parent, name).also { require(!it.exists()) }
    }

    override fun createDocument(parentDocumentId: String, mimeType: String, displayName: String): String {
        val f = target(file(parentDocumentId), displayName)
        check(if (mimeType == Document.MIME_TYPE_DIR) f.mkdir() else f.createNewFile())
        return id(f)
    }

    @Synchronized override fun renameDocument(documentId: String, displayName: String): String {
        val old = file(documentId)
        require(old != root && '/' in documentId)
        val next = target(requireNotNull(old.parentFile), displayName)
        check(old.renameTo(next))
        return id(next)
    }

    override fun deleteDocument(documentId: String) {
        val f = file(documentId)
        check('/' in documentId && f != root && f.delete())
    }
}

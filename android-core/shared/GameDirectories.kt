package com.jdjy.litebox

import android.content.ContentResolver
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.provider.DocumentsContract as Docs
import androidx.activity.result.contract.ActivityResultContracts

internal const val treeAccess = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION

internal fun gameDirectoryStart(platform: String, tree: Uri?): Uri {
    require(platform.matches(Regex("[A-Z0-9]+")))
    if (tree != null && Docs.isTreeUri(tree)) {
        return Docs.buildDocumentUriUsingTree(tree, directoryId(tree))
    }
    return Docs.buildDocumentUri("com.android.externalstorage.documents", "primary:$platform")
}

internal fun gameDirectoryLabel(platform: String, tree: Uri?): String {
    if (tree == null) return "默认「内部存储 / $platform」，点击授权或更换"
    val id=directoryId(tree)
    return "当前目录 · " + if (id.startsWith("primary:")) "内部存储 / "+id.removePrefix("primary:") else id
}

internal fun ContentResolver.hasGameDirectory(tree: Uri, write: Boolean = true) =
    persistedUriPermissions.any { it.uri==treeGrant(tree) && it.isReadPermission && (!write || it.isWritePermission) }

internal class LocalGameDirectory(private val write: Boolean=true): ActivityResultContracts.OpenDocumentTree() {
    override fun createIntent(context:Context, input:Uri?):Intent =
        super.createIntent(context,input)
            .putExtra(Intent.EXTRA_LOCAL_ONLY,true)
            .addFlags(Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION or
                (if(write) treeAccess else Intent.FLAG_GRANT_READ_URI_PERMISSION))
}

internal class LocalGameFiles: ActivityResultContracts.OpenMultipleDocuments() {
    var start:Uri?=null
    override fun createIntent(context:Context, input:Array<String>):Intent =
        super.createIntent(context,input).putExtra(Docs.EXTRA_INITIAL_URI,start)
}

// A child document keeps the original SAF tree grant. Its own document ID is the platform folder.
internal fun directoryId(folder:Uri):String =
    if(folder.pathSegments.size>=4 && folder.pathSegments[2]=="document")Docs.getDocumentId(folder)
    else Docs.getTreeDocumentId(folder)
internal fun treeGrant(folder:Uri):Uri=Docs.buildTreeDocumentUri(requireNotNull(folder.authority),Docs.getTreeDocumentId(folder))
internal fun romParent(rom:Uri):String {
    val tree=Docs.getTreeDocumentId(rom)
    if(rom.authority!="com.android.externalstorage.documents")return tree
    val parent=Docs.getDocumentId(rom).substringBeforeLast('/',tree)
    return if(parent.startsWith("$tree/"))parent else tree
}

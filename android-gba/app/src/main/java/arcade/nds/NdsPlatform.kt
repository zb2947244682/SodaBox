package com.jdjy.arcade.nds

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Build
import com.jdjy.arcade.*
import com.jdjy.litebox.dsDocumentName
import com.jdjy.litebox.dsGames
import com.jdjy.litebox.importDsFile
import com.jdjy.overlay.OverlayProfile

internal object NdsPlatform : LocalPlatform {
    override val id = "nds"
    override val title = "Nintendo DS"
    override val core = "melonDS"
    override val extensions = setOf("nds")
    override val formats = ".nds · ZIP · SAV"
    override fun unavailable() = when {
        Build.VERSION.SDK_INT < 33 -> "需要 Android 13 或更高版本"
        !android.os.Process.is64Bit() || Build.SUPPORTED_64_BIT_ABIS.none { it == "arm64-v8a" || it == "x86_64" } ->
            "需要 64 位 ARM 或 x86 设备"
        else -> null
    }
    override suspend fun scan(context: Context, folder: Uri) =
        context.dsGames(folder).map { GameFile(it.uri, it.name, it.bytes) }

    override suspend fun importFile(context: Context, folder: Uri, uri: Uri, confirm: suspend (String) -> Boolean): String {
        val name = context.dsDocumentName(uri)
        // Loose saves do not pass through the archive conflict callback.
        if (name.endsWith(".sav",true) || name.endsWith(".state",true)) {
            if (!confirm(name)) throw ImportFailure("已跳过")
        }
        return try {
            context.importDsFile(folder, uri, confirm = confirm)
        } catch (e: com.jdjy.litebox.ReceiveFailure) {
            throw ImportFailure(e.reason)
        }
    }

    override fun launch(context: Context, folder: Uri, game: GameFile): Intent {
        val profile = OverlayProfile(context)
        val style = context.getSharedPreferences("library",0)
        return Intent(context, NdsPlayer::class.java).setData(game.uri)
            .putExtra("skin",style.getString("skin",null))
            .putExtra("appearance",style.getString("appearance",null))
            .putExtra("language",context.getSharedPreferences("appLanguage",0).getString("tag",""))
            .putExtra("folder", folder.toString()).putExtra("name", game.name).putExtra("bytes", game.bytes)
            .putExtra("mask", profile.mode.name).putExtra("opacity", profile.opacity).putExtra("full", profile.full)
    }
}

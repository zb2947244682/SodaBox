package com.jdjy.arcade.gba

import android.net.Uri
import androidx.compose.runtime.Composable
import com.jdjy.arcade.Platform
import com.jdjy.rapidgba.GamePage

internal object GbaPlatform : Platform {
    override val id = "gba"
    override val extensions = setOf("gba")
    override val title = "Game Boy Advance"
    @Composable override fun Library(incoming: Uri?, consume: () -> Unit, exit: () -> Unit) {
        GamePage(incoming, consume, exit)
    }
}

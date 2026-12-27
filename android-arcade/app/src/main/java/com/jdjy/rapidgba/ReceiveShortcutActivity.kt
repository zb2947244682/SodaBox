package com.jdjy.rapidgba

import com.jdjy.transfer.forScan
import android.app.Activity
import android.content.Intent
import android.os.Bundle

internal fun String?.isReceiveShortcut() = this == "gba.RECEIVE_APK" || this == "gba.RECEIVE_ROM"

// Launcher shortcuts clear their target task. Keep that task separate from the running game.
class ReceiveShortcutActivity : Activity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (savedInstanceState != null || intent.flags and Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY != 0) {
            finish()
            return
        }
        if (intent.action.isReceiveShortcut()) {
            startActivity(Intent(this, HomeActivity::class.java).apply {
                action = this@ReceiveShortcutActivity.intent.action
                flags = Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_CLEAR_TOP or
                    Intent.FLAG_ACTIVITY_SINGLE_TOP
            }.forScan())
        }
        finish()
    }
}

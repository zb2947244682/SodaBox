package com.jdjy.litebox

import com.jdjy.transfer.forScan
import android.app.Activity
import android.content.Intent
import android.os.Bundle

internal const val RECEIVE_APK_ACTION = "soda.RECEIVE_APK"
// A launcher may clear the shortcut target task. Never clear the tool or game task.
class ReceiveEntry : Activity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        if (savedInstanceState != null || intent.flags and Intent.FLAG_ACTIVITY_LAUNCHED_FROM_HISTORY != 0) {
            finish()
            return
        }
        val request = intent.receiveAction()
        val home = packageManager.getLaunchIntentForPackage(packageName)?.component
        if (request != null && home != null && home.packageName == packageName) {
            startActivity(Intent(request).apply {
                component = home
                flags = Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_SINGLE_TOP or
                    Intent.FLAG_ACTIVITY_REORDER_TO_FRONT
            }.forScan())
        }
        finish()
    }
}

package com.jdjy.litebox

import android.content.Intent

internal const val RECEIVE_ROM_ACTION = "soda.RECEIVE_ROM"

internal fun Intent.receiveAction(): String? =
    action?.takeIf { it == RECEIVE_APK_ACTION || it == RECEIVE_ROM_ACTION }

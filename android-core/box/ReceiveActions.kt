package com.jdjy.litebox

import android.content.Intent

internal fun Intent.receiveAction(): String? = action?.takeIf { it == RECEIVE_APK_ACTION }

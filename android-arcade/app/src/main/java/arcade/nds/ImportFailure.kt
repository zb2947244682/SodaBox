package com.jdjy.litebox

// The standalone host declares this exception alongside its APK installer.
internal class ReceiveFailure(val reason: String) : Exception(reason)

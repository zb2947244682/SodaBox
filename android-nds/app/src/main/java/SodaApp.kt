package com.jdjy.litebox

internal class SodaApp : com.jdjy.feedback.EmulatorApp() {
    override fun onCreate() {
        super.onCreate()
        translateLabel = { com.jdjy.feedback.uiText(it) }
    }
}

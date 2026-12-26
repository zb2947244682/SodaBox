package com.jdjy.feedback

import com.jdjy.updates.Catalog
import com.jdjy.updates.loadCatalog
import android.app.Application
import android.app.LocaleManager
import android.content.res.Configuration
import android.os.LocaleList

// Keep storage keys, controller IDs and transfer messages independent of UI language.
internal open class EmulatorApp : Application() {
    override fun onCreate() {
        super.onCreate()
        // Older versions let users pin an app locale. Reset it before the first activity.
        if (android.os.Build.VERSION.SDK_INT < 33) {
            install(resources.configuration.locales)
            return
        }
        val manager = getSystemService(LocaleManager::class.java)
        if (!manager.applicationLocales.isEmpty) manager.applicationLocales = LocaleList.getEmptyLocaleList()
        install(manager.systemLocales)
    }

    override fun onConfigurationChanged(newConfig: Configuration) {
        super.onConfigurationChanged(newConfig)
        install(newConfig.locales)
    }

    private val languagePrefs by lazy { getSharedPreferences("appLanguage",0) }
    internal val languageTag get() = languagePrefs.getString("tag","").orEmpty()

    internal fun selectLanguage(tag:String) {
        require(tag in listOf("","zh","en","ja"))
        languagePrefs.edit().putString("tag",tag).apply()
        install(resources.configuration.locales)
    }

    private fun install(system: LocaleList) {
        val locales = if(languageTag.isEmpty()) system else LocaleList.forLanguageTags(languageTag)
        val language = locales.getFirstMatch(arrayOf("zh", "ja", "en"))?.language ?: "zh"
        if (language == current) return
        catalog.value = loadCatalog(locales, emulator = true)
        current = language
    }
}

private var current = ""
private val catalog = androidx.compose.runtime.mutableStateOf<Catalog?>(null)
internal fun uiText(text: String): String = catalog.value?.translate(text) ?: text

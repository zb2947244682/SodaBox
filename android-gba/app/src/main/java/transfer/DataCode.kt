package com.jdjy.transfer

internal enum class DataKind(val prefix: String) {
    APK("liteapk://"), GBA("litegba://"), GBA_VIDEO("litevideo://"),
    NDS("litends://"), NDS_VIDEO("ndsvid://"), CONSOLE("sodagame://")
}

// Classification only. Each receiver validates its protocol before opening a connection.
internal fun dataKind(raw: String) = DataKind.entries.firstOrNull { raw.startsWith(it.prefix) }

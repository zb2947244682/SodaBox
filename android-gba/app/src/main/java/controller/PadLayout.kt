package com.jdjy.controller

import android.content.SharedPreferences
import android.view.KeyEvent

/** Button order follows the native input bits. Shortcuts are deliberately absent from pad defaults. */
internal class PadLayout(val id: String, val buttons: List<String>, private val gamepad: List<String>,
                         private val typing: List<String>, val legacyPrefs: String,
                         private val oldKeyboard: List<String>, val shiftSpeedLock: Boolean = false, val analog:Boolean = false) {
    fun bit(index: Int) = 1 shl index
    val gameMask = bit(buttons.size)-1
    init {
        require(buttons.size == gamepad.size && typing.size == buttons.size)
        require(buttons.distinct().size == buttons.size)
    }

    fun defaults(keys: Boolean): Map<Int,String> = buildMap {
        val codes = if(keys) typing else gamepad
        for ((i,name) in buttons.withIndex()) put(KeyEvent.keyCodeFromString("KEYCODE_"+codes[i]),name)
        if(keys) {
            put(KeyEvent.KEYCODE_F5,"快存"); put(KeyEvent.KEYCODE_F6,"快读")
            put(KeyEvent.KEYCODE_3,"倍速"); put(KeyEvent.KEYCODE_M,"菜单")
            if ("A 连发" in oldKeyboard) { put(KeyEvent.KEYCODE_N,"A 连发"); put(KeyEvent.KEYCODE_I,"B 连发") }
        } else {
            for ((i,dir) in listOf("左","右","上","下").withIndex()) if(dir in buttons && !analog) put(-1-i,dir)
        }
    }

    fun readKeyboard(prefs: SharedPreferences) = defaults(true).toMutableMap().apply {
        val migrated = oldKeyboard.mapIndexedNotNull { index,name ->
            val key = if(legacyPrefs=="nds-controls") "1.$index" else name
            if(!prefs.contains(key)) null else prefs.getInt(key,0) to name
        }
        if(legacyPrefs=="nds-controls") entries.removeAll { entry -> migrated.any { it.second == entry.value } }
        for ((code,name) in migrated) if(code>0 && !KeyEvent.isGamepadButton(code)) put(code,name)
    }

    companion object {
        private val common = listOf("A","B","Select","Start","右","左","上","下","R","L")
        private val pad = listOf("BUTTON_A","BUTTON_B","BUTTON_SELECT","BUTTON_START","DPAD_RIGHT","DPAD_LEFT",
            "DPAD_UP","DPAD_DOWN","BUTTON_R1","BUTTON_L1")
        private val keys = listOf("Z","X","SHIFT_LEFT","ENTER","DPAD_RIGHT","DPAD_LEFT","DPAD_UP","DPAD_DOWN","W","Q")
        val GBA = PadLayout("gba", common, pad, keys, "hardware",
            common + listOf("倍速","快读","快存","菜单"), shiftSpeedLock=true)
        val NDS = PadLayout("nds", common + listOf("X","Y"),pad + listOf("BUTTON_X","BUTTON_Y"),
            keys + listOf("A","S"),"nds-controls",common + listOf("X","Y","倍速","快存","快读","菜单","A 连发","B 连发"))
    }
}

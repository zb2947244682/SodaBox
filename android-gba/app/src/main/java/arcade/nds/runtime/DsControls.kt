package com.jdjy.litebox

import android.content.Context
import com.jdjy.controller.Controller

internal fun DsSession.dsControls(context: Context) = Controller(context,com.jdjy.controller.PadLayout.NDS,tools.macros.track).also { pad ->
    pad.output = ::hardwareInput
    pad.shortcut = { name, down ->
        if (down && ready && !busy) when (name) {
            "快存" -> request(DsAction.SAVE)
            "快读" -> request(DsAction.LOAD)
            "切换槽位" -> {
                slot = com.jdjy.feedback.nextSlot(slot)
                hint = "即时存档 · 槽位 $slot"
            }
            "菜单" -> { pad.clear(); releaseInput(); menu = "菜单" }
        }
    }
}

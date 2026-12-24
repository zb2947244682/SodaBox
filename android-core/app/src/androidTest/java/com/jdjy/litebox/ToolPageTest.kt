package com.jdjy.litebox

import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.Column
import androidx.compose.runtime.*
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.test.platform.app.InstrumentationRegistry
import com.jdjy.flashcast.ui.theme.FlashCastTheme
import org.json.JSONObject
import org.junit.Assume.assumeTrue
import org.junit.Rule
import org.junit.Test

class ToolPageTest {
    @get:Rule val ui = createAndroidComposeRule<HomeActivity>()

    private fun content(block: @Composable () -> Unit) {
        ui.runOnUiThread { ui.activity.setContent { FlashCastTheme { Column { block() } } } }
        ui.waitForIdle()
    }

    @Test
    fun manualParseOnly() {
        content { BiliPage("invalid", {}) {} }
        val error = "请输入视频链接、BV 号或番剧链接"
        ui.mainClock.advanceTimeBy(1000)
        ui.onNodeWithText(error).assertDoesNotExist()
        ui.onNodeWithText("解析").performClick()
        ui.waitUntil(4000) { ui.onAllNodesWithText(error).fetchSemanticsNodes().isNotEmpty() }
        ui.onNode(hasSetTextAction()).performTextReplacement("still invalid")
        ui.mainClock.advanceTimeBy(1000)
        ui.onNodeWithText(error).assertDoesNotExist()
        ui.onNodeWithContentDescription("清空链接").performClick()
        ui.onNodeWithText("解析").assertIsNotEnabled()
    }

    @Test
    fun gesturesDoNotMix() {
        val account =
            JSONObject()
                .put("accountName", "Test account")
                .put("secret", "GEZDGNBVGY3TQOJQGEZDGNBVGY3TQOJQ")
                .put("type", "HOTP")
                .put("counter", 0)
        val copied = mutableListOf<String>()
        var managed = 0
        content { OtpRow(account, 59, { copied += it }, { managed++ }) }
        ui.onNodeWithText("755224").performTouchInput { click() }
        ui.waitForIdle()
        check(copied == listOf("755224") && managed == 0)
        ui.onNodeWithText("Test account").performTouchInput { longClick() }
        ui.waitForIdle()
        check(managed == 1 && copied.size == 1)
    }

    @Test
    fun shareAndSelection() {
        assumeTrue(InstrumentationRegistry.getArguments().getString("shareTest") == "true")
        content { BiliPage("【分享】 https://bili2233.cn/FohwajL", {}) {} }
        ui.onNodeWithText("解析").performClick()
        ui.waitUntil(30000) {
            ui.onAllNodesWithText("下载视频", substring = true).fetchSemanticsNodes().isNotEmpty()
        }
        ui.onNodeWithText("选集").performScrollTo().performClick()
        ui.onNodeWithText("全选").performClick()
        ui.onNodeWithText("完成 · 已选 3 集").performClick()
        ui.onNodeWithText("选择批量保存目录").assertIsDisplayed()
        ui.onNodeWithText("已选 3 集").performClick()
        ui.onNodeWithText("反选").performClick()
        ui.onNodeWithText("仅下载当前集").performClick()
        ui.onNodeWithText("下载视频", substring = true).assertIsDisplayed()
        ui.onNodeWithContentDescription("清空链接").performScrollTo().performClick()
        ui.onNodeWithText("下载视频", substring = true).assertDoesNotExist()
    }
}

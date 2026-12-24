package com.jdjy.litebox

import com.jdjy.transfer.takeScan
import com.jdjy.transfer.forScan
import androidx.activity.ComponentActivity
import androidx.compose.runtime.mutableStateOf
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import com.jdjy.updates.*
import java.util.concurrent.FutureTask
import java.util.concurrent.TimeUnit
import kotlinx.coroutines.runBlocking
import org.junit.Rule
import org.junit.Test

class ReceiveSheetTest {
    @get:Rule val ui = createAndroidComposeRule<ComponentActivity>()

    @Test fun consumedScanCannotRestartFromTaskHistory() {
        val launch = android.content.Intent("soda.RECEIVE_APK").forScan()
        val restored = android.content.Intent(launch)
        check(launch.takeScan())
        check(!restored.takeScan() && !launch.takeScan())
        check(!android.content.Intent("soda.RECEIVE_APK").takeScan())
        check(android.content.Intent("soda.RECEIVE_APK").forScan().takeScan())
    }

    @Test fun progressAndActions() {
        val stage = mutableStateOf(Receipt.BUSY)
        var cancelled = false
        ui.setContent {
            ReceiveSheet("GBA", stage.value, if (stage.value == Receipt.BUSY)
                "正在接收  50%\n8.00 MiB / 16.00 MiB · 4.00 MiB/s" else "测试.gba",
                { it }, { cancelled = true })
        }
        ui.onNodeWithText("50%").assertIsDisplayed()
        ui.onNodeWithText("4.00 MiB/s").assertIsDisplayed()
        ui.onNodeWithText("取消接收").assertIsDisplayed().performClick()
        ui.runOnIdle { check(cancelled); stage.value = Receipt.DONE }
        ui.onNodeWithText("接收完成").assertIsDisplayed()
        ui.onNodeWithText("关闭").assertIsDisplayed()
    }

    @Test fun longNameKeepsInstallVisible() {
        val longName = "GBA".repeat(75) + ".apk"
        ui.setContent {
            ReceiveSheet("APK", Receipt.INSTALL, longName + "\ncom.example.test · 1.0\n已接收 100%",
                { it }, {}, "安装", {})
        }
        ui.onNodeWithText("安装").assertIsDisplayed()
        ui.onNodeWithText("取消").assertIsDisplayed()
        ui.onNodeWithText("已接收 100%").performScrollTo().assertIsDisplayed()
        ui.onNodeWithText("安装").assertIsDisplayed()
    }

    @Test fun rejectInvalidPackage() {
        var retry = false
        ui.setContent { ApkReceipt("liteapk://invalid", { it }, {}, { retry = true }) }
        ui.waitUntil(5000) { ui.onAllNodesWithText("接收失败").fetchSemanticsNodes().isNotEmpty() }
        ui.onNodeWithText("重新扫码").assertIsDisplayed().performClick()
        ui.runOnIdle { check(retry) }
    }

    @Test fun entryReceivesAndCloses() {
        val inst = androidx.test.platform.app.InstrumentationRegistry.getInstrumentation()
        val ctx = inst.targetContext
        val payload = runBlocking { mediaPayload(ctx, SendRequest(SendKind.APP)) }
        LanSender(payload, lanIp()).use { sender ->
            val serve = FutureTask { sender.serve() }
            Thread(serve).start()
            val activity = inst.startActivitySync(android.content.Intent(ctx, ApkReceiveActivity::class.java)
                .addFlags(android.content.Intent.FLAG_ACTIVITY_NEW_TASK).putExtra("dataCode", sender.code).forScan())
            try {
                val cancel = com.jdjy.feedback.uiText("取消")
                ui.waitUntil(30000) { ui.onAllNodesWithText(cancel).fetchSemanticsNodes().isNotEmpty() }
                ui.onNodeWithText(com.jdjy.feedback.uiText("安装")).assertIsDisplayed()
                serve.get(5, TimeUnit.SECONDS)
                if (androidx.test.platform.app.InstrumentationRegistry.getArguments().getString("capture") == "true") {
                    val screenshot = inst.uiAutomation.takeScreenshot()
                    ctx.cacheDir.resolve("receipt.png").outputStream().use {
                        screenshot.compress(android.graphics.Bitmap.CompressFormat.PNG, 100, it)
                    }
                    screenshot.recycle()
                }
                ui.onNodeWithText(cancel).performClick()
                ui.waitUntil(5000) { activity.isFinishing || activity.isDestroyed }
            } finally { inst.runOnMainSync { activity.finish() } }
        }
    }

    @Test fun receiveAndCancelInstall() {
        val payload = runBlocking { mediaPayload(ui.activity, SendRequest(SendKind.APP)) }
        LanSender(payload, lanIp()).use { sender ->
            val serve = FutureTask { sender.serve() }
            Thread(serve).start()
            var closed = false
            ui.setContent { ApkReceipt(sender.code, { it }, { closed = true }, {}) }
            ui.waitUntil(60000) { ui.onAllNodesWithText("安装收到的 APK？").fetchSemanticsNodes().isNotEmpty() }
            serve.get(10, TimeUnit.SECONDS)
            ui.onNodeWithText("安装").assertIsDisplayed()
            ui.onNodeWithText("取消").assertIsDisplayed().performClick()
            ui.runOnIdle { check(closed) }
        }
    }
}

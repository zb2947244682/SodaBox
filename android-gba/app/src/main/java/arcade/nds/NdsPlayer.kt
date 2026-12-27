package com.jdjy.arcade.nds

import com.jdjy.controller.blockPadUi

import android.net.Uri
import android.os.Bundle
import android.view.*
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.runtime.*
import androidx.core.view.*
import com.jdjy.litebox.*
import com.jdjy.overlay.*
import com.jdjy.rapidgba.ConsoleTheme
import com.jdjy.rapidgba.palette
import com.jdjy.theme.allowsFrame
import com.jdjy.rapidgba.Rocker
import com.jdjy.rapidgba.KeyCap
import com.jdjy.rapidgba.FlatControl
import kotlinx.coroutines.*
import androidx.lifecycle.lifecycleScope

/** A separate process owns melonDS and its JNI tools for their entire lifetime. */
class NdsPlayer : ComponentActivity() {
    private var running: DsSession? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val file = intent.data
        val name = intent.getStringExtra("name").orEmpty()
        val folder = intent.getStringExtra("folder")
        if (file == null || folder == null || !validTitle(name) || NdsPlatform.unavailable() != null) {
            finish()
            return
        }
        enableEdgeToEdge()
        translateLabel = { com.jdjy.feedback.uiText(it) }
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        val game = Cartridge(file, name, intent.getLongExtra("bytes", -1))
        lifecycleScope.launch {
            try {
                withContext(Dispatchers.IO) {
                    val plugin=requireNotNull(com.jdjy.arcade.CorePlugin.installed(this@NdsPlayer,"nds"))
                    System.load(plugin.library(this@NdsPlayer,"litends"))
                }
                openSession(game,folder)
            } catch(cancel:CancellationException) { throw cancel }
            catch(error:Throwable) {
                android.util.Log.e("Arcade","NDS plugin",error)
                notice("无法加载 NDS 核心")
                finish()
            }
        }
    }

    private fun openSession(game:Cartridge,folder:String) {
        val television = intent.getBooleanExtra("television", false)
        if (television) requestedOrientation = android.content.pm.ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
        val session = DsSession(this, game)
        session.controls.television = television
        running = session
        setContent {
            val profile = remember {
                OverlayProfile(applicationContext).apply {
                    snapshot(Mask.entries.firstOrNull { it.name == intent.getStringExtra("mask") } ?: Mask.OFF,
                        intent.getIntExtra("opacity",60), intent.getBooleanExtra("full",false))
                }
            }
            val orientation = androidx.compose.ui.platform.LocalConfiguration.current.orientation
            LaunchedEffect(orientation) { profile.refresh(orientation == android.content.res.Configuration.ORIENTATION_PORTRAIT) }
            ConsoleTheme(intent.getStringExtra("skin"),intent.getStringExtra("appearance"),intent.getStringExtra("language"),"nds") {
                val shell = palette.shell
                val framed=profile.allowsFrame()
                val skin = remember(shell,framed) {
                    DsSkin(shell,framed) { text, mask, held, down, flat ->
                        when {
                            flat -> FlatControl(text, mask, held, down)
                            mask == 240 -> Rocker(held)
                            else -> KeyCap(text, mask, down)
                        }
                    }
                }
                DsGame(session, defaultZoom = -1, skin = skin, television = television) { areas -> ScreenOverlay(profile, areas) }
            }
            LaunchedEffect(session) {
                try {
                    session.run()
                    session.importAfterExit?.let { source ->
                        withContext(Dispatchers.IO) {
                            importDsFile(Uri.parse(folder), source, game, "sav")
                        }
                        notice("已导入 SAV，下次启动游戏时读取")
                    }
                } catch (cancel: CancellationException) {
                    throw cancel
                } catch (e: LinkageError) {
                    android.util.Log.e("Arcade", "melonDS load", e)
                    notice("无法加载 NDS 核心")
                } catch (e: Exception) {
                    android.util.Log.e("Arcade", "NDS session", e)
                    notice("运行失败，请检查游戏、存档及第二卡槽的文件和权限。")
                } finally {
                    running = null
                    finish()
                }
            }
        }
    }

    private fun notice(text: String) =
        Toast.makeText(this, com.jdjy.feedback.uiText(text), Toast.LENGTH_LONG).show()

    override fun onPause() {
        running?.apply { foreground = false; controls.clear(); releaseInput() }
        super.onPause()
    }

    override fun onResume() {
        super.onResume()
        running?.foreground = true
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) WindowCompat.getInsetsController(window,window.decorView).apply {
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            hide(WindowInsetsCompat.Type.systemBars())
        } else running?.apply { controls.clear(); releaseInput() }
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        val s = running
        if (s != null && s.menu.isEmpty() && s.foreground && event.action != KeyEvent.ACTION_MULTIPLE &&
            s.controls.key(event))
            return true
        return blockPadUi(event) || super.dispatchKeyEvent(event)
    }

    override fun dispatchGenericMotionEvent(event: MotionEvent): Boolean {
        val s = running
        if (s != null && s.menu.isEmpty() && s.foreground && event.isFromSource(InputDevice.SOURCE_JOYSTICK)) {
            s.controls.motion(event)
            return true
        }
        return blockPadUi(event) || super.dispatchGenericMotionEvent(event)
    }
}

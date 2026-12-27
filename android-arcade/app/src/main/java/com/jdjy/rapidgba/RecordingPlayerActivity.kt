package com.jdjy.rapidgba

import android.app.Activity
import com.jdjy.theme.*
import androidx.compose.ui.graphics.toArgb
import android.content.pm.ActivityInfo
import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.os.Bundle
import android.view.Gravity
import android.view.View
import android.view.WindowManager
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.core.view.ViewCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.media3.common.AudioAttributes
import androidx.media3.common.MediaItem
import androidx.media3.common.PlaybackException
import androidx.media3.common.Player
import androidx.media3.common.VideoSize
import androidx.media3.exoplayer.ExoPlayer
import androidx.media3.ui.AspectRatioFrameLayout
import androidx.media3.ui.PlayerView

@androidx.annotation.OptIn(androidx.media3.common.util.UnstableApi::class)
class RecordingPlayerActivity : Activity() {
    private lateinit var view: PlayerView
    private var player: ExoPlayer? = null
    private var position = 0L
    private var resume = true
    private var direction = ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED
    private var crop = false

    private fun immersive() {
        WindowCompat.getInsetsController(window, window.decorView).apply {
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
            hide(WindowInsetsCompat.Type.systemBars())
        }
    }

    private fun orient(landscape: Boolean) {
        direction = if (landscape) ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
            else ActivityInfo.SCREEN_ORIENTATION_SENSOR_PORTRAIT
        requestedOrientation = direction
    }

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        position = state?.getLong("position") ?: 0L
        resume = state?.getBoolean("resume") ?: true
        crop = state?.getBoolean("crop") ?: false
        direction = state?.getInt("direction") ?: direction
        if (direction != ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED) requestedOrientation = direction
        WindowCompat.setDecorFitsSystemWindows(window, false)
        if (android.os.Build.VERSION.SDK_INT >= 28) window.attributes = window.attributes.apply {
            layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
        }
        val root = FrameLayout(this).apply { setBackgroundColor(Color.BLACK) }
        view = PlayerView(this).apply {
            controllerShowTimeoutMs = 3000
            setShowBuffering(PlayerView.SHOW_BUFFERING_WHEN_PLAYING)
            setShowNextButton(false)
            setShowPreviousButton(false)
        }
        root.addView(view, FrameLayout.LayoutParams(-1, -1))
        val prefs=getSharedPreferences("library",0)
        val config=resources.configuration
        val night=when(prefs.getString("appearance","SYSTEM")) {
            "DARK" -> true
            "LIGHT" -> false
            else -> config.uiMode and android.content.res.Configuration.UI_MODE_NIGHT_MASK == android.content.res.Configuration.UI_MODE_NIGHT_YES
        }
        val skin=ResolvedTheme(ThemeCatalog.find(ThemeCatalog.all(this),prefs.getString("skin",null)),night,
            ThemeWindow(config.screenWidthDp,config.screenHeightDp,prefs.getBoolean("tvLayout",false),"video"))
        val bar = LinearLayout(this).apply {
            gravity = Gravity.CENTER_VERTICAL
            background = GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
                intArrayOf(skin.frame.toArgb(), Color.TRANSPARENT))
        }
        fun dp(n: Int) = (n * resources.displayMetrics.density).toInt()
        fun button(label: String, action: () -> Unit) = TextView(this).apply {
            text = com.jdjy.feedback.uiText(label)
            textSize = 15f
            setTextColor(skin.text.toArgb())
            gravity = Gravity.CENTER
            setPadding(dp(16), 0, dp(16), 0)
            val fill=GradientDrawable().apply {
                cornerRadius=dp(skin.radius).toFloat()
                setColor(skin.surface.toArgb())
                setStroke(dp(skin.stroke),skin.edge.toArgb())
            }
            background=android.graphics.drawable.RippleDrawable(
                android.content.res.ColorStateList.valueOf(skin.focus.toArgb()),fill,null)
            setOnClickListener { action(); view.showController() }
            bar.addView(this, LinearLayout.LayoutParams(-2, dp(52)))
        }
        button("返回") { finish() }
        bar.addView(View(this), LinearLayout.LayoutParams(0, 1, 1f))
        fun resize() {
            view.resizeMode = if (crop) AspectRatioFrameLayout.RESIZE_MODE_ZOOM
                else AspectRatioFrameLayout.RESIZE_MODE_FIT
        }
        resize()
        fun resizeLabel() = if (crop) "完整显示" else "铺满屏幕"
        val size = button(resizeLabel()) {}
        size.setOnClickListener {
            crop = !crop
            resize()
            size.text = com.jdjy.feedback.uiText(resizeLabel())
            view.showController()
        }
        button("横竖屏") { orient(root.height > root.width) }
        root.addView(bar, FrameLayout.LayoutParams(-1, -2, Gravity.TOP))
        view.setControllerVisibilityListener(PlayerView.ControllerVisibilityListener { bar.visibility = it })
        ViewCompat.setOnApplyWindowInsetsListener(root) { _, insets ->
            val safe = insets.getInsetsIgnoringVisibility(WindowInsetsCompat.Type.displayCutout() or
                WindowInsetsCompat.Type.systemBars())
            bar.setPadding(safe.left, safe.top, safe.right, 0)
            view.findViewById<View>(androidx.media3.ui.R.id.exo_controller)
                ?.setPadding(safe.left, 0, safe.right, safe.bottom)
            insets
        }
        setContentView(root)
        immersive()
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) immersive()
    }

    override fun onStart() {
        super.onStart()
        val uri = intent.data ?: return finish()
        val engine = ExoPlayer.Builder(this).setSeekBackIncrementMs(5000)
            .setSeekForwardIncrementMs(10000).build()
        player = engine
        engine.setAudioAttributes(AudioAttributes.DEFAULT, true)
        engine.setHandleAudioBecomingNoisy(true)
        engine.addListener(object : Player.Listener {
            override fun onVideoSizeChanged(videoSize: VideoSize) {
                if (direction != ActivityInfo.SCREEN_ORIENTATION_UNSPECIFIED ||
                    videoSize.width <= 0 || videoSize.height <= 0) return
                val w = videoSize.width * videoSize.pixelWidthHeightRatio
                if (w != videoSize.height.toFloat()) orient(w > videoSize.height)
            }
            override fun onIsPlayingChanged(isPlaying: Boolean) {
                view.keepScreenOn = isPlaying
            }
            override fun onPlayerError(error: PlaybackException) {
                Toast.makeText(this@RecordingPlayerActivity, com.jdjy.feedback.uiText("无法播放，请检查录像文件和读取权限。"), Toast.LENGTH_LONG).show()
                finish()
            }
        })
        view.player = engine
        engine.setMediaItem(MediaItem.fromUri(uri), position)
        engine.playWhenReady = resume
        engine.prepare()
    }

    private fun rememberPlayback() {
        player?.let {
            position = it.currentPosition
            resume = it.playWhenReady && it.playbackState != Player.STATE_ENDED
        }
    }

    override fun onSaveInstanceState(out: Bundle) {
        rememberPlayback()
        out.putLong("position", position)
        out.putBoolean("resume", resume)
        out.putInt("direction", direction)
        out.putBoolean("crop", crop)
        super.onSaveInstanceState(out)
    }

    override fun onStop() {
        rememberPlayback()
        view.player = null
        player?.release()
        player = null
        super.onStop()
    }
}

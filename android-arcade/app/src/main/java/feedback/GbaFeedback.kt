package com.jdjy.feedback

import android.content.Context
import android.os.SystemClock
import android.os.VibrationEffect
import android.os.VibratorManager
import android.widget.SeekBar
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView

internal class GbaFeedback(ctx: Context) {
    private val prefs = ctx.getSharedPreferences("library", 0)
    @Suppress("DEPRECATION")
    private val motor = if (android.os.Build.VERSION.SDK_INT >= 31)
        ctx.getSystemService(VibratorManager::class.java)?.defaultVibrator
    else ctx.getSystemService(android.os.Vibrator::class.java)
    val available = motor?.hasVibrator() == true
    private val amplitude = android.os.Build.VERSION.SDK_INT >= 26 && available && motor?.hasAmplitudeControl() == true
    var game by mutableStateOf(prefs.getBoolean("gbaRumble", true))
        private set
    var keys by mutableStateOf(prefs.getBoolean("gbaKeyFeedback", false))
        private set
    var strength by mutableIntStateOf(prefs.getInt("gbaStrength", 50).coerceIn(0, 100))
        private set

    fun toggleGame() {
        game = !game
        prefs.edit().putBoolean("gbaRumble", game).apply()
        stop()
    }

    fun toggleKeys() {
        keys = !keys
        prefs.edit().putBoolean("gbaKeyFeedback", keys).apply()
        if (keys) press()
    }

    fun setLevel(value: Int) {
        strength = value.coerceIn(0, 100)
        prefs.edit().putInt("gbaStrength", strength).apply()
        if (strength == 0) stop()
    }

    private var nextGame = 0L
    private var nextKey = 0L
    private var until = 0L

    // Short leases also bound motor time if the core stalls or stops sending frames.
    @Synchronized fun frame(on: Boolean) {
        val now = SystemClock.elapsedRealtime()
        if (!on) { nextGame = 0L; return }
        if (!game || now < nextGame) return
        nextGame = now + 55
        pulse(70, now)
    }

    @Synchronized fun press() {
        val now = SystemClock.elapsedRealtime()
        if (!keys || now < nextKey || now < nextGame) return
        nextKey = now + 28
        pulse(18, now)
    }

    @Synchronized fun preview() = pulse(45, SystemClock.elapsedRealtime())

    private fun pulse(duration: Long, now: Long) {
        val level = strength
        if (!available || level == 0) return
        val power = if (amplitude) (level * 255 + 50) / 100 else VibrationEffect.DEFAULT_AMPLITUDE
        val length = if (amplitude) duration else (duration * level / 100).coerceAtLeast(6L)
        runCatching {
            if (android.os.Build.VERSION.SDK_INT >= 26) motor?.vibrate(VibrationEffect.createOneShot(length, power))
            else motor?.vibrate(length)
        }
        until = now + length
    }

    @Synchronized fun stop() {
        if (SystemClock.elapsedRealtime() < until) runCatching { motor?.cancel() }
        until = 0L
        nextGame = 0L
        nextKey = 0L
    }
}

@Composable
internal fun SettingRows(vararg items: @Composable () -> Unit) {
    GameGrid { for (item in items) item() }
}

@Composable
internal fun StrengthControl(feedback: GbaFeedback) {
    AndroidView(modifier = Modifier.fillMaxWidth().height(48.dp), factory = { ctx ->
        SeekBar(ctx).apply {
            max = 100
            progress = feedback.strength
            contentDescription = "震动强度"
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(bar: SeekBar, value: Int, fromUser: Boolean) {
                    if (fromUser) feedback.setLevel(value)
                }
                override fun onStartTrackingTouch(bar: SeekBar) {}
                override fun onStopTrackingTouch(bar: SeekBar) { feedback.preview() }
            })
        }
    }, update = { if (it.progress != feedback.strength) it.progress = feedback.strength })
}

package com.jdjy.flashcast

import android.Manifest
import android.app.Activity
import android.content.ComponentName
import android.content.Context
import android.content.Intent
import android.content.ServiceConnection
import android.content.pm.PackageManager
import android.media.projection.MediaProjectionManager
import android.os.Build
import android.os.Bundle
import android.os.IBinder
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.core.content.ContextCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.lifecycle.ViewModelProvider
import com.jdjy.flashcast.service.CastService
import com.jdjy.flashcast.ui.CastViewModel
import com.jdjy.flashcast.ui.FlashCastApp

/**
 * 应用入口。
 *
 * 职责：
 * - 承载 Compose 界面，并管理全屏接收模式下的沉浸式显示
 * - 处理系统屏幕采集授权（MediaProjection）与通知权限
 * - 通过绑定前台服务取得投影对象，进而开始投屏
 */
class MainActivity : ComponentActivity() {

    companion object {
        /** 等待前台服务交出投影对象的最大重试次数（约 2 秒） */
        private const val PROJECTION_WAIT_ATTEMPTS = 20
        private const val PROJECTION_WAIT_INTERVAL_MS = 100L

        /** 全屏状态的持久化键：Activity 因配置变化重建后要恢复沉浸式显示 */
        private const val STATE_FULLSCREEN = "flashcast_fullscreen"
    }

    private lateinit var viewModel: CastViewModel

    /** 已绑定成功的前台服务 */
    private var castService: CastService? = null
    private var serviceBound = false

    /** 授权通过后等待服务交出投影对象：本次请求对应的代号 */
    private var pendingToken: Int = 0

    /**
     * 是否处于全屏接收模式。
     *
     * **必须是 Compose 的 State**：界面在 setContent 里读取这个值来切换
     * "普通模式 / 全屏模式"。原实现是普通 `var`，改动它不会触发重组，
     * 所以点"全屏显示"后画面毫无变化——按钮看起来完全没反应。
     */
    private var isFullscreen by mutableStateOf(false)

    private val serviceConnection = object : ServiceConnection {
        override fun onServiceConnected(name: ComponentName, binder: IBinder) {
            castService = (binder as CastService.LocalBinder).service
            serviceBound = true
            castService?.onPauseRequested = viewModel::togglePause
            viewModel.notifyPause = { castService?.updatePaused(it) }
            castService?.onCastStopped = {
                // 用户点击了通知上的"停止投屏"：同步界面状态
                runOnUiThread { viewModel.stopSender() }
            }
            if (pendingToken != 0) {
                awaitProjection(pendingToken)
            }
        }

        override fun onServiceDisconnected(name: ComponentName) {
            castService = null
            serviceBound = false
        }
    }

    /** 系统屏幕采集授权的结果回调 */
    private val projectionLauncher =
        registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { result ->
            if (result.resultCode == Activity.RESULT_OK && result.data != null) {
                @Suppress("DEPRECATION")
                val data = result.data
                // 先启动前台服务（必须先于 getMediaProjection 进入前台）
                // 服务返回本次请求的代号，稍后必须等它匹配再取投影对象
                val token = CastService.startCast(
                    this, result.resultCode, data!!,
                    viewModel.withAudio.value && viewModel.useMic.value,
                )
                pendingToken = token
                bindCastService()
                // 服务可能已绑定，也可能刚被拉起：统一用轮询等待，不区分路径
                awaitProjection(token)
            } else {
                viewModel.onCastPermissionDenied()
            }
        }

    /** 通知权限（Android 13+）：拒绝不影响投屏，只是不显示常驻通知 */
    private val notificationLauncher =
        registerForActivityResult(ActivityResultContracts.RequestPermission()) { _ ->
            requestSoundThenProjection()
        }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        // 让内容延伸到系统栏之下，由界面自行处理边距
        WindowCompat.setDecorFitsSystemWindows(window, false)
        viewModel = ViewModelProvider(this)[CastViewModel::class.java]


        // 配置变化（旋转、分屏）后恢复全屏状态。沉浸式标志必须在 setContent 之前
        // 设好，否则会先闪一帧带系统栏的布局。
        val restoredFullscreen = savedInstanceState?.getBoolean(STATE_FULLSCREEN) == true
        isFullscreen = restoredFullscreen
        if (restoredFullscreen) applyImmersive(true)

        setContent {
            FlashCastApp(
                viewModel = viewModel,
                onRequestCast = { onRequestCastClicked() },
                isFullscreen = isFullscreen,
                onEnterFullscreen = { toggleFullscreenMode(true) },
                onExitFullscreen = { byUser -> viewModel.onFullscreenExited(byUser); toggleFullscreenMode(false) },
            )
        }
    }

    override fun onSaveInstanceState(outState: Bundle) {
        super.onSaveInstanceState(outState)
        // 全屏是纯界面状态，不存下来旋转一次就会退回普通模式
        outState.putBoolean(STATE_FULLSCREEN, isFullscreen)
    }

    /** 进入或退出全屏接收模式，同步切换沉浸式显示 */
    private fun toggleFullscreenMode(value: Boolean) {
        if (isFullscreen == value) return
        isFullscreen = value
        applyImmersive(value)
    }

    /** 只负责系统栏的显隐，不碰 [isFullscreen] */
    private fun applyImmersive(value: Boolean) {
        val controller = WindowInsetsControllerCompat(window, window.decorView)
        if (value) {
            controller.hide(WindowInsetsCompat.Type.systemBars())
            controller.systemBarsBehavior =
                WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        } else {
            controller.show(WindowInsetsCompat.Type.systemBars())
        }
    }

    override fun onStart() {
        super.onStart()
        // 进入界面即绑定服务：接收端需要它保持前台侦听
        bindCastService()
    }

    override fun onResume() {
        super.onResume()
        // 用户可能在系统设置里改过本地网络权限（例如首次拒绝后又手动开启），回到前台时同步一次
        if (Build.VERSION.SDK_INT >= 37) {
            val granted = ContextCompat.checkSelfPermission(
                this, Manifest.permission.ACCESS_LOCAL_NETWORK,
            ) == PackageManager.PERMISSION_GRANTED
            viewModel.refreshLocalNetworkPermission(granted)
        }
    }

    override fun onDestroy() {
        viewModel.notifyPause = null
        castService?.onPauseRequested = null
        castService?.onCastStopped = null
        if (serviceBound) {
            try {
                unbindService(serviceConnection)
            } catch (_: Exception) {
            }
            serviceBound = false
        }
        super.onDestroy()
    }

    private fun bindCastService() {
        if (serviceBound) return
        val intent = Intent(this, CastService::class.java)
        val ok = bindService(intent, serviceConnection, Context.BIND_AUTO_CREATE)
        if (!ok) {
            // 系统拒绝绑定（极少见）：保持未绑定状态，投屏时再试
            serviceBound = false
        }
    }

    private fun onRequestCastClicked() {
        // 先校验目标地址，避免用户授权到一半才发现 IP 没填
        if (viewModel.resolveHost().isNullOrBlank()) {
            Toast.makeText(this, "请输入接收端 IP", Toast.LENGTH_SHORT).show()
            return
        }
        val granted = ContextCompat.checkSelfPermission(
            this, Manifest.permission.POST_NOTIFICATIONS,
        ) == PackageManager.PERMISSION_GRANTED
        if (!granted) {
            notificationLauncher.launch(Manifest.permission.POST_NOTIFICATIONS)
            return
        }
        requestSoundThenProjection()
    }

    private val audioPermissionLauncher =
        registerForActivityResult(ActivityResultContracts.RequestPermission()) { granted ->
            if (!granted) {
                viewModel.setWithAudio(false)
                Toast.makeText(this, "未授权录音，本次只投画面。可重新开启传输声音", Toast.LENGTH_LONG).show()
            }
            requestProjection()
        }

    private fun requestSoundThenProjection() {
        if (viewModel.withAudio.value && ContextCompat.checkSelfPermission(
                this, Manifest.permission.RECORD_AUDIO,
            ) != PackageManager.PERMISSION_GRANTED
        ) {
            audioPermissionLauncher.launch(Manifest.permission.RECORD_AUDIO)
        } else {
            requestProjection()
        }
    }

    private fun requestProjection() {
        val manager = getSystemService(Context.MEDIA_PROJECTION_SERVICE) as MediaProjectionManager
        projectionLauncher.launch(manager.createScreenCaptureIntent())
    }

    /**
     * 等待前台服务交出**本次请求**的投影对象，然后开始投屏。
     *
     * 两件事让"立即读取"必然失败：
     * 1. 服务启动是异步的：startForegroundService → onStartCommand → getMediaProjection()
     *    要跨进程往返，授权回调几乎总是早于它完成，直接读会拿到 null；
     * 2. 服务里可能还留着上一次请求的旧投影对象（已 stop，不能再用），
     *    只看 null 判断会误用旧对象，进而在 createVirtualDisplay 处抛
     *    IllegalStateException: Must register a callback before starting capture。
     *
     * 因此这里按 [CastService.projectionToken] 匹配本次请求，短暂轮询等待。
     */
    private fun awaitProjection(token: Int, attempt: Int = 0) {
        if (token != pendingToken) return
        val service = castService
        if (service != null && service.projectionToken == token) {
            val projection = service.projection
            if (projection != null) {
                pendingToken = 0
                viewModel.beginCast(projection)
                return
            }
        }
        if (attempt < PROJECTION_WAIT_ATTEMPTS) {
            window.decorView.postDelayed(
                { awaitProjection(token, attempt + 1) },
                PROJECTION_WAIT_INTERVAL_MS,
            )
            return
        }
        pendingToken = 0
        Toast.makeText(this, "投屏服务未就绪，请重试", Toast.LENGTH_SHORT).show()
    }
}

package com.jdjy.flashcast.service

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.media.projection.MediaProjection
import android.media.projection.MediaProjectionManager
import android.os.Binder
import android.os.Handler
import android.os.IBinder
import android.os.Looper
import android.util.Log
import androidx.core.app.NotificationCompat
import com.jdjy.flashcast.MainActivity
import com.jdjy.flashcast.R

/**
 * 前台服务，承担两个职责：
 *
 * 1. **投屏端**：持有 [MediaProjection]。系统要求采集屏幕期间必须有前台服务，
 *    否则采集会被立即终止。
 * 2. **接收端**：长时间保持 UDP 侦听，避免被系统因后台限制回收。
 *
 * 界面层通过 [LocalBinder] 获取服务实例，进而取得投影对象。
 */
class CastService : Service() {

    companion object {
        private const val TAG = "FlashCast.Service"
        private const val CHANNEL_CAST = "flashcast_cast"
        private const val CHANNEL_RECEIVE = "flashcast_receive"
        private const val NOTIFICATION_ID_CAST = 1001
        private const val NOTIFICATION_ID_RECEIVE = 1002

        private const val EXTRA_RESULT_CODE = "result_code"
        private const val EXTRA_RESULT_DATA = "result_data"
        private const val EXTRA_MIC = "use_microphone"
        private const val EXTRA_TOKEN = "projection_token"

        /** 单调递增的请求代号，用于区分不同次的授权请求 */
        private val tokenSeq = java.util.concurrent.atomic.AtomicInteger(0)

        /**
         * 由 Activity 在拿到系统授权后调用，启动投屏。
         *
         * @return 本次请求的代号；界面需等 [projectionToken] 与之相等后
         *         再取用 [projection]，否则会拿到上一次请求的失效对象。
         */
        fun startCast(context: Context, resultCode: Int, data: Intent, microphone: Boolean): Int {
            val token = tokenSeq.incrementAndGet()
            val intent = Intent(context, CastService::class.java).apply {
                action = ACTION_START_CAST
                putExtra(EXTRA_RESULT_CODE, resultCode)
                putExtra(EXTRA_RESULT_DATA, data)
                putExtra(EXTRA_TOKEN, token)
                putExtra(EXTRA_MIC, microphone)
            }
            context.startForegroundService(intent)
            return token
        }

        /** 启动前台以保持接收（不采集屏幕） */
        fun startReceive(context: Context) {
            context.startForegroundService(
                Intent(context, CastService::class.java).apply { action = ACTION_START_RECEIVE },
            )
        }

        /** 停止接收并结束服务 */
        fun stopService(context: Context) {
            context.startService(
                Intent(context, CastService::class.java).apply { action = ACTION_STOP_ALL },
            )
        }

        const val ACTION_START_CAST = "com.jdjy.flashcast.action.START_CAST"
        const val ACTION_STOP_CAST = "com.jdjy.flashcast.action.STOP_CAST"
        const val ACTION_START_RECEIVE = "com.jdjy.flashcast.action.START_RECEIVE"
        const val ACTION_STOP_ALL = "com.jdjy.flashcast.action.STOP_ALL"
    }

    /** 供界面层绑定的 Binder */
    inner class LocalBinder : Binder() {
        val service: CastService
            get() = this@CastService
    }

    private val binder = LocalBinder()

    /** 系统授权的屏幕投影对象；未在投屏时为 null */
    @Volatile
    var projection: MediaProjection? = null
        private set

    /**
     * 投影对象对应的请求代号。
     *
     * 每次 startCast 传入的 resultData 都不同，服务据此生成新的代号。
     * 界面拿到的投影对象必须与本代号匹配，否则说明拿到的是上一次请求
     * 遗留的对象（已被 stop、不能再用于 createVirtualDisplay）。
     */
    @Volatile
    var projectionToken: Int = 0
        private set

    @Volatile
    var isCasting: Boolean = false
        private set

    @Volatile
    var isReceiving: Boolean = false
        private set

    /** 投屏被停止时的回调（包括用户点击通知上的"停止"按钮） */
    @Volatile
    var onPauseRequested: (() -> Unit)? = null
    private var paused = false
    fun updatePaused(value: Boolean) {
        paused = value
        if (projection != null) getSystemService(NotificationManager::class.java)
            .notify(NOTIFICATION_ID_CAST, buildCastNotification())
    }

    var onCastStopped: (() -> Unit)? = null

    /**
     * 系统回收投屏权限时的回调。
     *
     * Android 14（SDK 34）起，targetSdk≥34 的应用必须先 [MediaProjection.registerCallback]，
     * 才能调用 createVirtualDisplay，否则会抛出 IllegalStateException。回调同时用于感知
     * 用户在系统里撤销了录屏授权（此时投影对象已失效，必须停止投屏会话）。
     */
    private var projectionCallback: MediaProjection.Callback? = null

    private var channelsCreated = false

    override fun onBind(intent: Intent?): IBinder = binder

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_START_CAST -> handleStartCast(intent)
            "com.jdjy.flashcast.TOGGLE" -> onPauseRequested?.invoke()
            ACTION_STOP_CAST -> handleStopCast()
            ACTION_START_RECEIVE -> handleStartReceive()
            ACTION_STOP_ALL -> handleStopAll()
        }
        return START_NOT_STICKY
    }

    private fun handleStartCast(intent: Intent) {
        paused = false
        val resultCode = intent.getIntExtra(EXTRA_RESULT_CODE, Int.MIN_VALUE)
        val data = intent.getParcelableExtra(EXTRA_RESULT_DATA, Intent::class.java)
        if (data == null) {
            stopSelf()
            return
        }
        // 必须先进入前台，再获取 MediaProjection，否则系统会抛出异常。
        //
        // 必须显式指定 foregroundServiceType：清单里的 mediaProjection|dataSync
        // 只是"允许声明"，实际进入前台时若不指定类型，系统会按普通前台服务对待。
        // 实测（OPPO ColorOS / Android 17）：应用失去前台焦点约 6 秒后，
        // system_server 就会回收 MediaCodec 硬件编码器，
        // GraphicBufferSource 队列随即 abandoned，画面永久停住。
        // 带上 FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION 后系统才会认可
        // "这是一次正在进行的屏幕采集"，不主动回收。
        var types = ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION
        if (intent.getBooleanExtra(EXTRA_MIC, false) &&
            checkSelfPermission(android.Manifest.permission.RECORD_AUDIO) == android.content.pm.PackageManager.PERMISSION_GRANTED
        ) {
            types = types or ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE
        }
        startForeground(NOTIFICATION_ID_CAST, buildCastNotification(), types)
        try {
            val manager = getSystemService(Context.MEDIA_PROJECTION_SERVICE) as MediaProjectionManager
            releaseProjection()
            val created = manager.getMediaProjection(resultCode, data)
            if (created == null) {
                Log.e(TAG, "getMediaProjection returned null (resultCode=$resultCode)")
                isCasting = false
                stopSelf()
                return
            }
            // Android 14+ 强制要求：注册回调之后才允许 createVirtualDisplay
            val cb = object : MediaProjection.Callback() {
                override fun onStop() {
                    // 用户在系统界面/通知里撤销了录屏授权：投影已失效，同步停止投屏
                    // 旧授权的异步回调不能结束刚开始的新投屏。
                    if (projection === created) handleStopCast()
                }
            }
            created.registerCallback(cb, Handler(Looper.getMainLooper()))
            projectionCallback = cb
            projection = created
            // 代号最后写入：界面看到代号匹配时，projection 一定已经就绪
            projectionToken = intent.getIntExtra(EXTRA_TOKEN, 0)
            isCasting = true
        } catch (e: Exception) {
            Log.e(TAG, "getMediaProjection failed", e)
            projection = null
            isCasting = false
            stopSelf()
        }
    }

    private fun handleStopCast() {
        releaseProjection()
        onCastStopped?.invoke()
        if (isReceiving) {
            // 仍在接收：切换为接收通知，继续以前台运行
            startForeground(NOTIFICATION_ID_RECEIVE, buildReceiveNotification())
        } else {
            stopForeground(STOP_FOREGROUND_REMOVE)
            stopSelf()
        }
    }

    private fun handleStartReceive() {
        isReceiving = true
        // 正在投屏时保留投屏通知（优先级更高），否则切换为接收通知
        if (!isCasting) {
            startForeground(NOTIFICATION_ID_RECEIVE, buildReceiveNotification())
        }
    }

    private fun handleStopAll() {
        releaseProjection()
        isReceiving = false
        stopForeground(STOP_FOREGROUND_REMOVE)
        stopSelf()
    }

    /** 界面层主动结束时调用：仅停止接收，投屏若在进行则保持 */
    fun stopReceiving() {
        isReceiving = false
        if (!isCasting) {
            stopForeground(STOP_FOREGROUND_REMOVE)
            stopSelf()
        }
    }

    /** 界面层主动结束投屏时调用 */
    fun stopCasting() {
        handleStopCast()
    }

    private fun releaseProjection() {
        val p = projection
        projection = null
        // 代号清零：界面据此判断当前对象已不可用
        projectionToken = 0
        // 先注销回调再 stop()，避免 stop 触发的 onStop 回调重复通知界面
        projectionCallback?.let { cb ->
            runCatching { p?.unregisterCallback(cb) }
        }
        projectionCallback = null
        try {
            p?.stop()
        } catch (_: Exception) {
        }
        isCasting = false
    }

    private fun ensureChannels() {
        if (channelsCreated) return
        val nm = getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
        nm.createNotificationChannel(
            NotificationChannel(CHANNEL_CAST, getString(R.string.notif_channel_cast), NotificationManager.IMPORTANCE_LOW).apply {
                description = getString(R.string.notif_channel_cast_desc)
                setShowBadge(false)
            },
        )
        nm.createNotificationChannel(
            NotificationChannel(CHANNEL_RECEIVE, getString(R.string.notif_channel_receive), NotificationManager.IMPORTANCE_LOW).apply {
                description = getString(R.string.notif_channel_receive_desc)
                setShowBadge(false)
            },
        )
        channelsCreated = true
    }

    private fun contentIntent(): PendingIntent {
        val intent = Intent(this, MainActivity::class.java).apply {
            flags = Intent.FLAG_ACTIVITY_SINGLE_TOP or Intent.FLAG_ACTIVITY_CLEAR_TOP
        }
        return PendingIntent.getActivity(
            this, 0, intent,
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
        )
    }

    private fun buildCastNotification(): Notification {
        ensureChannels()
        val stopIntent = PendingIntent.getService(
            this, 1,
            Intent(this, CastService::class.java).apply { action = ACTION_STOP_CAST },
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
        )
        return NotificationCompat.Builder(this, CHANNEL_CAST)
            .setSmallIcon(R.drawable.ic_notification)
            .setContentTitle(getString(R.string.notif_cast_title))
            .setContentText(if (paused) "已暂停画面和声音" else getString(R.string.notif_cast_text))
            .addAction(0, if (paused) "继续投屏" else "暂停投屏", PendingIntent.getService(
                this, 24, Intent(this, CastService::class.java).apply { action = "com.jdjy.flashcast.TOGGLE" },
                PendingIntent.FLAG_IMMUTABLE or PendingIntent.FLAG_UPDATE_CURRENT))
            .setOngoing(true)
            .setSilent(true)
            .setContentIntent(contentIntent())
            .addAction(0, getString(R.string.notif_stop_cast), stopIntent)
            .build()
    }

    private fun buildReceiveNotification(): Notification {
        ensureChannels()
        return NotificationCompat.Builder(this, CHANNEL_RECEIVE)
            .setSmallIcon(R.drawable.ic_notification)
            .setContentTitle(getString(R.string.notif_receive_title))
            .setContentText(getString(R.string.notif_receive_text))
            .setOngoing(true)
            .setSilent(true)
            .setContentIntent(contentIntent())
            .build()
    }

    override fun onDestroy() {
        releaseProjection()
        isReceiving = false
        super.onDestroy()
    }
}

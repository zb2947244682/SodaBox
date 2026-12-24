package com.jdjy.flashcast.ui

import android.app.Application
import androidx.core.content.edit
import android.media.projection.MediaProjection
import android.os.Handler
import android.os.Looper
import android.util.Log
import android.view.Surface
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.jdjy.flashcast.core.DiscoveredDevice
import com.jdjy.flashcast.core.Discovery
import com.jdjy.flashcast.core.LocalAddress
import com.jdjy.flashcast.core.NetworkInfo
import com.jdjy.flashcast.core.CaptureResolution
import com.jdjy.flashcast.core.CaptureBitrate
import com.jdjy.flashcast.core.CaptureFrameRate
import com.jdjy.flashcast.core.ReceiverSession
import com.jdjy.flashcast.core.SenderSession
import com.jdjy.flashcast.core.StreamStats
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

/** 当前角色：接收端或投屏端 */
enum class Role { RECEIVER, SENDER }

/** 一条界面提示（对应 PC 版底部状态栏的文字） */
data class UiMessage(val text: String, val timestamp: Long = System.currentTimeMillis())

/** 接收端的连接状态 */
enum class ReceiverState {
    /** 未在侦听（用户手动停止，或尚未启动） */
    IDLE,
    /** 正在等待可用的局域网网络 */
    WAITING_NETWORK,
    /** 已开启侦听，等待投屏端连接 */
    LISTENING,
    /** 正在接收投屏画面 */
    CONNECTED,
    /** 视频端口被本机其他实例占用 */
    PORT_BUSY,
}

/** 投屏端的运行状态 */
enum class SenderState { IDLE, CONNECTING, STREAMING }

/**
 * 界面状态与业务逻辑的桥梁，对应 PC 版 MainWindow 中的非布局逻辑。
 *
 * 设计要点：
 * - 角色互斥：同一实例内"接收端"与"投屏端"不能同时工作（切换即互斥），
 *   避免本机 UDP 端口争抢，与 PC 版行为一致。
 * - 接收端无人值守：投屏端断开约 5 秒后自动回到等待态并继续侦听。
 */
class CastViewModel(application: Application) : AndroidViewModel(application) {

    companion object {
        private const val TAG = "FlashCast"
        /** 投屏端断开的超时判定（秒） */
        const val RECV_TIMEOUT_SEC: Int = 5
        private const val STATS_INTERVAL_MS: Long = 1000L
    }

    private val prefs = application.getSharedPreferences("cast", 0)
    val unattended = MutableStateFlow(prefs.getBoolean("unattended", true))
    fun changeUnattended(enabled: Boolean) {
        unattended.value = enabled
        prefs.edit { putBoolean("unattended", enabled) }
        receiver?.link?.unattended = enabled
        log(if (enabled) "已开启无人值守，将自动接受投屏" else "新投屏需要你确认")
    }

    fun disconnectPeer() {
        receiver?.link?.decide(false)
    }

    val adaptive = MutableStateFlow(prefs.getBoolean("adaptive", true))
    val paused = MutableStateFlow(false)
    val linkStatus = MutableStateFlow("正在连接")
    val incoming = MutableStateFlow("")
    val peer = MutableStateFlow("")
    var notifyPause: ((Boolean) -> Unit)? = null
    private var startedAt = 0L
    private var online = emptyList<DiscoveredDevice>()

    fun togglePause() {
        val link = sender?.link ?: return
        if (_senderState.value != SenderState.STREAMING && !link.paused) return
        link.paused = !link.paused
        paused.value = link.paused
        notifyPause?.invoke(link.paused)
    }

    fun decide(yes: Boolean) {
        receiver?.link?.let {
            if (it.title == incoming.value && incoming.value.isNotEmpty()) it.decide(yes)
        }
        incoming.value = ""
    }

    fun saveDevice(d: DiscoveredDevice, alias: String, favorite: Boolean) {
        prefs.edit { putString("name." + d.address, d.name)
            .putString("alias." + d.address, alias.trim().take(28))
            .putBoolean("star." + d.address, favorite) }
        refreshDevices()
    }

    private fun refreshDevices() {
        val saved = prefs.all.keys.filter { it.startsWith("name.") }.map {
            DiscoveredDevice(it.substringAfter('.'), 9333, prefs.getString(it, "")!!, online = false)
        }
        _devices.value = (online + saved).distinctBy { it.address }.map {
            it.copy(favorite = prefs.getBoolean("star." + it.address, false),
                alias = prefs.getString("alias." + it.address, "")!!)
        }.sortedWith(compareByDescending<DiscoveredDevice> { it.online }.thenByDescending { it.favorite }
            .thenByDescending { it.address == prefs.getString("last", "") })
    }

    fun applyQuality(res: CaptureResolution, fps: CaptureFrameRate, rate: CaptureBitrate, low: Boolean, auto: Boolean) {
        _resolution.value = res
        _frameRate.value = fps
        _bitrate.value = rate
        _lowLatency.value = low
        adaptive.value = auto
        prefs.edit { putString("res", res.name).putString("fps", fps.name)
            .putString("rate", rate.name).putBoolean("lowLatency", low).putBoolean("adaptive", auto) }
        sender?.let { it.adaptive = auto; it.tune(res, fps, rate, low) }
    }

    private val network = NetworkInfo(application)
    val addresses: StateFlow<List<LocalAddress>> = network.addresses
    val deviceName: String
        get() = network.deviceName

    private val mainHandler = Handler(Looper.getMainLooper())

    // ---------- 状态 ----------
    private val _role = MutableStateFlow(Role.RECEIVER)
    val role: StateFlow<Role> = _role.asStateFlow()

    private val _receiverState = MutableStateFlow(ReceiverState.IDLE)
    val receiverState: StateFlow<ReceiverState> = _receiverState.asStateFlow()

    private val _senderState = MutableStateFlow(SenderState.IDLE)
    val senderState: StateFlow<SenderState> = _senderState.asStateFlow()

    private val _recvStats = MutableStateFlow(StreamStats())
    val recvStats: StateFlow<StreamStats> = _recvStats.asStateFlow()

    private val _sendStats = MutableStateFlow(StreamStats())
    val sendStats: StateFlow<StreamStats> = _sendStats.asStateFlow()

    private val _message = MutableStateFlow(UiMessage("就绪"))
    val message: StateFlow<UiMessage> = _message.asStateFlow()

    private val _devices = MutableStateFlow<List<DiscoveredDevice>>(emptyList())
    val devices: StateFlow<List<DiscoveredDevice>> = _devices.asStateFlow()

    private val _scanning = MutableStateFlow(false)
    val scanning: StateFlow<Boolean> = _scanning.asStateFlow()

    private val _toast = MutableStateFlow<String?>(null)
    /** 一次性提示，界面层取用后应调用 [consumeToast] 清除 */
    val toast: StateFlow<String?> = _toast.asStateFlow()

    // ---------- 设置（与 PC 版高级设置对应） ----------
    private val _autoFullscreen = MutableStateFlow(prefs.getBoolean("autoFullscreen", false))
    val autoFullscreen: StateFlow<Boolean> = _autoFullscreen.asStateFlow()

    /**
     * 用户手动退出全屏后，本次连接内不再自动全屏（避免反复抢夺操作）。
     * 投屏端断开导致的退出不设置该标志，下次连接仍可自动全屏。
     */
    @Volatile
    var suppressAutoFullscreen: Boolean = false
        private set

    private val _muted = MutableStateFlow(prefs.getBoolean("muted", false))
    val muted: StateFlow<Boolean> = _muted.asStateFlow()

    private val _resolution = MutableStateFlow(CaptureResolution.entries.find { it.name == prefs.getString("res", "") } ?: CaptureResolution.DEFAULT)
    val resolution = _resolution.asStateFlow()

    private val _frameRate = MutableStateFlow(CaptureFrameRate.entries.find { it.name == prefs.getString("fps", "") } ?: CaptureFrameRate.DEFAULT)
    val frameRate: StateFlow<CaptureFrameRate> = _frameRate.asStateFlow()

    private val _bitrate = MutableStateFlow(CaptureBitrate.entries.find { it.name == prefs.getString("rate", "") } ?: CaptureBitrate.DEFAULT)
    val bitrate: StateFlow<CaptureBitrate> = _bitrate.asStateFlow()

    private val _lowLatency = MutableStateFlow(prefs.getBoolean("lowLatency", true))
    val lowLatency: StateFlow<Boolean> = _lowLatency.asStateFlow()

    private val _withAudio = MutableStateFlow(prefs.getBoolean("withAudio", true))
    val withAudio: StateFlow<Boolean> = _withAudio.asStateFlow()

    private val _useMic = MutableStateFlow(prefs.getBoolean("useMic", false))
    val useMic: StateFlow<Boolean> = _useMic.asStateFlow()

    private val _targetHost = MutableStateFlow(prefs.getString("last", "")!!)
    val targetHost: StateFlow<String> = _targetHost.asStateFlow()

    // ---------- 会话 ----------
    private var receiver: ReceiverSession? = null
    private var sender: SenderSession? = null
    private var statsJob: Job? = null
    private var scanJob: Job? = null

    /**
     * 正在启动的投屏任务。
     *
     * 建立 socket 到编码器就绪需要一点时间，期间用户可能点"停止"。
     * 单靠 [sender] 判断会漏掉这段窗口（此时它还是 null），因此单独持有任务句柄。
     */
    private var castJob: Job? = null

    /** 接收端的渲染目标，由界面层的 SurfaceView 提供 */
    @Volatile
    private var recvSurface: Surface? = null

    /** 是否因为端口被占用而未能开启接收 */
    @Volatile
    private var portBusy = false

    /** 用户是否手动停止过接收：为 true 时不再自动重新开启侦听 */
    @Volatile
    private var userStoppedReceiver = false

    /**
     * 本地网络权限是否已授予。
     *
     * Android 17（SDK 37）起，目标版本为 37 及以上的应用默认不能访问局域网内的其他设备，
     * 此时 UDP 收发会被系统拒绝（计入 InErrors），表现为"能启动侦听但永远收不到包"。
     * 因此权限未授予时不启动接收，由界面引导用户授权。
     *
     * 注意：必须声明在 init 块之前——init 中的地址监听会立即调用 maybeAutoStartReceiver。
     */
    private val _localNetworkGranted = MutableStateFlow(false)
    val localNetworkGranted: StateFlow<Boolean> = _localNetworkGranted.asStateFlow()

    init {
        network.start()
        refreshDevices()
        startStatsLoop()
        // 网卡扫描是异步的：Surface 就绪时地址可能尚未就绪，反之亦然。
        // 监听地址变化，一旦拿到可用地址且处于接收端角色，就自动开始侦听（与 PC 版"自动侦听"一致）。
        viewModelScope.launch {
            addresses.collect { list ->
                if (receiver != null && list.firstOrNull() != listeningAddress) stopReceiver()
                if (list.isNotEmpty()) maybeAutoStartReceiver()
            }
        }
    }

    /** 刷新本地网络权限状态；授权后若处于接收端角色则自动开始侦听 */
    fun refreshLocalNetworkPermission(granted: Boolean) {
        val wasGranted = _localNetworkGranted.value
        _localNetworkGranted.value = granted
        if (granted && !wasGranted) maybeAutoStartReceiver()
    }

    /**
     * 满足条件时自动开启接收侦听。
     *
     * 判断只看"是否处于接收端角色"和"当前没有运行中的会话"，
     * 不依赖具体状态值——否则 Surface 与网卡地址两个异步事件会互相等待，导致永远不启动。
     */
    private fun maybeAutoStartReceiver() {
        if (_role.value != Role.RECEIVER) return
        if (receiver != null) return
        // 未获得本地网络权限：不启动，否则侦听形同虚设且用户毫无察觉
        if (!_localNetworkGranted.value) return
        // 用户手动停止过接收：尊重用户选择，不再自动重启
        if (userStoppedReceiver) return
        startReceiver()
    }

    // ================= 角色切换 =================

    /**
     * 切换角色。与 PC 版一致：
     * - 切到接收端：自动开启侦听
     * - 切到投屏端：停止侦听，避免本机端口争抢
     */
    fun switchRole(newRole: Role) {
        if (_role.value == newRole) return
        _role.value = newRole
        when (newRole) {
            Role.RECEIVER -> {
                stopSender()
                // 切回接收端：重新自动开启侦听（与 PC 版一致）
                userStoppedReceiver = false
                maybeAutoStartReceiver()
            }
            Role.SENDER -> {
                val wasListening = _receiverState.value != ReceiverState.IDLE
                stopReceiver()
                if (wasListening) {
                    log("已切到投屏端 · 停止侦听（接收请用另一台设备）")
                }
            }
        }
    }

    // ================= 接收端 =================

    /**
     * 界面层在 SurfaceView 就绪后调用。
     * 若当前处于接收端角色，会自动开始侦听。
     */
    fun attachReceiverSurface(surface: Surface) {
        Log.d(TAG, "attachReceiverSurface: valid=${surface.isValid}, role=${_role.value}, addresses=${addresses.value.size}")
        recvSurface = surface
        // Surface 就绪：若处于接收端角色，尝试自动开始侦听
        maybeAutoStartReceiver()
    }

    fun detachReceiverSurface(surface: Surface) {
        if (recvSurface === surface) {
            stopReceiver()
            recvSurface = null
        }
    }

    private var listeningAddress: LocalAddress? = null

    fun startReceiver() {
        val surface = recvSurface
        val local = network.primary
        Log.d(TAG, "startReceiver: surface=${surface != null}, local=${local?.address}, state=${_receiverState.value}")
        when {
            surface == null || !surface.isValid -> {
                // Surface 尚未就绪：等待界面层调用 attachReceiverSurface
                Log.d(TAG, "receiver: surface not ready, waiting")
                return
            }
            local == null -> {
                _receiverState.value = ReceiverState.WAITING_NETWORK
                log("未检测到局域网网络，请先连接 Wi-Fi")
                Log.d(TAG, "receiver: no local address yet")
                return
            }
        }
        if (receiver != null) return

        // 若上一次会话还在后台释放，先等它结束——否则端口仍被占用，本次启动会失败。
        // 等待在后台线程进行，不阻塞界面；结束后重新进入本方法。
        val pendingRelease = releaseJob
        if (pendingRelease != null && pendingRelease.isActive) {
            viewModelScope.launch {
                pendingRelease.join()
                maybeAutoStartReceiver()
            }
            return
        }

        portBusy = false
        // 整个启动过程加保护：此方法可能在 Compose 的 Surface 回调中被调用，
        // 未捕获的异常会被系统静默处理，表现为"点了没反应"。
        val session = try {
            ReceiverSession(
                onAudioError = { msg -> runOnMain { showToast(msg) } },
                onState = { state -> runOnMain { onReceiverSessionState(state) } },
                onStats = { stats -> runOnMain { _recvStats.value = stats } },
                onError = { msg ->
                    portBusy = true
                    runOnMain {
                        _receiverState.value = ReceiverState.PORT_BUSY
                        log(msg)
                    }
                },
            )
        } catch (e: Exception) {
            Log.e(TAG, "create receiver session failed", e)
            _receiverState.value = ReceiverState.IDLE
            log("接收初始化失败：${e.message}")
            return
        }
        val ok = try {
            session.link.unattended = unattended.value
            session.start(surface!!, local, _muted.value)
        } catch (e: Exception) {
            Log.e(TAG, "receiver start threw", e)
            runCatching { session.stop() }
            _receiverState.value = ReceiverState.IDLE
            log("接收启动失败：${e.message}")
            return
        }
        Log.d(TAG, "receiver start on ${local.address}: $ok")
        if (!ok) {
            session.stop()
            if (!portBusy) {
                _receiverState.value = ReceiverState.IDLE
                log("接收启动失败，请检查网络后重试")
            }
            return
        }
        receiver = session
        listeningAddress = local
        DiscoveryResponderHolder.start(getApplication(), "Android · $deviceName", listOf(local))
        log(if (DiscoveryResponderHolder.isRunning) "接收端已自动侦听，发现应答已开启" else "发现服务启动失败，请手动输入 IP 投屏")
    }

    private fun onReceiverSessionState(state: String) {
        when (state) {
            "connected" -> {
                // 新投屏连接：重置自动全屏抑制（新一轮会话）
                suppressAutoFullscreen = false
                _receiverState.value = ReceiverState.CONNECTED
            }
            "listening" -> _receiverState.value = ReceiverState.LISTENING
            "idle" -> Unit
        }
    }

    /**
     * 会话资源的释放队列。
     *
     * 停止会话需要等待接收线程退出、释放解码器与音频设备，整个过程可能长达一秒。
     * 若在主线程执行，切换角色时界面会明显卡顿，因此放到后台线程串行执行；
     * 串行是为了保证"先释放旧会话占用的端口，再启动新会话"。
     */
    private val releaseScope = CoroutineScope(SupervisorJob() + Dispatchers.IO.limitedParallelism(1))

    /** 正在后台执行的释放任务；启动新会话前需要等它结束，否则端口仍被旧会话占用 */
    @Volatile
    private var releaseJob: Job? = null

    /** 把会话的释放工作交给后台线程，不阻塞界面 */
    private fun releaseAsync(stop: () -> Unit) {
        releaseJob = releaseScope.launch { stop() }
    }

    /** 等待上一次会话释放完毕（在后台线程调用，不阻塞界面） */
    private suspend fun awaitReleased() {
        releaseJob?.join()
    }

    fun stopReceiver() {
        incoming.value = ""; peer.value = ""
        // 先把会话从成员变量上摘下来，界面状态立即更新；耗时的释放交给后台线程
        val session = receiver
        receiver = null
        // 发现应答器的停止需要等待其线程退出，同样不能在主线程执行
        val responderRunning = DiscoveryResponderHolder.isRunning
        _receiverState.value = ReceiverState.IDLE
        _recvStats.value = StreamStats()
        if (session != null || responderRunning) {
            releaseAsync {
                session?.stop()
                DiscoveryResponderHolder.stop()
            }
        }
    }

    /** 接收端页面按钮：在"侦听"与"停止"之间切换 */
    fun toggleReceiver() {
        if (receiver != null) {
            userStoppedReceiver = true
            stopReceiver()
            log("已手动停止侦听")
        } else {
            if (!_localNetworkGranted.value) {
                log("尚未获得本地网络权限，无法接收投屏")
                return
            }
            userStoppedReceiver = false
            startReceiver()
        }
    }

    fun setMuted(value: Boolean) {
        _muted.value = value
        prefs.edit { putBoolean("muted", value) }
        receiver?.setMuted(value)
    }

    fun setAutoFullscreen(value: Boolean) {
        if (value) suppressAutoFullscreen = false
        _autoFullscreen.value = value
        prefs.edit { putBoolean("autoFullscreen", value) }
    }

    /** 全屏界面退出时调用。[byUser] 为 true 表示用户主动退出 */
    fun onFullscreenExited(byUser: Boolean) {
        if (byUser && _receiverState.value == ReceiverState.CONNECTED) {
            // 流还在：本次连接内不再自动全屏
            suppressAutoFullscreen = true
        } else {
            suppressAutoFullscreen = false
        }
    }

    // ================= 投屏端 =================

    fun setTargetHost(value: String) {
        _targetHost.value = value
    }

    fun pickDevice(device: DiscoveredDevice) {
        _targetHost.value = device.address
        log("已选择接收端 ${device.address}")
    }

    fun setWithAudio(value: Boolean) {
        _withAudio.value = value
        prefs.edit { putBoolean("withAudio", value) }
    }

    fun setUseMic(value: Boolean) {
        _useMic.value = value
        prefs.edit { putBoolean("useMic", value) }
    }

    /** 解析目标地址；返回 null 表示输入无效 */
    fun resolveHost(): String? {
        val prefix = NetworkInfo.prefixOf(network.primary?.address)
        return NetworkInfo.expandHost(_targetHost.value, prefix)
    }

    /**
     * 界面层拿到系统授权后调用，正式开始投屏。
     *
     * 整个过程分两步，线程要求不同：
     * 1. 建立 UDP 发送通道（创建 socket + connect）→ **必须在后台线程**，
     *    主线程会抛 message 为 null 的 NetworkOnMainThreadException；
     * 2. 启动采集。编码器事件、尺寸变化与 GL 渲染分别在专用线程处理。
     */
    fun beginCast(projection: MediaProjection) {
        val host = resolveHost()
        if (host.isNullOrBlank()) {
            showToast("请输入接收端 IP")
            return
        }
        // 防止用户连点：重复请求直接忽略，避免并发创建会话
        if (_senderState.value != SenderState.IDLE) return

        val resolution = _resolution.value
        val frameRate = _frameRate.value
        val bitrate = _bitrate.value
        val local = network.primary
        val withAudio = _withAudio.value
        val useMic = _useMic.value
        val lowLatency = _lowLatency.value

        // 先占位，避免用户连点或界面闪烁回"未投屏"
        _senderState.value = SenderState.CONNECTING
        log("正在连接 $host…")

        // 会话一创建就挂到成员变量上：这样"连接中"阶段用户点停止也能找到它并释放，
        // 否则 socket 会随着协程一起变成孤儿（端口被长期占用）。
        lateinit var session: SenderSession
        session = SenderSession(
            context = getApplication(),
            projection = projection,
            onState = { state -> runOnMain { if (sender === session) onSenderSessionState(state) } },
            onStats = { stats -> runOnMain { _sendStats.value = stats } },
            onError = { msg -> runOnMain { log(msg); showToast(msg) } },
        )
        paused.value = false
        _sendStats.value = StreamStats()
        linkStatus.value = "正在连接"
        session.adaptive = adaptive.value
        startedAt = android.os.SystemClock.elapsedRealtime()
        sender = session

        castJob = viewModelScope.launch {
            // 若上一次会话还在后台释放，先等它结束——连续创建两个硬件编码器
            // 可能因资源未释放而失败。
            awaitReleased()
            // 等待期间可能已被停止
            if (sender !== session) return@launch

            // 第一步：建立发送通道。网络操作放 IO 线程，异常原因会转成可读文字
            val prepared = withContext(Dispatchers.IO) {
                session.prepare(host, local, withAudio)
            }
            // prepare 内部已通过 onError 提示具体原因
            if (sender !== session) {
                // 期间用户点了停止：stopSender 已把会话从成员变量摘下
                session.stop()
                return@launch
            }
            if (!prepared) {
                sender = null
                session.stop()
                _senderState.value = SenderState.IDLE
                return@launch
            }

            // 第二步：启动采集与编码（主线程，依赖 Looper）
            // 兜底捕获：任何未预期的异常都转成界面提示，绝不让它冒到主线程打崩应用
            val started = try {
                session.startCapture(
                    resolution = resolution,
                    frameRate = frameRate,
                    bitrate = bitrate,
                    lowLatency = lowLatency,
                    withAudio = withAudio,
                    useMic = useMic,
                )
            } catch (e: Exception) {
                Log.e(TAG, "startCapture threw", e)
                showToast("投屏启动失败：${e.message ?: e.javaClass.simpleName}")
                false
            }
            if (!started) {
                if (sender === session) sender = null
                session.stop()
                _senderState.value = SenderState.IDLE
                return@launch
            }
            log("开始投屏到 $host")
        }
    }

    /** 用户拒绝了系统的屏幕采集授权 */
    fun onCastPermissionDenied() {
        log("已取消投屏：未获得屏幕采集授权")
        showToast("需要屏幕采集授权才能投屏")
    }

    private fun onSenderSessionState(state: String) {
        // 没有 "streaming" 分支时，界面会永远停在"正在连接接收端…"，
        // 即使画面早已在发送（帧统计在涨）。这里补齐。
        when (state) {
            "connecting" -> _senderState.value = SenderState.CONNECTING
            "streaming" -> if (_senderState.value != SenderState.STREAMING) {
                _senderState.value = SenderState.STREAMING
                resolveHost()?.let { host ->
                    val name = online.find { it.address == host }?.name ?: sender?.link?.status?.substringAfter(" · ")?.substringBeforeLast(" · ") ?: host
                    prefs.edit { putString("last", host).putString("name.$host", name) }
                    refreshDevices()
                }
            }
            "idle" -> { sender = null; _senderState.value = SenderState.IDLE }
        }
    }

    fun stopSender() {
        // 取消尚未完成的启动流程（建立通道 → 编码器就绪这段窗口）
        val starting = castJob
        castJob = null
        runCatching { starting?.cancel() }
        val session = sender
        sender = null
        // 状态立即更新，耗时的资源释放交给后台线程
        _senderState.value = SenderState.IDLE
        _sendStats.value = StreamStats()
        if (session == null) return
        releaseAsync { session.stop() }
        log("已停止投屏")
    }

    // ================= 设备发现 =================

    fun scanDevices() {
        if (_scanning.value) return
        scanJob?.cancel()
        scanJob = viewModelScope.launch {
            _scanning.value = true
            log("正在扫描局域网接收端…")
            val result = withContext(Dispatchers.IO) {
                Discovery.scan(addresses.value)
            }
            online = result
            refreshDevices()
            _scanning.value = false
            if (result.isEmpty()) log("未发现接收端，可手动输入 IP")
        }
    }

    // ================= 统计与超时检测 =================

    private fun startStatsLoop() {
        statsJob?.cancel()
        statsJob = viewModelScope.launch {
            while (isActive) {
                delay(STATS_INTERVAL_MS)
                val r = receiver
                if (r != null && r.isActive) {
                    // 心跳检测：曾收到画面但超过 5 秒无新帧，视为投屏端断开
                    incoming.value = if (r.link.approved) "" else r.link.title
                    peer.value = if (r.link.approved) r.link.title + (if (r.link.paused) " · 已暂停" else "") else ""
                    if (r.connectionTimedOut()) {
                        r.resetConnection()
                        runOnMain {
                            _receiverState.value = ReceiverState.LISTENING
                            _recvStats.value = StreamStats()
                            log("投屏端已断开，已回到等待状态")
                        }
                    }
                    r.reportStats()
                }
                sender?.let {
                    val seconds = (android.os.SystemClock.elapsedRealtime() - startedAt) / 1000
                    linkStatus.value = it.link.status + " · %02d:%02d".format(seconds / 60, seconds % 60)
                    it.reportStats()
                }
            }
        }
    }

    // ================= 工具 =================

    private fun log(text: String) {
        _message.value = UiMessage(text)
    }

    private fun showToast(text: String) {
        _toast.value = text
    }

    fun consumeToast() {
        _toast.value = null
    }

    private fun runOnMain(block: () -> Unit) {
        if (Looper.myLooper() == Looper.getMainLooper()) block() else mainHandler.post(block)
    }

    override fun onCleared() {
        statsJob?.cancel()
        scanJob?.cancel()
        stopReceiver()
        stopSender()
        network.stop()
        // 应用即将退出：这里需要确保资源真正被释放，而不是把释放任务取消掉。
        // 等后台释放完成后再结束队列。
        val pending = releaseJob
        releaseScope.launch {
            pending?.join()
            releaseScope.cancel()
        }
    }
}

/**
 * 发现应答器的持有者。应答器与接收会话同生命周期：
 * 侦听开启时启动，停止时关闭。
 */
internal object DiscoveryResponderHolder {
    private var responder: Discovery.Responder? = null

    /** 是否有应答器正在运行（供界面层判断是否需要后台释放） */
    val isRunning: Boolean
        @Synchronized get() = responder != null

    @Synchronized
    fun start(context: android.content.Context, name: String, addresses: List<LocalAddress>) {
        // 这里的 stop() 不会阻塞界面：调用方保证启动新会话前，旧的释放任务已经完成
        stop()
        val r = Discovery.Responder(context, name)
        if (r.start(addresses)) {
            responder = r
        }
    }

    @Synchronized
    fun stop() {
        responder?.stop()
        responder = null
    }
}

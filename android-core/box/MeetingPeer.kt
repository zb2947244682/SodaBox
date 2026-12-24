package com.jdjy.litebox

import android.content.Context
import android.os.Handler
import android.os.Looper
import android.util.Base64
import java.net.URI
import java.nio.ByteBuffer
import java.security.MessageDigest
import java.security.SecureRandom
import java.util.concurrent.TimeUnit
import javax.crypto.Cipher
import javax.crypto.spec.GCMParameterSpec
import javax.crypto.spec.SecretKeySpec
import okhttp3.*
import org.json.JSONObject
import org.webrtc.*
import org.webrtc.PeerConnection.*

internal const val MEETING_URL = "ws://8.141.5.105:18017/meet"

// Derive the same pairing input as Web Crypto. Never send the password or embed it in a QR.
internal fun pairingId(code: String, password: String): String {
    val ticket = code.lowercase().replace(Regex("[-\\s]"), "")
    require(ticket.matches(Regex("[a-f0-9]{32}([a-f0-9]{32})?")))
    if (password.isEmpty()) return ticket
    val spec = javax.crypto.spec.PBEKeySpec(password.toCharArray(), "soda-remote:$ticket".toByteArray(), 600000, 256)
    return try {
        javax.crypto.SecretKeyFactory.getInstance("PBKDF2WithHmacSHA256")
            .generateSecret(spec).encoded.joinToString("") { "%02x".format(it) }
    } finally { spec.clearPassword() }
}

internal class MeetingPeer(
    context: Context, private val surface: SurfaceViewRenderer,
    private val announce: (String) -> Unit, private val metrics: (String) -> Unit,
    private val permission: (Boolean) -> Unit, private val ended: () -> Unit, private var onVerified: (() -> Unit)? = null
) : WebSocketListener(), Observer {
    companion object {
        private val http = OkHttpClient.Builder().followRedirects(false).connectTimeout(8, TimeUnit.SECONDS).build()
        private var initialized = false
        @Synchronized private fun init(context: Context) {
            if (!initialized) {
                PeerConnectionFactory.initialize(PeerConnectionFactory.InitializationOptions
                    .builder(context.applicationContext).createInitializationOptions())
                initialized = true
            }
        }
        fun endpoint(value: String): URI = URI(value.trim()).also {
            require(it.scheme in listOf("ws","wss") && it.port in 1025..65535 && !it.host.isNullOrBlank()
                && it.userInfo == null && it.fragment == null && it.query == null)
        }
    }
    private val main = Handler(Looper.getMainLooper())
    private val random = SecureRandom()
    private val egl = EglBase.create()
    private val factory: PeerConnectionFactory
    private var socket: WebSocket? = null
    private var pc: PeerConnection? = null
    private var audio: AudioTrack? = null
    private var video: VideoTrack? = null
    private var channel: DataChannel? = null
    private var muted = true
    private var inputEpoch = 0L
    private var transportReady = false
    private val permitted get() = transportReady && inputEpoch > 0
    private fun revokeInput() {
        inputEpoch = 0
        permission(false)
    }
    @Volatile private var aspect = 0f
    private var closed = false
    private var connected = false
    private lateinit var key: SecretKeySpec
    private lateinit var server: URI
    private val nonce = hex(ByteArray(16).also(random::nextBytes))
    private var host = ""
    private var username = ""
    private var credential = ""
    private var force = false
    private var remoteSet = false
    private var localSet = false
    private val incoming = mutableListOf<IceCandidate>()
    private val outgoing = mutableListOf<IceCandidate>()
    private var height = 720
    private var fps = 30

    init {
        init(context)
        surface.init(egl.eglBaseContext,object:RendererCommon.RendererEvents {
            override fun onFirstFrameRendered() {}
            override fun onFrameResolutionChanged(width:Int,height:Int,rotation:Int) {
                aspect=if(rotation%180==0)width.toFloat()/height else height.toFloat()/width
            }
        })
        surface.setScalingType(RendererCommon.ScalingType.SCALE_ASPECT_FIT)
        surface.setEnableHardwareScaler(true)
        factory = PeerConnectionFactory.builder()
            .setVideoDecoderFactory(DefaultVideoDecoderFactory(egl.eglBaseContext))
            .createPeerConnectionFactory()
    }
    private fun hex(bytes: ByteArray) = bytes.joinToString("") { "%02x".format(it) }
    private fun digest(text: String) = MessageDigest.getInstance("SHA-256").digest(text.toByteArray())
    private fun ui(block: () -> Unit) {
        main.post { if (!closed) try { block() } catch (_: Exception) { stop("请检查连接码和访问密码，再重新配对") } }
    }
    private fun ping() {
        if (closed) return
        socket?.send("ping")
        main.postDelayed({ping()},20000)
    }
    fun start(address: String, code: String, relay: Boolean) {
        server = endpoint(address)
        force = relay
        val id = code.lowercase().replace(Regex("[-\\s]"),"")
        require(id.matches(Regex("[a-f0-9]{32}([a-f0-9]{32})?")))
        key = SecretKeySpec(digest("key:$id"),"AES")
        val path = if (server.path.isNullOrEmpty() || server.path == "/") "/meet" else server.path
        val url = "${server.scheme}://${server.rawAuthority}$path?role=guest&room="+hex(digest("room:$id"))
        socket = http.newWebSocket(Request.Builder().url(url).build(),this)
        announce("正在配对…")
        main.postDelayed({ping()},20000)
        main.postDelayed({ if(!closed && !connected) stop("连接超时") },300000)
    }
    private fun send(value: JSONObject) {
        val cipher = Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.ENCRYPT_MODE,key)
        val data = cipher.iv + cipher.doFinal(value.toString().toByteArray())
        check(socket?.send("."+Base64.encodeToString(data, Base64.NO_WRAP)) == true)
    }
    private fun packet(type:String) = JSONObject().put("kind",type).put("guest",nonce).put("host",host)
    private fun quality() = JSONObject().put("type","quality").put("height",height).put("fps",fps)
    fun setQuality(h:Int, f:Int) {
        height=h
        fps=f
        channel?.send(DataChannel.Buffer(ByteBuffer.wrap(quality().toString().toByteArray()),false))
    }
    fun mute(value: Boolean) {
        muted=value
        audio?.setEnabled(!muted)
    }
    override fun onFailure(ws:WebSocket,t:Throwable,response:Response?) = ui { stop("服务连接中断，请检查网络和地址") }
    override fun onClosing(ws:WebSocket,code:Int,reason:String) = ui { stop("对方已断开") }
    override fun onMessage(ws:WebSocket,text:String) = ui {
        if (text=="pong") return@ui
        require(text.length<=131072)
        if (!text.startsWith('.')) {
            val event=JSONObject(text)
            if (event.optString("event")!="ready" || username.isNotEmpty()) {
                stop("请检查访问密码，连接码也可能已失效或被使用")
                return@ui
            }
            username=event.getString("username")
            credential=event.getString("credential")
            send(packet("hello"))
            return@ui
        }
        val raw=Base64.decode(text.substring(1), Base64.NO_WRAP)
        val cipher=Cipher.getInstance("AES/GCM/NoPadding")
        cipher.init(Cipher.DECRYPT_MODE,key,GCMParameterSpec(128,raw,0,12))
        val m=JSONObject(cipher.doFinal(raw,12,raw.size-12).decodeToString())
        require(m.getString("guest")==nonce)
        val kind=m.getString("kind")
        if (kind=="challenge" && host.isEmpty()) {
            host=m.getString("host")
            require(host.matches(Regex("[0-9a-f]{32}")))
            announce("等待电脑选择共享屏幕")
            send(packet("request").put("policy",if(force)"relay" else "all").put("quality",quality()))
            return@ui
        }
        require(host.isNotEmpty() && m.getString("host")==host)
        when(kind) {
            "offer" -> {
                check(pc==null)
                announce("正在协商连接…")
                val address=server.host+":"+(server.port-1)
                val stun=IceServer.builder("stun:$address").createIceServer()
                val turn=IceServer.builder(listOf("turn:$address?transport=udp","turn:$address?transport=tcp"))
                    .setUsername(username).setPassword(credential).createIceServer()
                val config=RTCConfiguration(listOf(stun,turn)).apply {
                    sdpSemantics=SdpSemantics.UNIFIED_PLAN
                    bundlePolicy=BundlePolicy.MAXBUNDLE
                    if(force || m.optString("policy")=="relay")iceTransportsType=IceTransportsType.RELAY
                }
                pc=checkNotNull(factory.createPeerConnection(config,this))
                pc!!.setRemoteDescription(Sdp(1),SessionDescription(SessionDescription.Type.OFFER,m.getString("sdp")))
            }
            "ice" -> {
                val item=m.getJSONObject("candidate")
                val ice=IceCandidate(item.optString("sdpMid"),item.optInt("sdpMLineIndex"),item.getString("candidate"))
                require(incoming.size<128)
                if(remoteSet)pc?.addIceCandidate(ice) else incoming.add(ice)
            }
        }
    }
    private inner class Sdp(val stage:Int):SdpObserver {
        override fun onSetSuccess() = ui {
            val peer=pc?:return@ui
            if(stage==1) {
                remoteSet=true
                incoming.forEach {peer.addIceCandidate(it)}
                incoming.clear()
                peer.createAnswer(Sdp(2),MediaConstraints())
            } else {
                send(packet("answer").put("sdp",peer.localDescription.description))
                localSet=true
                outgoing.forEach(::sendIce)
                outgoing.clear()
            }
        }
        override fun onCreateSuccess(desc: SessionDescription) = ui { pc?.setLocalDescription(Sdp(3),desc) }
        override fun onCreateFailure(error:String) = ui {stop("无法创建连接")}
        override fun onSetFailure(error:String) = ui {stop("设备不支持当前音视频参数")}
    }
    private fun sendIce(c:IceCandidate) {
        send(packet("ice").put("candidate",JSONObject().put("sdpMid",c.sdpMid)
            .put("sdpMLineIndex",c.sdpMLineIndex).put("candidate",c.sdp)))
    }
    override fun onIceCandidate(c:IceCandidate) = ui { if(localSet)sendIce(c) else outgoing.add(c) }
    override fun onTrack(t:RtpTransceiver) {
        val track=t.receiver.track()
        if(track is AudioTrack)track.setEnabled(false)
        ui {
            when(track){
                is VideoTrack -> {video=track;track.addSink(surface)}
                is AudioTrack -> {audio=track;mute(muted)}
            }
        }
    }
    fun gesture(kind:Int,x:Int,y:Int=0) {
        if (!permitted || closed) return
        val dc=channel ?: return
        if(dc.state()!=DataChannel.State.OPEN || (kind==0 && dc.bufferedAmount()>32768)) return
        val value=JSONObject().put("type","input").put("epoch",inputEpoch).put("kind",kind).put("x",x).put("y",y)
        dc.send(DataChannel.Buffer(ByteBuffer.wrap(value.toString().toByteArray()),false))
    }
    fun point(kind:Int,x:Float,y:Float,width:Int,height:Int):Boolean {
        val ratio=aspect
        if(!permitted || ratio<=0 || width<=0 || height<=0)return false
        val w=minOf(width.toFloat(),height*ratio)
        val h=w/ratio
        val u=(x-(width-w)/2)/w
        val v=(y-(height-h)/2)/h
        if(kind==1 && (u !in 0f..1f || v !in 0f..1f))return false
        gesture(kind,(65535*u.coerceIn(0f,1f)).toInt(),(65535*v.coerceIn(0f,1f)).toInt())
        return true
    }
    override fun onDataChannel(dc:DataChannel) = ui {
        if (channel!=null || dc.label()!="soda") {dc.dispose();return@ui}
        channel=dc
        dc.registerObserver(object:DataChannel.Observer {
            override fun onBufferedAmountChange(previousAmount:Long) {}
            override fun onStateChange() = ui {
                if(dc.state()!=DataChannel.State.OPEN){revokeInput()}
            }
            override fun onMessage(buffer:DataChannel.Buffer) {
                if(buffer.binary || buffer.data.remaining()>1024)return
                val value=ByteArray(buffer.data.remaining()).also {buffer.data.get(it)}
                ui {
                    val msg=JSONObject(value.decodeToString())
                    if(msg.optString("type")=="permission"){
                        inputEpoch = if (transportReady && dc.state()==DataChannel.State.OPEN &&
                            msg.optBoolean("enabled",false)) msg.optLong("epoch",0L) else 0L
                        permission(permitted)
                    }
                }
            }
        })
    }
    override fun onConnectionChange(state: PeerConnectionState) = ui {
        when(state) {
            PeerConnectionState.CONNECTED -> {
                transportReady=true
                if (connected) {
                    revokeInput()
                    channel?.takeIf { it.state()==DataChannel.State.OPEN }?.send(
                        DataChannel.Buffer(ByteBuffer.wrap("""{"type":"viewOnly"}""".toByteArray()), false)
                    )
                }
                announce("正在查看电脑屏幕")
                if(!connected) {
                    connected = true
                    onVerified?.invoke()
                    onVerified = null
                    poll()
                }
            }
            PeerConnectionState.DISCONNECTED -> {
                transportReady=false
                revokeInput()
                announce("网络中断，正在恢复…")
            }
            PeerConnectionState.CLOSED,PeerConnectionState.FAILED -> stop("连接结束，请重新配对")
            else -> Unit
        }
    }
    private fun poll() {
        if(closed)return
        pc?.getStats { report ->
            val all=report.statsMap
            val id=all.values.firstOrNull {it.type=="transport"}?.members?.get("selectedCandidatePairId") as? String
            val pair=all[id]?.members ?: return@getStats
            val relay=listOf("localCandidateId","remoteCandidateId").any {
                all[pair[it] as? String]?.members?.get("candidateType")=="relay"
            }
            val lag=(pair["currentRoundTripTime"] as? Number)?.toDouble()?.times(1000)?.toInt()
            val video=all.values.firstOrNull{it.type=="inbound-rtp" && it.members["kind"]=="video"}?.members
            val detail=listOfNotNull(if(relay)"中继" else "P2P 直连",lag?.let{"$it ms"},
                video?.get("frameHeight")?.let{"${it}p"},video?.get("framesPerSecond")?.let{"$it FPS"}).joinToString(" · ")
            ui {metrics(detail)}
        }
        main.postDelayed({poll()},1500)
    }
    override fun onSignalingChange(s:SignalingState) {}
    override fun onIceConnectionChange(s:IceConnectionState) {}
    override fun onIceConnectionReceivingChange(active:Boolean) {}
    override fun onIceGatheringChange(s:IceGatheringState) {}
    override fun onIceCandidatesRemoved(c:Array<IceCandidate>) {}
    override fun onAddStream(s:MediaStream) {}
    override fun onRemoveStream(s:MediaStream) {}
    override fun onRenegotiationNeeded() {}
    private fun stop(reason:String) {close();announce(reason);ended()}
    fun close() {
        if(closed)return
        closed=true
        main.removeCallbacksAndMessages(null)
        socket?.cancel()
        video?.removeSink(surface)
        channel?.unregisterObserver()
        channel?.dispose()
        pc?.dispose()
        factory.dispose()
        surface.release()
        egl.release()
    }
}

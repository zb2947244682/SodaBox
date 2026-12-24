package com.jdjy.flashcast.core

import android.graphics.SurfaceTexture
import android.opengl.EGLExt
import android.opengl.EGL14
import android.opengl.EGLConfig
import android.opengl.EGLContext
import android.opengl.EGLDisplay
import android.opengl.EGLSurface
import android.opengl.GLES11Ext
import android.opengl.GLES20
import android.os.Handler
import android.os.HandlerThread
import android.os.Process
import android.util.Log
import android.view.Surface
import com.jdjy.flashcast.BuildConfig
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.nio.FloatBuffer

/** 按绝对时间推进，允许一毫秒取整误差。长时间停顿后不追赶积压帧。 */
internal class FrameCadence(fps: Int) {
    private val intervalNs = 1_000_000_000L / fps
    private var nextFrameNs: Long? = null

    fun delayMs(now: Long): Long =
        (maxOf(0L, (nextFrameNs ?: now) - now) + 999_999L) / 1_000_000L

    fun rendered(now: Long) {
        nextFrameNs = maxOf(nextFrameNs ?: now, now - 1_000_000L) + intervalNs
    }
}

/**
 * 采集与编码之间的「取帧泵」。
 *
 * ## 为什么需要它
 *
 * 本机实测（OPPO ColorOS / Android 17 / MTK c2.mtk.avc.encoder）：屏幕像素不变时
 * 系统根本不向 VirtualDisplay 提交新帧，编码器的 `inputFps` 会掉到 1，甚至整秒为 0。
 * 硬件编码器对"没有输入"的响应是**完全不输出数据**——不是输出小 P 帧，而是一个
 * 字节都没有。接收端因此收不到任何画面数据，5 秒后判定投屏端已断开。
 *
 * 这不是 bug，是硬件编码器的正常行为（相同像素没有编码价值）。但它让"投屏"
 * 在画面静止时看起来像断了。用户能观察到的现象就是：
 *
 * - 手机停在桌面不动 → 电脑上的画面停住、状态变成"等待连接"
 * - 手指一滑 → 画面立刻恢复
 *
 * ## 做法
 *
 * 在 VirtualDisplay 与编码器之间插入一处 GPU 中转：
 *
 * ```
 * VirtualDisplay ──► SurfaceTexture(OES 纹理) ──[GL]──► 编码器 inputSurface
 * ```
 *
 * 有新帧时照常转发；**没有新帧时按固定节奏把上一帧重新渲染一次**，让编码器
 * 始终有输入，从而持续产出（很小的）数据包。接收端因此永远不会误判断开。
 *
 * 选 GPU 而不是 CPU 转换（ImageReader → YUV → queueInputBuffer）的原因：
 * 1080p 每帧做一次 RGB→YUV 是几十毫秒级的 CPU 开销，会直接把帧率拖垮；
 * 而 GL 只是把纹理重画一遍，开销可以忽略，也不额外占用内存带宽。
 */
class SurfacePump(
    /** 编码器的输入 Surface（GL 的渲染目标） */
    private val encoderSurface: Surface,
    /** 尺寸，用于建立 EGLSurface */
    private val width: Int,
    private val height: Int,
    fps: Int,
) {
    companion object {
        private const val TAG = "FlashCast.SurfacePump"

        /**
         * 静止时的重发节奏（毫秒）。
         *
         * 取 100ms 即 10fps：足够让接收端保持"有数据"，而静止画面的 P 帧通常
         * 只有几十字节，带宽与功耗代价可以忽略。设得更快没有收益——画面并不会
         * 因此变得更流畅。
         */
        private const val IDLE_REPEAT_INTERVAL_MS: Long = 100L

        private const val VERTEX_SHADER = """
            attribute vec4 aPosition;
            attribute vec4 aTexCoord;
            uniform mat4 uTexMatrix;
            varying vec2 vTexCoord;
            void main() {
                gl_Position = aPosition;
                vTexCoord = (uTexMatrix * aTexCoord).xy;
            }
        """

        private const val FRAGMENT_SHADER = """
            #extension GL_OES_EGL_image_external : require
            precision mediump float;
            varying vec2 vTexCoord;
            uniform samplerExternalOES uTexture;
            void main() {
                gl_FragColor = texture2D(uTexture, vTexCoord);
            }
        """

        /** 全屏四边形（两个三角形），裁剪空间坐标 */
        private val QUAD_VERTICES = floatArrayOf(
            -1f, -1f,
            1f, -1f,
            -1f, 1f,
            1f, 1f,
        )

        /** 纹理坐标，与 QUAD_VERTICES 一一对应 */
        private val QUAD_TEX_COORDS = floatArrayOf(
            0f, 0f,
            1f, 0f,
            0f, 1f,
            1f, 1f,
        )
    }

    /** 交给 VirtualDisplay 作为输出目标。必须在主线程之外创建，故用 lazy 之外的方式初始化 */
    @Volatile
    var displaySurface: Surface? = null
        private set

    /**
     * 编码器 Surface 失效时的回调（运行在 GL 线程）。
     * 上层据此结束会话——此时编码器已被系统回收，无法继续投屏。
     */
    @Volatile
    var onSurfaceLost: (() -> Unit)? = null

    private var thread: HandlerThread? = null
    private var handler: Handler? = null

    // ---- EGL ----
    private var eglDisplay: EGLDisplay = EGL14.EGL_NO_DISPLAY
    private var eglContext: EGLContext = EGL14.EGL_NO_CONTEXT
    private var eglSurface: EGLSurface = EGL14.EGL_NO_SURFACE

    // ---- GL ----
    private var textureId = 0
    private var program = 0
    private var aPositionLoc = 0
    private var aTexCoordLoc = 0
    private var uTexMatrixLoc = 0
    private var uTextureLoc = 0
    private var textureMatrix = FloatArray(16)

    private var surfaceTexture: SurfaceTexture? = null
    private val vertexBuffer: FloatBuffer = ByteBuffer
        .allocateDirect(QUAD_VERTICES.size * 4)
        .order(ByteOrder.nativeOrder())
        .asFloatBuffer()
        .apply {
            put(QUAD_VERTICES)
            position(0)
        }
    private val texCoordBuffer: FloatBuffer = ByteBuffer
        .allocateDirect(QUAD_TEX_COORDS.size * 4)
        .order(ByteOrder.nativeOrder())
        .asFloatBuffer()
        .apply {
            put(QUAD_TEX_COORDS)
            position(0)
        }

    @Volatile
    private var running = false

    /** 已渲染的总帧数，供诊断 */
    @Volatile
    var framesRendered: Long = 0
        private set

    // 仅 GL 线程读写。屏幕刷新可能达 120Hz，编码器的 KEY_FRAME_RATE 不负责限流。
    private val cadence = FrameCadence(fps)
    private var hasNewFrame = false
    private val draw = Runnable { renderFrame() }

    /** 初始化 GL 环境并创建中转 Surface。成功返回 true。 */
    fun start(): Boolean {
        val t = HandlerThread("flashcast-glpump", Process.THREAD_PRIORITY_DISPLAY)
        t.start()
        val h = Handler(t.looper)
        thread = t
        handler = h

        var ok = false
        val latch = java.util.concurrent.CountDownLatch(1)
        h.post {
            ok = try {
                initGl()
                true
            } catch (e: Exception) {
                Log.e(TAG, "init GL failed", e)
                false
            }
            latch.countDown()
        }
        latch.await()
        if (!ok) {
            release()
            return false
        }

        running = true
        // 等到真实画面到达再开始，未初始化的 OES 纹理不能作为首帧。
        return true
    }

    /** 建立 EGL 环境、着色器与 SurfaceTexture */
    private fun initGl() {
        eglDisplay = EGL14.eglGetDisplay(EGL14.EGL_DEFAULT_DISPLAY)
        check(eglDisplay != EGL14.EGL_NO_DISPLAY) { "no EGL display" }

        val version = IntArray(2)
        check(EGL14.eglInitialize(eglDisplay, version, 0, version, 1)) { "eglInitialize failed" }

        val configAttrs = intArrayOf(
            EGL14.EGL_RED_SIZE, 8,
            EGL14.EGL_GREEN_SIZE, 8,
            EGL14.EGL_BLUE_SIZE, 8,
            EGL14.EGL_ALPHA_SIZE, 8,
            EGL14.EGL_RENDERABLE_TYPE, EGL14.EGL_OPENGL_ES2_BIT,
            EGL14.EGL_SURFACE_TYPE, EGL14.EGL_WINDOW_BIT,
            EGL14.EGL_NONE,
        )
        val configs = arrayOfNulls<EGLConfig>(1)
        val numConfigs = IntArray(1)
        check(
            EGL14.eglChooseConfig(eglDisplay, configAttrs, 0, configs, 0, 1, numConfigs, 0) &&
                numConfigs[0] > 0,
        ) { "no EGL config" }
        val config = configs[0]!!

        eglContext = EGL14.eglCreateContext(
            eglDisplay, config, EGL14.EGL_NO_CONTEXT,
            intArrayOf(EGL14.EGL_CONTEXT_CLIENT_VERSION, 2, EGL14.EGL_NONE), 0,
        )
        checkEgl("eglCreateContext")

        eglSurface = EGL14.eglCreateWindowSurface(
            eglDisplay, config, encoderSurface,
            intArrayOf(EGL14.EGL_NONE), 0,
        )
        checkEgl("eglCreateWindowSurface")

        check(EGL14.eglMakeCurrent(eglDisplay, eglSurface, eglSurface, eglContext)) {
            "eglMakeCurrent failed"
        }

        program = buildProgram(VERTEX_SHADER, FRAGMENT_SHADER)
        aPositionLoc = GLES20.glGetAttribLocation(program, "aPosition")
        aTexCoordLoc = GLES20.glGetAttribLocation(program, "aTexCoord")
        uTexMatrixLoc = GLES20.glGetUniformLocation(program, "uTexMatrix")
        uTextureLoc = GLES20.glGetUniformLocation(program, "uTexture")

        val ids = IntArray(1)
        GLES20.glGenTextures(1, ids, 0)
        textureId = ids[0]
        GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, textureId)
        GLES20.glTexParameteri(
            GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MIN_FILTER, GLES20.GL_LINEAR,
        )
        GLES20.glTexParameteri(
            GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_MAG_FILTER, GLES20.GL_LINEAR,
        )
        GLES20.glTexParameteri(
            GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_S, GLES20.GL_CLAMP_TO_EDGE,
        )
        GLES20.glTexParameteri(
            GLES11Ext.GL_TEXTURE_EXTERNAL_OES, GLES20.GL_TEXTURE_WRAP_T, GLES20.GL_CLAMP_TO_EDGE,
        )

        // SurfaceTexture 的默认缓冲区尺寸跟随编码器分辨率
        val st = SurfaceTexture(textureId)
        st.setDefaultBufferSize(width, height)
        st.setOnFrameAvailableListener({
            if (running && !hasNewFrame) {
                hasNewFrame = true
                // 合并一个帧周期内的所有通知，到点只取最新纹理，取消静止补帧。
                handler?.removeCallbacks(draw)
                handler?.postDelayed(draw, cadence.delayMs(System.nanoTime()))
            }
        }, handler)
        surfaceTexture = st
        displaySurface = Surface(st)

        GLES20.glViewport(0, 0, width, height)
        GLES20.glClearColor(0f, 0f, 0f, 1f)
    }

    /**
     * 渲染一帧。
     *
     * 有新帧时先 `updateTexImage` 取最新内容；没有新帧时直接复用上一帧纹理，
     * 效果就是把静止画面重新提交给编码器一次。
     */
    private fun renderFrame() {
        if (!running) return
        try {
            val now = System.nanoTime()
            cadence.rendered(now)
            if (hasNewFrame) {
                surfaceTexture?.updateTexImage()
                surfaceTexture?.getTransformMatrix(textureMatrix)
                hasNewFrame = false
            }
            // 每一帧都重新绑定，并显式排空 GL 错误队列。
            //
            // 不这样做时实测会出现 `bindTextureImage: clearing GL error: 0x505`
            // （GL_OUT_OF_MEMORY）——上一步留下的错误状态会让后续绑定失效，
            // 纹理取不到内容，编码器随之收不到有效输入。
            GLES20.glGetError()
            GLES20.glClear(GLES20.GL_COLOR_BUFFER_BIT)
            GLES20.glUseProgram(program)

            GLES20.glActiveTexture(GLES20.GL_TEXTURE0)
            GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, textureId)
            GLES20.glUniform1i(uTextureLoc, 0)
            GLES20.glUniformMatrix4fv(uTexMatrixLoc, 1, false, textureMatrix, 0)

            vertexBuffer.position(0)
            GLES20.glEnableVertexAttribArray(aPositionLoc)
            GLES20.glVertexAttribPointer(aPositionLoc, 2, GLES20.GL_FLOAT, false, 0, vertexBuffer)
            texCoordBuffer.position(0)
            GLES20.glEnableVertexAttribArray(aTexCoordLoc)
            GLES20.glVertexAttribPointer(aTexCoordLoc, 2, GLES20.GL_FLOAT, false, 0, texCoordBuffer)

            GLES20.glDrawArrays(GLES20.GL_TRIANGLE_STRIP, 0, 4)

            GLES20.glDisableVertexAttribArray(aPositionLoc)
            GLES20.glDisableVertexAttribArray(aTexCoordLoc)
            GLES20.glBindTexture(GLES11Ext.GL_TEXTURE_EXTERNAL_OES, 0)

            EGLExt.eglPresentationTimeANDROID(eglDisplay, eglSurface, now)
            if (!EGL14.eglSwapBuffers(eglDisplay, eglSurface)) {
                val err = EGL14.eglGetError()
                // 0x300d = EGL_BAD_SURFACE：编码器的 Surface 已失效（系统回收了
                // MediaCodec）。此时继续渲染只会每 100ms 报一次错，白耗 CPU 与
                // 电量，因此直接停泵，由上层感知故障并收尾。
                Log.w(TAG, "eglSwapBuffers failed: 0x${Integer.toHexString(err)}, stopping pump")
                running = false
                onSurfaceLost?.invoke()
                return
            }
            framesRendered++
        } catch (e: Exception) {
            if (BuildConfig.DEBUG) Log.w(TAG, "render failed", e)
        }
        if (running) handler?.postDelayed(draw, IDLE_REPEAT_INTERVAL_MS)
    }

    private fun buildProgram(vertexSrc: String, fragmentSrc: String): Int {
        val vs = compileShader(GLES20.GL_VERTEX_SHADER, vertexSrc)
        val fs = compileShader(GLES20.GL_FRAGMENT_SHADER, fragmentSrc)
        val p = GLES20.glCreateProgram()
        GLES20.glAttachShader(p, vs)
        GLES20.glAttachShader(p, fs)
        GLES20.glLinkProgram(p)
        val status = IntArray(1)
        GLES20.glGetProgramiv(p, GLES20.GL_LINK_STATUS, status, 0)
        check(status[0] == GLES20.GL_TRUE) { "program link failed: ${GLES20.glGetProgramInfoLog(p)}" }
        GLES20.glDeleteShader(vs)
        GLES20.glDeleteShader(fs)
        return p
    }

    private fun compileShader(type: Int, src: String): Int {
        val s = GLES20.glCreateShader(type)
        GLES20.glShaderSource(s, src)
        GLES20.glCompileShader(s)
        val status = IntArray(1)
        GLES20.glGetShaderiv(s, GLES20.GL_COMPILE_STATUS, status, 0)
        check(status[0] == GLES20.GL_TRUE) { "shader compile failed: ${GLES20.glGetShaderInfoLog(s)}" }
        return s
    }

    private fun checkEgl(op: String) {
        val err = EGL14.eglGetError()
        check(err == EGL14.EGL_SUCCESS) { "$op failed: 0x${Integer.toHexString(err)}" }
    }

    fun stop() {
        running = false
        release()
    }

    private fun release() {
        val h = handler
        if (h != null) {
            val latch = java.util.concurrent.CountDownLatch(1)
            h.post {
                try {
                    surfaceTexture?.release()
                } catch (_: Exception) {
                }
                surfaceTexture = null
                runCatching { displaySurface?.release() }
                displaySurface = null
                if (program != 0) runCatching { GLES20.glDeleteProgram(program) }
                program = 0
                if (textureId != 0) runCatching { GLES20.glDeleteTextures(1, intArrayOf(textureId), 0) }
                textureId = 0
                if (eglDisplay != EGL14.EGL_NO_DISPLAY) {
                    runCatching { EGL14.eglMakeCurrent(eglDisplay, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_SURFACE, EGL14.EGL_NO_CONTEXT) }
                    if (eglSurface != EGL14.EGL_NO_SURFACE) runCatching { EGL14.eglDestroySurface(eglDisplay, eglSurface) }
                    if (eglContext != EGL14.EGL_NO_CONTEXT) runCatching { EGL14.eglDestroyContext(eglDisplay, eglContext) }
                    runCatching { EGL14.eglTerminate(eglDisplay) }
                }
                eglSurface = EGL14.EGL_NO_SURFACE
                eglContext = EGL14.EGL_NO_CONTEXT
                eglDisplay = EGL14.EGL_NO_DISPLAY
                latch.countDown()
            }
            runCatching { latch.await() }
            h.removeCallbacksAndMessages(null)
        }
        thread?.let { runCatching { it.quitSafely() } }
        thread = null
        handler = null
    }
}
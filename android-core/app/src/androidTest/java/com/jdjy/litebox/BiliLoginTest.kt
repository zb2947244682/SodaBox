package com.jdjy.litebox

import android.graphics.BitmapFactory
import android.provider.MediaStore
import androidx.test.platform.app.InstrumentationRegistry
import kotlinx.coroutines.runBlocking
import org.json.JSONObject
import org.junit.Assume.assumeTrue
import org.junit.Test

class BiliLoginTest {
    private fun seed() =
        JSONObject().put("url", "https://example.invalid/scan").put("qrcode_key", "example")

    @Test
    fun manualConfirmation() = runBlocking {
        val calls = mutableListOf<String>()
        var status = 86101
        var available = false
        val auth = BiliLogin { url ->
            calls += url
            when (url) {
                qrEndpoint + "generate" -> seed()
                qrEndpoint + "poll?qrcode_key=example" -> JSONObject().put("code", status)
                navEndpoint -> JSONObject().put("isLogin", available).put("uname", "test")
                else -> error("wrong endpoint")
            }
        }
        auth.begin()
        val original = requireNotNull(auth.image)
        repeat(3) { auth.check(false) }
        check(calls.size == 1)
        check(!auth.check(true) && auth.image === original && calls.size == 2)
        status = 86090
        check(!auth.check(true) && auth.image == null && auth.signing)
        status = 0
        check(!auth.check(true) && !auth.loggedIn)
        available = true
        check(auth.check(true) && auth.loggedIn && !auth.signing && auth.image == null)
        check(calls.count { it.startsWith(qrEndpoint + "poll") } == 3)
        check(calls.last() == navEndpoint)
    }

    @Test
    fun retryAndExpiry() = runBlocking {
        var fail = true
        val auth = BiliLogin { url ->
            if (url.endsWith("generate")) seed()
            else if (fail) throw java.io.IOException() else JSONObject().put("code", 86038)
        }
        auth.begin()
        val qr = requireNotNull(auth.image)
        check(!auth.check(true) && auth.image === qr && !auth.busy)
        fail = false
        check(!auth.check(true) && auth.expired && auth.image == null && !auth.signing)
        auth.begin()
        check(auth.image != null && !auth.expired)
        auth.reset()
        check(auth.image == null && !auth.signing)
    }

    @Test
    fun galleryRoundTrip() = runBlocking {
        val resolver = InstrumentationRegistry.getInstrumentation().targetContext.contentResolver
        var requests = 0
        val auth = BiliLogin {
            requests++
            seed()
        }
        auth.begin()
        val bitmap = requireNotNull(auth.image)
        val uri = saveLoginQr(resolver, bitmap)
        try {
            check(auth.image === bitmap && auth.signing && requests == 1)
            check(resolver.getType(uri) == "image/png")
            val columns =
                arrayOf(MediaStore.Images.Media.IS_PENDING, MediaStore.Images.Media.RELATIVE_PATH)
            requireNotNull(resolver.query(uri, columns, null, null, null)).use {
                check(
                    it.moveToFirst() &&
                        it.getInt(0) == 0 &&
                        it.getString(1).trimEnd('/') == "Pictures/汽水盒子"
                )
            }
            val restored = resolver.openInputStream(uri).use { BitmapFactory.decodeStream(it) }
            check(bitmap.sameAs(restored))
        } finally {
            check(resolver.delete(uri, null, null) == 1)
        }
    }

    @Test
    fun anonymousScanStatus() {
        assumeTrue(InstrumentationRegistry.getArguments().getString("qrTest") == "true")
        runBlocking {
            val auth = BiliLogin { json(it) }
            auth.begin()
            check(auth.image != null)
            auth.check(true)
            check(auth.message.startsWith("尚未检测到扫码"))
        }
    }
}

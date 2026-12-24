package com.jdjy.download

import com.sun.net.httpserver.HttpServer
import java.io.*
import java.net.InetSocketAddress
import java.nio.file.Files
import java.util.zip.*
import kotlinx.coroutines.*
import org.junit.Assert.*
import org.junit.Test

class GameFetchTest {
    private val rom = ByteArray(8192).apply { this[178]=150.toByte() }
    private val limit = 32L shl 20
    private fun archive(vararg names:String):ByteArray {
        val out=ByteArrayOutputStream()
        ZipOutputStream(out).use { zip ->
            for(name in names){
                zip.putNextEntry(ZipEntry(name))
                zip.write(rom)
                zip.closeEntry()
            }
        }
        return out.toByteArray()
    }

    @Test fun retriesAndLimits() = runBlocking {
        val folder=Files.createTempDirectory("download").toFile()
        val server=HttpServer.create(InetSocketAddress("127.0.0.1",0),0)
        var hits=0
        val zip=archive("dir/下载.gba")
        server.createContext("/") { req ->
            req.use {
                hits++
                when {
                    it.requestURI.path=="/missing" -> it.sendResponseHeaders(404,-1)
                    it.requestURI.path=="/game.zip" && hits==11 -> {
                        it.sendResponseHeaders(200,zip.size.toLong())
                        it.responseBody.write(zip)
                    }
                    else -> it.sendResponseHeaders(503,-1)
                }
            }
        }
        server.start()
        try {
            val base="http://127.0.0.1:"+server.address.port
            val status=mutableListOf<String>()
            val engine=GameFetch { status.add(it) }
            val dest=folder.resolve("download.part")
            val delays=mutableListOf<Long>()
            val name=engine.fetch("$base/game.zip",dest,limit){delays.add(it)}
            assertEquals((1..10).map { it*5000L },delays)
            assertTrue(status.any{it.contains("/s") && it.contains("100%")})
            val game=engine.prepare(dest,name,setOf("gba"),limit)
            assertEquals("下载.gba",game.name)
            assertArrayEquals(rom,game.readBytes())
            hits=0
            try {engine.fetch("$base/down",dest,limit){};fail()} catch(_:InvalidGame){}
            assertEquals(11,hits)
            hits=0
            try {engine.fetch("$base/missing",dest,limit){fail()};fail()}catch(_:InvalidGame){}
            assertEquals(1,hits)
            val waiting=CompletableDeferred<Unit>()
            val job=launch(Dispatchers.IO){engine.fetch("$base/down",dest,limit){waiting.complete(Unit);awaitCancellation()}}
            withTimeout(5000){waiting.await()}
            job.cancelAndJoin()
            assertTrue(job.isCancelled)
        } finally {server.stop(0);folder.deleteRecursively()}
    }

    @Test fun invalidFiles() = runBlocking {
        val dir=Files.createTempDirectory("reject").toFile()
        try {
            val input=dir.resolve("tmp")
            for(data in listOf(archive("../escape.gba"),archive("a.gba","b.gba"),archive("a.nds"),
                    "<html>no</html>".toByteArray(), ByteArray(500))){
                input.writeBytes(data)
                try {GameFetch{}.prepare(input,"sample.gba",setOf("gba"),limit);fail()}catch(_:InvalidGame){}
            }
            assertFalse(dir.resolve("escape.gba").exists())
        } finally {dir.deleteRecursively()}
    }
}

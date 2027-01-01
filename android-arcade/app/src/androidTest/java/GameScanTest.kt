package com.jdjy.rapidgba

import android.net.Uri
import com.jdjy.scan.*
import com.jdjy.arcade.platformTree
import com.jdjy.arcade.NES
import android.provider.DocumentsContract as Docs
import androidx.test.platform.app.InstrumentationRegistry
import java.io.File
import java.util.UUID
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import kotlinx.coroutines.runBlocking
import org.junit.Test

class GameScanTest {
    @Test fun slotImageTracksExactState() {
        val game=Uri.parse("content://test/$id")
        val preview=SlotPreview(ctx,game,2)
        val data=byteArrayOf(1,2,3)
        check(preview.load { data }==null)
        for((w,h) in listOf(240 to 160,256 to 384)) {
            val pixels=IntArray(w*h) { android.graphics.Color.RED }
            pixels[0]=android.graphics.Color.BLUE
            preview.save(data,pixels,w,h)
            val image=checkNotNull(preview.load { data })
            check(image.width==w && image.height==h && image.getPixel(0,0)==pixels[0])
            check(preview.load { byteArrayOf(9) }==null)
            check(SlotPreview(ctx,game,1).load { data }==null)
            data[0]++
        }
    }

    @Test fun mineralTownPresets() {
        check(initialRomUrl(null) == remakeRomUrl)
        val retired="牧场物语 - 矿石镇的伙伴们【汽水版】.gba"
        val old="http://8.141.5.105/roms/$retired"
        check(initialRomUrl(old) == remakeRomUrl)
        check(initialRomUrl(old.replace("汽水版","改版")) == remakeRomUrl)
        check(initialRomUrl("https://example.org/$retired") == "https://example.org/$retired")
        val custom = "https://example.org/custom.gba"
        check(initialRomUrl(custom) == custom)
        val games = withGbaPresets(emptyList())
        check(games.map { it.url } == listOf(remakeRomUrl))
        check(games.first().file == "牧场物语 - 矿石镇的伙伴们（重制版）.gba")
        check(games.first().bytes == 8388608L && games.first().valid)
        val updated = withGbaPresets(listOf(games.first().copy(file=retired,url=old)) + games)
        check(updated == games)
    }

    @Test fun retroOverlayLayers() {
        val dir=File(ctx.cacheDir,id).apply { mkdirs() }
        try {
            val png=dir.resolve("mask.png")
            png.outputStream().use { android.graphics.Bitmap.createBitmap(192,112,android.graphics.Bitmap.Config.ARGB_8888).compress(android.graphics.Bitmap.CompressFormat.PNG,100,it) }
            check(com.jdjy.overlay.loadLayer(png,false).image.width==192)
            val archive=dir.resolve("overlay.zip")
            fun pack(rect:String) {
                ZipOutputStream(archive.outputStream()).use { zip ->
                    zip.putNextEntry(ZipEntry("preset/main.cfg"))
                    zip.write("""overlays = 2
                        overlay0_overlay = "images/screen.png"
                        overlay0_rect = "$rect" # placement
                        overlay0_name = landscape
                        overlay1_overlay = images/screen.png
                        overlay1_name = portrait
                        overlay1_full_screen = true
                    """.trimIndent().toByteArray())
                    zip.closeEntry()
                    zip.putNextEntry(ZipEntry("preset/images/screen.png"))
                    zip.write(png.readBytes())
                    zip.closeEntry()
                }
            }
            pack("0.1, 0.2, 0.8, 0.6")
            val wide=com.jdjy.overlay.loadLayer(archive,false)
            check(!wide.full && wide.x==.1f && wide.y==.2f && wide.w==.8f && wide.h==.6f)
            val tall=com.jdjy.overlay.loadLayer(archive,true)
            check(tall.full && tall.w==1f && tall.h==1f)
            pack("0,0,NaN,1")
            check(runCatching { com.jdjy.overlay.loadLayer(archive,false) }.isFailure)
            png.writeText("not an image")
            check(runCatching { com.jdjy.overlay.loadLayer(png,false) }.isFailure)
        } finally { dir.deleteRecursively() }
    }

    @Test fun coverAliasesAndVersions() {
        for(alias in listOf("宝可梦","寶可夢","口袋妖怪","口袋怪兽","神奇宝贝","宠物小精灵","Pokémon","Pokemon","ポケモン")) {
            check(mintCover("$alias 绿宝石（汉化版）.gba")==4)
            check(mintCover("$alias - 火红 V1.2.gba")==7)
            check(mintCover("$alias.gba")==4)
        }
        check(mintCover("POKÉMON - Sapphire Version (USA).gba")==6)
        check(mintCover("口袋妖怪-漆黑的魅影 5.0.gba")==4)
        check(mintCover("宝可梦_红宝石.gba")==5)
        check(mintCover("口袋妖怪.gba","葉綠")==8)
        check(mintCover("牧场物语 矿石镇的伙伴们 女孩版.gba")==0)
        check(mintCover("Shining Soul II (U).gba")==9)
        check(mintCover("光明之魂２.gba")==9)
        check(mintCover("Fire Emblem - The Sacred Stones.gba")==12)
        check(mintCover("火焰纹章 烈火之剑.gba")==11)
        check(mintCover("火焰纹章 封印之剑.gba")==10)
        check(mintCover("123.gba","黄金太阳")==13)
        check(mintCover("Unknown.gba") in 0..3)
        val game=MintGame("口袋妖怪-火红.gba","我的卡带",7)
        check(matchesGame(game,"宝可梦"))
        check(matchesGame(game,"Pokémon"))
        check(matchesGame(game,"精灵宝可梦 火红"))
        check(!matchesGame(game,"宝可梦 叶绿"))
        check(matchesGame(game.copy(file="宝可梦 绿宝石.gba"),"口袋妖怪"))
    }

    @Test fun arcadeCatalogAndProfile() {
        val all=storeEntries(ctx,true)
        check(systems.all { id -> all.count{it.system==id}>=10 })
        check(all.zipWithNext().all { (a,b)->a.score>=b.score })
        val art=ctx.assets.list("arcade")!!.toSet()
        check(all.all { "game${it.art}.webp" in art })
        check((0..15).all { "avatar$it.webp" in art } && "poster.webp" !in art)
        val (personal,hot)=recommendations(all.first(),all,emptySet())
        check(personal.size==6 && hot.size==6 && (personal+hot).distinct().size==12)
        check(all.first() !in personal+hot && hot.zipWithNext().all { (a,b)->a.downloads+10*a.likes>=b.downloads+10*b.likes })
        check(player(ctx)==player(ctx))
        repeat(1000){ check(randomPlayerName().length in 1..6) }
    }

    @Test fun maximumAspectZoom() {
        val landscape = lcdBounds(1440,720,true)
        check(landscape.width == 1080 && landscape.height == 720 && landscape.left == 180)
        val portrait = lcdBounds(720,1440,true,zoom=-1)
        check(portrait == portraitScreen(720,1440))
        check(portrait.width == 648 && portrait.height == 432)
    }

    @Test fun mintCatalog() {
        check(parseMintCatalog("""{"bytes":1024}""").isEmpty())
        val entries = parseMintCatalog("""{"games":[{"filename":"Test.gba","bytes":2048},
            {"filename":"牧场物语 - 矿石镇的伙伴们【汽水版】.gba","bytes":8388608},
            {"filename":"../test.gba","bytes":2048},{"filename":"bad.gba","bytes":0},
            {"filename":"other.gba","platform":"NDS","bytes":2048}]}""")
        check(entries.single().file == "Test.gba")
    }

    @Test fun integerZoom() {
        check(lcdBounds(1920,960,false).height == 960)
        check(lcdBounds(1920,960,false,zoom=5).height == 800)
        check(lcdBounds(1920,720,false,zoom=6).width == 960)
        check(lcdBounds(1080,2400,false,zoom=2).width == 480)
        check(lcdBounds(1080,2400,false).width % 240 == 0)
        check(lcdBounds(200,140,false).width == 200)
    }

    private val ctx = InstrumentationRegistry.getInstrumentation().targetContext
    private val resolver = ctx.contentResolver
    private val tree = Docs.buildTreeDocumentUri(ctx.packageName + ".tv", "games")
    private val id = UUID.randomUUID().toString()

    @Test fun sharedStorageScan() = runBlocking {
        org.junit.Assume.assumeTrue(android.os.Build.VERSION.SDK_INT>=30 &&
            android.os.Environment.isExternalStorageManager())
        val root=File(android.os.Environment.getExternalStorageDirectory(),"scan-$id")
        val prefs=ctx.getSharedPreferences("arcade",0)
        val previous=prefs.getString("root",null)
        check(root.mkdir())
        try {
            val library=File(root,"custom/GBA").apply { check(mkdirs()) }
            check(prefs.edit().putString("root",library.parent).commit())
            val destination=ctx.platformTree("gba")
            val nested=File(root,"other/deep").apply { check(mkdirs()) }
            File(library,"hidden.gba").writeText("library")
            File(nested,"test.GBA").writeText("raw")
            File(root,"test.zip").writeText("archive")
            File(nested,"other.NES").writeText("game")
            val results=ctx.scanStorage(destination) {}.files.filter { it.location.startsWith(root.path) }
            check(results.map { it.name }.sorted()==listOf("test.GBA","test.zip"))
            val nes=ctx.scanStorage(destination,{ it.endsWith(".nes",true) }) {}.files
                .single { it.location.startsWith(root.path) }
            check(nes.name=="other.NES")
            File(root,"custom/NES").mkdir()
            NES.importFile(ctx,ctx.platformTree("nes"),nes.uri) { false }
            check(File(root,"custom/NES/other.NES").readText()=="game")
            check(File(nested,"other.NES").readText()=="game")
        } finally {
            prefs.edit().putString("root",previous).commit()
            root.deleteRecursively()
        }
        Unit
    }

    @Test fun scanAndImport() = runBlocking {
        val root = File(ctx.cacheDir, id).apply { mkdir() }
        val library = root.resolve("games").apply { mkdir() }
        val download = root.resolve("games-copy/nested").apply { mkdirs() }
        try {
            library.resolve("in.gba").writeText("hidden")
            library.resolve("in").apply { mkdir() }.resolve("in.zip").writeText("hidden")
            val single = download.resolve("$id.GBA").apply { writeText("raw") }
            download.resolve("other.sav").writeText("ignore")
            val bad = download.resolve("bad.zip").apply { writeText("broken") }
            val archive = root.resolve("pack.ZIP")
            ZipOutputStream(archive.outputStream()).use { zip ->
                zip.putNextEntry(ZipEntry("$id.gba"))
                zip.write(byteArrayOf(1, 2))
                zip.putNextEntry(ZipEntry("$id/$id.sav"))
                zip.write(byteArrayOf(3))
            }
            val files = scanDevice(listOf(root), listOf(library)) {}.files.associateBy { it.name }
            check(files.keys == setOf(single.name, bad.name, archive.name))
            check(!ctx.importScanned(tree, files.getValue(single.name), false) { false })
            check(single.exists())
            val game = children(resolver, tree, "games").single { it.first.name == "$id.gba" }.first
            fun read() = resolver.openInputStream(game.uri)!!.use { it.readBytes() }
            check(read().decodeToString() == "raw")
            check(runCatching { ctx.importScanned(tree, files.getValue(bad.name), true) { true } }.isFailure)
            check(bad.exists())
            val pack = files.getValue(archive.name)
            check(runCatching { ctx.importScanned(tree, pack, true) { false } }.isFailure)
            check(archive.exists() && read().decodeToString() == "raw")
            check(ctx.importScanned(tree, pack, true) { true })
            check(!archive.exists() && read().contentEquals(byteArrayOf(1, 2)))
            val folder = GameFolder(resolver, tree, id)
            check(folder.read(folder.find("$id.sav")!!).contentEquals(byteArrayOf(3)))
            val item = files.getValue(single.name)
            check(!ctx.importScanned(tree, item, true) { single.writeText("changed"); true })
            check(single.readText() == "changed")
            check(!ctx.deleteScanned(tree, item))
            check(ctx.deleteScanned(tree, files.getValue(bad.name)))
            check(!bad.exists() && single.exists() && library.resolve("in.gba").exists())
            check((1..5).map { com.jdjy.feedback.nextSlot(it) } == listOf(2, 3, 4, 5, 1))
        } finally {
            root.deleteRecursively()
            for ((file, dir) in children(resolver, tree, "games").filter { it.first.name in setOf(id, "$id.gba") }) {
                if (dir) children(resolver, tree, Docs.getDocumentId(file.uri)).forEach {
                    Docs.deleteDocument(resolver, it.first.uri)
                }
                Docs.deleteDocument(resolver, file.uri)
            }
        }
    }

    @Test fun documentTreeExclusion() = runBlocking {
        val library = GameFolder(resolver, tree, id)
        val uri = library.create("application/octet-stream", "demo.gba")
        val excluded = Docs.buildTreeDocumentUri(tree.authority!!, Docs.getDocumentId(library.parent))
        try {
            check(scanDocuments(ctx, tree, listOf(excluded)) {}.files.none { it.uri == uri })
            val file = scanDocuments(ctx, tree, emptyList()) {}.files.single { it.uri == uri }
            check(!ctx.deleteScanned(excluded, file))
            check(scanDocuments(ctx, excluded, listOf(excluded)) {}.files.isEmpty())
        } finally {
            library.remove(uri)
            library.remove(library.parent)
        }
    }
}

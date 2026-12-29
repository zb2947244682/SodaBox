package com.jdjy.litebox

import org.junit.Assert.*
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder
import java.io.File
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream

class FileOpsTest {
    @get:Rule val temp = TemporaryFolder()

    @Test fun swipeSelection() {
        val rows = (1..7).map { File("row$it") }
        val single = rangeSelection(rows, emptySet(), null, rows[1])
        assertEquals(setOf(rows[1]), single)
        val range = rangeSelection(rows, single, rows[1], rows[5])
        assertEquals(rows.subList(1, 6).toSet(), range)
        assertEquals(range, rangeSelection(rows, emptySet(), rows[5], rows[1]))
        assertEquals(setOf(rows[1], rows[2], rows[4], rows[5]), range - rows[3])
    }

    @Test fun filesAndArchives() {
        val root = temp.newFolder().canonicalFile
        val ops = FileOps(root, temp.newFolder())
        ops.create(root, "目标", true)
        val dst = File(root, "目标")
        val folder = File(root, "资料").apply { mkdir() }
        val note = File(folder, "note.txt").apply { writeText("汽水") }
        ops.transfer(listOf(folder), dst, false)
        assertEquals("汽水", File(dst, "资料/note.txt").readText())
        assertThrows(Exception::class.java) { ops.transfer(listOf(folder), folder, false) }
        assertThrows(Exception::class.java) { ops.transfer(listOf(folder), dst, true) }
        assertThrows(Exception::class.java) { ops.rename(note, "../oops") }
        ops.rename(note, "新.txt")
        val renamed = File(folder, "新.txt")
        ops.transfer(listOf(renamed), dst, true)
        assertFalse(renamed.exists())
        val moved = File(dst, "新.txt")
        ops.trash(moved)
        assertFalse(moved.exists())
        ops.dispose(ops.deleted().single().first, true)
        assertEquals("汽水", moved.readText())
        ops.trash(moved)
        ops.dispose(ops.deleted().single().first, false)
        assertTrue(ops.deleted().isEmpty())
        ops.zip(listOf(File(dst, "资料")), "资料.zip")
        val out = File(root, "out").apply { mkdir() }
        ops.unzip(File(dst, "资料.zip"), out)
        assertEquals("汽水", File(out, "资料/note.txt").readText())
        val bad = File(root, "bad.zip")
        ZipOutputStream(bad.outputStream()).use {
            it.putNextEntry(ZipEntry("../../escape"))
            it.write(42)
        }
        assertThrows(Exception::class.java) { ops.unzip(bad, out) }
        assertFalse(File(out, "escape").exists())
        assertEquals(1, out.listFiles()!!.size)
    }
}

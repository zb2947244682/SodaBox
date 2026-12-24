package com.jdjy.feedback

import org.junit.Test

class GbaToolsTest {
    @Test fun portraitMacroDockClearsHingeAndShoulders() {
        for (width in listOf(320, 360, 412, 600, 800)) {
            for (height in listOf(width+1, width*4/3, width*16/9, width*20/9)) {
                val hinge = minOf(height*.46f, width*1.04f)
                val radius = minOf(width.toFloat(), hinge)*.03f
                val dock = macroDock(hinge, radius, height, 1f)
                check(dock.top > hinge + radius)
                val deck = height - dock.bottom
                val shoulderTop = dock.bottom + deck*.12f - minOf(width.toFloat(), deck)*.055f
                check(dock.bottom < shoulderTop && shoulderTop < height)
            }
        }
    }

    @Test fun fadeInKeepsRecordingAndStereoIntact() {
        val fade = GbaFadeIn()
        val pcm = ShortArray(1600) { if (it % 2 == 0) 9600 else -9600 }
        val original = pcm.copyOf()
        val first = fade.apply(pcm, pcm.size)
        check(first[0].toInt() == 0 && first[1].toInt() == 0)
        check(first[1598].toInt() == 7990 && first[1599].toInt() == -7990)
        val second = fade.apply(pcm, pcm.size)
        check(second[0].toInt() == 8000 && second[1].toInt() == -8000)
        check(second[320] == pcm[320] && second[321] == pcm[321])
        check(fade.apply(pcm, pcm.size) === pcm)
        check(pcm.contentEquals(original))
        fade.reset()
        check(fade.apply(pcm, pcm.size)[0].toInt() == 0)
    }

    @Test fun fileRoundTrip() {
        check(CodeFile.code("A", "０２００１０００：ＦＦ").lines=="02001000:FF")
        val entries=listOf(Code("金币","02001000:FF",true), Code("A","82001002 0001\n82001004 0002"))
        val text=CodeFile.encode(entries)
        check(CodeFile.decode(text,false)==entries)
        check(CodeFile.decode(text,true)==entries.map { it.copy(on=false) })
        check(runCatching { CodeFile.decode("# bad\n02001000:1",true) }.isFailure)
        check(CodeFile.decode("[A]\n820010020001+820010040002",true).single()==entries[1])
    }

    @Test fun macroIntervals() {
        val track=MacroTrack()
        track.capture()
        listOf(0,3,3,0,2).forEach { track.sample(it) }
        track.stop()
        val keys=requireNotNull(track.draft)
        check(keys==listOf(3,3,0,2))
        track.replace(listOf(KeyMacro("a",keys),KeyMacro("b",keys,true)))
        track.trigger(0)
        check(List(5){track.sample(0)}==keys+0)
        track.trigger(1)
        check(List(8){track.sample(0)}==keys+keys)
        track.trigger(1)
        check(track.sample(1)==1)
    }

    @Test fun rewindBudgetAndBranch() {
        val original=ByteArray(397312){it.toByte()}
        val first=compressPoint(1,IntArray(8),original)
        check(first.unpack().contentEquals(original))
        val history=Rewind(first.cost*2)
        history.append(first)
        val second=first.copy(frame=30)
        history.append(second)
        history.append(first.copy(frame=60))
        check(history.list().first()==second)
        history.branch(second)
        check(history.list()==listOf(second))
        history.clear()
        check(history.list().isEmpty())
    }

    @Test fun unsignedBoundary() {
        val bytes=ByteArray(0x48000)
        val at=bytes.size-4
        bytes.fill(-1,at)
        val value=inputValue("0xFFFFFFFF",4)
        check(searchRam(null,bytes,4,Match.EXACT,value).offsets.single()==at)
        check(ramAddress(at)==0x03007ffc)
        check(runCatching { inputValue("256",1) }.isFailure)
    }
}

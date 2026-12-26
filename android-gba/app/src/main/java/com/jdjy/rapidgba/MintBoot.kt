package com.jdjy.rapidgba

import android.graphics.Bitmap
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.*
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.unit.dp
import kotlinx.coroutines.delay
import kotlin.math.*
import kotlin.random.Random

// Sky, horizon, distant hills, near hills, ground, shade, roof and light.
// One indexed 192 x 112 frame is rendered per launch. No bitmap pack to decode.
private val postcards = listOf(
    "61c6f4 ffeeb3 74bdac 338685 91d857 296758 ef6050 ffe98b", // farm
    "ff9378 ffd58c e78576 805586 408aaa 363466 d63e57 fff1a6", // lighthouse
    "6ecfd6 fff6bf 8bbebc 477c83 8dc751 255765 ff8850 fff4bb", // windmill
    "8789cd ffcedb b79ac4 766798 f6aabd 53436d c54d6d fff4c0", // spring
    "5474be d2f7ff 8fbad9 5788b4 e1fbff 394f80 ef555d ffffff", // snow
    "463285 f99099 865585 5b4177 524f98 242448 61e3c7 ffe667", // city
    "ffb361 ffe3a1 ea9765 bb6052 f7bd4e 734054 d84132 fff8bb", // autumn
    "253f79 77e0c4 47819a 285470 277c91 102e4c ff8367 f9ffdd", // northern sea
    "58abe2 ffc9ae a78abb 6e6299 74bec3 334573 ff8257 fffcbf", // airships
    "252257 955caa 65528d 434476 496da2 1a2549 ef5576 fff5b0", // observatory
)

internal fun bootImage(index:Int, dark:Boolean):Bitmap {
    val rng = Random(271 + index)
    val colors = postcards[index].split(' ').map { (it.toInt(16) or 0xff000000.toInt()) }
    val pixels = IntArray(192*112)
    val white = 0xfffffce1.toInt()
    val ink = 0xff1b2942.toInt()
    val (sky, horizon, far, near, ground) = colors
    val shade = colors[5]
    val roof = colors[6]
    val light = colors[7]
    fun rect(x:Int,y:Int,w:Int,h:Int,c:Int) {
        val left=x.coerceIn(0,192)
        val right=(x+w).coerceIn(0,192)
        for(row in max(0,y) until min(112,y+h)) pixels.fill(c,row*192+left,row*192+right)
    }
    fun disk(x:Int,y:Int,r:Int,c:Int) {
        for(d in -r..r) {
            val a=sqrt((r*r-d*d).toDouble()).toInt()
            rect(x-a,y+d,2*a+1,1,c)
        }
    }
    fun mix(a:Int,b:Int,t:Float)=lerp(Color(a),Color(b),t).toArgb()
    val night=index in listOf(5,7,9)
    for(y in 0..74 step 5) rect(0,y,192,5,mix(sky,horizon,y/75f))
    if(night) repeat(58) {
        val x=rng.nextInt(192)
        val y=rng.nextInt(45)
        rect(x,y,1,1,white)
        if(it%10==0) { rect(x-1,y,3,1,white); rect(x,y-1,1,3,white) }
    }
    val sun=if(index%2==0) 45 else 148
    disk(sun,31,14,light)
    if(night) disk(sun+5,27,12,mix(sky,horizon,.34f))
    repeat(7) {
        val x=rng.nextInt(193)
        val y=rng.nextInt(12,51)
        val c=if(night) mix(near,sky,.45f) else white
        rect(x-19,y,40,2,c)
        rect(x-11,y-3,22,3,c)
        rect(x-6,y-6,10,3,c)
        rect(x+11,y+4,15,1,c)
    }
    for(x in 0..191) {
        val y=62+(sin(x*.092+index)*8+cos(x*.21)*3).toInt()
        rect(x,y,1,80-y,far)
        if(index==4) rect(x,y,1,4,white)
        val ridge=73+(cos(x*.13+index)*4).toInt()
        rect(x,ridge,1,82-ridge,near)
    }
    val sea=index in listOf(1,5,7,8)
    rect(0,81,192,31,ground)
    repeat(160) {
        val x=rng.nextInt(192)
        val y=rng.nextInt(82,112)
        val highlight=sea && abs(x-sun)<(y-77)/2
        rect(x,y,if(sea) rng.nextInt(2,10) else 2,1,
            if(highlight) light else mix(ground,if(it%2==0) shade else white,.26f))
    }
    fun tree(x:Int,y:Int,r:Int) {
        rect(x-1,y-r*2,3,2*r,shade)
        val leaf=when(index){3->0xffffa5c4.toInt();6->0xffff793d.toInt();4->white;else->ground}
        if(index==4 || index==9) {
            for(j in 0..2) for(k in 0..r) {
                rect(x-k,y-r*4+j*r+k,2*k+1,2,shade)
                rect(x-k,y-r*4+j*r+k,k+1,1,leaf)
            }
        } else {
            disk(x,y-2*r,r+1,shade)
            disk(x-1,y-2*r-2,r,near)
            disk(x-2,y-2*r-3,r-1,leaf)
            disk(x-r/2,y-2*r-r/2-2,r/3,light)
        }
    }
    val x=if(index%2==0) 126 else 60
    if(!sea) {
        for(i in 0..10) tree(i*20,84,rng.nextInt(4,8))
        for(y in 85..111) rect(x+(sin((y-85)*.17)*9).toInt()-(y-83)/2,y,4+y-85,1,horizon)
    }
    fun house(cx:Int,y:Int) {
        rect(cx-15,y-20,32,21,ink)
        rect(cx-13,y-18,28,18,white)
        rect(cx+6,y-18,9,18,horizon)
        rect(cx+7,y-33,5,12,shade)
        for(i in 0..12) {
            rect(cx-6-i,y-31+i,14+2*i,2,ink)
            if(i>0) {
                rect(cx-4-i,y-31+i,10+2*i,1,if(i%4==0) mix(roof,shade,.32f) else roof)
                rect(cx-4-i,y-31+i,2,1,mix(roof,white,.45f))
            }
        }
        rect(cx-19,y-17,40,2,shade)
        rect(cx-3,y-11,7,11,shade)
        for(k in listOf(-11,7)) {
            rect(cx+k,y-12,6,7,shade)
            rect(cx+k+1,y-11,4,5,light)
            rect(cx+k+3,y-11,1,5,shade)
        }
    }
    when(index) {
        1,7 -> {
            disk(x,104,28,shade)
            rect(x-9,46,19,39,white)
            rect(x+4,46,6,39,horizon)
            for(y in 52..78 step 15) rect(x-9,y,19,7,roof)
            rect(x-12,43,25,4,ink)
            rect(x-8,32,17,11,ink)
            rect(x-6,34,13,9,light)
            for(j in 0..9) rect(x-j,23+j,2*j+1,1,roof)
            rect(x-1,17,2,7,ink)
            house(x+21,91)
        }
        2 -> {
            for(j in 0..39) rect(x-7-j/7,46+j,15+j/7*2,1,white)
            rect(x-3,75,7,11,ink)
            for(j in 0..12) rect(x-j,34+j,1+2*j,1,roof)
            for(j in -23..23) {
                rect(x+j,46+j,2,2,shade); rect(x+j,46-j,2,2,shade)
                if(abs(j)>7) { rect(x+j,46+j-3,2,3,white); rect(x+j,48-j,2,3,white) }
            }
            disk(x,46,4,ink);disk(x,46,2,light)
        }
        5 -> for(i in 0..15) {
            val top=rng.nextInt(35,72)
            val a=i*12
            rect(a,top,11,82-top,shade)
            rect(a+3,top-5,1,6,ink)
            for(j in top+3..79 step 5) for(k in 2..8 step 3)
                if(rng.nextBoolean()) rect(a+k,j,2,2,if(i%3==0) roof else light)
        }
        8 -> for(i in 0..2) {
            val a=22+i*56
            val b=listOf(58,31,50)[i]
            val r=if(i==1) 15 else 9
            disk(a,b,r,roof)
            for(j in -r..r) {
                val t=(sqrt((r*r-j*j).toFloat())*.5f).toInt()
                rect(a-t,b+j,t*2+1,1,white)
            }
            rect(a-4,b+r+3,9,5,shade)
            rect(a-4,b+r,1,4,shade);rect(a+4,b+r,1,4,shade)
        }
        9 -> {
            disk(x,64,19,horizon)
            rect(x-19,64,39,22,white)
            rect(x-21,63,43,4,ink)
            for(i in 0..21) rect(x+i,49-i,7,7,shade)
            for(i in -13..13 step 8) rect(x+i,71,4,8,roof)
        }
        else -> house(x,86)
    }
    if(!sea) {
        if(index==0 || index==6) {
            for(a in 0..191 step 12) if(abs(a-x)>18) {
                rect(a,84,3,12,shade)
                rect(a,83,2,12,white)
                rect(a,88,12,3,shade)
                rect(a,87,12,2,white)
            }
        }
        tree(10,106,14);tree(182,109,16)
        repeat(42) {
            val a=rng.nextInt(192)
            val b=rng.nextInt(92,112)
            if(abs(a-x)>23) { rect(a,b,1,4,shade);rect(a-1,b,3,2,if(it%2==0) white else light) }
        }
    }
    if(dark && !night) {
        val cache=mutableMapOf<Int,Int>()
        for(i in pixels.indices) {
            val c=pixels[i]
            pixels[i]=cache.getOrPut(c){mix(c,ink,.30f)}
        }
    }
    return Bitmap.createBitmap(pixels,192,112,Bitmap.Config.ARGB_8888)
}

@Composable
internal fun MintBoot(skip:()->Unit) {
    val index=remember { Random.nextInt(postcards.size) }
    val dark=palette.dark
    val scene=remember(index,dark){bootImage(index,dark).asImageBitmap()}
    LaunchedEffect(Unit) {
        withFrameNanos { }
        delay(1350)
        skip()
    }
    BoxWithConstraints(Modifier.fillMaxSize().background(palette.canvas)
        .clickable(role=Role.Button,onClick=skip).safeDrawingPadding(),contentAlignment=Alignment.Center) {
        val width=minOf(520.dp,maxWidth*.9f,maxHeight*.98f)
        Column(Modifier.width(width),horizontalAlignment=Alignment.CenterHorizontally,
            verticalArrangement=Arrangement.spacedBy(12.dp)) {
            Row(verticalAlignment=Alignment.CenterVertically,horizontalArrangement=Arrangement.spacedBy(9.dp)) {
                MintIcon("pet",side=34)
                PixelText("汽水掌机",24,strong=true)
            }
            Image(scene,null,Modifier.fillMaxWidth().plate().padding(5.dp).aspectRatio(192f/112),
                filterQuality=FilterQuality.None)
            PixelText("S O D A   /   "+(index+1).toString().padStart(2,'0')+"   •   10",14,accent)
            PixelText("点击进入",14,sub)
        }
    }
}

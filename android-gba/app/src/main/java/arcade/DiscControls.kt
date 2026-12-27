package com.jdjy.arcade

import com.jdjy.theme.*

import android.view.KeyEvent
import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.*
import androidx.compose.ui.unit.dp
import com.jdjy.controller.PadLayout
import com.jdjy.rapidgba.PixelText
import com.swordfish.libretrodroid.GLRetroView

private val inputNames=listOf("BUTTON_A","BUTTON_B","BUTTON_X","BUTTON_Y","DPAD_UP","DPAD_DOWN","DPAD_LEFT","DPAD_RIGHT",
    "BUTTON_L1","BUTTON_R1","BUTTON_SELECT","BUTTON_START","BUTTON_L2","BUTTON_R2","BUTTON_THUMBL","BUTTON_THUMBR")
internal val discCodes=listOf("BUTTON_B","BUTTON_A","BUTTON_Y","BUTTON_X").plus(inputNames.drop(4)).map {
    KeyEvent.keyCodeFromString("KEYCODE_"+it)
}
internal fun discLayout(system:DiscPlatform):PadLayout {
    val positions=system.positions
    val keys=listOf("Z","X","A","S","DPAD_UP","DPAD_DOWN","DPAD_LEFT","DPAD_RIGHT","Q","W","SHIFT_LEFT","ENTER","E","R","C","V")
    val face=if(system.cartridge) listOf("B","A","Y","X") else listOf("×","○","□","△")
    val names=face+listOf("上","下","左","右","L","R","Select","Start","L2","R2","L3","R3")
    return PadLayout(system.id,positions.map(names::get),positions.map(inputNames::get),
        positions.map(keys::get),"disc-"+system.id,emptyList(),analog=system.sticks>0)
}

@Composable internal fun DiscControls(system:DiscPlatform,names:List<String>,key:(Int,Boolean)->Unit,stick:(Int,Float,Float)->Unit) {
    val style=com.jdjy.rapidgba.palette
    BoxWithConstraints(Modifier.fillMaxSize().safeDrawingPadding()) {
        val d=minOf(58.dp,maxWidth/8.4f,maxHeight/7f)
        val y=maxHeight-d*2.95f
        val right=maxWidth-d*1.85f
        val left=d*1.85f
        val center=maxWidth/2
        val top=maxOf(d*.65f,y-d*2.1f)
        val middle=if(maxWidth<d*10) top-d*1.1f else maxHeight-d*.64f
        val points=listOf(right to y+d,right+d to y,right-d to y,right to y-d,
            left to y-d,left to y+d,left-d to y,left+d to y,left-d to top,right+d to top,
            center-d*.82f to middle,center+d*.82f to middle,
            left+d to top,right-d to top,left-d to maxHeight-d*.65f,right+d to maxHeight-d*.65f)
        val positions=system.positions
        for((index,name) in names.withIndex()) {
            if(name.isBlank()) continue
            val i=positions[index]
            val (x,cy)=points[i]
            val w=if(i in 10..11) d*1.5f else d
            var down by remember { mutableStateOf(false) }
            val cap=if(style.pixel) Color(0x99142739) else if(i<4) style.face.copy(.84f) else style.frame.copy(.78f)
            Box(Modifier.offset(x-w/2,cy-d/2).size(w,d).padding(2.dp)
                .then(if(style.artPath==null) Modifier.background(if(down) style.key.copy(.87f) else cap,CircleShape)
                    .border(1.dp,Color.White.copy(.65f),CircleShape) else Modifier)
                .pointerInput(i) {
                    awaitEachGesture {
                        val first=awaitFirstDown()
                        down=true
                        key(index,true)
                        try { while(awaitPointerEvent().changes.any { it.id==first.id && it.pressed }) Unit }
                        finally { down=false; key(index,false) }
                    }
                },contentAlignment=Alignment.Center) {
                if(!com.jdjy.theme.ArtControl(listOf("↑","↓","←","→").getOrNull(i-4) ?: name,0,down)) {
                if(i<4 && !style.pixel) Canvas(Modifier.fillMaxSize()){keyDetail(style,down)}
                PixelText(listOf("↑","↓","←","→").getOrNull(i-4) ?: name,
                    if(i<8) 20 else 12,if(down || (i<4 && !style.pixel)) Color.Black else Color.White)
                }
            }
        }
        for(side in 0 until system.sticks) {
            val source=if(side==0) GLRetroView.MOTION_SOURCE_ANALOG_LEFT else GLRetroView.MOTION_SOURCE_ANALOG_RIGHT
            val x=if(side==0) left+d*.65f else right-d*.65f
            var delta by remember { mutableStateOf(Offset.Zero) }
            Canvas(Modifier.offset(x-d*.7f,maxHeight-d*1.4f).size(d*1.4f).pointerInput(source) {
                awaitEachGesture {
                    val first=awaitFirstDown()
                    var event:PointerInputChange?=first
                    try {
                        while(event!=null && event.pressed) {
                            val pos=event.position-Offset(size.width/2f,size.height/2f)
                            delta=pos/maxOf(pos.getDistance(),size.width*.32f)
                            stick(source,delta.x,delta.y)
                            event=awaitPointerEvent().changes.firstOrNull { it.id==first.id }
                        }
                    } finally { delta=Offset.Zero; stick(source,0f,0f) }
                }
            }) {
                drawCircle(style.frame.copy(.65f))
                drawCircle(style.key.copy(.8f),size.width*.24f,this.center+delta*(size.width*.24f))
            }
        }
    }
}

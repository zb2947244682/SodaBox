package com.jdjy.arcade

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
    val count=if(system==PSP) 12 else 16
    val keys=listOf("Z","X","A","S","DPAD_UP","DPAD_DOWN","DPAD_LEFT","DPAD_RIGHT","Q","W","SHIFT_LEFT","ENTER","E","R","C","V")
    return PadLayout(system.id,listOf("×","○","□","△","上","下","左","右","L","R","Select","Start","L2","R2","L3","R3").take(count),
        inputNames.take(count),keys.take(count),"disc-"+system.id,emptyList(),analog=true)
}

@Composable internal fun DiscControls(names:List<String>,key:(Int,Boolean)->Unit,stick:(Int,Float,Float)->Unit) {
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
        for((i,name) in names.withIndex()) {
            val (x,cy)=points[i]
            val w=if(i in 10..11) d*1.5f else d
            var down by remember { mutableStateOf(false) }
            Box(Modifier.offset(x-w/2,cy-d/2).size(w,d).padding(2.dp)
                .background(if(down) Color(0xDDFFBB55) else Color(0x99142739),CircleShape)
                .border(1.dp,Color.White.copy(.65f),CircleShape)
                .pointerInput(i) {
                    awaitEachGesture {
                        val first=awaitFirstDown()
                        down=true
                        key(i,true)
                        try { while(awaitPointerEvent().changes.any { it.id==first.id && it.pressed }) Unit }
                        finally { down=false; key(i,false) }
                    }
                },contentAlignment=Alignment.Center) {
                PixelText(listOf("×","○","□","△","↑","↓","←","→").getOrNull(i) ?: name,
                    if(i<8) 20 else 12,Color.White)
            }
        }
        for(side in 0..if(names.size>12) 1 else 0) {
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
                drawCircle(Color(0x99142739))
                drawCircle(Color(0xBBCFFFE4),size.width*.24f,this.center+delta*(size.width*.24f))
            }
        }
    }
}

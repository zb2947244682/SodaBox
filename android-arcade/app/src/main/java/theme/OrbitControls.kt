package com.jdjy.theme

import androidx.compose.foundation.layout.*
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithCache
import androidx.compose.ui.geometry.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.graphics.drawscope.*

private val directions=intArrayOf(64,16,128,32)

@Composable
internal fun OrbitRocker(style:ResolvedTheme,held:Int,flat:Boolean) {
    Spacer(Modifier.fillMaxSize().drawWithCache {
        if(size.minDimension<=0f) return@drawWithCache onDrawBehind { }
        val u=size.minDimension/100f
        val center=size.center
        val x=center.x
        val y=center.y
        // Four identical arms with rounded shoulders and inside fillets.
        val cross=Path().apply {
            moveTo(x-12*u,y-45*u)
            for(i in 0..3) {
                fun point(a:Int,b:Int)=when(i) {
                    0 -> Offset(x+a*u,y+b*u)
                    1 -> Offset(x-b*u,y+a*u)
                    2 -> Offset(x-a*u,y-b*u)
                    else -> Offset(x+b*u,y-a*u)
                }
                fun line(a:Int,b:Int) { val p=point(a,b); lineTo(p.x,p.y) }
                fun arc(a:Int,b:Int,c:Int,d:Int) {
                    val p=point(a,b); val q=point(c,d)
                    quadraticTo(p.x,p.y,q.x,q.y)
                }
                line(12,-45);arc(18,-45,18,-39)
                line(18,-24);arc(18,-18,24,-18)
                line(39,-18);arc(45,-18,45,-12)
            }
            close()
        }
        val rim=Brush.verticalGradient(listOf(Color.White,style.trim,style.face))
        val graphite=Brush.verticalGradient(listOf(Color(0xff8269d8),Color(0xff594599),style.frame))
        val dish=Brush.radialGradient(listOf(style.frame,Color(0xff594599)),center,12*u)
        val a=Offset(x-6*u,y-30*u)
        val b=Offset(x,y-36*u)
        val c=Offset(x+6*u,y-30*u)
        onDrawBehind {
            if(!flat) {
                translate(top=2*u) { drawPath(cross,style.frame,style=Stroke(5*u)) }
                drawPath(cross,rim,style=Stroke(4*u))
                drawPath(cross,graphite)
            } else {
                drawPath(cross,style.frame.copy(.78f))
                drawPath(cross,style.trim,style=Stroke(1.4f*u))
            }
            drawCircle(dish,12*u)
            spark(center,9*u,style.key)
            drawCircle(Color.White.copy(.16f),12*u,style=Stroke(.8f*u))
            directions.forEachIndexed { i,bit ->
                rotate(i*90f) {
                    val active=held and bit!=0
                    if(active) drawRoundRect(style.key,Offset(x-14*u,y-42*u),Size(28*u,23*u),CornerRadius(4*u))
                    val ink=if(active) style.frame else Color.White
                    drawLine(ink,a,b,3*u,StrokeCap.Round)
                    drawLine(ink,b,c,3*u,StrokeCap.Round)
                }
            }
        }
    })
}

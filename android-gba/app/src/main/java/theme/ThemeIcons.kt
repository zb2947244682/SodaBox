package com.jdjy.theme

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.graphics.drawscope.*
import androidx.compose.ui.unit.dp
import com.jdjy.rapidgba.palette
import kotlin.math.*

@Composable internal fun ThemeIcon(id:String,tint:Color,side:Int) {
    val style=palette
    Canvas(Modifier.size(side.dp)) {
        val u=size.minDimension/24f
        fun p(x:Int,y:Int)=Offset(x*u,y*u)
        fun line(x:Int,y:Int,a:Int,b:Int) = drawLine(tint,p(x,y),p(a,b),2.1f*u,StrokeCap.Round)
        val pen=Stroke(2*u,cap=StrokeCap.Round,join=StrokeJoin.Round)
        fun circle(x:Int,y:Int,r:Int)=drawCircle(tint,r*u,p(x,y),style=pen)
        when(id) {
            "grid" -> for(x in listOf(3,14)) for(y in listOf(3,14))
                drawRoundRect(tint,p(x,y),Size(7*u,7*u),CornerRadius(2*u),style=pen)
            "list" -> for(y in listOf(5,12,19)) {
                drawCircle(tint,1.6f*u,p(4,y)); line(9,y,21,y)
            }
            "home" -> {
                line(2,11,12,3);line(12,3,22,11);line(5,10,5,21);line(19,10,19,21);line(5,21,19,21)
                line(12,15,12,20)
            }
            "find" -> {circle(10,10,7);line(15,15,21,21)}
            "lib" -> {
                drawRoundRect(tint,p(3,3),Size(18*u,18*u),CornerRadius(2*u),style=pen)
                line(8,4,8,9);line(8,9,16,9);line(16,9,16,4);line(8,16,16,16)
            }
            "me" -> {circle(12,7,4);drawArc(tint,180f,180f,false,p(3,14),Size(18*u,14*u),style=pen)}
            "net" -> {circle(5,17,3);circle(19,17,3);circle(12,5,3);line(7,14,10,8);line(14,8,17,14);line(9,17,15,17)}
            "sun" -> {circle(12,12,5);repeat(8){rotate(45f*it){line(12,1,12,4)}}}
            "moon" -> drawPath(Path().apply {
                moveTo(10*u,2*u);cubicTo(-3*u,6*u,2*u,26*u,17*u,20*u)
                lineTo(22*u,15*u);cubicTo(14*u,18*u,6*u,10*u,10*u,2*u);close()
            },tint)
            "plus" -> {line(3,12,21,12);line(12,3,12,21)}
            "clock" -> {circle(12,12,10);line(12,6,12,12);line(12,12,16,14)}
            "scan" -> {repeat(4){ rotate(90f*it){line(3,3,8,3);line(3,3,3,8)} };line(3,12,21,12)}
            "down" -> {line(12,2,12,16);line(6,10,12,16);line(18,10,12,16);line(4,21,20,21)}
            "play" -> drawPath(Path().apply {moveTo(5*u,2*u);lineTo(22*u,12*u);lineTo(5*u,22*u);close()},tint)
            "star" -> drawPath(Path().apply {
                for(i in 0..9) {
                    val angle=i*PI/5
                    val radius=if(i%2==0) 11*u else 5*u
                    val x=12*u+sin(angle).toFloat()*radius
                    val y=12*u-cos(angle).toFloat()*radius
                    if(i==0) moveTo(x,y) else lineTo(x,y)
                }
                close()
            },tint)
        }
    }
}

@Composable internal fun CoverBadge(modifier:Modifier) {
    val style=palette
    if(style.pixel) return
    Canvas(modifier.size(40.dp,20.dp)) {
        val u=size.width/8
        run {
            drawCircle(style.frame,u,center)
            drawCircle(style.trim,.76f*u,center)
            drawLine(style.frame,center-Offset(.48f*u,-.24f*u),center+Offset(.48f*u,-.24f*u),.26f*u)
        }
    }
}

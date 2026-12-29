package com.jdjy.theme

import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.*
import androidx.compose.ui.geometry.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.graphics.drawscope.*
import androidx.compose.ui.platform.*
import androidx.compose.ui.unit.*
import com.jdjy.rapidgba.palette


internal val LocalArt=staticCompositionLocalOf<ImageBitmap?> { null }

// Pre-filter the small printed edition once. A single bilinear pass loses fine ink lines.
internal fun printArt(source:ImageBitmap):ImageBitmap {
    var image=source.asAndroidBitmap()
    while(image.width>256) {
        image=android.graphics.Bitmap.createScaledBitmap(image,image.width/2,image.height/2,true)
    }
    return image.asImageBitmap()
}

@Composable internal fun orbitPrint():ImageBitmap? {
    val image=LocalArt.current ?: return null
    return remember(image) { printArt(image) }
}

internal fun DrawScope.spark(at:Offset,r:Float,tint:Color) {
    val star=Path().apply {
        moveTo(0f,-r)
        for(i in 0..3) {
            val x=when(i){0->r;2->-r;else->0f}
            val y=when(i){1->r;3->-r;else->0f}
            val dx=if(i==0 || i==1) .18f*r else -.18f*r
            val dy=if(i<2) -.18f*r else .18f*r
            quadraticTo(dx,dy,x,y)
        }
        close()
    }
    translate(at.x,at.y) { drawPath(star,tint) }
}

@Composable internal fun OrbitTrail(modifier:Modifier) {
    val s=palette
    Canvas(modifier) {
        rotate(-16f) {
            drawOval(s.accent.copy(.6f),Offset(0f,size.height*.33f),Size(size.width,size.height*.34f),style=Stroke(1.dp.toPx()))
        }
        spark(center,size.height*.43f,s.accent)
        spark(Offset(size.width*.2f,size.height*.36f),size.height*.18f,s.face)
        spark(Offset(size.width*.8f,size.height*.65f),size.height*.2f,s.highlight)
    }
}

@Composable internal fun Modifier.themeBackground(style:ResolvedTheme=palette):Modifier =
    background(Brush.linearGradient(listOf(lerp(style.canvas,style.shell,.52f),style.canvas,
        lerp(style.canvas,style.face,if(style.dark) .09f else .22f)))).drawBehind {
        val u=size.minDimension/100f
        for(i in 1..36) {
            val p=Offset(size.width*((i*37)%101)/101f,size.height*((i*67)%103)/103f)
            if(i%3==0) spark(p,u*(1+i%4*.4f),style.accent.copy(.19f))
            else drawCircle(Color.White.copy(.55f),u*.4f,p)
        }
        rotate(-24f) {
            for(i in 0..1) drawOval(style.trim.copy(.28f),Offset(-size.width*.37f,size.height*.18f+i*3*u),
                Size(size.width*1.7f,size.height*.64f),style=Stroke(.5f*u))
        }
    }

@Composable internal fun Modifier.themeSurface(style:ResolvedTheme,fill:Color,pressed:Boolean=false):Modifier =
    drawBehind {
        val active=fill==style.key || fill==style.selected
        val end=if(active) lerp(fill,style.trim,.4f) else lerp(fill,style.trim,.08f)
        drawRect(Brush.linearGradient(listOf(fill,end)))
        if(active && !pressed) spark(Offset(size.width-9.dp.toPx(),9.dp.toPx()),5.dp.toPx(),Color.White.copy(.85f))
    }

@Composable internal fun Modifier.themeShell(style:ResolvedTheme):Modifier =
    background(Brush.linearGradient(listOf(style.shell,lerp(style.shell,style.trim,.35f),style.shell)))

// Draw outside the native viewport. Parent clipping removes decoration at the display edge.
@Composable internal fun Modifier.themeFrame(style:ResolvedTheme,enabled:Boolean=true):Modifier {
    if(!enabled || style.outset==0) return this
    LocalArtwork.current["frame_lcd"]?.let { return trimArt(it,style.outset) }
    return drawWithCache {
        val d=style.outset.dp.toPx()
        onDrawBehind {
            fun rim(c:Color,w:Float) {
                drawRoundRect(c,Offset(-w,-w),Size(size.width+2*w,size.height+2*w),CornerRadius(w))
            }
            rim(style.frame,d)
            run {
                rim(style.trim,d*.73f)
                rim(style.frame,d*.5f)
            }
        }
    }
}

internal fun DrawScope.keyDetail(style:ResolvedTheme,down:Boolean) {
    val u=size.minDimension
    val mid=Offset(center.x,center.y+(if(down) .02f else -.04f)*u)
    drawCircle(Brush.verticalGradient(listOf(Color.White.copy(if(down) .14f else .54f),Color.Transparent,
        Color.Black.copy(.22f))),u*.42f,mid)
    drawCircle(style.trim,u*.42f,mid,style=Stroke(u*.03f))
}

internal fun com.jdjy.overlay.OverlayProfile.allowsFrame() =
    mode!=com.jdjy.overlay.Mask.BEZEL && !(mode==com.jdjy.overlay.Mask.CUSTOM && (full || layer?.full==true))

internal fun Modifier.focusDetail(style:ResolvedTheme,active:Boolean):Modifier {
    if (!active) return this
    return drawWithContent {
        drawContent()
        val radius=minOf(6.dp.toPx(),size.height*.15f)
        val at=Offset(size.width-14.dp.toPx(),size.height*.5f)
        run {
            drawCircle(style.frame,radius,at)
            drawCircle(style.face,radius*.64f,at)
        }
    }
}

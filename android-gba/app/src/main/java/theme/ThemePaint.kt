package com.jdjy.theme

import android.graphics.BitmapFactory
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
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import kotlin.math.roundToInt

private val silver=Color(0xffdce3f5)
private val crimson=Color(0xffbe2145)
private val violet=Color(0xff483094)
private val gold=Color(0xffefc473)

@Composable
internal fun themeArt(style:ResolvedTheme):ImageBitmap? {
    val path=style.wallpaper ?: return null
    val assets=LocalContext.current.assets
    val config=LocalConfiguration.current
    val target=with(LocalDensity.current) { maxOf(config.screenWidthDp,config.screenHeightDp).dp.roundToPx() }
    val sample=if(target<=840) 2 else 1
    val image by produceState<ImageBitmap?>(null,path,sample) {
        value=null
        value=withContext(Dispatchers.IO) {
            runCatching {
                assets.open(path).use { input ->
                    BitmapFactory.decodeStream(input,null,BitmapFactory.Options().apply { inSampleSize=sample })?.asImageBitmap()
                }
            }.getOrNull()
        }
    }
    return image
}

internal val LocalArt=staticCompositionLocalOf<ImageBitmap?> { null }

@Composable internal fun Modifier.themeBackground(style:ResolvedTheme=palette,poster:Boolean=false):Modifier {
    val image=LocalArt.current
    return background(style.canvas).drawBehind {
        val pic=image ?: return@drawBehind
        if (size.minDimension<=0) return@drawBehind
        val ratio=minOf(pic.width/size.width,pic.height/size.height)
        val w=(size.width*ratio).roundToInt().coerceIn(1,pic.width)
        val h=(size.height*ratio).roundToInt().coerceIn(1,pic.height)
        drawImage(pic,IntOffset(((pic.width-w)*style.anchor).roundToInt(),(pic.height-h)/2),IntSize(w,h),
            IntOffset.Zero,IntSize(size.width.roundToInt(),size.height.roundToInt()),alpha=if(poster) 1f else style.opacity)
    }
}

internal fun DrawScope.gem(at:Offset,r:Float) {
    drawCircle(Color(0xff211a4a),r,at)
    drawCircle(gold,.91f*r,at)
    drawCircle(Brush.radialGradient(listOf(Color.White,Color(0xff4af2ff),Color(0xff0650b7)),
        at-Offset(r*.22f,r*.22f),r),r*.73f,at)
}

internal fun DrawScope.wings(at:Offset,u:Float) {
    for (side in listOf(-1,1)) {
        fun band(c:Color,dy:Float,width:Float) {
            drawLine(c,at+Offset(side*u*.3f,dy*u),at+Offset(side*u*3.6f,(dy-1.25f)*u),width*u)
        }
        band(violet,.28f,.55f)
        band(crimson,.02f,.42f)
        band(silver,-.25f,.36f)
        band(gold,-.52f,.16f)
    }
    gem(at,u*.84f)
}

@Composable internal fun ThemeEmblem(side:Int) {
    val style=palette
    Canvas(Modifier.size(side.dp)) {
        val u=size.minDimension/8
        if(style.finish=="prism") wings(center+Offset(0f,.45f*u),u)
        else {
            drawCircle(style.frame,u*3.8f)
            drawCircle(style.trim,u*3.35f)
            drawCircle(style.frame,u*3f)
            drawLine(style.face,center-Offset(1.8f*u,0f),center+Offset(1.8f*u,0f),u)
            drawLine(style.face,center-Offset(0f,1.8f*u),center+Offset(0f,1.8f*u),u)
        }
    }
}

@Composable internal fun Modifier.themeSurface(style:ResolvedTheme,fill:Color,pressed:Boolean=false):Modifier {
    if(style.finish=="flat") return background(fill)
    val images=LocalArtwork.current
    val frame=images[if(pressed || fill==style.primary || fill==style.key)"frame_active" else "frame_panel"]
    if(frame!=null) return background(Brush.verticalGradient(listOf(lerp(fill,Color.White,.18f),fill,lerp(fill,Color.Black,.13f)))).trimArt(frame,large=images["frame_card"])
    return drawWithCache {
        val sheen=Brush.verticalGradient(listOf(lerp(fill,Color.White,if(pressed) .03f else .16f),fill,
            lerp(fill,Color.Black,if(pressed) .18f else .07f)))
        val u=1.dp.toPx()
        onDrawBehind {
            drawRect(sheen)
            drawLine(Color.White.copy(.45f),Offset(0f,u),Offset(size.width,u),u)
            if(style.finish=="metal") {
                drawLine(Color.Black.copy(.20f),Offset(0f,size.height-u),Offset(size.width,size.height-u),u)
                drawLine(Color.White.copy(.42f),Offset(u,0f),Offset(u,size.height),u)
            }
            if (style.finish=="prism") {
                val dx=minOf(size.height*.22f,10*u)
                for(i in 0..2) {
                    val x=size.width-(i+1)*2.7f*u
                    drawLine(when(i){0->crimson;1->silver;else->gold},Offset(x,size.height-dx),
                        Offset(x-dx*.65f,size.height),2.4f*u)
                }
            }
        }
    }
}

@Composable internal fun Modifier.themeShell(style:ResolvedTheme):Modifier {
    val timer=LocalArtwork.current["timer"]
    if(style.finish=="flat") return this
    return drawWithCache {
        val metal=style.finish=="metal"
        val body=Brush.linearGradient(if(metal) listOf(lerp(style.shell,Color.Black,.23f),style.shell,
            lerp(style.shell,Color.White,.2f),style.shell) else listOf(style.frame,style.shell,style.frame))
        val step=3.dp.toPx()
        onDrawBehind {
            drawRect(body)
            if(metal) {
                var y=0f
                while(y<size.height) { drawLine(Color.White.copy(.08f),Offset(0f,y),Offset(size.width,y)); y+=step }
            } else {
                val portrait=size.height>size.width
                val u=size.minDimension*(if(portrait) .031f else .045f)
                val axis=size.height*(if(portrait) .465f else .5f)
                for (side in listOf(-1,1)) {
                    val start=Offset(if(side==1)0f else size.width,axis-size.minDimension*.145f)
                    val end=Offset(center.x,axis)
                    drawLine(crimson,start,end,u*2)
                    drawLine(silver,start-Offset(0f,u),end-Offset(0f,u),u*.7f)
                    drawLine(gold,start-Offset(0f,u*1.6f),end-Offset(0f,u*1.6f),u*.26f)
                }
                if(timer==null) gem(Offset(center.x,axis),u*1.65f)
                else {
                    val r=(u*2.2f).toInt()
                    drawImage(timer,dstOffset=IntOffset(center.x.toInt()-r,axis.toInt()-r),dstSize=IntSize(2*r,2*r))
                }
            }
        }
    }
}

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
            if(style.finish!="flat") {
                rim(style.trim,d*.73f)
                rim(style.frame,d*.5f)
                if(style.finish=="prism") wings(Offset(center.x,size.height+d*.55f),d*.44f)
            }
        }
    }
}

internal fun DrawScope.keyDetail(style:ResolvedTheme,down:Boolean) {
    if(style.finish=="flat") return
    val u=size.minDimension
    val mid=Offset(center.x,center.y+(if(down) .02f else -.04f)*u)
    drawCircle(Brush.verticalGradient(listOf(Color.White.copy(if(down) .14f else .54f),Color.Transparent,
        Color.Black.copy(.22f))),u*.42f,mid)
    drawCircle(style.trim,u*.42f,mid,style=Stroke(u*.03f))
    if(style.finish=="prism") gem(mid+Offset(0f,u*.32f),u*.075f)
}

internal fun com.jdjy.overlay.OverlayProfile.allowsFrame() =
    mode!=com.jdjy.overlay.Mask.BEZEL && !(mode==com.jdjy.overlay.Mask.CUSTOM && (full || layer?.full==true))

internal fun Modifier.focusDetail(style:ResolvedTheme,active:Boolean):Modifier {
    if (!active || style.pixel) return this
    return drawWithContent {
        drawContent()
        val radius=minOf(6.dp.toPx(),size.height*.15f)
        val at=Offset(size.width-14.dp.toPx(),size.height*.5f)
        if(style.finish=="prism") gem(at,radius)
        else {
            drawCircle(style.frame,radius,at)
            drawCircle(style.face,radius*.64f,at)
        }
    }
}

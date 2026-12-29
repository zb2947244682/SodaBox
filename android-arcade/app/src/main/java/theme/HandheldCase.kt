package com.jdjy.theme

import android.graphics.Paint
import android.graphics.Typeface
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.drawWithCache
import androidx.compose.ui.geometry.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.graphics.drawscope.*
import androidx.compose.ui.unit.*

// Keep the static moulding in its own display list, independent of the emulator texture.
@Composable
internal fun HandheldCase(style: ResolvedTheme, screen: Rect, hinge: Float? = null,
                          touch: Rect? = null, joined: Boolean = false, badge: String = "SODA   ADVANCE") {
    val decal=orbitPrint()
    Canvas(Modifier.fillMaxSize().graphicsLayer {}) {
        drawCase(style, screen, hinge, touch, joined, badge, decal)
    }
}

internal fun DrawScope.drawCase(s: ResolvedTheme, screen: Rect, hinge: Float?,
                                 touch: Rect?, joined: Boolean, badge: String = "SODA   ADVANCE", decal:ImageBitmap?=null) {
    val w = size.width
    val h = size.height
    if (w <= 0 || h <= 0) return
    val u = minOf(w, h, 640.dp.toPx()) / 100f
    val dark = lerp(s.frame, Color.Black, .48f)
    val light = lerp(s.shell, Color.White, if (s.dark) .34f else .72f)
    val shade = lerp(s.shell, dark, .49f)
    val rim = .28f*u
    val ds = touch != null
    val landscape = !ds && h <= w
    val split = hinge?.takeIf { it in 4*u..h-4*u }

    fun round(x: Float, y: Float, width: Float, height: Float, radius: Float, color: Color) {
        if (width > 0 && height > 0)
            drawRoundRect(color, Offset(x,y), Size(width,height), CornerRadius(radius))
    }
    fun bevel(r: Rect, radius: Float, color: Color, thick: Float = rim) {
        drawRoundRect(color,r.topLeft,r.size,CornerRadius(radius),style = Stroke(thick))
    }
    fun screw(x: Float, y: Float) {
        val point = Offset(x,y)
        drawCircle(light.copy(.7f), 1.04f*u, point + Offset(0f,.24f*u))
        drawCircle(shade, 1.04f*u, point)
        drawCircle(s.shell, .72f*u, point)
        val slot = Offset(.42f*u,-.29f*u)
        drawLine(dark.copy(.65f),point-slot,point+slot,.23f*u)
    }
    fun led(x: Float, y: Float, color: Color) {
        val at = Offset(x,y)
        drawCircle(dark, 1.04f*u, at)
        drawCircle(color, .68f*u, at)
        drawCircle(Color.White.copy(.85f), .24f*u, at-Offset(.18f*u,.18f*u))
        drawCircle(Brush.radialGradient(listOf(color.copy(.4f),Color.Transparent),at,2.4f*u),2.4f*u,at)
    }
    fun speaker(x: Float, y: Float, columns: Int, rows: Int, pitch: Float) {
        for (i in 0 until columns) for (j in 0 until rows) {
            val p = Offset(x+(i-(columns-1)*.5f)*pitch, y+(j-(rows-1)*.5f)*pitch)
            val radius = pitch*.255f
            drawCircle(light.copy(.8f),radius,p+Offset(0f,radius*.65f))
            drawCircle(dark,radius,p)
        }
    }
    fun stamp(text: String, x: Float, y: Float, height: Float) {
        val paint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            typeface = Typeface.create("sans-serif", Typeface.BOLD_ITALIC)
            textSize = height
            letterSpacing = .1f
            textAlign = Paint.Align.CENTER
            color = light.toArgb()
        }
        drawContext.canvas.nativeCanvas.drawText(text,x,y-(paint.ascent()+paint.descent())/2,paint)
    }

    // Chamfered caps and mould line. The star print is clipped to each half of the case.
    drawRect(dark)
    fun plate(y: Float, bottom: Float) {
        val r = Rect(.55f*u,y+.6f*u,w-.55f*u,bottom-.65f*u)
        val radius = minOf(r.height*.21f, if (landscape) 12*u else 5*u)
        val face = r.deflate(1.15f*u)
        round(r.left,r.top,r.width,r.height,radius,shade)
        bevel(r,radius,light.copy(.58f))
        val material = Brush.linearGradient(listOf(lerp(s.shell,s.turbo,.24f),s.shell,
            lerp(s.shell,s.trim,.5f),lerp(s.shell,s.face,if(s.dark) .26f else .62f)),face.topLeft,face.bottomRight)
        drawRoundRect(material,face.topLeft,face.size,CornerRadius(radius*.8f))
        val mask=Path().apply { addRoundRect(RoundRect(face,CornerRadius(radius*.8f))) }
        clipPath(mask) {
            rotate(-22f,face.center) {
                for(i in 0..2) drawOval(if(i==1) s.key.copy(.45f) else Color.White.copy(.42f),
                    Offset(-w*.29f,face.top+face.height*.21f+i*2.8f*u),
                    Size(w*1.58f,face.height*.55f),style=Stroke(if(i==1) 2*u else .4f*u))
            }
            for(i in 1..58) {
                val point=Offset(w*((i*37)%101)/101f,face.top+face.height*((i*67)%103)/103f)
                if(i%3==0) spark(point,(1+i%5*.54f)*u,if(i%2==0) Color.White.copy(.84f) else s.face.copy(.72f))
                else drawCircle(Color.White.copy(.46f),.42f*u,point)
            }
            // Print on an exposed grip or below the hinge, behind all controls.
            val right=w-maxOf(screen.right,touch?.right ?: 0f)
            val grip=h<=w && right>14*u
            val lower=split!=null && face.top>split && h>w
            if(decal!=null && (grip || lower)) {
                val side=if(grip) minOf(right*.68f,23*u) else minOf(w*.23f,face.height*.28f)
                val x=if(grip) w-right*.58f else w*.50f
                val cy=when {
                    !grip -> face.top+side*.66f
                    ds && screen.center.y>h*.3f -> screen.center.y-7*u-side/2
                    ds -> screen.center.y+7*u+side/2
                    else -> h*.34f
                }
                val n=side.toInt().coerceAtLeast(1)
                if(cy-side/2>face.top && cy+side/2<face.bottom) drawImage(decal,dstOffset=IntOffset((x-side/2).toInt(),(cy-side/2).toInt()),
                    dstSize=IntSize(n,n),alpha=if(s.dark) .78f else 1f,filterQuality=FilterQuality.Medium)
            }
        }
        bevel(face,radius*.8f,light.copy(.78f))
        drawLine(Color.White.copy(.32f),Offset(radius+2*u,face.top+rim),
            Offset(w-radius-2*u,face.top+rim),rim)
    }
    if (split == null) plate(0f,h) else {
        plate(0f,split)
        plate(split,h)
        val rad = minOf(if (ds) 1.52f*u else 2.9f*u,split*.2f,(h-split)*.2f)
        round(0f,split-rad,w,rad*2,0f,dark)
        val hingePaint = Brush.verticalGradient(listOf(shade,light,s.shell,shade,dark),split-rad,split+rad)
        fun barrel(start: Float, end: Float) {
            val x = start*w+.32f*u
            val len = (end-start)*w-.64f*u
            drawRoundRect(hingePaint,Offset(x,split-rad),Size(len,2*rad),CornerRadius(.5f*u))
            for (at in listOf(x+1.25f*u,x+len-1.25f*u))
                drawLine(dark.copy(.5f),Offset(at,split-rad),Offset(at,split+rad),rim)
        }
        barrel(.008f,.19f)
        barrel(.19f,.81f)
        barrel(.81f,.992f)
        led(w*.9f,split,Color(0xff65ff9a))
        led(w*.9f+3.1f*u,split,s.face)
    }

    // LCD gaskets are behind the original frame artwork and never change the viewport.
    fun glass(rect: Rect, caption: String?) {
        val extra = if (caption == null) 0f else minOf(4.35f*u, ((split ?: h)-rect.bottom-6.1f*u).coerceAtLeast(0f))
        val d = if (ds) 1.85f*u else 3.15f*u
        val surround = Rect(rect.left-d,rect.top-d,rect.right+d,rect.bottom+d+extra)
        val radius = d*1.18f
        bevel(surround.inflate(.42f*u),radius,light.copy(.68f),.72f*u)
        drawRoundRect(dark,surround.topLeft,surround.size,CornerRadius(radius))
        bevel(surround,radius,shade)
        if (caption == null) return
        if (extra > 3.5f*u) {
            stamp(caption,rect.center.x,surround.bottom-extra*.55f,2.85f*u)
        } else if (landscape && rect.left >= 10*u) {
            // Full-height LCDs have only side rails. Leave the game pixels untouched.
            val center = Offset(rect.left-6.2f*u,h*.5f)
            rotate(-90f,center) {
                round(center.x-19*u,center.y-2.3f*u,38*u,4.6f*u,2*u,dark)
                stamp(caption,center.x,center.y,2.55f*u)
            }
        } else if (!landscape && rect.top > 9*u) {
            round(rect.center.x-20*u,rect.top-8.3f*u,40*u,4.7f*u,2*u,dark)
            stamp(caption,rect.center.x,rect.top-6*u,2.45f*u)
        }
    }
    if (touch == null) {
        if (landscape) {
            // Fluted grip on the left and the characteristic slanted grille on the right.
            for (i in 0..4) {
                val p = Offset(w*.888f,h*.725f+i*2.42f*u)
                val end = p+Offset(w*.065f,-3.2f*u)
                val shift = Offset(0f,.48f*u)
                drawLine(light,p+shift,end+shift,1.14f*u,StrokeCap.Round)
                drawLine(dark,p,end,1.14f*u,StrokeCap.Round)
                val x = w*.042f
                round(x,h*.76f+i*2.25f*u,w*.064f,1.08f*u,.55f*u,shade.copy(.68f))
            }
            led(w*.886f,h*.207f,Color(0xff68ff95))
            for (x in listOf(w*.018f,w*.982f)) screw(x,h*.2f)
        } else if (split != null) {
            val reach = minOf(w,h*.65f,520.dp.toPx())
            speaker(w*.5f,h-reach*.515f,5,6,1.85f*u)
            for (x in listOf(5.2f*u,w-5.2f*u)) {
                if (screen.top > 7*u) screw(x,4.6f*u)
                screw(x,h-4.6f*u)
            }
            round(w*.37f,h-3.5f*u,w*.26f,1.2f*u,.6f*u,shade)
        }
        val label = if (split != null && badge == "SODA   ADVANCE") "$badge SP" else badge
        glass(screen, label.takeIf { screen.width > 34*u })
    } else {
        if (screen.top > 8*u) {
            val lens = Offset(w*.5f,screen.top*.5f)
            drawCircle(light,1.55f*u,lens+Offset(0f,.22f*u))
            drawCircle(dark,1.55f*u,lens)
            drawCircle(s.trim.copy(.55f),.68f*u,lens)
            drawCircle(Color.White,.24f*u,lens-Offset(.24f*u,.24f*u))
        }
        val side = screen.right <= touch.left
        val outside = minOf(screen.left,w-(if (side) touch.right else screen.right))
        if (outside > 3.1f*u) {
            val cols = if (outside > 11*u) 4 else 2
            val pitch = minOf(1.58f*u,(outside-2.1f*u)/cols)
            for (x in listOf(outside*.5f,w-outside*.5f)) {
                speaker(x,screen.center.y,cols,6,pitch)
                if (outside > 9*u) screw(x,5*u)
            }
        }
        if (split != null && split > touch.bottom && h - split > 10*u) {
            // Bottom edge of the touch panel, above the lower controller bank.
            for (x in listOf(5*u,w-5*u)) screw(x,split-3.7f*u)
        }
        if (joined) glass(Rect(screen.topLeft,touch.bottomRight),null)
        else {
            glass(screen,null)
            glass(touch,null)
        }
    }
}

// Size the recess from the live key box so custom layouts never leave empty key outlines.
internal fun Modifier.keyWell(style: ResolvedTheme, mask: Int, enabled: Boolean): Modifier {
    if (!enabled || (mask != 240 && mask != 1 && mask != 2)) return this
    return drawWithCache {
        val r = size.minDimension * if (mask == 240) .50f else .535f
        val edge = minOf(2.dp.toPx(),r*.055f)
        val lip = lerp(style.shell,Color.White,.55f)
        val shade = lerp(style.shell,style.frame,.5f)
        val dish = Brush.verticalGradient(listOf(shade,style.shell),size.height*.5f-r,size.height*.5f+r)
        onDrawBehind {
            drawCircle(lip,r+edge,center+Offset(0f,edge))
            drawCircle(dish,r)
        }
    }
}

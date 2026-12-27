package com.jdjy.rapidgba

import com.jdjy.theme.*

import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.*
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.unit.dp

@Composable
internal fun MintBoot(finish:()->Unit) {
    LaunchedEffect(Unit) {
        kotlinx.coroutines.delay(1800)
        finish()
    }
    BoxWithConstraints(Modifier.fillMaxSize().background(palette.canvas).pointerInput(Unit) {
        awaitPointerEventScope { while(true) awaitPointerEvent().changes.forEach { it.consume() } }
    }) {
        if (palette.wallpaper==null) ArcadeImage("poster",Modifier.fillMaxSize())
        else Box(Modifier.fillMaxSize().themeBackground(poster=true))
        Box(Modifier.fillMaxSize().background(Brush.verticalGradient(
            0f to Color.Transparent,.68f to Color.Transparent,1f to Color(0xff070e29))))
        val compact=maxHeight<440.dp
        Column(Modifier.align(Alignment.BottomCenter).fillMaxWidth().fillMaxHeight(.19f)
            .windowInsetsPadding(WindowInsets.navigationBars),
            horizontalAlignment=Alignment.CenterHorizontally,verticalArrangement=Arrangement.Center) {
            if(!com.jdjy.theme.WordArt("汽水游戏厅",if(compact)28 else 46)) PixelText("汽水游戏厅",if(compact) 20 else 30,Color.White,strong=true)
            PixelText("v"+BuildConfig.VERSION_NAME,if(compact) 13 else 17,mint,strong=true,literal=true)
        }
    }
}

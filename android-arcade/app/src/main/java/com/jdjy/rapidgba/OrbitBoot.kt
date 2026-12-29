package com.jdjy.rapidgba

import androidx.compose.foundation.*
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.unit.dp
import com.jdjy.theme.*

@Composable
internal fun OrbitBoot(finish:()->Unit) {
    LaunchedEffect(Unit) {
        kotlinx.coroutines.delay(1400)
        finish()
    }
    BoxWithConstraints(Modifier.fillMaxSize().themeBackground().pointerInput(Unit) {
        awaitPointerEventScope { while(true) awaitPointerEvent().changes.forEach { it.consume() } }
    }.safeDrawingPadding(),contentAlignment=Alignment.Center) {
        val side=minOf(maxWidth*.8f,maxHeight*.56f,420.dp)
        val small=maxHeight<440.dp || maxWidth<330.dp
        Column(horizontalAlignment=Alignment.CenterHorizontally) {
            LocalArt.current?.let { Image(it,null,Modifier.size(side)) }
            PixelText("汽水游戏厅",if(small) 24 else 34,ink,strong=true)
            PixelText("✦   O R B I T   •   S O D A   ✦",if(small) 11 else 14,accent,strong=true,literal=true)
            Spacer(Modifier.height(8.dp))
            PixelText("v"+BuildConfig.VERSION_NAME,12,sub,literal=true)
        }
    }
}

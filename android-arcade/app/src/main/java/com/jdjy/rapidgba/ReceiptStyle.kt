package com.jdjy.updates

import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import com.jdjy.theme.themeSurface

internal val receiptShape @Composable get() = com.jdjy.rapidgba.square
@Composable internal fun Modifier.receiptSurface(colors: List<Color>) =
    themeSurface(com.jdjy.rapidgba.palette, colors.first())

@Composable internal fun ReceiptDialogGuard() = com.jdjy.controller.GuardTvDialog()

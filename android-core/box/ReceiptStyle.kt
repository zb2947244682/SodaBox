package com.jdjy.updates

import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.foundation.background
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.unit.dp

internal val receiptShape = RoundedCornerShape(12.dp)
internal fun Modifier.receiptSurface(colors: List<Color>) = background(Brush.linearGradient(colors))

// Only the arcade app routes TV controller input.
@Composable internal fun ReceiptDialogGuard() = Unit

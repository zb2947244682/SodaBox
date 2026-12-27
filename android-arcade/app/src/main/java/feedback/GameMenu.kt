package com.jdjy.feedback

import android.content.res.Configuration
import com.jdjy.rapidgba.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.unit.sp
import androidx.compose.foundation.layout.*
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.layout.Layout
import androidx.compose.ui.layout.layoutId
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.unit.Constraints
import androidx.compose.ui.unit.dp

private object Action
internal fun Modifier.gameAction() = layoutId(Action)

// Only adjacent buttons share a row. Headings, sliders and custom controls span the panel.
@Composable
internal fun GameGrid(modifier: Modifier = Modifier, content: @Composable () -> Unit) {
    val landscape = LocalConfiguration.current.orientation == Configuration.ORIENTATION_LANDSCAPE
    Layout(content, modifier.fillMaxWidth()) { children, bounds ->
        val width = bounds.maxWidth
        val gap = 8.dp.roundToPx().coerceAtMost(width / 3)
        val minimum = (28.dp + 136.dp * fontScale).roundToPx()
        val columns = if (landscape && width >= minimum * 3 + gap * 2) 3 else 2
        val cell = (width - gap * (columns - 1)) / columns
        val positions = mutableListOf<Triple<androidx.compose.ui.layout.Placeable, Int, Int>>()
        var y = 0
        var i = 0
        while (i < children.size) {
            val start = i
            val action = children[i].layoutId == Action
            i++
            if (action) while (i < children.size && i - start < columns && children[i].layoutId == Action) i++
            val full = !action || (i == start + 1 && (start == 0 || children[start - 1].layoutId != Action))
            var height = 0
            if (start > 0) y += gap
            for (j in start until i) {
                val p = children[j].measure(if (full) Constraints(maxWidth = width) else Constraints.fixedWidth(cell))
                positions.add(Triple(p, (j - start) * (cell + gap), y))
                height = maxOf(height, p.height)
            }
            y += height
        }
        layout(width, y.coerceIn(bounds.minHeight, bounds.maxHeight)) {
            positions.forEach { (p, x, top) -> p.placeRelative(x, top) }
        }
    }
}

@Composable
internal fun GameNavigation(resume: () -> Unit, library: () -> Unit, stacked: Boolean = false) {
    @Composable
    fun button(label:String, active:Boolean, modifier:Modifier, click:()->Unit) {
        Box(modifier.mintClick(if(active) palette.primary else palette.raised,action=click)
            .heightIn(min = 48.dp), contentAlignment = Alignment.Center) {
            PixelText(label,16,if(active) palette.onPrimary else palette.text,strong=true)
        }
    }
    @Composable
    fun actions(modifier: Modifier) {
        button("返回游戏库", false, modifier, library)
        button("继续游戏", true, modifier, resume)
    }
    if (stacked) Column(verticalArrangement = Arrangement.spacedBy(8.dp)) { actions(Modifier.fillMaxWidth()) }
    else Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.spacedBy(8.dp)) { actions(Modifier.weight(1f)) }
}

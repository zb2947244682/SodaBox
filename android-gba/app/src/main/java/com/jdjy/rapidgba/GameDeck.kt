package com.jdjy.rapidgba

import androidx.compose.ui.window.Popup
import androidx.compose.ui.window.PopupProperties
import androidx.compose.foundation.*
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.interaction.collectIsPressedAsState
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.*
import androidx.compose.runtime.*
import androidx.compose.ui.*
import androidx.compose.ui.geometry.*
import androidx.compose.ui.graphics.*
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.*
import java.util.concurrent.atomic.AtomicInteger
import kotlin.math.*

private data class KeyBox(
    val label: String,
    val x: Float,
    val y: Float,
    val w: Float,
    val h: Float,
    val mask: Int = 0,
)

private const val cornerInset = 5.4f
private const val innerInset = 12.5f
private const val cornerY = 86f

private const val directionSize = 35.65f
private const val faceSize = 13f
private const val rapidGap = 18.5f
private val buttonA = KeyBox("A", 94f, 50.5f, faceSize, faceSize, 1)
private val buttonB = KeyBox("B", 86.4f, 60f, faceSize, faceSize, 2)

private val deck =
    listOf(
        KeyBox("方向", 9f, 54f, directionSize, directionSize, 240),
        KeyBox("L", 9f, 8.5f, 30f, 13f, 512),
        KeyBox("R", 91f, 8.5f, 30f, 13f, 256),
        buttonA,
        buttonB,
        buttonA.copy(label = "A连发", y = buttonA.y - rapidGap, mask = 1024),
        buttonB.copy(label = "B连发", y = buttonB.y - rapidGap, mask = 2048),
        KeyBox("Select", 37.5f, 92.5f, 22f, 8f, 4),
        KeyBox("Start", 60f, 92.5f, 22f, 8f, 8),
        KeyBox("菜单", cornerInset, cornerY, 10f, 10f),
        KeyBox("横竖屏", innerInset, cornerY, 10f, 10f),
        KeyBox("滤镜", 100f - innerInset, cornerY, 10f, 10f),
        KeyBox("录制", 100f - cornerInset, cornerY, 10f, 10f),
        KeyBox("倍速", 4f, 28f, 13f, 11f),
        KeyBox("快存", 28.5f, 6f, 16f, 11.5f),
        KeyBox("快读", 70f, 6f, 16f, 11.5f),
        KeyBox("切换槽位", 49.25f, 6f, 11.5f, 11.5f),
    )

// Centers are percentages of the lower half. Sizes use the shorter side of that half.
private val compactDeck = listOf(
    KeyBox("方向",9f,54f,30f,30f,240),
    KeyBox("L",9f,9f,28f,12f,512),
    KeyBox("R",91f,9f,28f,12f,256),
    buttonA.copy(x=94.5f,y=44f,w=15f,h=15f),
    buttonB.copy(x=87.5f,y=61f,w=15f,h=15f),
    KeyBox("Select",9f,83f,23f,10f,4),
    KeyBox("Start",91f,80f,23f,10f,8),
    KeyBox("A连发",94.5f,25f,11f,12f,1024),
    KeyBox("B连发",87.5f,25f,11f,12f,2048),
    KeyBox("菜单",9f,94f,18f,10f),
    KeyBox("快存",32f,7f,16f,11.5f),
    KeyBox("快读",68f,7f,16f,11.5f),
    KeyBox("切换槽位",50f,7f,11.5f,11.5f),
    KeyBox("滤镜",15f,7f,14f,11.5f),
    KeyBox("录制",85f,7f,14f,11.5f),
    KeyBox("横竖屏",9f,26f,13f,12f),
    KeyBox("倍速",91f,93f,18f,10f),
)

private val foldingDeck = listOf(
    KeyBox("L", 16f, 12f, 25f, 11f, 512),
    KeyBox("快存", 40f, 12f, 18f, 11f),
    KeyBox("快读", 60f, 12f, 18f, 11f),
    KeyBox("切换槽位", 50f, 25f, 12f, 12f),
    KeyBox("R", 84f, 12f, 25f, 11f, 256),
    KeyBox("方向", 24f, 44f, 40f, 40f, 240),
    KeyBox("A连发", 87f, 30f, 15f, 15f, 1024),
    KeyBox("B连发", 67f, 38f, 15f, 15f, 2048),
    KeyBox("A", 87f, 50f, 17f, 17f, 1),
    KeyBox("B", 67f, 58f, 17f, 17f, 2),
    KeyBox("Select", 36f, 72f, 20f, 8f, 4),
    KeyBox("Start", 64f, 72f, 20f, 8f, 8),
    KeyBox("菜单", 12f, 88f, 13f, 13f),
    KeyBox("横竖屏", 31f, 88f, 13f, 13f),
    KeyBox("倍速", 50f, 88f, 16f, 12f),
    KeyBox("滤镜", 69f, 88f, 13f, 13f),
    KeyBox("录制", 88f, 88f, 13f, 13f),
)

internal fun direction(x: Float, y: Float): Int {
    if (x * x + y * y < .025f) return 0
    val horizontal = if (abs(x) < abs(y) * .414f) 0 else if (x > 0) 16 else 32
    val vertical = if (abs(y) < abs(x) * .414f) 0 else if (y > 0) 128 else 64
    return horizontal or vertical
}

@Composable
internal fun GameDeck(
    keys: AtomicInteger,
    speed: Int,
    slot: Int,
    edit: Boolean,
    fit: Boolean,
    enabled: Boolean,
    paused: Boolean,
    recording: Boolean,
    recordedSeconds: Int,
    hideKeys: Boolean = false,
    autoHide: Boolean = false,
    flat: Boolean = false,
    stretch: Boolean = false,
    zoom: Int = 0,
    portrait: Boolean = false,
    stripHint: String = "",
    dockBottom: Float = 0f,
    feedback: com.jdjy.feedback.GbaFeedback? = null,
    action: (String) -> Unit,
) {
    val ctx = LocalContext.current
    val hidden=LocalDeckOptions.current.hidden
    val pref = remember(portrait) {
        ctx.getSharedPreferences(if (portrait) "gameDeckPortrait" else "gameDeck", 0)
    }
    var compact by remember(pref) { mutableStateOf(pref.getBoolean("compact",pref.all.isEmpty())) }
    var selected by remember { mutableStateOf("方向") }
    var reset by remember(portrait) { mutableStateOf(false) }
    val changes = remember(portrait) { mutableStateMapOf<String, Float>() }
    fun storageKey(k: String) = when {
        compact && !portrait -> "mint.$k"
        k.startsWith("横竖屏") -> k.replaceFirst("横竖屏", "滤镜")
        k.startsWith("滤镜") -> k.replaceFirst("滤镜", "分享")
        else -> k
    }
    fun read(k: String, d: Float) = changes[storageKey(k)] ?: if (reset) d else {
        // Keep custom coordinates tied to the physical button slots.
        pref.getFloat(storageKey(k), d)
    }
    fun sizeKey(id: String) = if (id == "方向") "方向.size" else id
    fun keySize(id: String): Float {
        // Existing custom percentages were relative to a 31-unit D-pad.
        val default = if (id == "方向" && !reset && pref.contains(id))
            pref.getFloat(id, 100f) * 31f / directionSize
        else 100f
        return read(sizeKey(id), default)
    }
    var bottom by remember { mutableStateOf(false) }
    val monitor = autoHide && !hideKeys && enabled && !paused && !edit
    var idle by remember(monitor) { mutableStateOf(false) }
    var pressed by remember(monitor) { mutableStateOf(false) }
    var releases by remember { mutableIntStateOf(0) }
    LaunchedEffect(monitor, pressed, releases) {
        if (monitor && !pressed) {
            kotlinx.coroutines.delay(60_000)
            if (!pressed) idle = true
        }
    }
    // Observe before child controls consume events. Wait for the last finger to
    // lift before restoring the controls, so the wake gesture cannot hit a key.
    val touches = if (!monitor) Modifier else Modifier.pointerInput(monitor) {
        awaitPointerEventScope {
            while (true) {
                val event = awaitPointerEvent(androidx.compose.ui.input.pointer.PointerEventPass.Initial)
                val held = event.changes.any { it.pressed }
                if (pressed && !held) {
                    releases++
                    idle = false
                }
                pressed = held
            }
        }
    }
    BoxWithConstraints(Modifier.fillMaxSize().then(touches)) {
        val lcd = lcdBounds(constraints.maxWidth, constraints.maxHeight, fit, stretch, zoom)
        val width = constraints.maxWidth.toFloat()
        val height = constraints.maxHeight.toFloat()
        if (width <= 0 || height <= 0) return@BoxWithConstraints
        val folding = height > width
        val hinge = if (folding) hingeY(constraints.maxWidth, constraints.maxHeight) else 0f
        val deckTop = max(hinge, dockBottom)
        val density = androidx.compose.ui.platform.LocalDensity.current
        val natural = if (folding) min(width, height - deckTop) / 100 else min(width / 200, height / 100)
        // Keep the thumb reach comparable to a phone on large displays.
        val base = min(natural, 5.2f * density.density)
        val showTimer = recording && !edit
        if (showTimer || stripHint.isNotEmpty()) {
            val unit = min(width, hinge) / 100f
            val stripTop = lcd.bottom + bezelBelowLcd * unit
            val stripBottom = hinge - hingeRadius * unit
            val timerWidth = if (folding) min(width * .30f, (stripBottom - stripTop).coerceAtLeast(0f) * 3f)
                else min(25f * base, lcd.width * .19f)
            val timerHeight = timerWidth * .26f
            val centerY = if (folding) (stripTop + stripBottom) / 2 else lcd.top + lcd.height * .06f
            // PixelCopy captures the activity window only. Keep the timer in its own window.
            Popup(
                alignment = Alignment.TopCenter,
                offset = IntOffset(0, (centerY - timerHeight / 2).roundToInt()),
                properties = PopupProperties(focusable = false, dismissOnClickOutside = false),
            ) {
                val barHeight = with(density) { timerHeight.toDp() }
                Row(horizontalArrangement = Arrangement.spacedBy(with(density) { (width * .02f).toDp() })) {
                    if (showTimer) RecordingTimer(
                        recordedSeconds, Modifier.size(with(density) { timerWidth.toDp() }, barHeight),
                    )
                    if (stripHint.isNotEmpty()) StripHint(
                        stripHint, Modifier.size(with(density) { (width * (if (showTimer) .60f else .86f)).toDp() }, barHeight),
                    )
                }
            }
        }
        var selectedTransparency = 0f
        (if (folding) foldingDeck else if (compact) compactDeck else deck).forEach { b ->
            val id = b.label
            if (!edit && (hideKeys || id in hidden)) return@forEach
            if (idle && !edit && id != "菜单" && id != "滤镜" && id != "录制") return@forEach
            val scale = keySize(id) * base / 100
            // Preserve the 3:2 display. Fit the standard controls into narrow side rails
            // when possible, without shrinking touch targets on squarer tablets.
            val rail = lcd.left.toFloat()
            val side = compact && !folding && rail >= 24 * base
            val w = if(side && b.mask !in 1..2) min(b.w,rail/base - 4)*scale else b.w * scale
            val h = if(side && b.mask == 240) w else b.h * scale
            // Use the side rails when they can fit a full key. Never move a custom binding.
            val gap = base * 1.25f
            val home = b.x * width / 100 - w / 2
            // LCD controls are anchored inside the LCD instead of the side rails.
            val onScreen = !folding && when(id) {
                "切换槽位", "快存", "快读" -> true
                "滤镜", "录制" -> compact
                "Select", "Start" -> !compact
                else -> false
            }
            val defaultY = when {
                folding -> (hinge + (height - hinge) * b.y / 100) * 100 / height
                onScreen -> (lcd.top + lcd.height * b.y / 100) * 100 / height
                else -> b.y
            }
            val defaultX =
                when {
                    folding -> home
                    onScreen -> lcd.left + lcd.width * b.x / 100 - w / 2
                    side && b.mask == 1024 -> width-rail*.25f-w/2
                    side && b.mask == 2048 -> width-rail*.75f-w/2
                    compact && b.mask >= 1024 -> home
                    side && b.mask == 1 -> width-w-1.5f*base
                    side && b.mask == 2 -> lcd.right+1.5f*base
                    side && b.x < 50 -> (rail-w)/2
                    side -> width-(rail+w)/2
                    compact && lcd.left >= w + 2*gap && b.x < 50 -> min(home,lcd.left-w-gap)
                    compact && lcd.left >= w + 2*gap -> max(home,lcd.right+gap)
                    b.mask in 1..2 || b.mask >= 1024 -> home
                    lcd.left < w + 2 * gap -> home
                    b.x < 50 -> min(home, lcd.left - w - gap)
                    else -> max(home, lcd.right + gap)
                }
            val x =
                (read(id + "x", (defaultX + w / 2) * 100 / width) * width / 100 - w / 2).coerceIn(
                    0f,
                    width - w,
                )
            // Saved positions always refer to the full lower shell, even when editing with the dock open.
            val ratio = (height - deckTop) / (height - hinge)
            val savedY = read(id + "y", defaultY) * height / 100
            val center = if (deckTop > hinge) deckTop + (savedY - hinge) * ratio else savedY
            val floorY = if (deckTop > hinge) deckTop else 0f
            val y = (center - h / 2).coerceIn(floorY, height - h)
            var held by remember { mutableIntStateOf(0) }
            val source = remember { MutableInteractionSource() }
            val pressing by source.collectIsPressedAsState()
            val overlap = x + w > lcd.left && x < lcd.right && y + h > lcd.top && y < lcd.bottom
            val defaultTransparency = when {
                flat -> if (overlap) 55f else 30f
                onScreen -> if(compact) 52f else 75f
                overlap -> 50f
                else -> 0f
            }
            val transparency = read("$id.transparency", defaultTransparency).coerceIn(0f, 100f)
            if (id == selected) selectedTransparency = transparency
            val shape = RoundedCornerShape(if (id == "快存" || id == "快读") 22 else 50)
            val latest = rememberUpdatedState(Offset(x, y))
            val input =
                if (!enabled || (paused && !edit && id != "菜单")) Modifier
                else if (edit)
                    Modifier.clickable { selected = id }
                        .pointerInput(id, width, height, w, deckTop) {
                            detectDragGestures(onDragStart = { selected = id }) { c, d ->
                                c.consume()
                                val cur = latest.value + d
                                changes[storageKey(id + "x")] =
                                    (cur.x.coerceIn(0f, width - w) + w / 2) * 100 / width
                                val dragged = cur.y.coerceIn(floorY, height - h) + h / 2
                                changes[storageKey(id + "y")] = (hinge + (dragged - deckTop) / ratio) * 100 / height
                            }
                        }
                else if (b.mask == 0)
                    Modifier.clickable(interactionSource = source, indication = null) { feedback?.press(); action(id) }
                else
                    Modifier.pointerInput(id) {
                        try {
                            awaitPointerEventScope {
                                while (true) {
                                    val e = awaitPointerEvent()
                                    var value = 0
                                    for (p in e.changes) {
                                        if (p.pressed)
                                            value =
                                                value or
                                                    if (b.mask == 240)
                                                        direction(
                                                            p.position.x * 2 / size.width - 1,
                                                            p.position.y * 2 / size.height - 1,
                                                        )
                                                    else b.mask
                                        p.consume()
                                    }
                                    if ((value and held.inv()) != 0) feedback?.press()
                                    held = value
                                    keys.updateAndGet { (it and b.mask.inv()) or value }
                                }
                            }
                        } finally {
                            held = 0
                            keys.updateAndGet { it and b.mask.inv() }
                        }
                    }
            Box(
                Modifier.offset { IntOffset(x.roundToInt(), y.roundToInt()) }
                    .size(with(density) { w.toDp() }, with(density) { h.toDp() })
                    .then(
                        if (edit)
                            Modifier.border(
                                if (selected == id) 2.dp else 1.dp,
                                if (selected == id) Color(0xffffdb85) else Color.White.copy(.7f),
                                shape,
                            )
                        else Modifier
                    )
                    .semantics {
                        contentDescription = if (id == "录制" && recording) "停止录制" else id
                    }
                    .then(input)
                    .graphicsLayer {
                        val opacity = 1f - transparency / 100f
                        alpha = when {
                            edit -> max(.15f, opacity)
                            held != 0 || pressing -> min(1f, opacity + .30f)
                            else -> opacity
                        }
                    },
                contentAlignment = Alignment.Center,
            ) {
                val text = when (id) {
                    "录制" -> if (recording) "停止录制" else "录制"
                    "快存", "快读" -> "$id $slot"
                    "倍速" -> "$speed×"
                    else -> id
                }
                val down = held != 0 || pressing
                if (id == "切换槽位") com.jdjy.feedback.SlotButton(slot, down, flat)
                else if (flat) FlatControl(text, b.mask, held, down)
                else if (b.mask == 240) Rocker(held)
                else KeyCap(text, b.mask, down)
            }
        }
        if (edit) {
            val size = keySize(selected)
            val transparencyKey = "$selected.transparency"
            val current = selectedTransparency
            Row(
                Modifier.align(if (bottom) Alignment.BottomCenter else Alignment.TopCenter)
                    .padding(6.dp)
                    .background(panel, RoundedCornerShape(16.dp))
                    .border(1.dp, Color(0xffa89be1), RoundedCornerShape(16.dp))
                    .horizontalScroll(rememberScrollState())
                    .padding(7.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(6.dp),
            ) {
                if (!folding) ConsoleAction(if(compact) "切换经典布局" else "切换侧边布局") {
                    compact = !compact
                    selected = "方向"
                }
                val options=LocalDeckOptions.current
                ConsoleAction("辅助按键"){options.show(false)}
                Label(selected, 14, palette.highlight, true)
                ConsoleAction("−") { changes[storageKey(sizeKey(selected))] = max(if (selected == "方向") 50f else 60f, (ceil(size / 10) - 1) * 10) }
                Label("大小 ${size.roundToInt()}%", 14)
                ConsoleAction("＋") { changes[storageKey(sizeKey(selected))] = min(180f, (floor(size / 10) + 1) * 10) }
                ConsoleAction("−") { changes[storageKey(transparencyKey)] = max(0f, current - 5) }
                Label("透明度 ${current.toInt()}%", 14)
                ConsoleAction("＋") { changes[storageKey(transparencyKey)] = min(100f, current + 5) }
                ConsoleAction(if (bottom) "上移" else "下移") { bottom = !bottom }
                ConsoleAction("重置") {
                    changes.clear()
                    reset = true
                }
                ConsoleAction("完成", true) {
                    pref
                        .edit()
                        .apply {
                            if (reset) pref.all.keys.filter { it.startsWith("mint.") == (compact && !portrait) }.forEach { remove(it) }
                            putBoolean("compact",compact)
                            changes.forEach { (k, v) -> putFloat(k, v) }
                        }
                        .apply()
                    action("完成")
                }
            }
        }
    }
}

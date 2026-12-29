package com.falcon.launcher.controls

import android.content.Context
import android.graphics.Color
import com.falcon.launcher.GlfwKeys
import org.json.JSONArray
import org.json.JSONObject

/**
 * MJLauncher / MojoLauncher / PojavLauncher special negative keycodes.
 */
object SpecialKeycodes {
    const val KEY_NONE = 0
    const val SPECIAL_KEYBOARD = -1       // Toggle Android Soft Keyboard
    const val SPECIAL_TOGGLECTRL = -2     // Hide/Show all hideable controls
    const val SPECIAL_MOUSEPRI = -3       // Left mouse button (Attack / Break)
    const val SPECIAL_MOUSESEC = -4       // Right mouse button (Use / Place)
    const val SPECIAL_VIRTUALMOUSE = -5   // Toggle Virtual Mouse pointer
    const val SPECIAL_MOUSEMID = -6       // Middle mouse button (Pick Block)
    const val SPECIAL_SCROLLUP = -7       // Scroll wheel up
    const val SPECIAL_SCROLLDOWN = -8     // Scroll wheel down
    const val SPECIAL_MENU = -9           // Open Silk Quick Controls Menu
    const val SPECIAL_CHAT = -10          // Press T + Open Soft Keyboard

    data class Option(val code: Int, val name: String)

    val allOptions: List<Option> = listOf(
        Option(KEY_NONE, "None (Unbound)"),
        Option(SPECIAL_MOUSEPRI, "Primary Click (Left Mouse / Attack)"),
        Option(SPECIAL_MOUSESEC, "Secondary Click (Right Mouse / Use)"),
        Option(SPECIAL_MOUSEMID, "Middle Click (Pick Block)"),
        Option(SPECIAL_SCROLLUP, "Mouse Scroll Up"),
        Option(SPECIAL_SCROLLDOWN, "Mouse Scroll Down"),
        Option(SPECIAL_KEYBOARD, "Toggle Soft Keyboard"),
        Option(SPECIAL_CHAT, "Open Chat + Keyboard"),
        Option(SPECIAL_TOGGLECTRL, "Toggle Controls HUD (GUI)"),
        Option(SPECIAL_VIRTUALMOUSE, "Toggle Virtual Mouse"),
        Option(SPECIAL_MENU, "Silk Quick Controls Menu")
    )

    fun labelFor(code: Int): String = when (code) {
        KEY_NONE -> "None"
        SPECIAL_KEYBOARD -> "Keyboard"
        SPECIAL_TOGGLECTRL -> "Toggle HUD"
        SPECIAL_MOUSEPRI -> "PRI (Left Click)"
        SPECIAL_MOUSESEC -> "SEC (Right Click)"
        SPECIAL_VIRTUALMOUSE -> "Virtual Mouse"
        SPECIAL_MOUSEMID -> "Middle Click"
        SPECIAL_SCROLLUP -> "Scroll Up"
        SPECIAL_SCROLLDOWN -> "Scroll Down"
        SPECIAL_MENU -> "Quick Menu"
        SPECIAL_CHAT -> "Chat + KB"
        else -> GlfwKeys.bindableKeys.firstOrNull { it.code == code }?.name ?: "Key #$code"
    }
}

enum class DrawerOrientation(val id: String, val displayName: String) {
    UP("UP", "Expand Up"),
    DOWN("DOWN", "Expand Down"),
    LEFT("LEFT", "Expand Left"),
    RIGHT("RIGHT", "Expand Right"),
    FREE("FREE", "Free Position");

    companion object {
        fun fromId(raw: String?): DrawerOrientation =
            entries.firstOrNull { it.id.equals(raw?.trim(), ignoreCase = true) } ?: DOWN
    }
}

/**
 * Full 1:1 MJLauncher / MojoLauncher control button descriptor.
 * Coordinates use MJLauncher dynamicX / dynamicY expressions when present, or normalized xFrac/yFrac.
 */
data class MojoControlButton(
    val id: String = "btn_${System.nanoTime()}",
    val name: String = "KEY",
    val keycodes: List<Int> = listOf(GlfwKeys.KEY_SPACE, 0, 0, 0),
    val dynamicX: String = "",
    val dynamicY: String = "",
    val xFrac: Float = 0.5f,          // fallback center X (0..1) when dynamicX is empty
    val yFrac: Float = 0.5f,          // fallback center Y (0..1) when dynamicY is empty
    val widthDp: Float = 56f,
    val heightDp: Float = 56f,
    val widthFracH: Float = 0f,       // optional screen-height fraction (> 0 overrides widthDp for 1:1 Horizon/Goy fidelity)
    val heightFracH: Float = 0f,      // optional screen-height fraction (> 0 overrides heightDp for 1:1 Horizon/Goy fidelity)
    val opacity: Float = 1.0f,        // 0.05..1.0 per-button opacity multiplier
    val bgColor: Int = Color.argb(128, 18, 22, 34),
    val pressedBgColor: Int = 0,      // optional ARGB when pressed (0 = default highlight)
    val toggledBgColor: Int = 0,      // optional ARGB when toggled ON (0 = default highlight)
    val textColor: Int = Color.WHITE, // label ARGB color
    val strokeColor: Int = Color.argb(175, 255, 255, 255),
    val strokeWidthDp: Float = 1.5f,
    val cornerRadiusDp: Float = 12f,
    val isCircle: Boolean = false,    // true for circular/oval buttons (Horizon shape == 2)
    val isToggle: Boolean = false,
    val passThruEnabled: Boolean = false,
    val isSwipeable: Boolean = false,
    val isHideable: Boolean = true,
    val displayInGame: Boolean = true,
    val displayInMenu: Boolean = true,
    val outputText: String = ""       // FCL/Zalith macro text output (optional)
) {
    fun paddedKeycodes(): List<Int> {
        val list = keycodes.take(4).toMutableList()
        while (list.size < 4) list.add(0)
        return list
    }

    fun activeKeycodes(): List<Int> = keycodes.filter { it != 0 }

    fun resolveRectPx(screenW: Float, screenH: Float, density: Float, globalScale: Float): FloatArray {
        val w = if (widthFracH > 0f) {
            (widthFracH * screenH * globalScale).coerceAtLeast(18f * density)
        } else {
            (widthDp * density * globalScale).coerceAtLeast(24f * density)
        }
        val h = if (heightFracH > 0f) {
            (heightFracH * screenH * globalScale).coerceAtLeast(16f * density)
        } else {
            (heightDp * density * globalScale).coerceAtLeast(20f * density)
        }
        val fallbackLeft = xFrac * screenW - w * 0.5f
        val fallbackTop = yFrac * screenH - h * 0.5f
        val vars = ControlExpression.Vars(screenW, screenH, w, h, margin = 8f * density, preferredScale = globalScale)
        val left = if (dynamicX.isNotBlank()) ControlExpression.evaluate(dynamicX, vars, fallbackLeft) else fallbackLeft
        val top = if (dynamicY.isNotBlank()) ControlExpression.evaluate(dynamicY, vars, fallbackTop) else fallbackTop
        val clampedLeft = left.coerceIn(0f, (screenW - w).coerceAtLeast(0f))
        val clampedTop = top.coerceIn(0f, (screenH - h).coerceAtLeast(0f))
        return floatArrayOf(clampedLeft, clampedTop, clampedLeft + w, clampedTop + h)
    }

    fun toMojoJson(scaledAt: Float = 100f): JSONObject = JSONObject().apply {
        put("id", id)
        put("name", name)
        val kArr = JSONArray()
        paddedKeycodes().forEach { kArr.put(it) }
        put("keycodes", kArr)
        val dx = dynamicX.ifBlank { "${String.format(java.util.Locale.US, "%.4f", xFrac)} * \${screen_width} - \${width} / 2" }
        val dy = dynamicY.ifBlank { "${String.format(java.util.Locale.US, "%.4f", yFrac)} * \${screen_height} - \${height} / 2" }
        put("dynamicX", dx)
        put("dynamicY", dy)
        put("xFrac", xFrac.toDouble())
        put("yFrac", yFrac.toDouble())
        put("width", (widthDp * scaledAt / 100f).toDouble())
        put("height", (heightDp * scaledAt / 100f).toDouble())
        if (widthFracH > 0f) put("widthFracH", widthFracH.toDouble())
        if (heightFracH > 0f) put("heightFracH", heightFracH.toDouble())
        put("opacity", opacity.toDouble())
        put("bgColor", bgColor)
        if (pressedBgColor != 0) put("pressedBgColor", pressedBgColor)
        if (toggledBgColor != 0) put("toggledBgColor", toggledBgColor)
        if (textColor != Color.WHITE) put("textColor", textColor)
        put("strokeColor", strokeColor)
        put("strokeWidth", strokeWidthDp.toDouble())
        put("cornerRadius", cornerRadiusDp.toDouble())
        if (isCircle) put("isCircle", true)
        put("isToggle", isToggle)
        put("passThruEnabled", passThruEnabled)
        put("isSwipeable", isSwipeable)
        put("isHideable", isHideable)
        put("isDynamicBtn", false)
        put("displayInGame", displayInGame)
        put("displayInMenu", displayInMenu)
        if (outputText.isNotEmpty()) put("outputText", outputText)
    }
}

/**
 * MJLauncher collapsible button drawer (holds a parent trigger button + sub-buttons expanding in UP/DOWN/LEFT/RIGHT/FREE).
 */
data class MojoControlDrawer(
    val id: String = "drw_${System.nanoTime()}",
    val properties: MojoControlButton,
    val buttonProperties: List<MojoControlButton> = emptyList(),
    val orientation: DrawerOrientation = DrawerOrientation.DOWN
) {
    fun toMojoJson(scaledAt: Float = 100f): JSONObject = JSONObject().apply {
        put("id", id)
        put("properties", properties.toMojoJson(scaledAt))
        val arr = JSONArray()
        buttonProperties.forEach { arr.put(it.toMojoJson(scaledAt)) }
        put("buttonProperties", arr)
        put("orientation", orientation.id)
    }
}

/**
 * MJLauncher 8-way WASD thumbstick with optional forward sprint-lock and absolute/floating anchor.
 */
data class MojoControlJoystick(
    val id: String = "joy_${System.nanoTime()}",
    val name: String = "MOVE",
    val dynamicX: String = "",
    val dynamicY: String = "",
    val xFrac: Float = 0.145f,
    val yFrac: Float = 0.72f,
    val sizeDp: Float = 152f,
    val sizeFracH: Float = 0f,        // optional screen-height fraction (> 0 overrides sizeDp)
    val opacity: Float = 0.9f,
    val bgColor: Int = Color.argb(95, 18, 22, 34),
    val strokeColor: Int = Color.argb(165, 255, 255, 255),
    val strokeWidthDp: Float = 1.6f,
    val forwardLock: Boolean = true,
    val absolute: Boolean = true,
    val isHideable: Boolean = true,
    val displayInGame: Boolean = true,
    val displayInMenu: Boolean = false
) {
    fun resolveRectPx(screenW: Float, screenH: Float, density: Float, globalScale: Float): FloatArray {
        val sz = if (sizeFracH > 0f) {
            (sizeFracH * screenH * globalScale).coerceAtLeast(64f * density)
        } else {
            (sizeDp * density * globalScale).coerceAtLeast(80f * density)
        }
        val fallbackLeft = xFrac * screenW - sz * 0.5f
        val fallbackTop = yFrac * screenH - sz * 0.5f
        val vars = ControlExpression.Vars(screenW, screenH, sz, sz, margin = 8f * density, preferredScale = globalScale)
        val left = if (dynamicX.isNotBlank()) ControlExpression.evaluate(dynamicX, vars, fallbackLeft) else fallbackLeft
        val top = if (dynamicY.isNotBlank()) ControlExpression.evaluate(dynamicY, vars, fallbackTop) else fallbackTop
        val clampedLeft = left.coerceIn(0f, (screenW - sz).coerceAtLeast(0f))
        val clampedTop = top.coerceIn(0f, (screenH - sz).coerceAtLeast(0f))
        return floatArrayOf(clampedLeft, clampedTop, clampedLeft + sz, clampedTop + sz)
    }

    fun toMojoJson(scaledAt: Float = 100f): JSONObject = JSONObject().apply {
        put("id", id)
        put("name", name)
        val dx = dynamicX.ifBlank { "${String.format(java.util.Locale.US, "%.4f", xFrac)} * \${screen_width} - \${width} / 2" }
        val dy = dynamicY.ifBlank { "${String.format(java.util.Locale.US, "%.4f", yFrac)} * \${screen_height} - \${height} / 2" }
        put("dynamicX", dx)
        put("dynamicY", dy)
        put("xFrac", xFrac.toDouble())
        put("yFrac", yFrac.toDouble())
        put("width", (sizeDp * scaledAt / 100f).toDouble())
        put("height", (sizeDp * scaledAt / 100f).toDouble())
        if (sizeFracH > 0f) put("sizeFracH", sizeFracH.toDouble())
        put("opacity", opacity.toDouble())
        put("bgColor", bgColor)
        put("strokeColor", strokeColor)
        put("strokeWidth", strokeWidthDp.toDouble())
        put("forwardLock", forwardLock)
        put("absolute", absolute)
        put("isHideable", isHideable)
        put("displayInGame", displayInGame)
        put("displayInMenu", displayInMenu)
    }
}

/**
 * Complete MJLauncher v8 compatible touch layout document.
 */
data class MojoControlLayout(
    val version: Int = 8,
    val scaledAt: Float = 100f,
    val name: String = "Default (MJLauncher)",
    val sourceFormat: String = "MJLauncher / MojoLauncher v8",
    val showHotbarStrip: Boolean = true,
    val buttons: List<MojoControlButton> = emptyList(),
    val drawers: List<MojoControlDrawer> = emptyList(),
    val joysticks: List<MojoControlJoystick> = emptyList()
) {
    fun toMojoJson(): JSONObject = JSONObject().apply {
        put("version", version)
        put("scaledAt", scaledAt.toDouble())
        put("silkName", name)
        put("silkSourceFormat", sourceFormat)
        put("showHotbarStrip", showHotbarStrip)
        val bArr = JSONArray()
        buttons.forEach { bArr.put(it.toMojoJson(scaledAt)) }
        put("mControlDataList", bArr)
        val dArr = JSONArray()
        drawers.forEach { dArr.put(it.toMojoJson(scaledAt)) }
        put("mDrawerDataList", dArr)
        val jArr = JSONArray()
        joysticks.forEach { jArr.put(it.toMojoJson(scaledAt)) }
        put("mJoystickDataList", jArr)
    }
}

/**
 * Backward-compatible facade for existing GameActivity / LauncherActivity call sites.
 */
object TouchLayoutConfig {
    fun load(context: Context): MojoControlLayout = ControlLayoutManager.loadActive(context)
    fun save(context: Context, layout: MojoControlLayout) = ControlLayoutManager.saveActive(context, layout)
    fun reset(context: Context): MojoControlLayout = ControlLayoutManager.resetActiveToDefault(context)
}

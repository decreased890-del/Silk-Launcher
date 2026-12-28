package com.falcon.launcher.controls

import android.content.Context
import com.falcon.launcher.GlfwKeys
import com.falcon.launcher.NativeBridge
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

enum class ControlAction(val id: String, val displayName: String) {
    KEY("key", "Keyboard Key"),
    MOUSE_BUTTON("mouse", "Mouse Button"),
    OPEN_KEYBOARD("keyboard", "Toggle Soft Keyboard"),
    TOGGLE_MOUSE_MODE("mouse_mode", "Toggle Virtual Mouse"),
    OPEN_MENU("menu", "Controls Quick Menu"),
    CHAT_AND_KEYBOARD("chat", "Open Chat + Keyboard"),
    SCROLL_UP("scroll_up", "Scroll Wheel Up"),
    SCROLL_DOWN("scroll_down", "Scroll Wheel Down");

    companion object {
        fun fromId(id: String): ControlAction = entries.firstOrNull { it.id == id } ?: KEY
    }
}

enum class ControlShape(val id: String, val displayName: String) {
    ROUNDED("rounded", "Rounded Box"),
    CIRCLE("circle", "Circle"),
    PILL("pill", "Pill");

    companion object {
        fun fromId(id: String): ControlShape = entries.firstOrNull { it.id == id } ?: ROUNDED
    }
}

enum class ControlVisibility(val id: String, val displayName: String) {
    ALWAYS("always", "Always Visible"),
    IN_GAME("in_game", "In-Game Only"),
    IN_MENU("in_menu", "Menus / Inventory Only");

    companion object {
        fun fromId(id: String): ControlVisibility = entries.firstOrNull { it.id == id } ?: ALWAYS
    }
}

data class TouchButtonConfig(
    val id: String,
    val label: String,
    val xFrac: Float,      // center X as fraction of screen width (0..1)
    val yFrac: Float,      // center Y as fraction of screen height (0..1)
    val widthDp: Float,
    val heightDp: Float,
    val shape: ControlShape = ControlShape.ROUNDED,
    val action: ControlAction = ControlAction.KEY,
    val code: Int = GlfwKeys.KEY_SPACE,
    val toggleable: Boolean = false,
    val visibility: ControlVisibility = ControlVisibility.IN_GAME,
    val passThroughLook: Boolean = false
) {
    fun toJson(): JSONObject = JSONObject().apply {
        put("id", id)
        put("label", label)
        put("xFrac", xFrac.toDouble())
        put("yFrac", yFrac.toDouble())
        put("widthDp", widthDp.toDouble())
        put("heightDp", heightDp.toDouble())
        put("shape", shape.id)
        put("action", action.id)
        put("code", code)
        put("toggleable", toggleable)
        put("visibility", visibility.id)
        put("passThroughLook", passThroughLook)
    }

    companion object {
        fun fromJson(obj: JSONObject): TouchButtonConfig = TouchButtonConfig(
            id = obj.optString("id", "btn_${System.nanoTime()}"),
            label = obj.optString("label", "KEY"),
            xFrac = obj.optDouble("xFrac", 0.5).toFloat().coerceIn(0.03f, 0.97f),
            yFrac = obj.optDouble("yFrac", 0.5).toFloat().coerceIn(0.04f, 0.96f),
            widthDp = obj.optDouble("widthDp", 56.0).toFloat().coerceIn(32f, 160f),
            heightDp = obj.optDouble("heightDp", 56.0).toFloat().coerceIn(28f, 160f),
            shape = ControlShape.fromId(obj.optString("shape", "rounded")),
            action = ControlAction.fromId(obj.optString("action", "key")),
            code = obj.optInt("code", GlfwKeys.KEY_SPACE),
            toggleable = obj.optBoolean("toggleable", false),
            visibility = ControlVisibility.fromId(obj.optString("visibility", "in_game")),
            passThroughLook = obj.optBoolean("passThroughLook", false)
        )
    }
}

data class TouchLayoutConfig(
    val presetName: String = "Default (Pojav / FCL)",
    val useJoystick: Boolean = false,
    val movePadXFrac: Float = 0.145f,
    val movePadYFrac: Float = 0.72f,
    val movePadSizeDp: Float = 164f,
    val showHotbarStrip: Boolean = true,
    val buttons: List<TouchButtonConfig> = defaultButtons()
) {
    fun toJson(): JSONObject = JSONObject().apply {
        put("presetName", presetName)
        put("useJoystick", useJoystick)
        put("movePadXFrac", movePadXFrac.toDouble())
        put("movePadYFrac", movePadYFrac.toDouble())
        put("movePadSizeDp", movePadSizeDp.toDouble())
        put("showHotbarStrip", showHotbarStrip)
        val arr = JSONArray()
        buttons.forEach { arr.put(it.toJson()) }
        put("buttons", arr)
    }

    companion object {
        private const val FILE_NAME = "touch_controls.json"

        fun defaultButtons(): List<TouchButtonConfig> = listOf(
            // ---- Top utility bar (compact semi-transparent pills) ----
            TouchButtonConfig("esc", "ESC", 0.055f, 0.075f, 52f, 32f, ControlShape.PILL, ControlAction.KEY, GlfwKeys.KEY_ESCAPE, false, ControlVisibility.ALWAYS),
            TouchButtonConfig("chat", "CHAT", 0.135f, 0.075f, 56f, 32f, ControlShape.PILL, ControlAction.CHAT_AND_KEYBOARD, GlfwKeys.KEY_T, false, ControlVisibility.IN_GAME),
            TouchButtonConfig("tab", "TAB", 0.215f, 0.075f, 52f, 32f, ControlShape.PILL, ControlAction.KEY, GlfwKeys.KEY_TAB, false, ControlVisibility.IN_GAME),
            TouchButtonConfig("f3", "F3", 0.285f, 0.075f, 44f, 32f, ControlShape.PILL, ControlAction.KEY, GlfwKeys.KEY_F3, false, ControlVisibility.IN_GAME),
            TouchButtonConfig("f5", "F5", 0.350f, 0.075f, 44f, 32f, ControlShape.PILL, ControlAction.KEY, GlfwKeys.KEY_F5, false, ControlVisibility.IN_GAME),

            TouchButtonConfig("kb", "KB", 0.765f, 0.075f, 46f, 32f, ControlShape.PILL, ControlAction.OPEN_KEYBOARD, 0, false, ControlVisibility.ALWAYS),
            TouchButtonConfig("mouse", "MOUSE", 0.850f, 0.075f, 64f, 32f, ControlShape.PILL, ControlAction.TOGGLE_MOUSE_MODE, 0, false, ControlVisibility.ALWAYS),
            TouchButtonConfig("menu", "⚙", 0.945f, 0.075f, 44f, 32f, ControlShape.PILL, ControlAction.OPEN_MENU, 0, false, ControlVisibility.ALWAYS),

            // ---- Left side movement modifiers ----
            TouchButtonConfig("sprint", "SPRINT", 0.062f, 0.44f, 62f, 38f, ControlShape.ROUNDED, ControlAction.KEY, GlfwKeys.KEY_LEFT_CONTROL, true, ControlVisibility.IN_GAME),
            TouchButtonConfig("sneak", "SNEAK", 0.245f, 0.86f, 60f, 42f, ControlShape.ROUNDED, ControlAction.KEY, GlfwKeys.KEY_LEFT_SHIFT, true, ControlVisibility.IN_GAME),

            // ---- Right side primary action cluster (Pojav / FCL layout with pass-through look!) ----
            TouchButtonConfig("attack", "PRI", 0.825f, 0.52f, 64f, 64f, ControlShape.CIRCLE, ControlAction.MOUSE_BUTTON, GlfwKeys.MOUSE_BUTTON_LEFT, false, ControlVisibility.IN_GAME, passThroughLook = true),
            TouchButtonConfig("use", "SEC", 0.925f, 0.43f, 64f, 64f, ControlShape.CIRCLE, ControlAction.MOUSE_BUTTON, GlfwKeys.MOUSE_BUTTON_RIGHT, false, ControlVisibility.IN_GAME, passThroughLook = true),
            TouchButtonConfig("jump", "JUMP", 0.905f, 0.74f, 74f, 74f, ControlShape.CIRCLE, ControlAction.KEY, GlfwKeys.KEY_SPACE, false, ControlVisibility.IN_GAME, passThroughLook = true),

            // ---- Secondary right-side gameplay buttons ----
            TouchButtonConfig("inv", "INV", 0.790f, 0.84f, 54f, 44f, ControlShape.ROUNDED, ControlAction.KEY, GlfwKeys.KEY_E, false, ControlVisibility.ALWAYS),
            TouchButtonConfig("drop", "Q", 0.720f, 0.68f, 44f, 44f, ControlShape.ROUNDED, ControlAction.KEY, GlfwKeys.KEY_Q, false, ControlVisibility.IN_GAME),
            TouchButtonConfig("swap", "F", 0.720f, 0.53f, 44f, 44f, ControlShape.ROUNDED, ControlAction.KEY, GlfwKeys.KEY_F, false, ControlVisibility.IN_GAME),

            // ---- Menu / Inventory helpers (visible in GUI screens!) ----
            TouchButtonConfig("menu_pri", "L-CLK", 0.065f, 0.60f, 64f, 46f, ControlShape.ROUNDED, ControlAction.MOUSE_BUTTON, GlfwKeys.MOUSE_BUTTON_LEFT, false, ControlVisibility.IN_MENU),
            TouchButtonConfig("menu_sec", "R-CLK", 0.065f, 0.74f, 64f, 46f, ControlShape.ROUNDED, ControlAction.MOUSE_BUTTON, GlfwKeys.MOUSE_BUTTON_RIGHT, false, ControlVisibility.IN_MENU),
            TouchButtonConfig("menu_shift", "SHIFT", 0.065f, 0.88f, 64f, 44f, ControlShape.ROUNDED, ControlAction.KEY, GlfwKeys.KEY_LEFT_SHIFT, true, ControlVisibility.IN_MENU),
            TouchButtonConfig("menu_scrup", "▲", 0.935f, 0.62f, 46f, 44f, ControlShape.ROUNDED, ControlAction.SCROLL_UP, 0, false, ControlVisibility.IN_MENU),
            TouchButtonConfig("menu_scrdn", "▼", 0.935f, 0.75f, 46f, 44f, ControlShape.ROUNDED, ControlAction.SCROLL_DOWN, 0, false, ControlVisibility.IN_MENU)
        )

        fun presetDefault(): TouchLayoutConfig = TouchLayoutConfig(
            presetName = "Default (Pojav / FCL)",
            useJoystick = false,
            buttons = defaultButtons()
        )

        fun presetJoystick(): TouchLayoutConfig = TouchLayoutConfig(
            presetName = "Modern Thumbstick",
            useJoystick = true,
            movePadXFrac = 0.145f,
            movePadYFrac = 0.73f,
            movePadSizeDp = 152f,
            buttons = defaultButtons()
        )

        fun presetPvpClaw(): TouchLayoutConfig = TouchLayoutConfig(
            presetName = "PvP 4-Finger Claw",
            useJoystick = true,
            movePadXFrac = 0.135f,
            movePadYFrac = 0.74f,
            movePadSizeDp = 148f,
            buttons = defaultButtons().map { btn ->
                when (btn.id) {
                    "attack" -> btn.copy(xFrac = 0.14f, yFrac = 0.25f, widthDp = 68f, heightDp = 68f)
                    "use" -> btn.copy(xFrac = 0.86f, yFrac = 0.26f, widthDp = 68f, heightDp = 68f)
                    "jump" -> btn.copy(xFrac = 0.90f, yFrac = 0.74f, widthDp = 78f, heightDp = 78f)
                    "sneak" -> btn.copy(xFrac = 0.81f, yFrac = 0.62f, widthDp = 58f, heightDp = 50f)
                    else -> btn
                }
            }
        )

        fun fromJson(raw: String?): TouchLayoutConfig {
            if (raw.isNullOrBlank()) return presetDefault()
            return try {
                val obj = JSONObject(raw)
                val arr = obj.optJSONArray("buttons")
                val list = mutableListOf<TouchButtonConfig>()
                if (arr != null) {
                    for (i in 0 until arr.length()) {
                        arr.optJSONObject(i)?.let { list.add(TouchButtonConfig.fromJson(it)) }
                    }
                }
                TouchLayoutConfig(
                    presetName = obj.optString("presetName", "Custom"),
                    useJoystick = obj.optBoolean("useJoystick", false),
                    movePadXFrac = obj.optDouble("movePadXFrac", 0.145).toFloat().coerceIn(0.06f, 0.94f),
                    movePadYFrac = obj.optDouble("movePadYFrac", 0.72).toFloat().coerceIn(0.15f, 0.92f),
                    movePadSizeDp = obj.optDouble("movePadSizeDp", 164.0).toFloat().coerceIn(110f, 240f),
                    showHotbarStrip = obj.optBoolean("showHotbarStrip", true),
                    buttons = if (list.isEmpty()) defaultButtons() else list
                )
            } catch (_: Throwable) {
                presetDefault()
            }
        }

        fun load(context: Context): TouchLayoutConfig {
            val file = File(NativeBridge.falconDataDir(context), FILE_NAME)
            if (!file.exists()) return presetDefault()
            return fromJson(runCatching { file.readText() }.getOrNull())
        }

        fun save(context: Context, config: TouchLayoutConfig) {
            val dir = NativeBridge.falconDataDir(context)
            val tmp = File(dir, "$FILE_NAME.tmp")
            val dst = File(dir, FILE_NAME)
            runCatching {
                tmp.writeText(config.toJson().toString(2))
                if (!tmp.renameTo(dst)) {
                    dst.writeText(config.toJson().toString(2))
                    tmp.delete()
                }
            }
        }

        fun reset(context: Context): TouchLayoutConfig {
            val def = presetDefault()
            save(context, def)
            return def
        }
    }
}

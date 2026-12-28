package com.falcon.launcher.controls

import android.graphics.Color
import com.falcon.launcher.GlfwKeys
import org.json.JSONArray
import org.json.JSONObject

/**
 * 100% Universal Multi-Launcher Control Layout Importer.
 *
 * Auto-detects and converts JSON control layouts from:
 *  - MJLauncher / MojoLauncher / PojavLauncher / Amethyst (v1 through v8)
 *  - Horizon / Goy / Controlify-Android (`custom_buttons` + `layouts` + `key.keyboard.*`)
 *  - Zalith Launcher v1 & Zalith Launcher 2 (ZL2: layers, styles, 0..10000 coords, GLFW_KEY_* names)
 *  - Fold Craft Launcher (FCL: viewGroups, buttonList/directionList, 0..1000 per-mille coords, ROCKER)
 *  - HMCL-PE / Boat / Quartz / Silk Legacy (touch_controls.json)
 */
object ControlFormatImporter {

    data class ImportResult(
        val layout: MojoControlLayout,
        val detectedFormat: String,
        val warnings: List<String> = emptyList()
    )

    private val glfwNameToCode: Map<String, Int> = buildMap {
        put("GLFW_KEY_SPACE", GlfwKeys.KEY_SPACE); put("KEY_SPACE", GlfwKeys.KEY_SPACE); put("SPACE", GlfwKeys.KEY_SPACE)
        put("GLFW_KEY_ESCAPE", GlfwKeys.KEY_ESCAPE); put("KEY_ESCAPE", GlfwKeys.KEY_ESCAPE); put("ESC", GlfwKeys.KEY_ESCAPE)
        put("GLFW_KEY_ENTER", GlfwKeys.KEY_ENTER); put("KEY_ENTER", GlfwKeys.KEY_ENTER); put("ENTER", GlfwKeys.KEY_ENTER)
        put("GLFW_KEY_TAB", GlfwKeys.KEY_TAB); put("KEY_TAB", GlfwKeys.KEY_TAB); put("TAB", GlfwKeys.KEY_TAB)
        put("GLFW_KEY_BACKSPACE", GlfwKeys.KEY_BACKSPACE); put("BACKSPACE", GlfwKeys.KEY_BACKSPACE)
        put("GLFW_KEY_LEFT_SHIFT", GlfwKeys.KEY_LEFT_SHIFT); put("KEY_LEFT_SHIFT", GlfwKeys.KEY_LEFT_SHIFT); put("LSHIFT", GlfwKeys.KEY_LEFT_SHIFT); put("SHIFT", GlfwKeys.KEY_LEFT_SHIFT)
        put("GLFW_KEY_RIGHT_SHIFT", GlfwKeys.KEY_RIGHT_SHIFT); put("RSHIFT", GlfwKeys.KEY_RIGHT_SHIFT)
        put("GLFW_KEY_LEFT_CONTROL", GlfwKeys.KEY_LEFT_CONTROL); put("KEY_LEFT_CONTROL", GlfwKeys.KEY_LEFT_CONTROL); put("LCTRL", GlfwKeys.KEY_LEFT_CONTROL); put("CTRL", GlfwKeys.KEY_LEFT_CONTROL)
        put("GLFW_KEY_RIGHT_CONTROL", GlfwKeys.KEY_RIGHT_CONTROL); put("RCTRL", GlfwKeys.KEY_RIGHT_CONTROL)
        put("GLFW_KEY_LEFT_ALT", GlfwKeys.KEY_LEFT_ALT); put("LALT", GlfwKeys.KEY_LEFT_ALT); put("ALT", GlfwKeys.KEY_LEFT_ALT)
        put("GLFW_KEY_RIGHT_ALT", GlfwKeys.KEY_RIGHT_ALT); put("RALT", GlfwKeys.KEY_RIGHT_ALT)
        put("GLFW_KEY_UP", GlfwKeys.KEY_UP); put("UP", GlfwKeys.KEY_UP)
        put("GLFW_KEY_DOWN", GlfwKeys.KEY_DOWN); put("DOWN", GlfwKeys.KEY_DOWN)
        put("GLFW_KEY_LEFT", GlfwKeys.KEY_LEFT); put("LEFT", GlfwKeys.KEY_LEFT)
        put("GLFW_KEY_RIGHT", GlfwKeys.KEY_RIGHT); put("RIGHT", GlfwKeys.KEY_RIGHT)
        put("GLFW_KEY_GRAVE_ACCENT", GlfwKeys.KEY_GRAVE_ACCENT); put("GRAVE", GlfwKeys.KEY_GRAVE_ACCENT)
        put("GLFW_KEY_MINUS", GlfwKeys.KEY_MINUS); put("GLFW_KEY_EQUAL", GlfwKeys.KEY_EQUAL)
        put("GLFW_KEY_SLASH", GlfwKeys.KEY_SLASH); put("SLASH", GlfwKeys.KEY_SLASH)
        for (c in 'A'..'Z') {
            val code = GlfwKeys.KEY_A + (c - 'A')
            put("GLFW_KEY_$c", code); put("KEY_$c", code); put("$c", code)
        }
        for (d in '0'..'9') {
            val code = GlfwKeys.KEY_0 + (d - '0')
            put("GLFW_KEY_$d", code); put("KEY_$d", code); put("$d", code)
        }
        for (f in 1..12) {
            val code = GlfwKeys.KEY_F1 + (f - 1)
            put("GLFW_KEY_F$f", code); put("KEY_F$f", code); put("F$f", code)
        }
        // Mouse & Special event names (Zalith ZL2 / FCL / Pojav)
        put("GLFW_MOUSE_BUTTON_LEFT", SpecialKeycodes.SPECIAL_MOUSEPRI)
        put("GLFW_MOUSE_BUTTON_1", SpecialKeycodes.SPECIAL_MOUSEPRI)
        put("MOUSE_LEFT", SpecialKeycodes.SPECIAL_MOUSEPRI); put("PRI", SpecialKeycodes.SPECIAL_MOUSEPRI); put("ATTACK", SpecialKeycodes.SPECIAL_MOUSEPRI)
        put("GLFW_MOUSE_BUTTON_RIGHT", SpecialKeycodes.SPECIAL_MOUSESEC)
        put("GLFW_MOUSE_BUTTON_2", SpecialKeycodes.SPECIAL_MOUSESEC)
        put("MOUSE_RIGHT", SpecialKeycodes.SPECIAL_MOUSESEC); put("SEC", SpecialKeycodes.SPECIAL_MOUSESEC); put("USE", SpecialKeycodes.SPECIAL_MOUSESEC)
        put("GLFW_MOUSE_BUTTON_MIDDLE", SpecialKeycodes.SPECIAL_MOUSEMID)
        put("GLFW_MOUSE_BUTTON_3", SpecialKeycodes.SPECIAL_MOUSEMID)
        put("MOUSE_MIDDLE", SpecialKeycodes.SPECIAL_MOUSEMID); put("MID", SpecialKeycodes.SPECIAL_MOUSEMID)
        put("SCROLL_UP", SpecialKeycodes.SPECIAL_SCROLLUP); put("MOUSE_SCROLL_UP", SpecialKeycodes.SPECIAL_SCROLLUP)
        put("SCROLL_DOWN", SpecialKeycodes.SPECIAL_SCROLLDOWN); put("MOUSE_SCROLL_DOWN", SpecialKeycodes.SPECIAL_SCROLLDOWN)
        put("KEYBOARD", SpecialKeycodes.SPECIAL_KEYBOARD); put("SWITCH_IME", SpecialKeycodes.SPECIAL_KEYBOARD); put("OPEN_KEYBOARD", SpecialKeycodes.SPECIAL_KEYBOARD)
        put("TOGGLE_GUI", SpecialKeycodes.SPECIAL_TOGGLECTRL); put("TOGGLE_CONTROLS", SpecialKeycodes.SPECIAL_TOGGLECTRL); put("SWITCH_HIDE", SpecialKeycodes.SPECIAL_TOGGLECTRL)
        put("VIRTUAL_MOUSE", SpecialKeycodes.SPECIAL_VIRTUALMOUSE); put("SWITCH_MOUSE", SpecialKeycodes.SPECIAL_VIRTUALMOUSE); put("MOUSE_MODE", SpecialKeycodes.SPECIAL_VIRTUALMOUSE)
        put("MENU", SpecialKeycodes.SPECIAL_MENU); put("OPEN_MENU", SpecialKeycodes.SPECIAL_MENU)
        put("CHAT", SpecialKeycodes.SPECIAL_CHAT)

        // Minecraft translation key names & Horizon/Goy action strings (key.keyboard.*, key.mouse.*, action:horizon.*)
        put("KEY.KEYBOARD.SPACE", GlfwKeys.KEY_SPACE)
        put("KEY.KEYBOARD.ESCAPE", GlfwKeys.KEY_ESCAPE)
        put("KEY.KEYBOARD.ENTER", GlfwKeys.KEY_ENTER)
        put("KEY.KEYBOARD.TAB", GlfwKeys.KEY_TAB)
        put("KEY.KEYBOARD.BACKSPACE", GlfwKeys.KEY_BACKSPACE)
        put("KEY.KEYBOARD.LEFT.SHIFT", GlfwKeys.KEY_LEFT_SHIFT)
        put("KEY.KEYBOARD.RIGHT.SHIFT", GlfwKeys.KEY_RIGHT_SHIFT)
        put("KEY.KEYBOARD.LEFT.CONTROL", GlfwKeys.KEY_LEFT_CONTROL)
        put("KEY.KEYBOARD.RIGHT.CONTROL", GlfwKeys.KEY_RIGHT_CONTROL)
        put("KEY.KEYBOARD.LEFT.ALT", GlfwKeys.KEY_LEFT_ALT)
        put("KEY.KEYBOARD.RIGHT.ALT", GlfwKeys.KEY_RIGHT_ALT)
        put("KEY.KEYBOARD.UP", GlfwKeys.KEY_UP)
        put("KEY.KEYBOARD.DOWN", GlfwKeys.KEY_DOWN)
        put("KEY.KEYBOARD.LEFT", GlfwKeys.KEY_LEFT)
        put("KEY.KEYBOARD.RIGHT", GlfwKeys.KEY_RIGHT)
        put("KEY.KEYBOARD.GRAVE.ACCENT", GlfwKeys.KEY_GRAVE_ACCENT)
        put("KEY.KEYBOARD.MINUS", GlfwKeys.KEY_MINUS)
        put("KEY.KEYBOARD.EQUAL", GlfwKeys.KEY_EQUAL)
        put("KEY.KEYBOARD.SLASH", GlfwKeys.KEY_SLASH)
        put("KEY.KEYBOARD.UNKNOWN", 0)
        for (c in 'A'..'Z') {
            put("KEY.KEYBOARD.$c", GlfwKeys.KEY_A + (c - 'A'))
        }
        for (d in '0'..'9') {
            put("KEY.KEYBOARD.$d", GlfwKeys.KEY_0 + (d - '0'))
        }
        for (f in 1..12) {
            put("KEY.KEYBOARD.F$f", GlfwKeys.KEY_F1 + (f - 1))
        }
        put("KEY.MOUSE.LEFT", SpecialKeycodes.SPECIAL_MOUSEPRI)
        put("KEY.MOUSE.RIGHT", SpecialKeycodes.SPECIAL_MOUSESEC)
        put("KEY.MOUSE.MIDDLE", SpecialKeycodes.SPECIAL_MOUSEMID)
        put("KEY.MOUSE.4", SpecialKeycodes.SPECIAL_MOUSEPRI)
        put("KEY.MOUSE.5", SpecialKeycodes.SPECIAL_MOUSESEC)
        put("MOUSE.VIRTUAL.TOGGLE", SpecialKeycodes.SPECIAL_VIRTUALMOUSE)
        put("ACTION:HORIZON.TOGGLE_CONTROLS", SpecialKeycodes.SPECIAL_TOGGLECTRL)
        put("ACTION:HORIZON.TOGGLE_KEYBOARD", SpecialKeycodes.SPECIAL_KEYBOARD)
        put("ACTION:HORIZON.TOGGLE_VIRTUAL_MOUSE", SpecialKeycodes.SPECIAL_VIRTUALMOUSE)
        put("ACTION:HORIZON.OPEN_MENU", SpecialKeycodes.SPECIAL_MENU)
        put("ACTION:HORIZON.OPEN_CHAT", SpecialKeycodes.SPECIAL_CHAT)
        put("ACTION:HORIZON.SCROLL_UP", SpecialKeycodes.SPECIAL_SCROLLUP)
        put("ACTION:HORIZON.SCROLL_DOWN", SpecialKeycodes.SPECIAL_SCROLLDOWN)
    }

    /** Strip single-line and multi-line comments safely outside quoted JSON strings. */
    fun stripJsonComments(raw: String): String {
        val sb = StringBuilder(raw.length)
        var i = 0
        var inStr = false
        var escaped = false
        while (i < raw.length) {
            val c = raw[i]
            if (inStr) {
                sb.append(c)
                if (escaped) escaped = false
                else if (c == '\\') escaped = true
                else if (c == '"') inStr = false
                i++
            } else if (c == '"') {
                inStr = true
                sb.append(c)
                i++
            } else if (c == '/' && i + 1 < raw.length && raw[i + 1] == '/') {
                i += 2
                while (i < raw.length && raw[i] != '\n') i++
            } else if (c == '/' && i + 1 < raw.length && raw[i + 1] == '*') {
                i += 2
                while (i + 1 < raw.length && !(raw[i] == '*' && raw[i + 1] == '/')) i++
                i = (i + 2).coerceAtMost(raw.length)
            } else {
                sb.append(c)
                i++
            }
        }
        return sb.toString().trim()
    }

    fun parseKeycode(raw: Any?): Int {
        return when (raw) {
            null -> 0
            is Number -> mapNumericKeycode(raw.toInt())
            is String -> {
                val trimmed = raw.trim()
                trimmed.toIntOrNull()?.let { return mapNumericKeycode(it) }
                glfwNameToCode[trimmed.uppercase()] ?: 0
            }
            else -> 0
        }
    }

    private fun mapNumericKeycode(v: Int): Int {
        // Pojav/Mojo negative codes match SpecialKeycodes 1:1 (-1..-10); FCL uses some 1000+ mouse codes occasionally
        return when (v) {
            -100, 1000 -> SpecialKeycodes.SPECIAL_MOUSEPRI
            -99, 1001 -> SpecialKeycodes.SPECIAL_MOUSESEC
            -98, 1002 -> SpecialKeycodes.SPECIAL_MOUSEMID
            else -> v
        }
    }

    private fun parseColor(raw: Any?, fallback: Int): Int {
        return when (raw) {
            is Number -> raw.toLong().toInt()
            is String -> {
                val s = raw.trim()
                if (s.isEmpty()) return fallback
                try {
                    if (s.startsWith("#")) Color.parseColor(s)
                    else s.toLong(16).toInt()
                } catch (_: Throwable) {
                    fallback
                }
            }
            else -> fallback
        }
    }

    fun importJson(rawText: String, fallbackName: String = "Imported Layout"): ImportResult {
        val cleaned = stripJsonComments(rawText)
        if (cleaned.isEmpty()) throw IllegalArgumentException("Empty JSON control layout.")

        // Handle top-level array (some HMCL-PE / Boat layouts are raw button arrays)
        if (cleaned.startsWith("[")) {
            val arr = JSONArray(cleaned)
            return importGenericButtonArray(arr, fallbackName, "HMCL-PE / Boat / Quartz")
        }

        val root = JSONObject(cleaned)

        // 1. MJLauncher / MojoLauncher / PojavLauncher / Amethyst (v1..v8)
        if (root.has("mControlDataList") || root.has("mDrawerDataList") || root.has("mJoystickDataList")) {
            return importMojoPojav(root, fallbackName)
        }

        // 2. Horizon / Goy / Controlify-Android (custom_buttons + layouts + button_visibility)
        if (root.has("custom_buttons") || (root.has("layouts") && root.has("button_visibility"))) {
            return importHorizonGoy(root, fallbackName)
        }

        // 3. Zalith Launcher 2 (ZL2: layers + styles + 0..10000 coords)
        if (root.has("layers") && root.optJSONArray("layers") != null) {
            return importZalith2(root, fallbackName)
        }

        // 4. Fold Craft Launcher (FCL: viewGroups or viewData)
        if (root.has("viewGroups") || root.has("viewData")) {
            return importFcl(root, fallbackName)
        }

        // 5. Silk legacy touch_controls.json (movePadXFrac + buttons with xFrac/yFrac)
        if (root.has("buttons") && (root.has("movePadXFrac") || root.has("presetName"))) {
            return importSilkLegacy(root, fallbackName)
        }

        // 6. Zalith v1 / HMCL-PE / Boat / Quartz / Generic ("buttons" or "controls" or "controlDataList")
        val arr = root.optJSONArray("controlDataList")
            ?: root.optJSONArray("buttons")
            ?: root.optJSONArray("controls")
            ?: root.optJSONArray("buttonList")
        if (arr != null) {
            return importGenericButtonArray(arr, root.optString("name", fallbackName).ifBlank { fallbackName }, "Zalith / HMCL-PE / Generic")
        }

        throw IllegalArgumentException("Unrecognized control JSON format. Supported: MJLauncher, MojoLauncher, PojavLauncher, Amethyst, Horizon/Goy, Zalith (v1/ZL2), Fold Craft Launcher (FCL), HMCL-PE, Boat, Quartz, Silk.")
    }

    // ---- 2. Horizon / Goy / Controlify-Android --------------------------------------------------------------------------------------------------------

    private fun friendlyLabelForKey(key: String): String {
        val k = key.trim().lowercase()
        return when {
            k.isEmpty() || k == "key.keyboard.unknown" -> "KEY"
            k == "key.mouse.left" -> "PRI"
            k == "key.mouse.right" -> "SEC"
            k == "key.mouse.middle" -> "MID"
            k == "key.keyboard.space" -> "JUMP"
            k == "key.keyboard.left.shift" || k == "key.keyboard.right.shift" -> "SNEAK"
            k == "key.keyboard.left.control" || k == "key.keyboard.right.control" -> "SPRINT"
            k == "key.keyboard.escape" -> "ESC"
            k == "key.keyboard.enter" -> "ENT"
            k == "key.keyboard.tab" -> "TAB"
            k == "mouse.virtual.toggle" || k.contains("virtual_mouse") -> "MOUSE"
            k.contains("toggle_controls") -> "GUI"
            k.contains("toggle_keyboard") -> "KB"
            k.startsWith("key.keyboard.") -> k.removePrefix("key.keyboard.").uppercase()
            else -> k.substringAfterLast('.').substringAfterLast(':').uppercase().take(6)
        }
    }

    private fun importHorizonGoy(root: JSONObject, fallbackName: String): ImportResult {
        val name = root.optString("preset_name", "").ifBlank { fallbackName }
        val globalScale = root.optDouble("button_scale", 1.0).toFloat().coerceIn(0.5f, 2.0f)
        val buttons = mutableListOf<MojoControlButton>()
        val joysticks = mutableListOf<MojoControlJoystick>()

        // Built-in Horizon joystick slot is layouts[0][0], governed by button_visibility[0] (0/1 = visible, 2 = hidden)
        val visArr = root.optJSONArray("button_visibility")
        val joyVis = if (visArr != null && visArr.length() > 0) visArr.optInt(0, 2) else 2
        val topLayouts = root.optJSONArray("layouts")
        val firstLayout = topLayouts?.optJSONArray(0)
        val joyObj = firstLayout?.optJSONObject(0)
        if (joyObj != null && (joyVis != 2 || joyObj.optBoolean("visible_in_game", false))) {
            val center = joyObj.optJSONArray("center")
            val cx = (center?.optDouble(0, 0.145) ?: 0.145).toFloat().coerceIn(0.05f, 0.95f)
            val cy = (center?.optDouble(1, 0.72) ?: 0.72).toFloat().coerceIn(0.08f, 0.95f)
            val sizeNorm = joyObj.optDouble("size", 0.32).toFloat().coerceIn(0.12f, 0.65f)
            val sizeFracH = (sizeNorm * globalScale).coerceIn(0.14f, 0.72f)
            val sizeDp = (sizeFracH * 410f).coerceIn(80f, 260f)
            val opacity = joyObj.optDouble("opacity", 0.75).toFloat().coerceIn(0.10f, 1.0f)
            val bgColor = parseColor(joyObj.opt("button_color"), Color.argb(95, 18, 22, 34))
            val strokeColor = parseColor(joyObj.opt("stroke_color"), Color.argb(175, 255, 255, 255))
            joysticks.add(
                MojoControlJoystick(
                    id = "horizon_joy_0",
                    name = "MOVE",
                    xFrac = cx,
                    yFrac = cy,
                    sizeDp = sizeDp,
                    sizeFracH = sizeFracH,
                    opacity = opacity,
                    bgColor = bgColor,
                    strokeColor = strokeColor,
                    strokeWidthDp = joyObj.optDouble("stroke_size", 1.6).toFloat().coerceIn(0f, 6f),
                    forwardLock = root.optBoolean("sprint_with_joystick", true),
                    absolute = !root.optBoolean("dynamic_joystick", false),
                    isHideable = true,
                    displayInGame = true,
                    displayInMenu = false
                )
            )
        }

        // Custom buttons
        val customArr = root.optJSONArray("custom_buttons")
        if (customArr != null) {
            for (i in 0 until customArr.length()) {
                val obj = customArr.optJSONObject(i) ?: continue
                if (obj.optBoolean("hidden", false)) continue
                val btnLayouts = obj.optJSONArray("layouts")
                val l0 = btnLayouts?.optJSONObject(0) ?: continue

                val alwaysVisible = obj.optBoolean("always_visible", false)
                val visInGame = l0.optBoolean("visible_in_game", true) || alwaysVisible
                val visInMenu = l0.optBoolean("visible_in_menu", false) || alwaysVisible
                if (!visInGame && !visInMenu) continue

                val keyFields = listOf(
                    obj.optString("key", ""),
                    obj.optString("second_key", ""),
                    obj.optString("third_key", ""),
                    obj.optString("fourth_key", "")
                )
                val keys = mutableListOf<Int>()
                for (kf in keyFields) {
                    if (kf.isBlank()) continue
                    val code = parseKeycode(kf)
                    if (code != 0 && code !in keys) keys.add(code)
                    if (keys.size >= 4) break
                }
                while (keys.size < 4) keys.add(0)

                val center = l0.optJSONArray("center")
                val xFrac = (center?.optDouble(0, 0.5) ?: 0.5).toFloat().coerceIn(0.02f, 0.98f)
                val yFrac = (center?.optDouble(1, 0.5) ?: 0.5).toFloat().coerceIn(0.02f, 0.98f)

                val sizeNorm = l0.optDouble("size", 0.13).toFloat().coerceIn(0.04f, 0.55f)
                val widthRatio = l0.optDouble("width_ratio", 1.0).toFloat().coerceIn(0.25f, 4.0f)
                val heightRatio = l0.optDouble("height_ratio", 1.0).toFloat().coerceIn(0.25f, 4.0f)
                // Horizon/Goy sizes buttons directly as fractions of screen height: width = size * screenH * width_ratio.
                val widthFracH = (sizeNorm * widthRatio * globalScale).coerceIn(0.04f, 0.80f)
                val heightFracH = (sizeNorm * heightRatio * globalScale).coerceIn(0.04f, 0.65f)
                val widthDp = (widthFracH * 410f).coerceIn(20f, 260f)
                val heightDp = (heightFracH * 410f).coerceIn(18f, 260f)

                // Exact Horizon/Goy shape enum: 0 = rounded rect (uses roundness), 1 = sharp rectangle (0dp radius), 2 = circle/oval.
                val shape = l0.optInt("shape", 0)
                val roundness = l0.optDouble("roundness", 0.0).toFloat().coerceIn(0f, 80f)
                val isCircle = shape == 2
                val cornerRadiusDp = when (shape) {
                    1 -> 0f
                    2 -> minOf(widthDp, heightDp) * 0.5f
                    else -> roundness
                }

                val opacity = l0.optDouble("opacity", 1.0).toFloat().coerceIn(0.05f, 1.0f)
                val bgColor = parseColor(l0.opt("button_color"), Color.argb(128, 0, 0, 0))
                val rawClick = l0.opt("on_click_color")
                val pressedBgColor = if (rawClick != null && rawClick != JSONObject.NULL) parseColor(rawClick, 0) else 0
                val rawToggle = l0.opt("on_toggle_color")
                val toggledBgColor = if (rawToggle != null && rawToggle != JSONObject.NULL) parseColor(rawToggle, 0) else 0
                val rawText = l0.opt("text_color")
                val parsedText = if (rawText != null && rawText != JSONObject.NULL) parseColor(rawText, 0) else 0
                val textColor = if (parsedText == 0 || Color.alpha(parsedText) == 0) Color.WHITE else parsedText
                val strokeColor = parseColor(l0.opt("stroke_color"), Color.WHITE)
                val strokeWidthDp = l0.optDouble("stroke_size", 0.0).toFloat().coerceIn(0f, 6f)

                val label = obj.optString("custom_label", "").trim().ifEmpty {
                    friendlyLabelForKey(keyFields.firstOrNull { it.isNotBlank() } ?: "")
                }

                buttons.add(
                    MojoControlButton(
                        id = "hzn_btn_$i",
                        name = label,
                        keycodes = keys,
                        xFrac = xFrac,
                        yFrac = yFrac,
                        widthDp = widthDp,
                        heightDp = heightDp,
                        widthFracH = widthFracH,
                        heightFracH = heightFracH,
                        opacity = opacity,
                        bgColor = bgColor,
                        pressedBgColor = pressedBgColor,
                        toggledBgColor = toggledBgColor,
                        textColor = textColor,
                        strokeColor = strokeColor,
                        strokeWidthDp = strokeWidthDp,
                        cornerRadiusDp = cornerRadiusDp,
                        isCircle = isCircle,
                        isToggle = l0.optBoolean("toggleable", false),
                        passThruEnabled = l0.optBoolean("passthrough", false),
                        isSwipeable = l0.optBoolean("swipeable", false),
                        isHideable = !alwaysVisible,
                        displayInGame = visInGame,
                        displayInMenu = visInMenu
                    )
                )
            }
        }

        if (buttons.isEmpty() && joysticks.isEmpty()) {
            throw IllegalArgumentException("Horizon/Goy layout contains no visible buttons or joysticks.")
        }

        val layout = MojoControlLayout(
            version = 8,
            scaledAt = 100f,
            name = name,
            sourceFormat = "Horizon / Goy",
            showHotbarStrip = true,
            buttons = buttons,
            joysticks = joysticks
        )
        return ImportResult(layout, "Horizon / Goy")
    }

    // ---- 1. MJLauncher / MojoLauncher / PojavLauncher / Amethyst (v1–v8) -----------------------------------------------------------------------------

    private fun importMojoPojav(root: JSONObject, fallbackName: String): ImportResult {
        val version = root.optInt("version", 8)
        val scaledAt = root.optDouble("scaledAt", 100.0).toFloat().coerceIn(25f, 400f)
        val scaleFactor = if (scaledAt > 1f) 100f / scaledAt else 1f
        val name = root.optString("silkName", "").ifBlank { fallbackName }
        val fmt = root.optString("silkSourceFormat", "").ifBlank { "MJLauncher / Pojav v$version" }

        val buttons = mutableListOf<MojoControlButton>()
        val rawButtons = root.optJSONArray("mControlDataList")
        if (rawButtons != null) {
            for (i in 0 until rawButtons.length()) {
                val obj = rawButtons.optJSONObject(i) ?: continue
                buttons.add(parseMojoButton(obj, scaleFactor, i))
            }
        }

        val drawers = mutableListOf<MojoControlDrawer>()
        val rawDrawers = root.optJSONArray("mDrawerDataList")
        if (rawDrawers != null) {
            for (i in 0 until rawDrawers.length()) {
                val obj = rawDrawers.optJSONObject(i) ?: continue
                val propsObj = obj.optJSONObject("properties") ?: continue
                val parent = parseMojoButton(propsObj, scaleFactor, i)
                val subs = mutableListOf<MojoControlButton>()
                val subArr = obj.optJSONArray("buttonProperties")
                if (subArr != null) {
                    for (j in 0 until subArr.length()) {
                        val subObj = subArr.optJSONObject(j) ?: continue
                        subs.add(parseMojoButton(subObj, scaleFactor, j))
                    }
                }
                val orient = DrawerOrientation.fromId(obj.optString("orientation", "DOWN"))
                drawers.add(
                    MojoControlDrawer(
                        id = obj.optString("id", "drw_$i"),
                        properties = parent,
                        buttonProperties = subs,
                        orientation = orient
                    )
                )
            }
        }

        val joysticks = mutableListOf<MojoControlJoystick>()
        val rawJoysticks = root.optJSONArray("mJoystickDataList")
        if (rawJoysticks != null) {
            for (i in 0 until rawJoysticks.length()) {
                val obj = rawJoysticks.optJSONObject(i) ?: continue
                val w = (obj.optDouble("width", 150.0).toFloat() * scaleFactor).coerceIn(80f, 260f)
                val h = (obj.optDouble("height", w.toDouble()).toFloat() * scaleFactor).coerceIn(80f, 260f)
                val sizeDp = (w + h) * 0.5f
                val dx = obj.optString("dynamicX", "")
                val dy = obj.optString("dynamicY", "")
                val xFrac = obj.optDouble("xFrac", 0.145).toFloat().coerceIn(0.05f, 0.95f)
                val yFrac = obj.optDouble("yFrac", 0.72).toFloat().coerceIn(0.08f, 0.95f)
                joysticks.add(
                    MojoControlJoystick(
                        id = obj.optString("id", "joy_$i"),
                        name = obj.optString("name", "MOVE").ifBlank { "MOVE" },
                        dynamicX = dx,
                        dynamicY = dy,
                        xFrac = xFrac,
                        yFrac = yFrac,
                        sizeDp = sizeDp,
                        sizeFracH = obj.optDouble("sizeFracH", 0.0).toFloat().coerceIn(0f, 0.8f),
                        opacity = obj.optDouble("opacity", 0.9).toFloat().coerceIn(0.1f, 1f),
                        bgColor = parseColor(obj.opt("bgColor"), Color.argb(95, 18, 22, 34)),
                        strokeColor = parseColor(obj.opt("strokeColor"), Color.argb(165, 255, 255, 255)),
                        strokeWidthDp = obj.optDouble("strokeWidth", 1.5).toFloat().coerceIn(0f, 8f),
                        forwardLock = obj.optBoolean("forwardLock", true),
                        absolute = obj.optBoolean("absolute", true),
                        isHideable = obj.optBoolean("isHideable", true),
                        displayInGame = obj.optBoolean("displayInGame", true),
                        displayInMenu = obj.optBoolean("displayInMenu", false)
                    )
                )
            }
        }

        val layout = MojoControlLayout(
            version = 8,
            scaledAt = 100f,
            name = name,
            sourceFormat = fmt,
            showHotbarStrip = root.optBoolean("showHotbarStrip", true),
            buttons = buttons,
            drawers = drawers,
            joysticks = joysticks
        )
        return ImportResult(layout, fmt)
    }

    private fun parseMojoButton(obj: JSONObject, scaleFactor: Float, index: Int): MojoControlButton {
        val keys = mutableListOf<Int>()
        val kArr = obj.optJSONArray("keycodes")
        if (kArr != null) {
            for (k in 0 until minOf(4, kArr.length())) {
                keys.add(parseKeycode(kArr.opt(k)))
            }
        } else if (obj.has("keycode")) {
            keys.add(parseKeycode(obj.opt("keycode")))
        }
        while (keys.size < 4) keys.add(0)

        val wDp = (obj.optDouble("width", 56.0).toFloat() * scaleFactor).coerceIn(24f, 220f)
        val hDp = (obj.optDouble("height", 56.0).toFloat() * scaleFactor).coerceIn(20f, 220f)
        val rawDx = obj.optString("dynamicX", "")
        val rawDy = obj.optString("dynamicY", "")
        // Legacy v1/v2 Pojav layouts stored raw absolute `x`/`y` in 1920x1080 space
        val xFrac = when {
            obj.has("xFrac") -> obj.optDouble("xFrac", 0.5).toFloat().coerceIn(0.02f, 0.98f)
            obj.has("x") && rawDx.isBlank() -> {
                val x = obj.optDouble("x", 0.5).toFloat()
                if (x > 1.0f) (x / 1920f).coerceIn(0.02f, 0.98f) else x.coerceIn(0.02f, 0.98f)
            }
            else -> 0.5f
        }
        val yFrac = when {
            obj.has("yFrac") -> obj.optDouble("yFrac", 0.5).toFloat().coerceIn(0.02f, 0.98f)
            obj.has("y") && rawDy.isBlank() -> {
                val y = obj.optDouble("y", 0.5).toFloat()
                if (y > 1.0f) (y / 1080f).coerceIn(0.02f, 0.98f) else y.coerceIn(0.02f, 0.98f)
            }
            else -> 0.5f
        }
        val rawOpacity = obj.optDouble("opacity", 1.0).toFloat()
        val normOpacity = if (rawOpacity > 1.01f) (rawOpacity / 100f).coerceIn(0.05f, 1f) else rawOpacity.coerceIn(0.05f, 1f)

        return MojoControlButton(
            id = obj.optString("id", "btn_${index}_${System.nanoTime()}"),
            name = obj.optString("name", "KEY"),
            keycodes = keys,
            dynamicX = rawDx,
            dynamicY = rawDy,
            xFrac = xFrac,
            yFrac = yFrac,
            widthDp = wDp,
            heightDp = hDp,
            widthFracH = obj.optDouble("widthFracH", 0.0).toFloat().coerceIn(0f, 0.9f),
            heightFracH = obj.optDouble("heightFracH", 0.0).toFloat().coerceIn(0f, 0.8f),
            opacity = normOpacity,
            bgColor = parseColor(obj.opt("bgColor"), Color.argb(128, 18, 22, 34)),
            pressedBgColor = if (obj.has("pressedBgColor")) parseColor(obj.opt("pressedBgColor"), 0) else 0,
            toggledBgColor = if (obj.has("toggledBgColor")) parseColor(obj.opt("toggledBgColor"), 0) else 0,
            textColor = if (obj.has("textColor")) parseColor(obj.opt("textColor"), Color.WHITE) else Color.WHITE,
            strokeColor = parseColor(obj.opt("strokeColor"), Color.argb(175, 255, 255, 255)),
            strokeWidthDp = obj.optDouble("strokeWidth", 1.5).toFloat().coerceIn(0f, 8f),
            cornerRadiusDp = obj.optDouble("cornerRadius", 12.0).toFloat().coerceIn(0f, 80f),
            isCircle = obj.optBoolean("isCircle", false),
            isToggle = obj.optBoolean("isToggle", false),
            passThruEnabled = obj.optBoolean("passThruEnabled", false),
            isSwipeable = obj.optBoolean("isSwipeable", false),
            isHideable = obj.optBoolean("isHideable", true),
            displayInGame = obj.optBoolean("displayInGame", true),
            displayInMenu = obj.optBoolean("displayInMenu", true),
            outputText = obj.optString("outputText", "")
        )
    }

    // ---- 2. Zalith Launcher 2 (ZL2) -------------------------------------------------------------------------------------------------------------------

    private fun importZalith2(root: JSONObject, fallbackName: String): ImportResult {
        val info = root.optJSONObject("info")
        val name = info?.optString("name", "")?.ifBlank { fallbackName }
            ?: root.optString("name", fallbackName).ifBlank { fallbackName }
        val buttons = mutableListOf<MojoControlButton>()
        val joysticks = mutableListOf<MojoControlJoystick>()

        // Optional styles map by id
        val styleMap = mutableMapOf<String, JSONObject>()
        val stylesArr = root.optJSONArray("styles")
        if (stylesArr != null) {
            for (i in 0 until stylesArr.length()) {
                val st = stylesArr.optJSONObject(i) ?: continue
                val sid = st.optString("id", "")
                if (sid.isNotEmpty()) styleMap[sid] = st
            }
        }

        val layers = root.optJSONArray("layers") ?: JSONArray()
        for (li in 0 until layers.length()) {
            val layer = layers.optJSONObject(li) ?: continue
            val visType = layer.optString("visibilityType", "ALWAYS").uppercase()
            val layerInGame = visType != "IN_MENU"
            val layerInMenu = visType != "IN_GAME"
            val layerHideable = !layer.optBoolean("hide", false)

            // Normal buttons
            val btnArr = layer.optJSONArray("normalButtons") ?: layer.optJSONArray("buttons")
            if (btnArr != null) {
                for (bi in 0 until btnArr.length()) {
                    val b = btnArr.optJSONObject(bi) ?: continue
                    val pos = b.optJSONObject("position")
                    val size = b.optJSONObject("buttonSize") ?: b.optJSONObject("size")
                    val x = normalizeTenThousand(pos?.optDouble("x", 5000.0) ?: b.optDouble("x", 5000.0))
                    val y = normalizeTenThousand(pos?.optDouble("y", 5000.0) ?: b.optDouble("y", 5000.0))
                    val wDp = parseZl2SizeDp(size?.optDouble("widthPercentage", 0.0), size?.optDouble("widthDp", 56.0), 56f, 840f)
                    val hDp = parseZl2SizeDp(size?.optDouble("heightPercentage", 0.0), size?.optDouble("heightDp", 56.0), 56f, 410f)

                    val keys = mutableListOf<Int>()
                    var outputText = ""
                    val events = b.optJSONArray("clickEvents")
                    if (events != null) {
                        for (ei in 0 until events.length()) {
                            val ev = events.optJSONObject(ei) ?: continue
                            val type = ev.optString("type", "").uppercase()
                            val keyStr = ev.optString("key", ev.optString("value", ""))
                            when {
                                type.contains("SEND_TEXT") -> outputText = keyStr
                                type.contains("SWITCH_IME") || type.contains("KEYBOARD") -> keys.add(SpecialKeycodes.SPECIAL_KEYBOARD)
                                type.contains("SWITCH_MOUSE") -> keys.add(SpecialKeycodes.SPECIAL_VIRTUALMOUSE)
                                type.contains("SWITCH_HIDE") || type.contains("HIDE") -> keys.add(SpecialKeycodes.SPECIAL_TOGGLECTRL)
                                type.contains("MENU") -> keys.add(SpecialKeycodes.SPECIAL_MENU)
                                else -> {
                                    val code = parseKeycode(keyStr)
                                    if (code != 0) keys.add(code)
                                }
                            }
                        }
                    }
                    while (keys.size < 4) keys.add(0)

                    val stObj = styleMap[b.optString("style", "")]?.optJSONObject("lightStyle")
                    val bgColor = parseColor(stObj?.opt("backgroundColor"), Color.argb(128, 18, 22, 34))
                    val strokeColor = parseColor(stObj?.opt("borderColor"), Color.argb(175, 255, 255, 255))
                    val radius = stObj?.optJSONObject("borderRadius")?.optDouble("leftTop", 12.0)?.toFloat() ?: 12f
                    val bVis = b.optString("visibilityType", visType).uppercase()

                    buttons.add(
                        MojoControlButton(
                            id = b.optString("uuid", "zl2_${li}_$bi"),
                            name = b.optString("text", b.optString("name", "KEY")),
                            keycodes = keys.take(4),
                            xFrac = x,
                            yFrac = y,
                            widthDp = wDp,
                            heightDp = hDp,
                            opacity = b.optDouble("opacity", 1.0).toFloat().coerceIn(0.1f, 1f),
                            bgColor = bgColor,
                            strokeColor = strokeColor,
                            cornerRadiusDp = radius.coerceIn(0f, 60f),
                            isToggle = b.optBoolean("isSwitched", b.optBoolean("isToggle", false)),
                            passThruEnabled = b.optBoolean("isPenetrable", false),
                            isSwipeable = b.optBoolean("isSwipable", false),
                            isHideable = layerHideable,
                            displayInGame = bVis != "IN_MENU" && layerInGame,
                            displayInMenu = bVis != "IN_GAME" && layerInMenu,
                            outputText = outputText
                        )
                    )
                }
            }

            // Text / Joystick controls in ZL2
            val joyArr = layer.optJSONArray("joysticks")
            if (joyArr != null) {
                for (ji in 0 until joyArr.length()) {
                    val j = joyArr.optJSONObject(ji) ?: continue
                    val pos = j.optJSONObject("position")
                    val x = normalizeTenThousand(pos?.optDouble("x", 1500.0) ?: 1500.0)
                    val y = normalizeTenThousand(pos?.optDouble("y", 7200.0) ?: 7200.0)
                    val sz = j.optDouble("size", 150.0).toFloat().coerceIn(90f, 240f)
                    joysticks.add(
                        MojoControlJoystick(
                            id = j.optString("uuid", "zl2_joy_${li}_$ji"),
                            xFrac = x,
                            yFrac = y,
                            sizeDp = sz,
                            forwardLock = j.optBoolean("canLock", true),
                            displayInGame = layerInGame,
                            displayInMenu = false
                        )
                    )
                }
            }
        }

        val layout = MojoControlLayout(
            version = 8,
            scaledAt = 100f,
            name = name,
            sourceFormat = "Zalith Launcher 2 (ZL2)",
            showHotbarStrip = true,
            buttons = buttons,
            drawers = emptyList(),
            joysticks = joysticks
        )
        return ImportResult(layout, "Zalith Launcher 2 (ZL2)")
    }

    private fun normalizeTenThousand(v: Double): Float {
        return when {
            v > 1000.0 -> (v / 10000.0).toFloat().coerceIn(0.03f, 0.97f)
            v > 1.0 -> (v / 1000.0).toFloat().coerceIn(0.03f, 0.97f)
            else -> v.toFloat().coerceIn(0.03f, 0.97f)
        }
    }

    private fun parseZl2SizeDp(percent: Double?, dp: Double?, fallback: Float, refSpanDp: Float): Float {
        if (percent != null && percent > 1.0) {
            return ((percent / 10000.0) * refSpanDp).toFloat().coerceIn(28f, 200f)
        }
        return (dp?.toFloat() ?: fallback).coerceIn(28f, 200f)
    }

    // ---- 3. Fold Craft Launcher (FCL) -----------------------------------------------------------------------------------------------------------------

    private fun importFcl(root: JSONObject, fallbackName: String): ImportResult {
        val name = root.optString("name", fallbackName).ifBlank { fallbackName }
        val buttons = mutableListOf<MojoControlButton>()
        val joysticks = mutableListOf<MojoControlJoystick>()

        val groups = root.optJSONArray("viewGroups")
        val viewDataList = mutableListOf<JSONObject>()
        if (groups != null) {
            for (i in 0 until groups.length()) {
                val g = groups.optJSONObject(i) ?: continue
                g.optJSONObject("viewData")?.let { viewDataList.add(it) }
            }
        }
        root.optJSONObject("viewData")?.let { viewDataList.add(it) }

        for ((gi, vd) in viewDataList.withIndex()) {
            val bList = vd.optJSONArray("buttonList")
            if (bList != null) {
                for (bi in 0 until bList.length()) {
                    val b = bList.optJSONObject(bi) ?: continue
                    val x = normalizeFclCoord(b.optDouble("xPosition", b.optDouble("x", 500.0)))
                    val y = normalizeFclCoord(b.optDouble("yPosition", b.optDouble("y", 500.0)))
                    val wDp = b.optDouble("sizeX", b.optDouble("width", 56.0)).toFloat().let { if (it <= 1f) it * 800f else it }.coerceIn(28f, 200f)
                    val hDp = b.optDouble("sizeY", b.optDouble("height", 56.0)).toFloat().let { if (it <= 1f) it * 400f else it }.coerceIn(24f, 200f)

                    val keys = mutableListOf<Int>()
                    val ev = b.optJSONObject("event")
                    val outputKeys = ev?.optJSONArray("outputKeycodes") ?: b.optJSONArray("keycodes")
                    if (outputKeys != null) {
                        for (k in 0 until minOf(4, outputKeys.length())) {
                            keys.add(parseKeycode(outputKeys.opt(k)))
                        }
                    }
                    if (ev?.optBoolean("openMenu", false) == true) keys.add(SpecialKeycodes.SPECIAL_MENU)
                    if (ev?.optBoolean("switchTouchMode", false) == true) keys.add(SpecialKeycodes.SPECIAL_VIRTUALMOUSE)
                    if (ev?.optBoolean("switchInput", false) == true) keys.add(SpecialKeycodes.SPECIAL_KEYBOARD)
                    while (keys.size < 4) keys.add(0)

                    val style = b.optJSONObject("style")
                    val vis = b.optInt("visibilityType", 1) // 1=always, 2=in-game, 3=in-menu
                    buttons.add(
                        MojoControlButton(
                            id = b.optString("id", "fcl_${gi}_$bi"),
                            name = b.optString("text", b.optString("name", "KEY")),
                            keycodes = keys.take(4),
                            xFrac = x,
                            yFrac = y,
                            widthDp = wDp,
                            heightDp = hDp,
                            bgColor = parseColor(style?.opt("fillColor"), Color.argb(128, 18, 22, 34)),
                            strokeColor = parseColor(style?.opt("strokeColor"), Color.argb(175, 255, 255, 255)),
                            strokeWidthDp = style?.optDouble("strokeWidth", 1.5)?.toFloat()?.coerceIn(0f, 8f) ?: 1.5f,
                            cornerRadiusDp = style?.optDouble("cornerRadius", 12.0)?.toFloat()?.coerceIn(0f, 60f) ?: 12f,
                            isToggle = ev?.optBoolean("autoKeep", false) ?: b.optBoolean("autoKeep", false),
                            passThruEnabled = ev?.optBoolean("pointerFollow", false) ?: b.optBoolean("pointerFollow", false),
                            isSwipeable = false,
                            isHideable = true,
                            displayInGame = vis != 3,
                            displayInMenu = vis != 2,
                            outputText = ev?.optString("outputText", "") ?: ""
                        )
                    )
                }
            }

            val dList = vd.optJSONArray("directionList")
            if (dList != null) {
                for (di in 0 until dList.length()) {
                    val d = dList.optJSONObject(di) ?: continue
                    val x = normalizeFclCoord(d.optDouble("xPosition", 150.0))
                    val y = normalizeFclCoord(d.optDouble("yPosition", 720.0))
                    val sz = d.optDouble("size", 152.0).toFloat().coerceIn(96f, 240f)
                    val style = d.optJSONObject("style")
                    val mode = style?.optString("styleType", "ROCKER")?.uppercase() ?: "ROCKER"
                    if (mode == "BUTTON") {
                        // Convert FCL D-Pad into 4 swipeable WASD buttons + center Sneak
                        buttons.addAll(createDpadButtons(x, y, sz / 3f, "fcl_dpad_${gi}_$di"))
                    } else {
                        joysticks.add(
                            MojoControlJoystick(
                                id = d.optString("id", "fcl_joy_${gi}_$di"),
                                xFrac = x,
                                yFrac = y,
                                sizeDp = sz,
                                forwardLock = d.optBoolean("followOption", true),
                                displayInGame = true,
                                displayInMenu = false
                            )
                        )
                    }
                }
            }
        }

        val layout = MojoControlLayout(
            version = 8,
            scaledAt = 100f,
            name = name,
            sourceFormat = "Fold Craft Launcher (FCL)",
            showHotbarStrip = true,
            buttons = buttons,
            drawers = emptyList(),
            joysticks = joysticks
        )
        return ImportResult(layout, "Fold Craft Launcher (FCL)")
    }

    private fun normalizeFclCoord(v: Double): Float {
        return when {
            v > 1000.0 -> (v / 10000.0).toFloat().coerceIn(0.03f, 0.97f)
            v > 1.0 -> (v / 1000.0).toFloat().coerceIn(0.03f, 0.97f)
            else -> v.toFloat().coerceIn(0.03f, 0.97f)
        }
    }

    // ---- 4. Silk Legacy touch_controls.json -----------------------------------------------------------------------------------------------------------

    private fun importSilkLegacy(root: JSONObject, fallbackName: String): ImportResult {
        val name = root.optString("presetName", fallbackName).ifBlank { fallbackName }
        val buttons = mutableListOf<MojoControlButton>()
        val joysticks = mutableListOf<MojoControlJoystick>()

        val padX = root.optDouble("movePadXFrac", 0.145).toFloat().coerceIn(0.06f, 0.94f)
        val padY = root.optDouble("movePadYFrac", 0.72).toFloat().coerceIn(0.12f, 0.92f)
        val padSz = root.optDouble("movePadSizeDp", 164.0).toFloat().coerceIn(108f, 240f)
        if (root.optBoolean("useJoystick", false)) {
            joysticks.add(MojoControlJoystick(id = "joy_legacy", xFrac = padX, yFrac = padY, sizeDp = padSz))
        } else {
            buttons.addAll(createDpadButtons(padX, padY, (padSz / 3f).coerceIn(44f, 64f), "legacy_dpad"))
        }

        val arr = root.optJSONArray("buttons") ?: JSONArray()
        for (i in 0 until arr.length()) {
            val b = arr.optJSONObject(i) ?: continue
            val action = b.optString("action", "key")
            val code = b.optInt("code", GlfwKeys.KEY_SPACE)
            val keycode = when (action) {
                "mouse" -> when (code) {
                    GlfwKeys.MOUSE_BUTTON_LEFT -> SpecialKeycodes.SPECIAL_MOUSEPRI
                    GlfwKeys.MOUSE_BUTTON_RIGHT -> SpecialKeycodes.SPECIAL_MOUSESEC
                    GlfwKeys.MOUSE_BUTTON_MIDDLE -> SpecialKeycodes.SPECIAL_MOUSEMID
                    else -> SpecialKeycodes.SPECIAL_MOUSEPRI
                }
                "keyboard" -> SpecialKeycodes.SPECIAL_KEYBOARD
                "mouse_mode" -> SpecialKeycodes.SPECIAL_VIRTUALMOUSE
                "menu" -> SpecialKeycodes.SPECIAL_MENU
                "chat" -> SpecialKeycodes.SPECIAL_CHAT
                "scroll_up" -> SpecialKeycodes.SPECIAL_SCROLLUP
                "scroll_down" -> SpecialKeycodes.SPECIAL_SCROLLDOWN
                else -> code
            }
            val vis = b.optString("visibility", "in_game")
            val shape = b.optString("shape", "rounded")
            val wDp = b.optDouble("widthDp", 56.0).toFloat().coerceIn(28f, 180f)
            val hDp = b.optDouble("heightDp", 56.0).toFloat().coerceIn(24f, 180f)
            val radius = when (shape) {
                "circle" -> maxOf(wDp, hDp) * 0.5f
                "pill" -> hDp * 0.5f
                else -> 12f
            }
            buttons.add(
                MojoControlButton(
                    id = b.optString("id", "silk_$i"),
                    name = b.optString("label", "KEY"),
                    keycodes = listOf(keycode, 0, 0, 0),
                    xFrac = b.optDouble("xFrac", 0.5).toFloat().coerceIn(0.03f, 0.97f),
                    yFrac = b.optDouble("yFrac", 0.5).toFloat().coerceIn(0.04f, 0.96f),
                    widthDp = wDp,
                    heightDp = hDp,
                    cornerRadiusDp = radius,
                    isToggle = b.optBoolean("toggleable", false),
                    passThruEnabled = b.optBoolean("passThroughLook", false),
                    displayInGame = vis != "in_menu",
                    displayInMenu = vis != "in_game"
                )
            )
        }

        val layout = MojoControlLayout(
            version = 8,
            scaledAt = 100f,
            name = name,
            sourceFormat = "Silk Legacy Layout",
            showHotbarStrip = root.optBoolean("showHotbarStrip", true),
            buttons = buttons,
            drawers = emptyList(),
            joysticks = joysticks
        )
        return ImportResult(layout, "Silk Legacy Layout")
    }

    // ---- 5. HMCL-PE / Boat / Quartz / Generic button array --------------------------------------------------------------------------------------------

    private fun importGenericButtonArray(arr: JSONArray, name: String, formatName: String): ImportResult {
        val buttons = mutableListOf<MojoControlButton>()
        for (i in 0 until arr.length()) {
            val b = arr.optJSONObject(i) ?: continue
            val rawX = b.optDouble("xFrac", b.optDouble("x", 0.5))
            val rawY = b.optDouble("yFrac", b.optDouble("y", 0.5))
            val xFrac = when {
                rawX > 1000.0 -> (rawX / 10000.0).toFloat()
                rawX > 100.0 -> (rawX / 1920.0).toFloat()
                rawX > 1.0 -> (rawX / 100.0).toFloat()
                else -> rawX.toFloat()
            }.coerceIn(0.03f, 0.97f)
            val yFrac = when {
                rawY > 1000.0 -> (rawY / 10000.0).toFloat()
                rawY > 100.0 -> (rawY / 1080.0).toFloat()
                rawY > 1.0 -> (rawY / 100.0).toFloat()
                else -> rawY.toFloat()
            }.coerceIn(0.04f, 0.96f)
            val wDp = b.optDouble("widthDp", b.optDouble("width", 56.0)).toFloat().coerceIn(28f, 180f)
            val hDp = b.optDouble("heightDp", b.optDouble("height", 56.0)).toFloat().coerceIn(24f, 180f)
            val keys = mutableListOf<Int>()
            val kArr = b.optJSONArray("keycodes")
            if (kArr != null) {
                for (k in 0 until minOf(4, kArr.length())) keys.add(parseKeycode(kArr.opt(k)))
            } else {
                val single = parseKeycode(b.opt("keycode") ?: b.opt("key") ?: b.opt("code"))
                if (single != 0) keys.add(single)
            }
            while (keys.size < 4) keys.add(0)
            buttons.add(
                MojoControlButton(
                    id = b.optString("id", "gen_$i"),
                    name = b.optString("name", b.optString("label", b.optString("text", "KEY"))),
                    keycodes = keys.take(4),
                    xFrac = xFrac,
                    yFrac = yFrac,
                    widthDp = wDp,
                    heightDp = hDp,
                    isToggle = b.optBoolean("isToggle", b.optBoolean("autoKeep", false)),
                    passThruEnabled = b.optBoolean("passThruEnabled", false),
                    isSwipeable = b.optBoolean("isSwipeable", false)
                )
            )
        }
        return ImportResult(
            MojoControlLayout(
                version = 8,
                scaledAt = 100f,
                name = name,
                sourceFormat = formatName,
                showHotbarStrip = true,
                buttons = buttons
            ),
            formatName
        )
    }

    fun createDpadButtons(centerX: Float, centerY: Float, cellDp: Float, prefix: String): List<MojoControlButton> {
        val dx = 0.068f
        val dy = 0.125f
        return listOf(
            MojoControlButton("${prefix}_w", "▲", listOf(GlfwKeys.KEY_W, 0, 0, 0), xFrac = centerX, yFrac = (centerY - dy).coerceIn(0.08f, 0.92f), widthDp = cellDp, heightDp = cellDp, isSwipeable = true, displayInGame = true, displayInMenu = false),
            MojoControlButton("${prefix}_s", "▼", listOf(GlfwKeys.KEY_S, 0, 0, 0), xFrac = centerX, yFrac = (centerY + dy).coerceIn(0.08f, 0.92f), widthDp = cellDp, heightDp = cellDp, isSwipeable = true, displayInGame = true, displayInMenu = false),
            MojoControlButton("${prefix}_a", "◀", listOf(GlfwKeys.KEY_A, 0, 0, 0), xFrac = (centerX - dx).coerceIn(0.04f, 0.96f), yFrac = centerY, widthDp = cellDp, heightDp = cellDp, isSwipeable = true, displayInGame = true, displayInMenu = false),
            MojoControlButton("${prefix}_d", "▶", listOf(GlfwKeys.KEY_D, 0, 0, 0), xFrac = (centerX + dx).coerceIn(0.04f, 0.96f), yFrac = centerY, widthDp = cellDp, heightDp = cellDp, isSwipeable = true, displayInGame = true, displayInMenu = false),
            MojoControlButton("${prefix}_sneak", "SNEAK", listOf(GlfwKeys.KEY_LEFT_SHIFT, 0, 0, 0), xFrac = centerX, yFrac = centerY, widthDp = cellDp * 0.92f, heightDp = cellDp * 0.92f, isToggle = true, displayInGame = true, displayInMenu = false)
        )
    }
}

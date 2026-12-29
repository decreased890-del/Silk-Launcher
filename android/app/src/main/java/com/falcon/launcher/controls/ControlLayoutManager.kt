package com.falcon.launcher.controls

import android.content.Context
import android.graphics.Color
import com.falcon.launcher.GlfwKeys
import com.falcon.launcher.NativeBridge
import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/**
 * Manages multiple named MJLauncher-compatible control layouts stored under
 * `<falconData>/control_layouts/` as `.json` files, with seamless migration from legacy `touch_controls.json`.
 */
object ControlLayoutManager {

    private const val LAYOUTS_DIR = "control_layouts"
    private const val META_FILE = "control_layouts_meta.json"
    private const val LEGACY_FILE = "touch_controls.json"
    const val DEFAULT_FILE = "default.json"

    data class LayoutSummary(
        val fileName: String,
        val name: String,
        val sourceFormat: String,
        val buttonCount: Int,
        val drawerCount: Int,
        val joystickCount: Int,
        val active: Boolean
    ) {
        fun toJson(): JSONObject = JSONObject().apply {
            put("fileName", fileName)
            put("name", name)
            put("sourceFormat", sourceFormat)
            put("buttonCount", buttonCount)
            put("drawerCount", drawerCount)
            put("joystickCount", joystickCount)
            put("active", active)
        }
    }

    private fun layoutsDir(context: Context): File =
        File(NativeBridge.falconDataDir(context), LAYOUTS_DIR).apply { mkdirs() }

    private fun metaFile(context: Context): File =
        File(NativeBridge.falconDataDir(context), META_FILE)

    private fun ensureSeeded(context: Context) {
        val dir = layoutsDir(context)
        val defaultFile = File(dir, DEFAULT_FILE)
        if (!defaultFile.exists()) {
            // Migrate legacy touch_controls.json if present
            val legacy = File(NativeBridge.falconDataDir(context), LEGACY_FILE)
            val migrated = if (legacy.exists()) {
                runCatching { ControlFormatImporter.importJson(legacy.readText(), "Default (MJLauncher)").layout }.getOrNull()
            } else null
            saveLayout(context, DEFAULT_FILE, migrated ?: builtinDefaultMojoLayout())
        }
        val pvpFile = File(dir, "pvp_claw.json")
        if (!pvpFile.exists()) {
            saveLayout(context, "pvp_claw.json", builtinPvpClawLayout())
        }
        val joyFile = File(dir, "joystick_compact.json")
        if (!joyFile.exists()) {
            saveLayout(context, "joystick_compact.json", builtinJoystickCompactLayout())
        }
    }

    fun activeFileName(context: Context): String {
        ensureSeeded(context)
        val mf = metaFile(context)
        val candidate = if (mf.exists()) {
            runCatching { JSONObject(mf.readText()).optString("active", DEFAULT_FILE) }.getOrDefault(DEFAULT_FILE)
        } else DEFAULT_FILE
        val target = File(layoutsDir(context), sanitizeFileName(candidate))
        return if (target.exists()) target.name else DEFAULT_FILE
    }

    fun setActive(context: Context, fileName: String): Boolean {
        ensureSeeded(context)
        val clean = sanitizeFileName(fileName)
        if (!File(layoutsDir(context), clean).exists()) return false
        writeAtomic(metaFile(context), JSONObject().put("active", clean).toString(2))
        return true
    }

    fun loadActive(context: Context): MojoControlLayout {
        return loadLayout(context, activeFileName(context))
    }

    fun loadLayout(context: Context, fileName: String): MojoControlLayout {
        ensureSeeded(context)
        val file = File(layoutsDir(context), sanitizeFileName(fileName))
        if (!file.exists()) return builtinDefaultMojoLayout()
        return runCatching {
            ControlFormatImporter.importJson(file.readText(), file.nameWithoutExtension).layout
        }.getOrElse { builtinDefaultMojoLayout() }
    }

    fun saveActive(context: Context, layout: MojoControlLayout) {
        saveLayout(context, activeFileName(context), layout)
    }

    fun saveLayout(context: Context, fileName: String, layout: MojoControlLayout): String {
        val dir = layoutsDir(context)
        val clean = sanitizeFileName(fileName)
        val dst = File(dir, clean)
        writeAtomic(dst, layout.toMojoJson().toString(2))
        return clean
    }

    fun resetActiveToDefault(context: Context): MojoControlLayout {
        val def = builtinDefaultMojoLayout()
        saveLayout(context, activeFileName(context), def)
        return def
    }

    fun deleteLayout(context: Context, fileName: String): Boolean {
        ensureSeeded(context)
        val clean = sanitizeFileName(fileName)
        if (clean == DEFAULT_FILE) return false
        val f = File(layoutsDir(context), clean)
        val deleted = f.exists() && f.delete()
        if (deleted && activeFileName(context) == clean) {
            setActive(context, DEFAULT_FILE)
        }
        return deleted
    }

    fun listLayouts(context: Context): List<LayoutSummary> {
        ensureSeeded(context)
        val active = activeFileName(context)
        val files = layoutsDir(context).listFiles { f -> f.isFile && f.name.endsWith(".json", ignoreCase = true) }
            ?.sortedBy { if (it.name == DEFAULT_FILE) "" else it.name.lowercase() }
            ?: emptyList()
        return files.mapNotNull { file ->
            runCatching {
                val layout = ControlFormatImporter.importJson(file.readText(), file.nameWithoutExtension).layout
                LayoutSummary(
                    fileName = file.name,
                    name = layout.name,
                    sourceFormat = layout.sourceFormat,
                    buttonCount = layout.buttons.size,
                    drawerCount = layout.drawers.size,
                    joystickCount = layout.joysticks.size,
                    active = file.name == active
                )
            }.getOrNull()
        }
    }

    fun listLayoutsJson(context: Context): String {
        val arr = JSONArray()
        listLayouts(context).forEach { arr.put(it.toJson()) }
        return arr.toString()
    }

    fun importFromJson(context: Context, rawJson: String, preferredName: String = "Imported", activate: Boolean = true): Pair<String, ControlFormatImporter.ImportResult> {
        ensureSeeded(context)
        val res = ControlFormatImporter.importJson(rawJson, preferredName)
        val baseSlug = (res.layout.name.ifBlank { preferredName })
            .lowercase()
            .replace(Regex("[^a-z0-9_\\-]+"), "_")
            .trim('_')
            .ifEmpty { "imported_${System.currentTimeMillis() % 10000}" }
        var fileName = "$baseSlug.json"
        var n = 2
        while (File(layoutsDir(context), fileName).exists() && fileName == DEFAULT_FILE) {
            fileName = "${baseSlug}_${n++}.json"
        }
        val saved = saveLayout(context, fileName, res.layout)
        if (activate) setActive(context, saved)
        return saved to res
    }

    fun exportLayoutJson(context: Context, fileName: String): String {
        return loadLayout(context, fileName).toMojoJson().toString(2)
    }

    fun sanitizeFileName(raw: String): String {
        val trimmed = raw.trim().substringAfterLast('/').substringAfterLast('\\')
            .replace(Regex("[^A-Za-z0-9._\\-]"), "_")
            .ifEmpty { "custom" }
        return if (trimmed.endsWith(".json", ignoreCase = true)) trimmed else "$trimmed.json"
    }

    private fun writeAtomic(dst: File, content: String) {
        dst.parentFile?.mkdirs()
        val tmp = File(dst.parentFile, "${dst.name}.tmp")
        runCatching {
            tmp.writeText(content)
            if (!tmp.renameTo(dst)) {
                dst.writeText(content)
                tmp.delete()
            }
        }
    }

    // ---- Built-in Presets (MJLauncher v8 Native) ------------------------------------------------------------------------------------------------------

    fun builtinDefaultMojoLayout(): MojoControlLayout {
        val glassBg = Color.argb(118, 16, 20, 32)
        val glassStroke = Color.argb(170, 255, 255, 255)
        val amberBg = Color.argb(145, 232, 168, 72)
        val amberStroke = Color.argb(235, 255, 232, 180)
        val roseBg = Color.argb(145, 198, 70, 92)

        val buttons = listOf(
            // Top utility bar
            MojoControlButton("esc", "ESC", listOf(GlfwKeys.KEY_ESCAPE, 0, 0, 0), xFrac = 0.055f, yFrac = 0.075f, widthDp = 50f, heightDp = 30f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 15f, displayInGame = true, displayInMenu = true),
            MojoControlButton("chat", "CHAT", listOf(SpecialKeycodes.SPECIAL_CHAT, 0, 0, 0), xFrac = 0.130f, yFrac = 0.075f, widthDp = 54f, heightDp = 30f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 15f, displayInGame = true, displayInMenu = false),
            MojoControlButton("tab", "TAB", listOf(GlfwKeys.KEY_TAB, 0, 0, 0), xFrac = 0.205f, yFrac = 0.075f, widthDp = 50f, heightDp = 30f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 15f, displayInGame = true, displayInMenu = false),
            MojoControlButton("f3", "F3", listOf(GlfwKeys.KEY_F3, 0, 0, 0), xFrac = 0.275f, yFrac = 0.075f, widthDp = 44f, heightDp = 30f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 15f, displayInGame = true, displayInMenu = false),
            MojoControlButton("gui_toggle", "GUI", listOf(SpecialKeycodes.SPECIAL_TOGGLECTRL, 0, 0, 0), xFrac = 0.770f, yFrac = 0.075f, widthDp = 48f, heightDp = 30f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 15f, isHideable = false, displayInGame = true, displayInMenu = true),
            MojoControlButton("kb", "KB", listOf(SpecialKeycodes.SPECIAL_KEYBOARD, 0, 0, 0), xFrac = 0.845f, yFrac = 0.075f, widthDp = 46f, heightDp = 30f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 15f, displayInGame = true, displayInMenu = true),
            MojoControlButton("menu", "MENU", listOf(SpecialKeycodes.SPECIAL_MENU, 0, 0, 0), xFrac = 0.930f, yFrac = 0.075f, widthDp = 58f, heightDp = 30f, bgColor = glassBg, strokeColor = amberStroke, cornerRadiusDp = 15f, isHideable = false, displayInGame = true, displayInMenu = true),

            // Left D-Pad (swipe-across enabled + center Sneak toggle)
            MojoControlButton("dpad_w", "▲", listOf(GlfwKeys.KEY_W, 0, 0, 0), xFrac = 0.145f, yFrac = 0.575f, widthDp = 54f, heightDp = 54f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 12f, isSwipeable = true, displayInGame = true, displayInMenu = false),
            MojoControlButton("dpad_s", "▼", listOf(GlfwKeys.KEY_S, 0, 0, 0), xFrac = 0.145f, yFrac = 0.825f, widthDp = 54f, heightDp = 54f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 12f, isSwipeable = true, displayInGame = true, displayInMenu = false),
            MojoControlButton("dpad_a", "◀", listOf(GlfwKeys.KEY_A, 0, 0, 0), xFrac = 0.075f, yFrac = 0.700f, widthDp = 54f, heightDp = 54f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 12f, isSwipeable = true, displayInGame = true, displayInMenu = false),
            MojoControlButton("dpad_d", "▶", listOf(GlfwKeys.KEY_D, 0, 0, 0), xFrac = 0.215f, yFrac = 0.700f, widthDp = 54f, heightDp = 54f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 12f, isSwipeable = true, displayInGame = true, displayInMenu = false),
            MojoControlButton("dpad_sneak", "SNEAK", listOf(GlfwKeys.KEY_LEFT_SHIFT, 0, 0, 0), xFrac = 0.145f, yFrac = 0.700f, widthDp = 48f, heightDp = 48f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 10f, isToggle = true, displayInGame = true, displayInMenu = false),
            MojoControlButton("sprint", "SPRINT", listOf(GlfwKeys.KEY_LEFT_CONTROL, 0, 0, 0), xFrac = 0.075f, yFrac = 0.545f, widthDp = 56f, heightDp = 32f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 16f, isToggle = true, displayInGame = true, displayInMenu = false),

            // Right Action Cluster (PRI / SEC / JUMP / INV / DROP)
            MojoControlButton("pri", "PRI", listOf(SpecialKeycodes.SPECIAL_MOUSEPRI, 0, 0, 0), xFrac = 0.805f, yFrac = 0.555f, widthDp = 64f, heightDp = 64f, bgColor = roseBg, strokeColor = glassStroke, cornerRadiusDp = 32f, passThruEnabled = true, displayInGame = true, displayInMenu = true),
            MojoControlButton("sec", "SEC", listOf(SpecialKeycodes.SPECIAL_MOUSESEC, 0, 0, 0), xFrac = 0.915f, yFrac = 0.480f, widthDp = 64f, heightDp = 64f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 32f, passThruEnabled = true, displayInGame = true, displayInMenu = true),
            MojoControlButton("jump", "JUMP", listOf(GlfwKeys.KEY_SPACE, 0, 0, 0), xFrac = 0.905f, yFrac = 0.740f, widthDp = 72f, heightDp = 72f, bgColor = amberBg, strokeColor = amberStroke, cornerRadiusDp = 36f, passThruEnabled = true, displayInGame = true, displayInMenu = false),
            MojoControlButton("inv", "INV", listOf(GlfwKeys.KEY_E, 0, 0, 0), xFrac = 0.790f, yFrac = 0.800f, widthDp = 56f, heightDp = 42f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 12f, displayInGame = true, displayInMenu = true),
            MojoControlButton("drop", "Q", listOf(GlfwKeys.KEY_Q, 0, 0, 0), xFrac = 0.720f, yFrac = 0.700f, widthDp = 44f, heightDp = 44f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 22f, displayInGame = true, displayInMenu = false)
        )

        // Collapsible MJLauncher Quick Drawer (F5 / SWAP / PICK / MOUSE)
        val quickDrawer = MojoControlDrawer(
            id = "drw_quick",
            properties = MojoControlButton("drw_quick_btn", "TOOLS", listOf(0, 0, 0, 0), xFrac = 0.930f, yFrac = 0.215f, widthDp = 58f, heightDp = 34f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 12f, displayInGame = true, displayInMenu = true),
            buttonProperties = listOf(
                MojoControlButton("sub_f5", "F5", listOf(GlfwKeys.KEY_F5, 0, 0, 0), widthDp = 54f, heightDp = 34f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 10f, displayInGame = true, displayInMenu = false),
                MojoControlButton("sub_swap", "OFFH", listOf(GlfwKeys.KEY_F, 0, 0, 0), widthDp = 54f, heightDp = 34f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 10f, displayInGame = true, displayInMenu = false),
                MojoControlButton("sub_mid", "PICK", listOf(SpecialKeycodes.SPECIAL_MOUSEMID, 0, 0, 0), widthDp = 54f, heightDp = 34f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 10f, displayInGame = true, displayInMenu = false),
                MojoControlButton("sub_mouse", "MOUSE", listOf(SpecialKeycodes.SPECIAL_VIRTUALMOUSE, 0, 0, 0), widthDp = 54f, heightDp = 34f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 10f, displayInGame = true, displayInMenu = true)
            ),
            orientation = DrawerOrientation.LEFT
        )

        return MojoControlLayout(
            version = 8,
            scaledAt = 100f,
            name = "Default (MJLauncher)",
            sourceFormat = "MJLauncher / MojoLauncher v8",
            showHotbarStrip = true,
            buttons = buttons,
            drawers = listOf(quickDrawer),
            joysticks = emptyList()
        )
    }

    fun builtinPvpClawLayout(): MojoControlLayout {
        val glassBg = Color.argb(120, 16, 20, 32)
        val glassStroke = Color.argb(175, 255, 255, 255)
        val amberBg = Color.argb(150, 232, 168, 72)
        val amberStroke = Color.argb(235, 255, 232, 180)
        val roseBg = Color.argb(155, 205, 65, 88)

        return MojoControlLayout(
            version = 8,
            scaledAt = 100f,
            name = "PvP Claw (4-Finger)",
            sourceFormat = "MJLauncher / MojoLauncher v8",
            showHotbarStrip = true,
            buttons = listOf(
                MojoControlButton("pvp_esc", "ESC", listOf(GlfwKeys.KEY_ESCAPE, 0, 0, 0), xFrac = 0.055f, yFrac = 0.075f, widthDp = 48f, heightDp = 28f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 14f),
                MojoControlButton("pvp_chat", "CHAT", listOf(SpecialKeycodes.SPECIAL_CHAT, 0, 0, 0), xFrac = 0.130f, yFrac = 0.075f, widthDp = 52f, heightDp = 28f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 14f, displayInMenu = false),
                MojoControlButton("pvp_menu", "MENU", listOf(SpecialKeycodes.SPECIAL_MENU, 0, 0, 0), xFrac = 0.930f, yFrac = 0.075f, widthDp = 56f, heightDp = 28f, bgColor = glassBg, strokeColor = amberStroke, cornerRadiusDp = 14f, isHideable = false),
                // Left index-finger claw buttons (PRI + SPRINT)
                MojoControlButton("pvp_pri", "ATK", listOf(SpecialKeycodes.SPECIAL_MOUSEPRI, 0, 0, 0), xFrac = 0.120f, yFrac = 0.275f, widthDp = 66f, heightDp = 66f, bgColor = roseBg, strokeColor = glassStroke, cornerRadiusDp = 33f, passThruEnabled = true),
                MojoControlButton("pvp_sprint", "SPR", listOf(GlfwKeys.KEY_LEFT_CONTROL, 0, 0, 0), xFrac = 0.220f, yFrac = 0.275f, widthDp = 48f, heightDp = 48f, bgColor = glassBg, strokeColor = amberStroke, cornerRadiusDp = 24f, isToggle = true, displayInMenu = false),
                // Right index + thumb cluster
                MojoControlButton("pvp_sec", "USE", listOf(SpecialKeycodes.SPECIAL_MOUSESEC, 0, 0, 0), xFrac = 0.875f, yFrac = 0.275f, widthDp = 66f, heightDp = 66f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 33f, passThruEnabled = true),
                MojoControlButton("pvp_jump", "JUMP", listOf(GlfwKeys.KEY_SPACE, 0, 0, 0), xFrac = 0.900f, yFrac = 0.720f, widthDp = 74f, heightDp = 74f, bgColor = amberBg, strokeColor = amberStroke, cornerRadiusDp = 37f, passThruEnabled = true, displayInMenu = false),
                MojoControlButton("pvp_sneak", "SHFT", listOf(GlfwKeys.KEY_LEFT_SHIFT, 0, 0, 0), xFrac = 0.785f, yFrac = 0.760f, widthDp = 54f, heightDp = 54f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 27f, isToggle = false, passThruEnabled = true, displayInMenu = false),
                MojoControlButton("pvp_swap", "F", listOf(GlfwKeys.KEY_F, 0, 0, 0), xFrac = 0.785f, yFrac = 0.560f, widthDp = 46f, heightDp = 46f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 23f, displayInMenu = false),
                MojoControlButton("pvp_inv", "INV", listOf(GlfwKeys.KEY_E, 0, 0, 0), xFrac = 0.900f, yFrac = 0.500f, widthDp = 52f, heightDp = 38f, bgColor = glassBg, strokeColor = glassStroke, cornerRadiusDp = 12f)
            ),
            drawers = emptyList(),
            joysticks = listOf(
                MojoControlJoystick("pvp_joy", "MOVE", xFrac = 0.145f, yFrac = 0.725f, sizeDp = 154f, forwardLock = true, absolute = true)
            )
        )
    }

    fun builtinJoystickCompactLayout(): MojoControlLayout {
        val base = builtinDefaultMojoLayout()
        val nonDpad = base.buttons.filterNot { it.id.startsWith("dpad_") }
        return base.copy(
            name = "Joystick Compact",
            buttons = nonDpad + MojoControlButton("joy_sneak", "SNEAK", listOf(GlfwKeys.KEY_LEFT_SHIFT, 0, 0, 0), xFrac = 0.255f, yFrac = 0.800f, widthDp = 52f, heightDp = 40f, isToggle = true, displayInGame = true, displayInMenu = false),
            joysticks = listOf(
                MojoControlJoystick("compact_joy", "MOVE", xFrac = 0.140f, yFrac = 0.725f, sizeDp = 150f, forwardLock = true, absolute = true)
            )
        )
    }
}

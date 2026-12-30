package com.falcon.launcher

import android.content.Context
import org.json.JSONObject
import java.io.File

/**
 * Multi-process-safe Android settings stored in Falcon's data folder (android_settings.json)
 * so LauncherActivity (:main) and GameActivity (:game) always read identical settings.
 */
data class AndroidSettings(
    val renderer: String = "opengl",
    val sensitivity: Float = 1.0f,
    val buttonOpacity: Float = 0.72f,
    val buttonScale: Float = 1.0f,
    val virtualMouseInMenus: Boolean = false,
    val hapticFeedback: Boolean = true,
    val showHotbarTouch: Boolean = true,
    val invertLookY: Boolean = false,
    val showSilkOrb: Boolean = true
) {
    fun toJson(): JSONObject = JSONObject().apply {
        put("renderer", renderer)
        put("sensitivity", sensitivity.toDouble())
        put("buttonOpacity", buttonOpacity.toDouble())
        put("buttonScale", buttonScale.toDouble())
        put("virtualMouseInMenus", virtualMouseInMenus)
        put("hapticFeedback", hapticFeedback)
        put("showHotbarTouch", showHotbarTouch)
        put("invertLookY", invertLookY)
        put("showSilkOrb", showSilkOrb)
    }

    companion object {
        private const val FILE_NAME = "android_settings.json"

        fun fromJson(raw: String?): AndroidSettings {
            if (raw.isNullOrBlank()) return AndroidSettings()
            return try {
                val obj = JSONObject(raw)
                val renderer = when (obj.optString("renderer", "opengl")) {
                    "vulkan" -> "vulkan"
                    "software" -> "software"
                    else -> "opengl"
                }
                AndroidSettings(
                    renderer = renderer,
                    sensitivity = obj.optDouble("sensitivity", 1.0).toFloat().coerceIn(0.25f, 3.0f),
                    buttonOpacity = obj.optDouble("buttonOpacity", 0.72).toFloat().coerceIn(0.2f, 1.0f),
                    buttonScale = obj.optDouble("buttonScale", 1.0).toFloat().coerceIn(0.6f, 1.6f),
                    virtualMouseInMenus = obj.optBoolean("virtualMouseInMenus", false),
                    hapticFeedback = obj.optBoolean("hapticFeedback", true),
                    showHotbarTouch = obj.optBoolean("showHotbarTouch", true),
                    invertLookY = obj.optBoolean("invertLookY", false),
                    showSilkOrb = obj.optBoolean("showSilkOrb", true)
                )
            } catch (_: Throwable) {
                AndroidSettings()
            }
        }

        fun load(context: Context): AndroidSettings {
            val file = File(NativeBridge.falconDataDir(context), FILE_NAME)
            if (!file.exists()) return AndroidSettings()
            return fromJson(runCatching { file.readText() }.getOrNull())
        }

        fun save(context: Context, settings: AndroidSettings) {
            val dir = NativeBridge.falconDataDir(context)
            val tmp = File(dir, "$FILE_NAME.tmp")
            val dst = File(dir, FILE_NAME)
            runCatching {
                tmp.writeText(settings.toJson().toString(2))
                if (!tmp.renameTo(dst)) {
                    dst.writeText(settings.toJson().toString(2))
                    tmp.delete()
                }
            }
        }
    }
}

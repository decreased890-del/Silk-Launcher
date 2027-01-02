package com.falcon.launcher

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.net.Uri
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream

/**
 * Manages custom Minecraft Skins (64x64 Classic / Slim) and Capes (64x32) for ALL accounts
 * (Offline, Ely.by, and Microsoft). Equipped textures are passed to falcon_client via
 * --skin, --skin-slim, and --cape so they render in 1st-person, 3rd-person, cape physics, and inventory.
 */
object SkinManager {

    private const val DIR_NAME = "silk_skins"
    private const val META_FILE = "skins.json"

    fun dir(context: Context): File = File(context.filesDir, DIR_NAME).apply { mkdirs() }

    fun mediaUrlFor(fileName: String): String =
        "https://appassets.androidplatform.net/silkmedia/skins/$fileName"

    fun resolveMediaFile(context: Context, fileName: String): File? {
        if (fileName.contains("..") || fileName.contains("/") || fileName.contains("\\")) return null
        val f = File(dir(context), fileName)
        return if (f.exists() && f.isFile) f else null
    }

    private fun ensurePresets(context: Context) {
        val d = dir(context)
        val presets = listOf(
            PresetSkin("preset_obsidian", "Silk Obsidian", false, "#1B2230", "#67E8F9", "#0E1420", "#E8C3A0", "#111622"),
            PresetSkin("preset_cyber", "Cyber Voyager", true, "#1A1B2E", "#A78BFA", "#262B47", "#F2CEB1", "#121324"),
            PresetSkin("preset_emerald", "Emerald Ranger", false, "#193529", "#34D399", "#242A24", "#E5BC96", "#2B1E14"),
            PresetSkin("preset_crimson", "Crimson Samurai", false, "#3A151D", "#FB7185", "#1E161A", "#EAC3A2", "#160D10"),
        )
        for (p in presets) {
            val f = File(d, "${p.id}.png")
            if (!f.exists()) generateSkinPng(f, p)
        }
        val capes = listOf(
            PresetCape("cape_silk", "Silk Horizon", "#0D1729", "#67E8F9", "#C4B5FD"),
            PresetCape("cape_starlight", "Starlight Void", "#0E0B1E", "#A78BFA", "#F472B6"),
            PresetCape("cape_emerald", "Emerald Crest", "#0D261C", "#34D399", "#A7F3D0"),
            PresetCape("cape_crimson", "Crimson Banner", "#2A0D14", "#FB7185", "#FDE047"),
        )
        for (c in capes) {
            val f = File(d, "${c.id}.png")
            if (!f.exists()) generateCapePng(f, c)
        }
    }

    private data class PresetSkin(
        val id: String, val name: String, val slim: Boolean,
        val tunic: String, val accent: String, val pants: String, val face: String, val hair: String
    )
    private data class PresetCape(val id: String, val name: String, val bg: String, val stripe: String, val emblem: String)

    private fun loadMeta(context: Context): JSONObject {
        ensurePresets(context)
        val f = File(dir(context), META_FILE)
        val obj = if (f.exists()) runCatching { JSONObject(f.readText()) }.getOrNull() else null
        if (obj != null) return obj
        return JSONObject()
            .put("activeSkinId", "")
            .put("activeSkinSlim", false)
            .put("activeCapeId", "")
            .put("customSkins", JSONArray())
            .put("customCapes", JSONArray())
    }

    private fun saveMeta(context: Context, meta: JSONObject) {
        File(dir(context), META_FILE).writeText(meta.toString(2))
    }

    fun getStateJson(context: Context): String {
        val meta = loadMeta(context)
        val d = dir(context)
        val skins = JSONArray()
        // Built-in presets
        val builtInSkins = listOf(
            Triple("preset_obsidian", "Silk Obsidian", false),
            Triple("preset_cyber", "Cyber Voyager", true),
            Triple("preset_emerald", "Emerald Ranger", false),
            Triple("preset_crimson", "Crimson Samurai", false),
        )
        for ((id, name, slim) in builtInSkins) {
            skins.put(
                JSONObject()
                    .put("id", id)
                    .put("name", name)
                    .put("slim", slim)
                    .put("builtin", true)
                    .put("fileName", "$id.png")
                    .put("textureUrl", mediaUrlFor("$id.png"))
            )
        }
        val customSkins = meta.optJSONArray("customSkins") ?: JSONArray()
        for (i in 0 until customSkins.length()) {
            val s = customSkins.optJSONObject(i) ?: continue
            val fn = s.optString("fileName", "")
            if (fn.isNotEmpty() && File(d, fn).exists()) {
                skins.put(JSONObject(s.toString()).put("builtin", false).put("textureUrl", mediaUrlFor(fn)))
            }
        }

        val capes = JSONArray()
        val builtInCapes = listOf(
            "cape_silk" to "Silk Horizon",
            "cape_starlight" to "Starlight Void",
            "cape_emerald" to "Emerald Crest",
            "cape_crimson" to "Crimson Banner",
        )
        for ((id, name) in builtInCapes) {
            capes.put(
                JSONObject()
                    .put("id", id)
                    .put("name", name)
                    .put("builtin", true)
                    .put("fileName", "$id.png")
                    .put("textureUrl", mediaUrlFor("$id.png"))
            )
        }
        val customCapes = meta.optJSONArray("customCapes") ?: JSONArray()
        for (i in 0 until customCapes.length()) {
            val c = customCapes.optJSONObject(i) ?: continue
            val fn = c.optString("fileName", "")
            if (fn.isNotEmpty() && File(d, fn).exists()) {
                capes.put(JSONObject(c.toString()).put("builtin", false).put("textureUrl", mediaUrlFor(fn)))
            }
        }

        return JSONObject()
            .put("activeSkinId", meta.optString("activeSkinId", ""))
            .put("activeSkinSlim", meta.optBoolean("activeSkinSlim", false))
            .put("activeCapeId", meta.optString("activeCapeId", ""))
            .put("skins", skins)
            .put("capes", capes)
            .toString()
    }

    fun equipSkin(context: Context, id: String, slim: Boolean? = null): String {
        val meta = loadMeta(context)
        meta.put("activeSkinId", id)
        if (slim != null) meta.put("activeSkinSlim", slim)
        saveMeta(context, meta)
        return getStateJson(context)
    }

    fun setSkinSlim(context: Context, slim: Boolean): String {
        val meta = loadMeta(context)
        meta.put("activeSkinSlim", slim)
        saveMeta(context, meta)
        return getStateJson(context)
    }

    fun equipCape(context: Context, id: String): String {
        val meta = loadMeta(context)
        meta.put("activeCapeId", id)
        saveMeta(context, meta)
        return getStateJson(context)
    }

    fun deleteSkin(context: Context, id: String): String {
        val meta = loadMeta(context)
        val arr = meta.optJSONArray("customSkins") ?: JSONArray()
        val next = JSONArray()
        for (i in 0 until arr.length()) {
            val s = arr.optJSONObject(i) ?: continue
            if (s.optString("id") == id) {
                File(dir(context), s.optString("fileName", "")).delete()
            } else {
                next.put(s)
            }
        }
        meta.put("customSkins", next)
        if (meta.optString("activeSkinId") == id) meta.put("activeSkinId", "")
        saveMeta(context, meta)
        return getStateJson(context)
    }

    fun deleteCape(context: Context, id: String): String {
        val meta = loadMeta(context)
        val arr = meta.optJSONArray("customCapes") ?: JSONArray()
        val next = JSONArray()
        for (i in 0 until arr.length()) {
            val c = arr.optJSONObject(i) ?: continue
            if (c.optString("id") == id) {
                File(dir(context), c.optString("fileName", "")).delete()
            } else {
                next.put(c)
            }
        }
        meta.put("customCapes", next)
        if (meta.optString("activeCapeId") == id) meta.put("activeCapeId", "")
        saveMeta(context, meta)
        return getStateJson(context)
    }

    fun importSkinPng(context: Context, uri: Uri, displayName: String?): String {
        val bmp = context.contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it) }
            ?: throw IllegalArgumentException("Could not decode PNG skin image")
        // Convert legacy 64x32 skins to 64x64 cleanly or keep 64x64/128x128 crisp nearest-neighbor
        val finalBmp = if (bmp.width == 64 && bmp.height == 32) {
            val out = Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888)
            val canvas = Canvas(out)
            canvas.drawBitmap(bmp, 0f, 0f, null)
            // Mirror right leg & arm into left leg & arm slots for legacy 64x32 skins
            canvas.drawBitmap(Bitmap.createBitmap(bmp, 0, 16, 16, 16), 16f, 48f, null)
            canvas.drawBitmap(Bitmap.createBitmap(bmp, 40, 16, 16, 16), 32f, 48f, null)
            bmp.recycle()
            out
        } else {
            bmp
        }
        val id = "skin_${System.currentTimeMillis()}"
        val fileName = "$id.png"
        FileOutputStream(File(dir(context), fileName)).use {
            finalBmp.compress(Bitmap.CompressFormat.PNG, 100, it)
        }
        finalBmp.recycle()

        val name = (displayName ?: "Custom Skin").substringAfterLast('/').substringBeforeLast('.').ifBlank { "Custom Skin" }
        val meta = loadMeta(context)
        val arr = meta.optJSONArray("customSkins") ?: JSONArray()
        arr.put(JSONObject().put("id", id).put("name", name).put("slim", meta.optBoolean("activeSkinSlim", false)).put("fileName", fileName))
        meta.put("customSkins", arr)
        meta.put("activeSkinId", id)
        saveMeta(context, meta)
        return getStateJson(context)
    }

    fun importCapePng(context: Context, uri: Uri, displayName: String?): String {
        val bmp = context.contentResolver.openInputStream(uri)?.use { BitmapFactory.decodeStream(it) }
            ?: throw IllegalArgumentException("Could not decode PNG cape image")
        val id = "cape_${System.currentTimeMillis()}"
        val fileName = "$id.png"
        FileOutputStream(File(dir(context), fileName)).use {
            bmp.compress(Bitmap.CompressFormat.PNG, 100, it)
        }
        bmp.recycle()

        val name = (displayName ?: "Custom Cape").substringAfterLast('/').substringBeforeLast('.').ifBlank { "Custom Cape" }
        val meta = loadMeta(context)
        val arr = meta.optJSONArray("customCapes") ?: JSONArray()
        arr.put(JSONObject().put("id", id).put("name", name).put("fileName", fileName))
        meta.put("customCapes", arr)
        meta.put("activeCapeId", id)
        saveMeta(context, meta)
        return getStateJson(context)
    }

    /** Appends --skin, --skin-slim, and --cape to falcon_client args when custom items are equipped
     *  (without overriding account skins already passed by the launcher, e.g. Ely.by). */
    fun appendLaunchArgs(context: Context, args: MutableList<String>) {
        val meta = loadMeta(context)
        val d = dir(context)
        val activeSkinId = meta.optString("activeSkinId", "")
        if (activeSkinId.isNotEmpty() && !args.contains("--skin")) {
            val skinFile = File(d, "$activeSkinId.png")
            if (skinFile.exists()) {
                args.add("--skin")
                args.add(skinFile.absolutePath)
                if (meta.optBoolean("activeSkinSlim", false)) {
                    args.add("--skin-slim")
                }
            }
        }
        val activeCapeId = meta.optString("activeCapeId", "")
        if (activeCapeId.isNotEmpty() && !args.contains("--cape")) {
            val capeFile = File(d, "$activeCapeId.png")
            if (capeFile.exists()) {
                args.add("--cape")
                args.add(capeFile.absolutePath)
            }
        }
    }

    // ---- Crisp Procedural 64x64 Skin & 64x32 Cape Generators ----

    private fun generateSkinPng(file: File, p: PresetSkin) {
        val bmp = Bitmap.createBitmap(64, 64, Bitmap.Config.ARGB_8888)
        val c = Canvas(bmp)
        val paint = Paint().apply { isAntiAlias = false }
        fun fill(x: Int, y: Int, w: Int, h: Int, hex: String) {
            paint.color = Color.parseColor(hex)
            c.drawRect(x.toFloat(), y.toFloat(), (x + w).toFloat(), (y + h).toFloat(), paint)
        }
        // Head base (0..32, 0..16)
        fill(0, 0, 32, 16, p.hair)
        fill(8, 8, 8, 8, p.face)   // Front face
        fill(8, 8, 8, 2, p.hair)   // Hairline
        // Eyes with Silk glowing iris accent
        fill(9, 11, 2, 1, "#FFFFFF")
        fill(10, 11, 1, 1, p.accent)
        fill(13, 11, 2, 1, "#FFFFFF")
        fill(13, 11, 1, 1, p.accent)
        // Torso (16..40, 16..32) + chest accent stripe
        fill(16, 16, 24, 16, p.tunic)
        fill(20, 21, 8, 2, p.accent)
        fill(23, 20, 2, 8, p.accent)
        // Right & Left Arms
        fill(40, 16, 16, 16, p.tunic)
        fill(40, 28, 16, 4, p.face)
        fill(40, 26, 16, 2, p.accent)
        fill(32, 48, 16, 16, p.tunic)
        fill(32, 60, 16, 4, p.face)
        fill(32, 58, 16, 2, p.accent)
        // Right & Left Legs
        fill(0, 16, 16, 16, p.pants)
        fill(0, 29, 16, 3, "#101218")
        fill(16, 48, 16, 16, p.pants)
        fill(16, 61, 16, 3, "#101218")

        FileOutputStream(file).use { bmp.compress(Bitmap.CompressFormat.PNG, 100, it) }
        bmp.recycle()
    }

    private fun generateCapePng(file: File, p: PresetCape) {
        val bmp = Bitmap.createBitmap(64, 32, Bitmap.Config.ARGB_8888)
        val c = Canvas(bmp)
        val paint = Paint().apply { isAntiAlias = false }
        fun fill(x: Int, y: Int, w: Int, h: Int, hex: String) {
            paint.color = Color.parseColor(hex)
            c.drawRect(x.toFloat(), y.toFloat(), (x + w).toFloat(), (y + h).toFloat(), paint)
        }
        // Standard 64x32 Minecraft Cape layout (front face at x=1..11, y=1..17; back face at x=12..22, y=1..17)
        fill(0, 0, 22, 17, p.bg)
        // Trim border
        fill(1, 1, 10, 1, p.stripe)
        fill(1, 16, 10, 1, p.stripe)
        // Stylized "S" Silk Emblem centered on cape back (x=1..11, y=1..17)
        fill(3, 4, 6, 2, p.emblem)
        fill(3, 6, 2, 2, p.emblem)
        fill(3, 8, 6, 2, p.stripe)
        fill(7, 10, 2, 2, p.emblem)
        fill(3, 12, 6, 2, p.emblem)
        // Elytra wing matching pattern (x=22..46, y=0..22)
        fill(22, 0, 24, 22, p.bg)
        fill(24, 2, 10, 18, p.stripe)
        fill(26, 4, 6, 14, p.emblem)

        FileOutputStream(file).use { bmp.compress(Bitmap.CompressFormat.PNG, 100, it) }
        bmp.recycle()
    }
}

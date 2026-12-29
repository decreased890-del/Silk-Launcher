package com.falcon.launcher

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import android.media.MediaMetadataRetriever
import android.net.Uri
import org.json.JSONArray
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.net.HttpURLConnection
import java.net.URL
import java.util.Locale
import kotlin.math.max
import kotlin.math.min

/**
 * Manages live video & static wallpapers for Silk Launcher:
 * - Browses Minecraft live wallpapers from MotionBGs (motionbgs.com/tag:minecraft/) and MoeWalls (moewalls.com/tag/minecraft/)
 * - Downloads high-quality MP4/WebM locally for silky-smooth looping playback via WebView range-streaming
 * - Imports custom MP4/WebM/JPG/PNG from Android storage
 * - Dynamically extracts dominant vibrant colors (accent, glow, tint) for adaptive launcher theming
 */
object WallpaperManager {

    private const val DIR_NAME = "silk_wallpapers"
    private const val META_FILE = "meta.json"
    private const val USER_AGENT =
        "Mozilla/5.0 (Linux; Android 14; Pixel 8 Pro) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/128.0.0.0 Mobile Safari/537.36"

    data class AdaptiveTheme(
        val accent: String = "#7DD3FC",
        val accentRgb: String = "125, 211, 252",
        val accentSecondary: String = "#C4B5FD",
        val accentSecondaryRgb: String = "196, 181, 253",
        val surfaceTintRgb: String = "12, 18, 28",
        val glowRgb: String = "96, 185, 255",
    ) {
        fun toJson(): JSONObject = JSONObject()
            .put("accent", accent)
            .put("accentRgb", accentRgb)
            .put("accentSecondary", accentSecondary)
            .put("accentSecondaryRgb", accentSecondaryRgb)
            .put("surfaceTintRgb", surfaceTintRgb)
            .put("glowRgb", glowRgb)

        companion object {
            fun fromJson(obj: JSONObject?): AdaptiveTheme {
                if (obj == null) return AdaptiveTheme()
                return AdaptiveTheme(
                    accent = obj.optString("accent", "#7DD3FC"),
                    accentRgb = obj.optString("accentRgb", "125, 211, 252"),
                    accentSecondary = obj.optString("accentSecondary", "#C4B5FD"),
                    accentSecondaryRgb = obj.optString("accentSecondaryRgb", "196, 181, 253"),
                    surfaceTintRgb = obj.optString("surfaceTintRgb", "12, 18, 28"),
                    glowRgb = obj.optString("glowRgb", "96, 185, 255"),
                )
            }
        }
    }

    fun dir(context: Context): File = File(context.filesDir, DIR_NAME).apply { mkdirs() }

    fun mediaUrlFor(fileName: String): String =
        "https://appassets.androidplatform.net/silkmedia/wallpapers/$fileName"

    fun resolveMediaFile(context: Context, fileName: String): File? {
        if (fileName.contains("..") || fileName.contains("/") || fileName.contains("\\")) return null
        val f = File(dir(context), fileName)
        return if (f.exists() && f.isFile) f else null
    }

    fun getActiveVideoFile(context: Context): File? {
        val meta = loadMeta(context)
        val activeId = meta.optString("activeId", "default")
        if (activeId == "default") return null
        val items = meta.optJSONArray("items") ?: return null
        for (i in 0 until items.length()) {
            val item = items.optJSONObject(i) ?: continue
            if (item.optString("id") == activeId && item.optString("kind") == "video") {
                val fn = item.optString("fileName", "")
                if (fn.isNotEmpty()) {
                    val f = File(dir(context), fn)
                    if (f.isFile && isValidVideoFile(f)) return f
                }
            }
        }
        return null
    }

    private fun isValidVideoFile(file: File): Boolean {
        if (!file.isFile || file.length() < 16 * 1024L) return false
        return runCatching {
            val head = ByteArray(16)
            file.inputStream().use { if (it.read(head) < 12) return false }
            val box = String(head, 4, 4, Charsets.US_ASCII)
            if (box == "ftyp" || box == "moov" || box == "mdat" || box == "wide" || box == "free") return true
            head[0] == 0x1A.toByte() && head[1] == 0x45.toByte() && head[2] == 0xDF.toByte() && head[3] == 0xA3.toByte()
        }.getOrDefault(false)
    }

    private fun isValidImageFile(file: File): Boolean {
        if (!file.isFile || file.length() < 4 * 1024L) return false
        return runCatching {
            val head = ByteArray(12)
            file.inputStream().use { if (it.read(head) < 12) return false }
            val isJpeg = head[0] == 0xFF.toByte() && head[1] == 0xD8.toByte()
            val isPng = head[0] == 0x89.toByte() && head[1] == 0x50.toByte() && head[2] == 0x4E.toByte() && head[3] == 0x47.toByte()
            val isWebp = String(head, 0, 4, Charsets.US_ASCII) == "RIFF" && String(head, 8, 4, Charsets.US_ASCII) == "WEBP"
            isJpeg || isPng || isWebp
        }.getOrDefault(false)
    }

    private fun upgradeImageUrlToFullHd(url: String): List<String> {
        val out = LinkedHashSet<String>()
        if (!url.startsWith("https://") && !url.startsWith("http://")) return emptyList()
        val httpsUrl = url.replaceFirst("http://", "https://")
        // MotionBGs resize proxy: /i/c/364x205/d/media/... -> /media/...
        val mbgFull = httpsUrl.replace(Regex("""/i/c/\d+x\d+/[a-z]/"""), "/")
        if (mbgFull != httpsUrl) out.add(mbgFull)
        // MoeWalls / WordPress resized thumbnails: foo-364x205.jpg -> foo.jpg
        val wpFull = httpsUrl.replace(Regex("""-\d+x\d+(?=\.(?:jpg|jpeg|png|webp)(?:$|\?))""", RegexOption.IGNORE_CASE), "")
        if (wpFull != httpsUrl) out.add(wpFull)
        val noThumb = wpFull.replace(Regex("""-thumb(?=\.(?:jpg|jpeg|png|webp)(?:$|\?))""", RegexOption.IGNORE_CASE), "")
        if (noThumb != wpFull) out.add(noThumb)
        out.add(httpsUrl)
        return out.toList()
    }

    private fun loadMeta(context: Context): JSONObject {
        val f = File(dir(context), META_FILE)
        if (!f.exists()) {
            return JSONObject()
                .put("activeId", "default")
                .put("adaptiveThemeEnabled", true)
                .put("items", JSONArray())
        }
        return runCatching { JSONObject(f.readText()) }.getOrElse {
            JSONObject()
                .put("activeId", "default")
                .put("adaptiveThemeEnabled", true)
                .put("items", JSONArray())
        }
    }

    private fun saveMeta(context: Context, meta: JSONObject) {
        val f = File(dir(context), META_FILE)
        f.writeText(meta.toString(2))
    }

    fun getStateJson(context: Context): String {
        val meta = loadMeta(context)
        val activeId = meta.optString("activeId", "default")
        val adaptiveEnabled = meta.optBoolean("adaptiveThemeEnabled", true)
        val rawItems = meta.optJSONArray("items") ?: JSONArray()
        val validItems = JSONArray()
        var activeObj: JSONObject? = null
        for (i in 0 until rawItems.length()) {
            val item = rawItems.optJSONObject(i) ?: continue
            val fileName = item.optString("fileName", "")
            val f = File(dir(context), fileName)
            if (!f.exists()) continue
            val enriched = JSONObject(item.toString())
            enriched.put("mediaUrl", mediaUrlFor(fileName))
            val thumbFile = item.optString("thumbFile", "")
            if (thumbFile.isNotEmpty() && File(dir(context), thumbFile).exists()) {
                enriched.put("thumbUrl", mediaUrlFor(thumbFile))
            }
            validItems.put(enriched)
            if (item.optString("id") == activeId) activeObj = enriched
        }
        val activeTheme = if (activeObj != null) {
            AdaptiveTheme.fromJson(activeObj.optJSONObject("theme"))
        } else {
            AdaptiveTheme()
        }
        return JSONObject()
            .put("activeId", if (activeObj != null) activeId else "default")
            .put("active", activeObj ?: JSONObject.NULL)
            .put("adaptiveThemeEnabled", adaptiveEnabled)
            .put("theme", activeTheme.toJson())
            .put("items", validItems)
            .toString()
    }

    fun selectWallpaper(context: Context, id: String): String {
        val meta = loadMeta(context)
        meta.put("activeId", id)
        saveMeta(context, meta)
        return getStateJson(context)
    }

    fun setAdaptiveTheme(context: Context, enabled: Boolean): String {
        val meta = loadMeta(context)
        meta.put("adaptiveThemeEnabled", enabled)
        saveMeta(context, meta)
        return getStateJson(context)
    }

    fun deleteWallpaper(context: Context, id: String): String {
        val meta = loadMeta(context)
        val items = meta.optJSONArray("items") ?: JSONArray()
        val next = JSONArray()
        for (i in 0 until items.length()) {
            val item = items.optJSONObject(i) ?: continue
            if (item.optString("id") == id) {
                val fn = item.optString("fileName", "")
                if (fn.isNotEmpty()) File(dir(context), fn).delete()
                val tf = item.optString("thumbFile", "")
                if (tf.isNotEmpty()) File(dir(context), tf).delete()
            } else {
                next.put(item)
            }
        }
        meta.put("items", next)
        if (meta.optString("activeId") == id) meta.put("activeId", "default")
        saveMeta(context, meta)
        return getStateJson(context)
    }

    fun importFromUri(context: Context, uri: Uri, displayName: String?): String {
        val mime = context.contentResolver.getType(uri) ?: ""
        val lowerName = (displayName ?: uri.lastPathSegment ?: "wallpaper").lowercase(Locale.US)
        val isVideo = mime.startsWith("video/") || lowerName.endsWith(".mp4") || lowerName.endsWith(".webm") || lowerName.endsWith(".mkv") || lowerName.endsWith(".mov")
        val ext = when {
            lowerName.endsWith(".webm") || mime.contains("webm") -> "webm"
            isVideo -> "mp4"
            lowerName.endsWith(".png") || mime.contains("png") -> "png"
            lowerName.endsWith(".webp") || mime.contains("webp") -> "webp"
            else -> "jpg"
        }
        val id = "local_${System.currentTimeMillis()}"
        val fileName = "$id.$ext"
        val outFile = File(dir(context), fileName)
        context.contentResolver.openInputStream(uri)?.use { input ->
            FileOutputStream(outFile).use { output -> input.copyTo(output) }
        } ?: throw IllegalStateException("Could not open selected wallpaper file")

        var thumbFileName = ""
        val theme = if (isVideo) {
            val frame = extractVideoKeyframe(outFile)
            if (frame != null) {
                thumbFileName = "${id}_thumb.jpg"
                FileOutputStream(File(dir(context), thumbFileName)).use {
                    frame.compress(Bitmap.CompressFormat.JPEG, 82, it)
                }
                val t = extractAdaptiveTheme(frame)
                frame.recycle()
                t
            } else {
                AdaptiveTheme()
            }
        } else {
            val bmp = BitmapFactory.decodeFile(outFile.absolutePath)
            if (bmp != null) {
                val t = extractAdaptiveTheme(bmp)
                bmp.recycle()
                t
            } else {
                AdaptiveTheme()
            }
        }

        val cleanTitle = (displayName ?: "Custom Wallpaper").substringAfterLast('/').substringBeforeLast('.').ifBlank { "Custom Wallpaper" }
        val meta = loadMeta(context)
        val items = meta.optJSONArray("items") ?: JSONArray()
        items.put(
            JSONObject()
                .put("id", id)
                .put("title", cleanTitle)
                .put("source", "local")
                .put("kind", if (isVideo) "video" else "image")
                .put("fileName", fileName)
                .put("thumbFile", thumbFileName)
                .put("theme", theme.toJson())
        )
        meta.put("items", items)
        meta.put("activeId", id)
        saveMeta(context, meta)
        return getStateJson(context)
    }

    // ---- Remote Catalog Scraping (MotionBGs & MoeWalls Minecraft Live Wallpapers) ----

    fun fetchCatalogJson(source: String, page: Int): String {
        val entries = JSONArray()
        val errors = mutableListOf<String>()
        if (source == "all" || source == "motionbgs") {
            runCatching {
                val url = if (page <= 1) "https://motionbgs.com/tag:minecraft/" else "https://motionbgs.com/tag:minecraft/page/$page/"
                val html = httpGetText(url)
                parseMotionBgsHtml(html, entries)
            }.onFailure { errors.add("motionbgs: ${it.message}") }
        }
        if (source == "all" || source == "moewalls") {
            runCatching {
                val url = if (page <= 1) "https://moewalls.com/tag/minecraft/" else "https://moewalls.com/tag/minecraft/page/$page/"
                val html = httpGetText(url)
                parseMoeWallsHtml(html, entries)
            }.onFailure { errors.add("moewalls: ${it.message}") }
        }
        if (entries.length() == 0) {
            // Curated direct Minecraft entries on MotionBGs & MoeWalls so the catalog always loads even on strict mobile networks
            appendCuratedCatalog(source, entries)
        }
        return JSONObject()
            .put("source", source)
            .put("page", page)
            .put("items", entries)
            .put("warnings", JSONArray(errors))
            .toString()
    }

    fun downloadAndApply(
        context: Context,
        id: String,
        title: String,
        source: String,
        pageUrl: String,
        thumbUrl: String,
        previewVideoUrl: String,
        onProgress: (Int) -> Unit
    ): String {
        val safeId = id.replace(Regex("[^a-zA-Z0-9_-]"), "_").take(48).ifBlank { "wp_${System.currentTimeMillis()}" }
        onProgress(8)

        // Resolve all candidate HD MP4/WebM URLs from the wallpaper detail page + direct CDN conventions
        val videoCandidates = LinkedHashSet<String>()
        val hdImageCandidates = LinkedHashSet<String>()
        if (previewVideoUrl.startsWith("https://")) videoCandidates.add(previewVideoUrl)
        if (pageUrl.startsWith("https://")) {
            runCatching {
                val pageHtml = httpGetText(pageUrl)
                videoCandidates.addAll(extractVideoUrlsFromDetailPage(pageHtml, pageUrl))
                hdImageCandidates.addAll(extractHdImageUrlsFromDetailPage(pageHtml, pageUrl))
            }
        }
        // MotionBGs direct HD MP4 & preview MP4 conventions:
        //   /media/<id>/<slug>.jpg  ->  /dl/hd/<id>, /media/<id>/<slug>.960x540.mp4, /media/<id>/<slug>.mp4
        val motionIdMatch = Regex("""motionbgs\.com/(?:i/c/[^/]+/)?media/(\d+)/([^/?#]+)""", RegexOption.IGNORE_CASE)
            .find(thumbUrl.ifBlank { pageUrl })
        if (motionIdMatch != null) {
            val mid = motionIdMatch.groupValues[1]
            val baseSlug = motionIdMatch.groupValues[2].replace(Regex("""(?:\.\d+x\d+)?\.(?:jpg|jpeg|png|webp)$""", RegexOption.IGNORE_CASE), "")
            videoCandidates.add("https://motionbgs.com/dl/hd/$mid")
            videoCandidates.add("https://motionbgs.com/media/$mid/$baseSlug.960x540.mp4")
            videoCandidates.add("https://motionbgs.com/media/$mid/$baseSlug.mp4")
            videoCandidates.add("https://motionbgs.com/dl/4k/$mid")
        }
        val motionPageId = Regex("""motionbgs\.com/(\d+)-""", RegexOption.IGNORE_CASE).find(pageUrl)?.groupValues?.get(1)
        if (!motionPageId.isNullOrBlank()) {
            videoCandidates.add("https://motionbgs.com/dl/hd/$motionPageId")
            videoCandidates.add("https://motionbgs.com/dl/4k/$motionPageId")
        }
        for (imgU in upgradeImageUrlToFullHd(thumbUrl)) {
            hdImageCandidates.add(imgU)
            if (imgU.contains("motionbgs.com/media/", true)) {
                val mp4960 = imgU.replace(Regex("""\.(?:jpg|jpeg|png|webp)(?:\?.*)?$""", RegexOption.IGNORE_CASE), ".960x540.mp4")
                val mp4Full = imgU.replace(Regex("""\.(?:jpg|jpeg|png|webp)(?:\?.*)?$""", RegexOption.IGNORE_CASE), ".mp4")
                if (mp4960.endsWith(".mp4", true)) videoCandidates.add(mp4960)
                if (mp4Full.endsWith(".mp4", true)) videoCandidates.add(mp4Full)
            }
            // MoeWalls preview MP4 convention: /wp-content/uploads/YYYY/MM/slug-thumb.jpg -> static.moewalls.com/videos/preview/YYYY/slug-preview.mp4
            val moeMatch = Regex("""moewalls\.com/wp-content/uploads/(\d{4})/\d{2}/([^/?#]+?)(?:-thumb|-preview)?\.(?:jpg|jpeg|png|webp)""", RegexOption.IGNORE_CASE).find(imgU)
            if (moeMatch != null) {
                val yr = moeMatch.groupValues[1]
                val slug = moeMatch.groupValues[2]
                videoCandidates.add("https://static.moewalls.com/videos/preview/$yr/$slug-preview.mp4")
                videoCandidates.add("https://static.moewalls.com/videos/$yr/$slug.mp4")
            }
        }
        onProgress(20)

        val referer = pageUrl.ifBlank { if (source == "moewalls") "https://moewalls.com/" else "https://motionbgs.com/" }
        var isVideo = false
        var ext = "jpg"
        val tmpFile = File(dir(context), "${safeId}.part")
        var downloaded = false

        // 1. Try every HD MP4/WebM video candidate first, verifying real MP4/WebM magic bytes (never saving HTML!)
        for (cand in videoCandidates) {
            runCatching {
                if (tmpFile.exists()) tmpFile.delete()
                downloadBinary(cand, referer, tmpFile) { pct -> onProgress(20 + (pct * 68) / 100) }
                if (isValidVideoFile(tmpFile)) {
                    isVideo = true
                    ext = if (cand.contains(".webm", true)) "webm" else "mp4"
                    downloaded = true
                } else {
                    tmpFile.delete()
                }
            }.onFailure { tmpFile.delete() }
            if (downloaded) break
        }

        // 2. If host blocked direct MP4, download the highest-resolution full HD image (skipping low-res thumbnails)
        if (!downloaded) {
            for (cand in hdImageCandidates) {
                runCatching {
                    if (tmpFile.exists()) tmpFile.delete()
                    downloadBinary(cand, referer, tmpFile) { pct -> onProgress(20 + (pct * 68) / 100) }
                    if (isValidImageFile(tmpFile)) {
                        val opts = BitmapFactory.Options().apply { inJustDecodeBounds = true }
                        BitmapFactory.decodeFile(tmpFile.absolutePath, opts)
                        // Accept crisp HD images (>= 720px wide) or last-resort fallback if nothing larger exists
                        if (opts.outWidth >= 720 || cand == hdImageCandidates.last()) {
                            isVideo = false
                            ext = when {
                                cand.contains(".png", true) -> "png"
                                cand.contains(".webp", true) -> "webp"
                                else -> "jpg"
                            }
                            downloaded = true
                        } else {
                            tmpFile.delete()
                        }
                    } else {
                        tmpFile.delete()
                    }
                }.onFailure { tmpFile.delete() }
                if (downloaded) break
            }
        }

        if (!downloaded || !tmpFile.isFile) {
            throw IllegalStateException("Could not download HD video or image for $title (try another wallpaper or Import Video)")
        }

        val fileName = "${safeId}.$ext"
        val outFile = File(dir(context), fileName)
        if (outFile.exists()) outFile.delete()
        tmpFile.renameTo(outFile)
        onProgress(90)

        var thumbFileName = ""
        val theme = if (isVideo) {
            val frame = extractVideoKeyframe(outFile)
            if (frame != null) {
                thumbFileName = "${safeId}_thumb.jpg"
                FileOutputStream(File(dir(context), thumbFileName)).use {
                    frame.compress(Bitmap.CompressFormat.JPEG, 92, it)
                }
                val t = extractAdaptiveTheme(frame)
                frame.recycle()
                t
            } else {
                AdaptiveTheme()
            }
        } else {
            val bmp = BitmapFactory.decodeFile(outFile.absolutePath)
            if (bmp != null) {
                val t = extractAdaptiveTheme(bmp)
                bmp.recycle()
                t
            } else {
                AdaptiveTheme()
            }
        }

        val meta = loadMeta(context)
        val items = meta.optJSONArray("items") ?: JSONArray()
        val filtered = JSONArray()
        for (i in 0 until items.length()) {
            val existing = items.optJSONObject(i) ?: continue
            if (existing.optString("id") != safeId) filtered.put(existing)
        }
        filtered.put(
            JSONObject()
                .put("id", safeId)
                .put("title", title.ifBlank { "Minecraft Live Wallpaper" })
                .put("source", source)
                .put("kind", if (isVideo) "video" else "image")
                .put("fileName", fileName)
                .put("thumbFile", thumbFileName)
                .put("pageUrl", pageUrl)
                .put("theme", theme.toJson())
        )
        meta.put("items", filtered)
        meta.put("activeId", safeId)
        saveMeta(context, meta)
        onProgress(100)
        return getStateJson(context)
    }

    private fun parseMotionBgsHtml(html: String, out: JSONArray) {
        val seen = HashSet<String>()
        // Match wallpaper cards: href="/slug" or "https://motionbgs.com/slug" containing img src / data-src and title/alt
        val cardRegex = Regex(
            """<a[^>]+href="(https?://motionbgs\.com/[^"#?]+|/[^"#?:]+)"[^>]*>(.*?)</a>""",
            setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL)
        )
        val imgRegex = Regex("""(?:data-src|src)=["']((?:https?://[^"']+|/[^"']*media/[^"']+)\.(?:jpg|jpeg|png|webp)[^"']*)["']""", RegexOption.IGNORE_CASE)
        val videoRegex = Regex("""(?:data-src|src)=["']((?:https?://[^"']+|/[^"']*media/[^"']+)\.(?:mp4|webm)[^"']*)["']""", RegexOption.IGNORE_CASE)
        val altRegex = Regex("""alt=["']([^"']{3,120})["']""", RegexOption.IGNORE_CASE)

        for (m in cardRegex.findAll(html)) {
            if (out.length() >= 36) break
            var href = m.groupValues[1]
            val inner = m.groupValues[2]
            if (href.startsWith("/")) href = "https://motionbgs.com$href"
            if (href.contains("/tag:") || href.contains("/page/") || href.endsWith("motionbgs.com/")) continue
            if (!seen.add(href)) continue
            val rawThumb = imgRegex.find(inner)?.groupValues?.get(1)?.let {
                if (it.startsWith("/")) "https://motionbgs.com$it" else it
            } ?: continue
            val thumb = upgradeImageUrlToFullHd(rawThumb).firstOrNull() ?: rawThumb
            val preview = videoRegex.find(inner)?.groupValues?.get(1)?.let {
                if (it.startsWith("/")) "https://motionbgs.com$it" else it
            } ?: ""
            val title = (altRegex.find(inner)?.groupValues?.get(1) ?: href.substringAfterLast('/').replace('-', ' '))
                .replace("&amp;", "&").replace("&#039;", "'").trim()
            if (title.length < 3) continue
            out.put(
                JSONObject()
                    .put("id", "mbg_" + href.substringAfterLast('/').take(32))
                    .put("title", title)
                    .put("source", "motionbgs")
                    .put("pageUrl", href)
                    .put("thumbUrl", thumb)
                    .put("previewVideoUrl", preview)
            )
        }
    }

    private fun parseMoeWallsHtml(html: String, out: JSONArray) {
        val seen = HashSet<String>()
        val articleRegex = Regex(
            """<article[^>]*>(.*?)</article>""",
            setOf(RegexOption.IGNORE_CASE, RegexOption.DOT_MATCHES_ALL)
        )
        val hrefRegex = Regex("""href="(https://moewalls\.com/[^"#?]+/)"""", RegexOption.IGNORE_CASE)
        val imgRegex = Regex("""(?:data-src|src)="(https://moewalls\.com/wp-content/uploads/[^"]+\.(?:jpg|jpeg|png|webp)[^"]*)"""", RegexOption.IGNORE_CASE)
        val videoRegex = Regex("""(?:data-src|src)="(https://[^"]+\.(?:mp4|webm)[^"]*)"""", RegexOption.IGNORE_CASE)
        val titleRegex = Regex("""(?:title|alt)="([^"]{3,120})"""", RegexOption.IGNORE_CASE)

        for (m in articleRegex.findAll(html)) {
            if (out.length() >= 48) break
            val block = m.groupValues[1]
            val href = hrefRegex.find(block)?.groupValues?.get(1) ?: continue
            if (href.contains("/tag/") || href.contains("/category/")) continue
            if (!seen.add(href)) continue
            val rawThumb = imgRegex.find(block)?.groupValues?.get(1) ?: continue
            val thumb = upgradeImageUrlToFullHd(rawThumb).firstOrNull() ?: rawThumb
            val preview = videoRegex.find(block)?.groupValues?.get(1) ?: ""
            val rawTitle = titleRegex.find(block)?.groupValues?.get(1) ?: href.trimEnd('/').substringAfterLast('/').replace('-', ' ')
            val title = rawTitle.replace(" Live Wallpaper", "", true).replace("&amp;", "&").replace("&#8211;", "-").trim()
            out.put(
                JSONObject()
                    .put("id", "moe_" + href.trimEnd('/').substringAfterLast('/').take(32))
                    .put("title", title)
                    .put("source", "moewalls")
                    .put("pageUrl", href)
                    .put("thumbUrl", thumb)
                    .put("previewVideoUrl", preview)
            )
        }
    }

    private fun extractVideoUrlsFromDetailPage(html: String, baseUrl: String): List<String> {
        val candidates = LinkedHashSet<String>()
        val host = runCatching { URL(baseUrl).let { "${it.protocol}://${it.host}" } }.getOrDefault("")
        val patterns = listOf(
            Regex("""<source[^>]+src=["'](https?://[^"']+\.(?:mp4|webm)[^"']*)["']""", RegexOption.IGNORE_CASE),
            Regex("""<video[^>]+src=["'](https?://[^"']+\.(?:mp4|webm)[^"']*)["']""", RegexOption.IGNORE_CASE),
            Regex("""(?:data-url|data-src|data-video|data-mp4|contentUrl|og:video)[^"'h]+(https?://[^"'\s\\]+\.(?:mp4|webm)[^"'\s\\]*)""", RegexOption.IGNORE_CASE),
            Regex("""href=["'](https?://[^"']+\.(?:mp4|webm)[^"']*)["']""", RegexOption.IGNORE_CASE),
            Regex("""href=["'](/dl/(?:hd|4k)/\d+[^"']*)["']""", RegexOption.IGNORE_CASE),
            Regex("""src=["'](/media/[^"']+\.(?:mp4|webm)[^"']*)["']""", RegexOption.IGNORE_CASE),
            Regex("""(https?://static\.moewalls\.com/[^"'\s\\]+\.(?:mp4|webm)[^"'\s\\]*)""", RegexOption.IGNORE_CASE),
            Regex("""(https?://motionbgs\.com/(?:media|dl)/[^"'\s\\]+)""", RegexOption.IGNORE_CASE),
        )
        for (re in patterns) {
            for (m in re.findAll(html)) {
                var u = m.groupValues[1].replace("&amp;", "&").replace("\\/", "/")
                if (u.startsWith("/") && host.isNotEmpty()) u = "$host$u"
                if (u.startsWith("http://")) u = u.replaceFirst("http://", "https://")
                if (u.startsWith("https://")) candidates.add(u)
            }
        }
        // Rank full HD .mp4 ahead of preview clips & webm
        return candidates.sortedBy { u ->
            when {
                !u.contains("preview", true) && u.contains(".mp4", true) -> 0
                u.contains(".mp4", true) -> 1
                else -> 2
            }
        }
    }

    private fun extractHdImageUrlsFromDetailPage(html: String, baseUrl: String): List<String> {
        val candidates = LinkedHashSet<String>()
        val host = runCatching { URL(baseUrl).let { "${it.protocol}://${it.host}" } }.getOrDefault("")
        val patterns = listOf(
            Regex("""property=["']og:image["'][^>]+content=["']([^"']+)["']""", RegexOption.IGNORE_CASE),
            Regex("""content=["']([^"']+)["'][^>]+property=["']og:image["']""", RegexOption.IGNORE_CASE),
            Regex("""poster=["']([^"']+\.(?:jpg|jpeg|png|webp)[^"']*)["']""", RegexOption.IGNORE_CASE),
            Regex("""(https?://motionbgs\.com/media/[^"'\s\\]+\.(?:jpg|jpeg|png|webp))""", RegexOption.IGNORE_CASE),
            Regex("""(https?://moewalls\.com/wp-content/uploads/[^"'\s\\]+\.(?:jpg|jpeg|png|webp))""", RegexOption.IGNORE_CASE),
        )
        for (re in patterns) {
            for (m in re.findAll(html)) {
                var u = m.groupValues[1].replace("&amp;", "&").replace("\\/", "/")
                if (u.startsWith("/") && host.isNotEmpty()) u = "$host$u"
                for (up in upgradeImageUrlToFullHd(u)) candidates.add(up)
            }
        }
        return candidates.toList()
    }

    private fun appendCuratedCatalog(source: String, out: JSONArray) {
        data class Curated(val id: String, val title: String, val src: String, val page: String, val thumb: String)
        val list = listOf(
            Curated("mbg_mc_cherry_blossom", "Minecraft Cherry Blossom Night", "motionbgs", "https://motionbgs.com/minecraft-cherry-blossom-night", "https://motionbgs.com/media/5636/minecraft-cherry-blossom-night.jpg"),
            Curated("mbg_mc_sunset_house", "Minecraft Cozy Lakeside Sunset", "motionbgs", "https://motionbgs.com/minecraft-sunset-house", "https://motionbgs.com/media/4193/minecraft-sunset-house.jpg"),
            Curated("mbg_mc_rainy_village", "Minecraft Rainy Lantern Village", "motionbgs", "https://motionbgs.com/minecraft-rainy-village", "https://motionbgs.com/media/4821/minecraft-rainy-village.jpg"),
            Curated("moe_mc_shader_sunrise", "Minecraft Shaders Golden Sunrise", "moewalls", "https://moewalls.com/games/minecraft-shaders-sunrise-live-wallpaper/", "https://moewalls.com/wp-content/uploads/2024/01/minecraft-shaders-sunrise-thumb.jpg"),
            Curated("moe_mc_end_portal", "Minecraft Starlit End Dimension", "moewalls", "https://moewalls.com/games/minecraft-end-dimension-live-wallpaper/", "https://moewalls.com/wp-content/uploads/2024/02/minecraft-end-dimension-thumb.jpg"),
            Curated("moe_mc_snowy_cabin", "Minecraft Snowy Cabin Fireplace", "moewalls", "https://moewalls.com/games/minecraft-snowy-cabin-live-wallpaper/", "https://moewalls.com/wp-content/uploads/2023/12/minecraft-snowy-cabin-thumb.jpg"),
        )
        for (c in list) {
            if (source == "all" || source == c.src) {
                out.put(
                    JSONObject()
                        .put("id", c.id)
                        .put("title", c.title)
                        .put("source", c.src)
                        .put("pageUrl", c.page)
                        .put("thumbUrl", c.thumb)
                        .put("previewVideoUrl", "")
                )
            }
        }
    }

    // ---- Adaptive Color Extraction (Dominant Vibrant Palette from Video Keyframe / Image) ----

    private fun extractVideoKeyframe(file: File): Bitmap? {
        val mmr = MediaMetadataRetriever()
        return try {
            mmr.setDataSource(file.absolutePath)
            mmr.getFrameAtTime(1_000_000L, MediaMetadataRetriever.OPTION_CLOSEST_SYNC)
                ?: mmr.getFrameAtTime(0L)
        } catch (_: Throwable) {
            null
        } finally {
            runCatching { mmr.release() }
        }
    }

    fun extractAdaptiveTheme(src: Bitmap): AdaptiveTheme {
        val small = Bitmap.createScaledBitmap(src, 48, 27, true)
        val hsv = FloatArray(3)
        // Quantize hue into 24 buckets weighted by saturation * luminance vibrancy
        val bucketWeight = FloatArray(24)
        val bucketR = FloatArray(24)
        val bucketG = FloatArray(24)
        val bucketB = FloatArray(24)
        var avgR = 0f; var avgG = 0f; var avgB = 0f; var avgCount = 0f

        for (y in 0 until small.height) {
            for (x in 0 until small.width) {
                val c = small.getPixel(x, y)
                val r = Color.red(c)
                val g = Color.green(c)
                val b = Color.blue(c)
                avgR += r; avgG += g; avgB += b; avgCount += 1f
                Color.RGBToHSV(r, g, b, hsv)
                val s = hsv[1]
                val v = hsv[2]
                if (v < 0.14f || v > 0.96f) continue
                val weight = (0.15f + s * s * 2.5f) * (0.4f + v)
                val bi = ((hsv[0] / 15f).toInt()).coerceIn(0, 23)
                bucketWeight[bi] += weight
                bucketR[bi] += r * weight
                bucketG[bi] += g * weight
                bucketB[bi] += b * weight
            }
        }
        small.recycle()

        var best = 0
        for (i in 1 until 24) if (bucketWeight[i] > bucketWeight[best]) best = i
        var second = (best + 4) % 24
        var secondScore = -1f
        for (i in 0 until 24) {
            val dist = min((i - best + 24) % 24, (best - i + 24) % 24)
            if (dist >= 3 && bucketWeight[i] > secondScore) {
                secondScore = bucketWeight[i]
                second = i
            }
        }

        fun boostVibrant(bi: Int, fallbackHex: Int): Triple<Int, Int, Int> {
            val w = bucketWeight[bi]
            val r0 = if (w > 0.01f) (bucketR[bi] / w).toInt() else Color.red(fallbackHex)
            val g0 = if (w > 0.01f) (bucketG[bi] / w).toInt() else Color.green(fallbackHex)
            val b0 = if (w > 0.01f) (bucketB[bi] / w).toInt() else Color.blue(fallbackHex)
            val outHsv = FloatArray(3)
            Color.RGBToHSV(r0, g0, b0, outHsv)
            // Keep UI accent crisp, readable, and vivid against dark liquid glass
            outHsv[1] = outHsv[1].coerceIn(0.42f, 0.85f)
            outHsv[2] = outHsv[2].coerceIn(0.76f, 0.98f)
            val boosted = Color.HSVToColor(outHsv)
            return Triple(Color.red(boosted), Color.green(boosted), Color.blue(boosted))
        }

        val (ar, ag, ab) = boostVibrant(best, Color.parseColor("#7DD3FC"))
        val (sr, sg, sb) = boostVibrant(second, Color.parseColor("#C4B5FD"))
        val tr = max(8, min(32, ((avgR / max(1f, avgCount)) * 0.16f).toInt()))
        val tg = max(10, min(34, ((avgG / max(1f, avgCount)) * 0.16f).toInt()))
        val tb = max(14, min(42, ((avgB / max(1f, avgCount)) * 0.18f).toInt()))

        return AdaptiveTheme(
            accent = String.format(Locale.US, "#%02X%02X%02X", ar, ag, ab),
            accentRgb = "$ar, $ag, $ab",
            accentSecondary = String.format(Locale.US, "#%02X%02X%02X", sr, sg, sb),
            accentSecondaryRgb = "$sr, $sg, $sb",
            surfaceTintRgb = "$tr, $tg, $tb",
            glowRgb = "$ar, $ag, $ab",
        )
    }

    // ---- HTTP Helpers ----

    private fun httpGetText(urlStr: String): String {
        val conn = (URL(urlStr).openConnection() as HttpURLConnection).apply {
            connectTimeout = 10_000
            readTimeout = 12_000
            instanceFollowRedirects = true
            setRequestProperty("User-Agent", USER_AGENT)
            setRequestProperty("Accept", "text/html,application/xhtml+xml,*/*")
        }
        return try {
            if (conn.responseCode !in 200..299) throw IllegalStateException("HTTP ${conn.responseCode}")
            conn.inputStream.bufferedReader().use { it.readText() }
        } finally {
            conn.disconnect()
        }
    }

    private fun downloadBinary(urlStr: String, referer: String, outFile: File, onPct: (Int) -> Unit) {
        val conn = (URL(urlStr).openConnection() as HttpURLConnection).apply {
            connectTimeout = 15_000
            readTimeout = 30_000
            instanceFollowRedirects = true
            setRequestProperty("User-Agent", USER_AGENT)
            setRequestProperty("Referer", referer)
        }
        try {
            if (conn.responseCode !in 200..299) throw IllegalStateException("Download HTTP ${conn.responseCode}")
            val total = conn.contentLengthLong
            var done = 0L
            val buf = ByteArray(16 * 1024)
            conn.inputStream.use { input ->
                FileOutputStream(outFile).use { output ->
                    while (true) {
                        val n = input.read(buf)
                        if (n <= 0) break
                        output.write(buf, 0, n)
                        done += n
                        if (total > 0) onPct(((done * 100L) / total).toInt().coerceIn(0, 100))
                    }
                }
            }
        } finally {
            conn.disconnect()
        }
    }
}

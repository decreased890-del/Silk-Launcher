package com.falcon.launcher

import android.annotation.SuppressLint
import android.app.ActivityManager
import android.app.ApplicationExitInfo
import android.app.Dialog
import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.graphics.Matrix
import android.graphics.SurfaceTexture
import android.media.MediaPlayer
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.view.Surface
import android.view.TextureView
import android.view.View
import android.view.ViewGroup
import android.view.WindowManager
import android.webkit.CookieManager
import android.webkit.JavascriptInterface
import android.webkit.WebChromeClient
import android.webkit.WebResourceRequest
import android.webkit.WebResourceResponse
import android.webkit.WebSettings
import android.webkit.WebView
import android.webkit.WebViewClient
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.TextView
import android.widget.Toast
import androidx.activity.OnBackPressedCallback
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AppCompatActivity
import androidx.core.content.pm.PackageInfoCompat
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.webkit.WebViewAssetLoader
import com.falcon.launcher.controls.ControlLayoutManager
import com.falcon.launcher.controls.ControlsEditorActivity
import com.falcon.launcher.controls.TouchLayoutConfig
import org.json.JSONObject
import java.io.ByteArrayInputStream
import java.io.File
import java.io.FileInputStream
import java.io.InputStream
import java.io.RandomAccessFile
import java.nio.charset.StandardCharsets
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.Executors

class LauncherActivity : AppCompatActivity(), NativeBridge.LauncherHostCallbacks {

    private lateinit var webView: WebView
    private lateinit var wallpaperTextureView: TextureView
    private var wallpaperPlayer: MediaPlayer? = null
    private var wallpaperSurface: Surface? = null
    private var activeVideoPath: String? = null
    private var signInDialog: Dialog? = null
    private var activeSignInId: Long = -1L
    private val rpcExecutor = Executors.newSingleThreadExecutor()
    private val mediaExecutor = Executors.newFixedThreadPool(2)

    private val gameLauncher = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        if (::webView.isInitialized) webView.onResume()
        recordAndroidGameExitReasons()
        NativeBridge.nativeLauncherNotifyGameExited()
    }

    private val editorLauncher = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        notifyControlsChanged()
    }

    private val importControlsPicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null) importControlsFromUri(uri)
    }

    private val importWallpaperPicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        val name = queryDisplayName(uri)
        mediaExecutor.execute {
            runCatching {
                val importWp = WallpaperManager.importFromUri(this, uri, name)
                emitMediaEvent("wallpapersChanged", JSONObject(importWp))
                runOnUiThread {
                    syncNativeVideoWallpaper()
                    Toast.makeText(this, "Applied custom wallpaper & adaptive theme", Toast.LENGTH_SHORT).show()
                }
            }.onFailure { err ->
                runOnUiThread { Toast.makeText(this, "Wallpaper import failed: ${err.message}", Toast.LENGTH_LONG).show() }
            }
        }
    }

    private val importSkinPicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        val name = queryDisplayName(uri)
        mediaExecutor.execute {
            runCatching {
                val stateJson = SkinManager.importSkinPng(this, uri, name)
                emitMediaEvent("skinsChanged", JSONObject(stateJson))
                runOnUiThread { Toast.makeText(this, "Equipped custom skin", Toast.LENGTH_SHORT).show() }
            }.onFailure { err ->
                runOnUiThread { Toast.makeText(this, "Skin import failed: ${err.message}", Toast.LENGTH_LONG).show() }
            }
        }
    }

    private val importCapePicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        val name = queryDisplayName(uri)
        mediaExecutor.execute {
            runCatching {
                val stateJson = SkinManager.importCapePng(this, uri, name)
                emitMediaEvent("skinsChanged", JSONObject(stateJson))
                runOnUiThread { Toast.makeText(this, "Equipped custom cape", Toast.LENGTH_SHORT).show() }
            }.onFailure { err ->
                runOnUiThread { Toast.makeText(this, "Cape import failed: ${err.message}", Toast.LENGTH_LONG).show() }
            }
        }
    }

    private fun queryDisplayName(uri: Uri): String? {
        return runCatching {
            contentResolver.query(uri, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
                if (c.moveToFirst()) c.getString(0) else null
            }
        }.getOrNull() ?: uri.lastPathSegment
    }

    private fun emitMediaEvent(eventName: String, data: JSONObject) {
        val evt = JSONObject()
            .put("type", "event")
            .put("event", eventName)
            .put("data", data)
            .toString()
        emitToWebView(evt)
    }

    private val exportControlsPicker = registerForActivityResult(ActivityResultContracts.CreateDocument("application/json")) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        runCatching {
            val activeFile = ControlLayoutManager.activeFileName(this)
            val json = ControlLayoutManager.exportLayoutJson(this, activeFile)
            contentResolver.openOutputStream(uri)?.bufferedWriter()?.use { it.write(json) }
            Toast.makeText(this, "Exported MJLauncher v8 JSON", Toast.LENGTH_SHORT).show()
        }.onFailure { err ->
            Toast.makeText(this, "Export failed: ${err.message}", Toast.LENGTH_LONG).show()
        }
    }

    private fun importControlsFromUri(uri: Uri) {
        runCatching {
            val raw = contentResolver.openInputStream(uri)?.bufferedReader()?.use { it.readText() }
                ?: throw IllegalArgumentException("Could not read selected file")
            val guessed = uri.lastPathSegment?.substringAfterLast('/')?.substringBeforeLast('.') ?: "Imported"
            val (_, res) = ControlLayoutManager.importFromJson(this, raw, guessed, activate = true)
            notifyControlsChanged()
            Toast.makeText(
                this,
                "Imported ${res.detectedFormat}: ${res.layout.name} (${res.layout.buttons.size}B/${res.layout.drawers.size}D/${res.layout.joysticks.size}J)",
                Toast.LENGTH_LONG
            ).show()
        }.onFailure { err ->
            Toast.makeText(this, "Import failed: ${err.message}", Toast.LENGTH_LONG).show()
        }
    }

    private fun notifyControlsChanged() {
        val evt = JSONObject()
            .put("type", "event")
            .put("event", "controlsChanged")
            .toString()
        emitToWebView(evt)
    }

    companion object {
        private const val LAUNCHER_ORIGIN_URL = "https://appassets.androidplatform.net/assets/launcher/index.html"
        private const val SHIM_SCRIPT = """
<script>
(function() {
  var listeners = [];
  window.__falconReceive = function(raw) {
    var ev = { data: raw };
    for (var i = 0; i < listeners.length; i++) {
      try { listeners[i](ev); } catch (e) { console.error(e); }
    }
  };
  window.chrome = window.chrome || {};
  window.chrome.webview = {
    postMessage: function(msg) {
      if (window.__falconNativeBridge) {
        window.__falconNativeBridge.postMessage(typeof msg === 'string' ? msg : JSON.stringify(msg));
      }
    },
    addEventListener: function(type, fn) {
      if (type === 'message' && typeof fn === 'function') listeners.push(fn);
    }
  };
})();
</script>
"""
    }

    @SuppressLint("SetJavaScriptEnabled")
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableImmersiveFullscreen()

        val dataDir = NativeBridge.falconDataDir(this).absolutePath
        val cacheDir = (externalCacheDir ?: cacheDir).absolutePath
        recordAndroidGameExitReasons()
        NativeBridge.nativeInitHost(dataDir, cacheDir, NativeBridge.DefaultHostCallbacks(this))

        val mock = intent.getBooleanExtra("mock", false)
        val mockState = intent.getStringExtra("mockState") ?: ""
        NativeBridge.nativeLauncherStart(this, mock, mockState)

        val assetLoader = WebViewAssetLoader.Builder()
            .addPathHandler("/assets/", WebViewAssetLoader.AssetsPathHandler(this))
            .build()

        wallpaperTextureView = TextureView(this).apply {
            visibility = View.INVISIBLE
            surfaceTextureListener = object : TextureView.SurfaceTextureListener {
                override fun onSurfaceTextureAvailable(st: SurfaceTexture, width: Int, height: Int) {
                    wallpaperSurface?.release()
                    wallpaperSurface = Surface(st)
                    startOrBindWallpaperPlayer()
                }
                override fun onSurfaceTextureSizeChanged(st: SurfaceTexture, width: Int, height: Int) {
                    applyWallpaperCenterCrop()
                }
                override fun onSurfaceTextureDestroyed(st: SurfaceTexture): Boolean {
                    releaseWallpaperPlayer()
                    wallpaperSurface?.release()
                    wallpaperSurface = null
                    return true
                }
                override fun onSurfaceTextureUpdated(st: SurfaceTexture) = Unit
            }
        }

        webView = WebView(this).apply {
            setBackgroundColor(Color.TRANSPARENT)
            setLayerType(View.LAYER_TYPE_HARDWARE, null)
            overScrollMode = View.OVER_SCROLL_NEVER
            isVerticalScrollBarEnabled = false
            isHorizontalScrollBarEnabled = false
            settings.javaScriptEnabled = true
            settings.domStorageEnabled = true
            settings.databaseEnabled = true
            settings.allowFileAccess = false
            settings.allowContentAccess = false
            settings.mediaPlaybackRequiresUserGesture = false
            settings.mixedContentMode = WebSettings.MIXED_CONTENT_NEVER_ALLOW
            settings.cacheMode = WebSettings.LOAD_NO_CACHE
            settings.useWideViewPort = true
            settings.loadWithOverviewMode = true

            addJavascriptInterface(JsBridge(), "__falconNativeBridge")
            addJavascriptInterface(AndroidSettingsJsBridge(), "falconAndroid")

            webChromeClient = WebChromeClient()
            webViewClient = object : WebViewClient() {
                override fun shouldInterceptRequest(view: WebView, request: WebResourceRequest): WebResourceResponse? {
                    val url = request.url.toString()
                    if (url == LAUNCHER_ORIGIN_URL || url.startsWith("$LAUNCHER_ORIGIN_URL#") || url.startsWith("$LAUNCHER_ORIGIN_URL?")) {
                        return buildInjectedLauncherHtml()
                    }
                    if (url.startsWith("https://appassets.androidplatform.net/silkmedia/")) {
                        return serveSilkMedia(request)
                    }
                    return assetLoader.shouldInterceptRequest(request.url)
                }

                override fun shouldOverrideUrlLoading(view: WebView, request: WebResourceRequest): Boolean {
                    val url = request.url.toString()
                    if (url.startsWith("https://appassets.androidplatform.net/")) return false
                    if (url.startsWith("https://")) {
                        NativeBridge.DefaultHostCallbacks(this@LauncherActivity).openUrl(url)
                    }
                    return true
                }
            }
        }

        val rootContainer = FrameLayout(this).apply {
            setBackgroundColor(Color.parseColor("#060A14"))
            addView(
                wallpaperTextureView,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT
                )
            )
            addView(
                webView,
                FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT,
                    ViewGroup.LayoutParams.MATCH_PARENT
                )
            )
        }
        setContentView(rootContainer)
        syncNativeVideoWallpaper()
        webView.loadUrl(LAUNCHER_ORIGIN_URL)

        if (intent?.action == Intent.ACTION_VIEW && intent.data != null) {
            importControlsFromUri(intent.data!!)
        }

        onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() {
                if (signInDialog?.isShowing == true) {
                    signInDialog?.dismiss()
                } else {
                    moveTaskToBack(true)
                }
            }
        })
    }

    private fun enableImmersiveFullscreen() {
        WindowCompat.setDecorFitsSystemWindows(window, false)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            window.attributes = window.attributes.apply {
                layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
            }
        }
        WindowInsetsControllerCompat(window, window.decorView).apply {
            hide(WindowInsetsCompat.Type.systemBars())
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    }

    override fun onResume() {
        super.onResume()
        enableImmersiveFullscreen()
        if (::webView.isInitialized) webView.onResume()
        syncNativeVideoWallpaper()
    }

    override fun onPause() {
        runCatching {
            if (wallpaperPlayer?.isPlaying == true) wallpaperPlayer?.pause()
        }
        super.onPause()
    }

    private fun syncNativeVideoWallpaper() {
        if (!::wallpaperTextureView.isInitialized) return
        val videoFile = WallpaperManager.getActiveVideoFile(this)
        if (videoFile == null) {
            activeVideoPath = null
            releaseWallpaperPlayer()
            // Keep INVISIBLE (not GONE) so the SurfaceTexture stays attached and ready the instant a video wallpaper is applied!
            wallpaperTextureView.visibility = View.INVISIBLE
            return
        }
        val path = videoFile.absolutePath
        wallpaperTextureView.visibility = View.VISIBLE
        if (path == activeVideoPath && wallpaperPlayer != null) {
            runCatching {
                if (wallpaperPlayer?.isPlaying != true) wallpaperPlayer?.start()
            }
            return
        }
        activeVideoPath = path
        if (wallpaperSurface == null && wallpaperTextureView.isAvailable) {
            wallpaperTextureView.surfaceTexture?.let { st ->
                wallpaperSurface = Surface(st)
            }
        }
        if (wallpaperSurface != null && wallpaperTextureView.isAvailable) {
            startOrBindWallpaperPlayer()
        } else {
            // Re-try on next layout pass if TextureView was just shown
            wallpaperTextureView.post {
                if (wallpaperSurface == null && wallpaperTextureView.isAvailable) {
                    wallpaperTextureView.surfaceTexture?.let { st -> wallpaperSurface = Surface(st) }
                }
                if (activeVideoPath != null && wallpaperSurface != null && wallpaperPlayer == null) {
                    startOrBindWallpaperPlayer()
                }
            }
        }
    }

    private fun startOrBindWallpaperPlayer() {
        val path = activeVideoPath ?: return
        val surf = wallpaperSurface ?: return
        releaseWallpaperPlayer()
        runCatching {
            val mp = MediaPlayer()
            FileInputStream(path).use { fis ->
                mp.setDataSource(fis.fd)
            }
            mp.setSurface(surf)
            mp.isLooping = true
            mp.setVolume(0f, 0f)
            mp.setVideoScalingMode(MediaPlayer.VIDEO_SCALING_MODE_SCALE_TO_FIT_WITH_CROPPING)
            mp.setOnVideoSizeChangedListener { _, _, _ -> applyWallpaperCenterCrop() }
            mp.setOnPreparedListener { player ->
                player.isLooping = true
                player.setVolume(0f, 0f)
                applyWallpaperCenterCrop()
                runCatching { player.start() }
            }
            mp.setOnCompletionListener { player ->
                runCatching {
                    player.seekTo(0)
                    player.start()
                }
            }
            mp.setOnErrorListener { _, _, _ ->
                releaseWallpaperPlayer()
                true
            }
            mp.prepareAsync()
            wallpaperPlayer = mp
        }.onFailure {
            releaseWallpaperPlayer()
        }
    }

    private fun applyWallpaperCenterCrop() {
        val mp = wallpaperPlayer ?: return
        val vw = mp.videoWidth.toFloat()
        val vh = mp.videoHeight.toFloat()
        val tw = wallpaperTextureView.width.toFloat()
        val th = wallpaperTextureView.height.toFloat()
        if (vw <= 0f || vh <= 0f || tw <= 0f || th <= 0f) return
        val viewAspect = tw / th
        val videoAspect = vw / vh
        val scaleX: Float
        val scaleY: Float
        if (videoAspect > viewAspect) {
            scaleX = videoAspect / viewAspect
            scaleY = 1f
        } else {
            scaleX = 1f
            scaleY = viewAspect / videoAspect
        }
        val m = Matrix()
        m.setScale(scaleX, scaleY, tw * 0.5f, th * 0.5f)
        wallpaperTextureView.setTransform(m)
    }

    private fun releaseWallpaperPlayer() {
        val mp = wallpaperPlayer
        wallpaperPlayer = null
        if (mp != null) {
            runCatching { mp.stop() }
            runCatching { mp.release() }
        }
    }

    override fun onWindowFocusChanged(hasFocus: Boolean) {
        super.onWindowFocusChanged(hasFocus)
        if (hasFocus) enableImmersiveFullscreen()
    }

    private fun buildInjectedLauncherHtml(): WebResourceResponse {
        val rawHtml = assets.open("launcher/index.html").bufferedReader(StandardCharsets.UTF_8).use { it.readText() }
        val injected = if (rawHtml.contains("<head>", ignoreCase = true)) {
            rawHtml.replaceFirst("<head>", "<head>$SHIM_SCRIPT", ignoreCase = true)
        } else {
            SHIM_SCRIPT + rawHtml
        }
        val bytes = injected.toByteArray(StandardCharsets.UTF_8)
        return WebResourceResponse("text/html", "UTF-8", ByteArrayInputStream(bytes))
    }

    private fun emitToWebView(json: String) {
        if (json.isEmpty()) return
        val quoted = JSONObject.quote(json)
        runOnUiThread {
            if (!isDestroyed && !isFinishing) {
                webView.evaluateJavascript("window.__falconReceive && window.__falconReceive($quoted);", null)
            }
        }
    }

    // ---- JavascriptInterfaces ---------------------------------------------------------------------------------------------------------------------------

    inner class JsBridge {
        @JavascriptInterface
        fun postMessage(message: String) {
            rpcExecutor.execute {
                val reply = NativeBridge.nativeLauncherHandleMessage(message)
                if (reply.isNotEmpty()) {
                    emitToWebView(reply)
                }
            }
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        if (intent.action == Intent.ACTION_VIEW && intent.data != null) {
            importControlsFromUri(intent.data!!)
        }
    }

    inner class AndroidSettingsJsBridge {
        @JavascriptInterface
        fun getSettings(): String = AndroidSettings.load(this@LauncherActivity).toJson().toString()

        @JavascriptInterface
        fun saveSettings(json: String) {
            val parsed = AndroidSettings.fromJson(json)
            AndroidSettings.save(this@LauncherActivity, parsed)
        }

        @JavascriptInterface
        fun openControlsEditor() {
            runOnUiThread {
                editorLauncher.launch(Intent(this@LauncherActivity, ControlsEditorActivity::class.java))
            }
        }

        @JavascriptInterface
        fun openControlsEditorFor(fileName: String) {
            runOnUiThread {
                val i = Intent(this@LauncherActivity, ControlsEditorActivity::class.java).apply {
                    if (fileName.isNotBlank()) putExtra(ControlsEditorActivity.EXTRA_LAYOUT_FILE, fileName)
                }
                editorLauncher.launch(i)
            }
        }

        @JavascriptInterface
        fun listControlLayouts(): String = ControlLayoutManager.listLayoutsJson(this@LauncherActivity)

        @JavascriptInterface
        fun getActiveControlLayoutJson(): String {
            val active = ControlLayoutManager.activeFileName(this@LauncherActivity)
            return ControlLayoutManager.exportLayoutJson(this@LauncherActivity, active)
        }

        @JavascriptInterface
        fun selectControlLayout(fileName: String): Boolean {
            val ok = ControlLayoutManager.setActive(this@LauncherActivity, fileName)
            if (ok) notifyControlsChanged()
            return ok
        }

        @JavascriptInterface
        fun deleteControlLayout(fileName: String): Boolean {
            val ok = ControlLayoutManager.deleteLayout(this@LauncherActivity, fileName)
            if (ok) notifyControlsChanged()
            return ok
        }

        @JavascriptInterface
        fun openImportControlsPicker() {
            runOnUiThread {
                importControlsPicker.launch(arrayOf("application/json", "text/*", "*/*"))
            }
        }

        @JavascriptInterface
        fun importControlsJson(rawJson: String, name: String): String {
            return runCatching {
                val (fileName, res) = ControlLayoutManager.importFromJson(
                    this@LauncherActivity,
                    rawJson,
                    name.ifBlank { "Imported" },
                    activate = true
                )
                notifyControlsChanged()
                JSONObject()
                    .put("ok", true)
                    .put("fileName", fileName)
                    .put("name", res.layout.name)
                    .put("detectedFormat", res.detectedFormat)
                    .put("buttonCount", res.layout.buttons.size)
                    .put("drawerCount", res.layout.drawers.size)
                    .put("joystickCount", res.layout.joysticks.size)
                    .toString()
            }.getOrElse { err ->
                JSONObject().put("ok", false).put("error", err.message ?: "Import failed").toString()
            }
        }

        @JavascriptInterface
        fun exportActiveControlLayout() {
            runOnUiThread {
                val active = ControlLayoutManager.loadActive(this@LauncherActivity)
                exportControlsPicker.launch(ControlLayoutManager.sanitizeFileName(active.name))
            }
        }

        @JavascriptInterface
        fun resetControlsLayout() {
            TouchLayoutConfig.reset(this@LauncherActivity)
            notifyControlsChanged()
            runOnUiThread {
                Toast.makeText(this@LauncherActivity, "Touch controls restored to defaults", Toast.LENGTH_SHORT).show()
            }
        }

        // ---- Wallpapers & Adaptive Theme Bridge ----

        @JavascriptInterface
        fun getWallpapersState(): String = WallpaperManager.getStateJson(this@LauncherActivity)

        @JavascriptInterface
        fun fetchWallpaperCatalog(source: String, page: Int) {
            mediaExecutor.execute {
                val res = WallpaperManager.fetchCatalogJson(source, page)
                emitMediaEvent("wallpaperCatalog", JSONObject(res))
            }
        }

        @JavascriptInterface
        fun downloadWallpaper(payloadJson: String) {
            mediaExecutor.execute {
                runCatching {
                    val p = JSONObject(payloadJson)
                    val id = p.optString("id", "")
                    val title = p.optString("title", "Minecraft Live Wallpaper")
                    val source = p.optString("source", "motionbgs")
                    val pageUrl = p.optString("pageUrl", "")
                    val thumbUrl = p.optString("thumbUrl", "")
                    val previewVideoUrl = p.optString("previewVideoUrl", "")
                    val stateJson = WallpaperManager.downloadAndApply(
                        this@LauncherActivity, id, title, source, pageUrl, thumbUrl, previewVideoUrl
                    ) { pct ->
                        emitMediaEvent("wallpaperProgress", JSONObject().put("id", id).put("percent", pct))
                    }
                    emitMediaEvent("wallpapersChanged", JSONObject(stateJson))
                    runOnUiThread { syncNativeVideoWallpaper() }
                }.onFailure { err ->
                    emitMediaEvent(
                        "wallpaperError",
                        JSONObject().put("error", err.message ?: "Failed to download wallpaper")
                    )
                }
            }
        }

        @JavascriptInterface
        fun selectWallpaper(id: String): String {
            val state = WallpaperManager.selectWallpaper(this@LauncherActivity, id)
            emitMediaEvent("wallpapersChanged", JSONObject(state))
            runOnUiThread { syncNativeVideoWallpaper() }
            return state
        }

        @JavascriptInterface
        fun deleteWallpaper(id: String): String {
            val state = WallpaperManager.deleteWallpaper(this@LauncherActivity, id)
            emitMediaEvent("wallpapersChanged", JSONObject(state))
            runOnUiThread { syncNativeVideoWallpaper() }
            return state
        }

        @JavascriptInterface
        fun setAdaptiveTheme(enabled: Boolean): String {
            val state = WallpaperManager.setAdaptiveTheme(this@LauncherActivity, enabled)
            emitMediaEvent("wallpapersChanged", JSONObject(state))
            return state
        }

        @JavascriptInterface
        fun importWallpaperFromStorage() {
            runOnUiThread {
                importWallpaperPicker.launch(arrayOf("video/*", "image/*"))
            }
        }

        // ---- Skins & Capes Bridge (Offline, Ely.by, Microsoft) ----

        @JavascriptInterface
        fun getSkinsState(): String = SkinManager.getStateJson(this@LauncherActivity)

        @JavascriptInterface
        fun equipSkin(id: String): String {
            val state = SkinManager.equipSkin(this@LauncherActivity, id)
            emitMediaEvent("skinsChanged", JSONObject(state))
            return state
        }

        @JavascriptInterface
        fun setSkinSlim(slim: Boolean): String {
            val state = SkinManager.setSkinSlim(this@LauncherActivity, slim)
            emitMediaEvent("skinsChanged", JSONObject(state))
            return state
        }

        @JavascriptInterface
        fun deleteSkin(id: String): String {
            val state = SkinManager.deleteSkin(this@LauncherActivity, id)
            emitMediaEvent("skinsChanged", JSONObject(state))
            return state
        }

        @JavascriptInterface
        fun importSkinPng() {
            runOnUiThread { importSkinPicker.launch(arrayOf("image/png", "image/*")) }
        }

        @JavascriptInterface
        fun equipCape(id: String): String {
            val state = SkinManager.equipCape(this@LauncherActivity, id)
            emitMediaEvent("skinsChanged", JSONObject(state))
            return state
        }

        @JavascriptInterface
        fun deleteCape(id: String): String {
            val state = SkinManager.deleteCape(this@LauncherActivity, id)
            emitMediaEvent("skinsChanged", JSONObject(state))
            return state
        }

        @JavascriptInterface
        fun importCapePng() {
            runOnUiThread { importCapePicker.launch(arrayOf("image/png", "image/*")) }
        }
    }

    private fun serveSilkMedia(request: WebResourceRequest): WebResourceResponse? {
        val path = request.url.path ?: return null
        val file = when {
            path.startsWith("/silkmedia/wallpapers/") ->
                WallpaperManager.resolveMediaFile(this, path.removePrefix("/silkmedia/wallpapers/"))
            path.startsWith("/silkmedia/skins/") ->
                SkinManager.resolveMediaFile(this, path.removePrefix("/silkmedia/skins/"))
            else -> null
        } ?: return WebResourceResponse("text/plain", "UTF-8", 404, "Not Found", emptyMap(), ByteArrayInputStream(ByteArray(0)))

        val ext = file.extension.lowercase(Locale.US)
        val mime = when (ext) {
            "mp4" -> "video/mp4"
            "webm" -> "video/webm"
            "png" -> "image/png"
            "webp" -> "image/webp"
            else -> "image/jpeg"
        }
        val fileLen = file.length()
        val rangeHeader = request.requestHeaders["Range"] ?: request.requestHeaders["range"]
        if (rangeHeader != null && rangeHeader.startsWith("bytes=")) {
            val spec = rangeHeader.removePrefix("bytes=").substringBefore(',')
            val parts = spec.split('-')
            val start = parts.getOrNull(0)?.toLongOrNull() ?: 0L
            val end = parts.getOrNull(1)?.toLongOrNull()?.coerceAtMost(fileLen - 1) ?: (fileLen - 1)
            if (start in 0..end && end < fileLen) {
                val len = end - start + 1
                val raf = RandomAccessFile(file, "r")
                raf.seek(start)
                val boundedStream = object : InputStream() {
                    private var remaining = len
                    override fun read(): Int {
                        if (remaining <= 0) return -1
                        val b = raf.read()
                        if (b >= 0) remaining--
                        return b
                    }
                    override fun read(b: ByteArray, off: Int, l: Int): Int {
                        if (remaining <= 0) return -1
                        val toRead = minOf(l.toLong(), remaining).toInt()
                        val n = raf.read(b, off, toRead)
                        if (n > 0) remaining -= n
                        return n
                    }
                    override fun close() { raf.close() }
                }
                val headers = mapOf(
                    "Content-Type" to mime,
                    "Accept-Ranges" to "bytes",
                    "Content-Range" to "bytes $start-$end/$fileLen",
                    "Content-Length" to len.toString(),
                    "Access-Control-Allow-Origin" to "*",
                    "Cross-Origin-Resource-Policy" to "cross-origin",
                    "Cache-Control" to "no-store",
                )
                return WebResourceResponse(mime, null, 206, "Partial Content", headers, boundedStream)
            }
        }
        val headers = mapOf(
            "Content-Type" to mime,
            "Accept-Ranges" to "bytes",
            "Content-Length" to fileLen.toString(),
            "Access-Control-Allow-Origin" to "*",
            "Cross-Origin-Resource-Policy" to "cross-origin",
            "Cache-Control" to "no-store",
        )
        return WebResourceResponse(mime, null, 200, "OK", headers, FileInputStream(file))
    }

    // ---- NativeBridge.LauncherHostCallbacks -------------------------------------------------------------------------------------------------------------

    override fun onLauncherEvent(json: String) {
        emitToWebView(json)
    }

    override fun onLauncherGameRunning(running: Boolean) {
        // Handled seamlessly by GameActivity foreground lifecycle
    }

    override fun onLauncherQuit() {
        runOnUiThread { finish() }
    }

    @SuppressLint("SetJavaScriptEnabled")
    override fun onBeginSignIn(requestId: Long, startUrl: String, redirectPrefix: String) {
        runOnUiThread {
            dismissSignInDialog(cancelled = false)
            activeSignInId = requestId
            var completed = false

            val finishAuth = { redirectedUrl: String, error: String ->
                if (!completed) {
                    completed = true
                    val req = activeSignInId
                    activeSignInId = -1L
                    signInDialog?.dismiss()
                    signInDialog = null
                    if (req > 0) {
                        NativeBridge.nativeLauncherCompleteSignIn(req, redirectedUrl, error)
                    }
                }
            }

            val dialog = Dialog(this, android.R.style.Theme_DeviceDefault_NoActionBar)
            val root = LinearLayout(this).apply {
                orientation = LinearLayout.VERTICAL
                setBackgroundColor(Color.parseColor("#0E0A0D"))
            }

            val dp = resources.displayMetrics.density
            val header = LinearLayout(this).apply {
                orientation = LinearLayout.HORIZONTAL
                setBackgroundColor(Color.parseColor("#161015"))
                setPadding((14 * dp).toInt(), (10 * dp).toInt(), (14 * dp).toInt(), (10 * dp).toInt())
            }
            val titleView = TextView(this).apply {
                text = getString(R.string.sign_in_title)
                setTextColor(Color.WHITE)
                textSize = 15f
                layoutParams = LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f)
            }
            val closeView = TextView(this).apply {
                text = "Cancel"
                setTextColor(Color.parseColor("#FF8D97"))
                textSize = 14f
                setPadding((10 * dp).toInt(), (4 * dp).toInt(), (4 * dp).toInt(), (4 * dp).toInt())
                setOnClickListener { finishAuth("", "cancelled") }
            }
            header.addView(titleView)
            header.addView(closeView)
            root.addView(header, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT))

            val authWebView = WebView(this).apply {
                settings.javaScriptEnabled = true
                settings.domStorageEnabled = true
                settings.databaseEnabled = true
                CookieManager.getInstance().setAcceptCookie(true)
                CookieManager.getInstance().setAcceptThirdPartyCookies(this, true)
                webChromeClient = WebChromeClient()
                webViewClient = object : WebViewClient() {
                    private fun interceptIfRedirect(url: String?): Boolean {
                        if (url != null && url.startsWith(redirectPrefix)) {
                            finishAuth(url, "")
                            return true
                        }
                        return false
                    }

                    override fun shouldOverrideUrlLoading(view: WebView, request: WebResourceRequest): Boolean {
                        return interceptIfRedirect(request.url?.toString())
                    }

                    override fun onPageStarted(view: WebView, url: String?, favicon: android.graphics.Bitmap?) {
                        interceptIfRedirect(url)
                    }
                }
            }
            root.addView(authWebView, LinearLayout.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f))

            dialog.setContentView(root)
            dialog.setOnCancelListener { finishAuth("", "cancelled") }
            dialog.setOnDismissListener {
                authWebView.stopLoading()
                authWebView.destroy()
            }
            signInDialog = dialog
            dialog.show()
            authWebView.loadUrl(startUrl)
        }
    }

    override fun onCancelSignIn() {
        runOnUiThread { dismissSignInDialog(cancelled = true) }
    }

    private fun dismissSignInDialog(cancelled: Boolean) {
        val req = activeSignInId
        activeSignInId = -1L
        signInDialog?.dismiss()
        signInDialog = null
        if (cancelled && req > 0) {
            NativeBridge.nativeLauncherCompleteSignIn(req, "", "cancelled")
        }
    }

    override fun onLaunchClient(args: Array<String>, accessToken: String): String {
        return try {
            val androidCfg = AndroidSettings.load(this)
            val finalArgs = args.toMutableList()
            if (androidCfg.renderer != "opengl" && !finalArgs.contains("--graphics-api") && !finalArgs.contains("--graphics")) {
                finalArgs.add("--graphics-api")
                finalArgs.add(androidCfg.renderer)
            }
            SkinManager.appendLaunchArgs(this, finalArgs)
            val intent = Intent(this, GameActivity::class.java).apply {
                putExtra(GameActivity.EXTRA_ARGS, finalArgs.toTypedArray())
                putExtra(GameActivity.EXTRA_ACCESS_TOKEN, accessToken)
            }
            runOnUiThread {
                runCatching { if (wallpaperPlayer?.isPlaying == true) wallpaperPlayer?.pause() }
                if (::webView.isInitialized) {
                    webView.clearCache(false)
                    webView.onPause()
                }
                gameLauncher.launch(intent)
            }
            ""
        } catch (t: Throwable) {
            t.message ?: "Failed to launch Falcon client activity"
        }
    }

    private fun recordAndroidGameExitReasons() {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.R) return
        runCatching {
            val am = getSystemService(Context.ACTIVITY_SERVICE) as? ActivityManager ?: return
            val reasons = am.getHistoricalProcessExitReasons(packageName, 0, 8)
            val gameExits = reasons.filter { it.processName.endsWith(":game") }
            if (gameExits.isEmpty()) return
            val logsDir = File(NativeBridge.falconDataDir(this), "logs")
            logsDir.mkdirs()
            val fmt = SimpleDateFormat("yyyy-MM-dd HH:mm:ss", Locale.US)
            val sb = StringBuilder()
            sb.append("\n---- Android OS process exit history (:game) ----\n")
            for (info in gameExits.take(3)) {
                val reasonName = when (info.reason) {
                    ApplicationExitInfo.REASON_EXIT_SELF -> "EXIT_SELF"
                    ApplicationExitInfo.REASON_SIGNALED -> "SIGNALED"
                    ApplicationExitInfo.REASON_LOW_MEMORY -> "LOW_MEMORY (OOM / LMK)"
                    ApplicationExitInfo.REASON_CRASH -> "CRASH (Java/Kotlin)"
                    ApplicationExitInfo.REASON_CRASH_NATIVE -> "CRASH_NATIVE (SIGSEGV/SIGABRT)"
                    ApplicationExitInfo.REASON_ANR -> "ANR"
                    ApplicationExitInfo.REASON_INITIALIZATION_FAILURE -> "INIT_FAILURE"
                    ApplicationExitInfo.REASON_USER_REQUESTED -> "USER_REQUESTED"
                    ApplicationExitInfo.REASON_EXCESSIVE_RESOURCE_USAGE -> "EXCESSIVE_RESOURCE_USAGE"
                    else -> "REASON_${info.reason}"
                }
                val ts = fmt.format(Date(info.timestamp))
                val pssMb = info.pss / 1024.0
                val rssMb = info.rss / 1024.0
                sb.append(String.format(
                    Locale.US,
                    "%s  pid=%d  reason=%s  status=%d  pss=%.1f MB  rss=%.1f MB  desc=%s\n",
                    ts, info.pid, reasonName, info.status, pssMb, rssMb, info.description ?: ""
                ))
                if (info.reason == ApplicationExitInfo.REASON_CRASH_NATIVE || info.reason == ApplicationExitInfo.REASON_CRASH) {
                    runCatching {
                        val bytes = info.traceInputStream?.use { it.readBytes() }
                        if (bytes != null && bytes.isNotEmpty()) {
                            if (info.reason == ApplicationExitInfo.REASON_CRASH_NATIVE && looksLikeProtobuf(bytes)) {
                                sb.append(decodeAndroidTombstoneProto(bytes))
                            } else {
                                bytes.toString(StandardCharsets.UTF_8).lineSequence().take(35).forEach { line ->
                                    sb.append("  ").append(line).append('\n')
                                }
                            }
                        }
                    }
                }
            }
            File(logsDir, "android_exit_info.log").writeText(sb.toString())
        }
    }

    private fun looksLikeProtobuf(bytes: ByteArray): Boolean {
        val sample = bytes.size.coerceAtMost(64)
        var nonPrintable = 0
        for (i in 0 until sample) {
            val b = bytes[i].toInt() and 0xFF
            if (b < 0x09 || (b in 0x0E..0x1F) || b == 0x7F) nonPrintable++
        }
        return nonPrintable >= 3
    }

    private fun decodeAndroidTombstoneProto(data: ByteArray): String {
        class Reader(val buf: ByteArray, var pos: Int, val end: Int) {
            fun hasMore() = pos < end
            fun readVarint(): Long {
                var result = 0L
                var shift = 0
                while (pos < end && shift < 64) {
                    val b = buf[pos++].toInt() and 0xFF
                    result = result or ((b and 0x7F).toLong() shl shift)
                    if ((b and 0x80) == 0) return result
                    shift += 7
                }
                return result
            }
            fun readBytesSlice(): Pair<Int, Int> {
                val len = readVarint().toInt().coerceAtLeast(0).coerceAtMost(end - pos)
                val start = pos
                pos += len
                return start to (start + len)
            }
            fun readString(): String {
                val (s, e) = readBytesSlice()
                return String(buf, s, e - s, StandardCharsets.UTF_8)
            }
            fun skip(wireType: Int) {
                when (wireType) {
                    0 -> readVarint()
                    1 -> pos = (pos + 8).coerceAtMost(end)
                    2 -> readBytesSlice()
                    5 -> pos = (pos + 4).coerceAtMost(end)
                    else -> pos = end
                }
            }
        }

        var crashTid = -1L
        var sigName = ""
        var sigCode = ""
        var hasFaultAddr = false
        var faultAddr = 0L
        var abortMsg = ""
        val causes = mutableListOf<String>()
        var crashThreadName = ""
        val frames = mutableListOf<String>()
        var firstThreadName = ""
        val firstFrames = mutableListOf<String>()

        fun parseThread(start: Int, end: Int): Pair<Pair<Long, String>, List<String>> {
            val r = Reader(data, start, end)
            var id = -1L
            var name = ""
            val bt = mutableListOf<String>()
            while (r.hasMore()) {
                val tag = r.readVarint()
                val field = (tag ushr 3).toInt()
                val wire = (tag and 7L).toInt()
                when {
                    field == 1 && wire == 0 -> id = r.readVarint()
                    field == 2 && wire == 2 -> name = r.readString()
                    field == 4 && wire == 2 -> {
                        val (fs, fe) = r.readBytesSlice()
                        val fr = Reader(data, fs, fe)
                        var relPc = 0L
                        var fnName = ""
                        var fnOff = 0L
                        var fileName = ""
                        while (fr.hasMore()) {
                            val ft = fr.readVarint()
                            val ff = (ft ushr 3).toInt()
                            val fw = (ft and 7L).toInt()
                            when {
                                ff == 1 && fw == 0 -> relPc = fr.readVarint()
                                ff == 4 && fw == 2 -> fnName = fr.readString()
                                ff == 5 && fw == 0 -> fnOff = fr.readVarint()
                                ff == 6 && fw == 2 -> fileName = fr.readString()
                                else -> fr.skip(fw)
                            }
                        }
                        if (bt.size < 28) {
                            val shortFile = fileName.substringAfterLast('/')
                            val fnPart = if (fnName.isNotEmpty()) " ($fnName+$fnOff)" else ""
                            bt.add(String.format(Locale.US, "#%02d pc 0x%016x  %s%s", bt.size, relPc, shortFile.ifEmpty { "<unknown>" }, fnPart))
                        }
                    }
                    else -> r.skip(wire)
                }
            }
            return (id to name) to bt
        }

        val root = Reader(data, 0, data.size)
        while (root.hasMore()) {
            val tag = root.readVarint()
            val field = (tag ushr 3).toInt()
            val wire = (tag and 7L).toInt()
            when {
                field == 6 && wire == 0 -> crashTid = root.readVarint()
                field == 10 && wire == 2 -> {
                    val (ss, se) = root.readBytesSlice()
                    val sr = Reader(data, ss, se)
                    while (sr.hasMore()) {
                        val st = sr.readVarint()
                        val sf = (st ushr 3).toInt()
                        val sw = (st and 7L).toInt()
                        when {
                            sf == 2 && sw == 2 -> sigName = sr.readString()
                            sf == 4 && sw == 2 -> sigCode = sr.readString()
                            sf == 8 && sw == 0 -> hasFaultAddr = sr.readVarint() != 0L
                            sf == 9 && sw == 0 -> faultAddr = sr.readVarint()
                            else -> sr.skip(sw)
                        }
                    }
                }
                field == 14 && wire == 2 -> abortMsg = root.readString()
                field == 15 && wire == 2 -> {
                    val (cs, ce) = root.readBytesSlice()
                    val cr = Reader(data, cs, ce)
                    while (cr.hasMore()) {
                        val ct = cr.readVarint()
                        val cf = (ct ushr 3).toInt()
                        val cw = (ct and 7L).toInt()
                        if (cf == 1 && cw == 2) causes.add(cr.readString()) else cr.skip(cw)
                    }
                }
                field == 16 && wire == 2 -> {
                    val (ms, me) = root.readBytesSlice()
                    val mr = Reader(data, ms, me)
                    var keyTid = -1L
                    var valStart = -1
                    var valEnd = -1
                    while (mr.hasMore()) {
                        val mt = mr.readVarint()
                        val mf = (mt ushr 3).toInt()
                        val mw = (mt and 7L).toInt()
                        when {
                            mf == 1 && mw == 0 -> keyTid = mr.readVarint()
                            mf == 2 && mw == 2 -> {
                                val (vs, ve) = mr.readBytesSlice()
                                valStart = vs
                                valEnd = ve
                            }
                            else -> mr.skip(mw)
                        }
                    }
                    if (valStart >= 0) {
                        val isCrash = (crashTid >= 0 && keyTid == crashTid)
                        if (isCrash || firstFrames.isEmpty()) {
                            val parsed = parseThread(valStart, valEnd)
                            val tid = parsed.first.first
                            val tname = parsed.first.second
                            val bt = parsed.second
                            if (isCrash || (crashTid >= 0 && tid == crashTid)) {
                                crashThreadName = tname
                                frames.clear()
                                frames.addAll(bt)
                            } else if (firstFrames.isEmpty()) {
                                firstThreadName = tname
                                firstFrames.addAll(bt)
                            }
                        }
                    }
                }
                else -> root.skip(wire)
            }
        }

        val out = StringBuilder()
        if (sigName.isNotEmpty()) {
            out.append("  signal: ").append(sigName)
            if (sigCode.isNotEmpty()) out.append(" (").append(sigCode).append(')')
            if (hasFaultAddr) out.append(String.format(Locale.US, " fault_addr=0x%016x", faultAddr))
            out.append('\n')
        }
        if (abortMsg.isNotEmpty()) out.append("  abort: ").append(abortMsg).append('\n')
        for (c in causes.take(3)) out.append("  cause: ").append(c).append('\n')
        val usedName = crashThreadName.ifEmpty { firstThreadName }
        val usedFrames = if (frames.isNotEmpty()) frames else firstFrames
        if (usedName.isNotEmpty()) out.append("  thread: ").append(usedName).append(" (tid=").append(crashTid).append(")\n")
        for (f in usedFrames) out.append("  ").append(f).append('\n')
        return out.toString()
    }

    override fun onDestroy() {
        releaseWallpaperPlayer()
        wallpaperSurface?.release()
        wallpaperSurface = null
        dismissSignInDialog(cancelled = true)
        rpcExecutor.shutdownNow()
        mediaExecutor.shutdownNow()
        NativeBridge.nativeLauncherShutdown()
        webView.destroy()
        super.onDestroy()
    }
}

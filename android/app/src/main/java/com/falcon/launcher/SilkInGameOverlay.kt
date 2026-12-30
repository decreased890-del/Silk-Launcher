package com.falcon.launcher

import android.app.Activity
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import android.graphics.Typeface
import android.graphics.drawable.GradientDrawable
import android.net.Uri
import android.os.Handler
import android.os.Looper
import android.text.TextUtils
import android.util.LruCache
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.ViewGroup
import android.view.inputmethod.EditorInfo
import android.widget.Button
import android.widget.CheckBox
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.GridLayout
import android.widget.HorizontalScrollView
import android.widget.ImageView
import android.widget.LinearLayout
import android.widget.ProgressBar
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.TextView
import android.widget.Toast
import org.json.JSONArray
import org.json.JSONObject
import java.io.BufferedInputStream
import java.io.File
import java.io.FileOutputStream
import java.net.HttpURLConnection
import java.net.URL
import java.net.URLEncoder
import java.util.Locale
import java.util.concurrent.Executors
import java.util.zip.ZipInputStream
import kotlin.math.abs

/**
 * Silk Launcher In-Game Liquid Glass Overlay Hub (works identically in Minecraft 26.3 and 26.4).
 *
 * Features:
 *  - Floating draggable "✦ Silk" trigger orb + live recording timer badge
 *  - Popup modal with 6 tabs:
 *      1. Shaders (picture cards, search bar, detail page w/ logo/info/screenshots, strict version filter, hot-apply w/o restart)
 *      2. Resource Packs (picture cards, search bar, detail page w/ logo/info/screenshots, strict version filter, hot-apply w/o restart)
 *      3. World Control & Worlds (live gamemode/time/weather/difficulty/rules + worlds picture cards, search bar, detail page, import .zip, live open)
 *      4. Universal Sensitivity (live touch + engine sensitivity sync)
 *      5. Game Recorder (720p/1080p, 30/60 FPS, mic audio, MediaProjection service)
 *      6. Installed & Built-in QoL Mods (live Fullbright, LODs, Zoom Reach, Entity Shadows, Clouds, Auto-Jump, etc. + installed mods list)
 */
class SilkInGameOverlay(
    private val activity: Activity,
    private val gameVersion: String,
    private val gameDir: File,
    private val host: OverlayHost
) {
    interface OverlayHost {
        fun onApplyTouchSensitivity(sensitivity: Float)
        fun onRequestStartRecording(width: Int, height: Int, fps: Int, withAudio: Boolean)
        fun onRequestStopRecording()
        fun onRequestImportWorldZip()
        fun onOverlayVisibilityChanged(open: Boolean)
    }

    private enum class Tab { SHADERS, RESOURCE_PACKS, WORLDS, SENSITIVITY, RECORDER, MODS }

    data class CatalogItem(
        val id: String,
        val slug: String,
        val title: String,
        val author: String,
        val summary: String,
        val iconUrl: String,
        val coverUrl: String,
        val downloads: Long,
        val projectType: String,
        val localWorldFolder: String = "",
        val localFileName: String = "",
        val directDownloadUrl: String = "",
        val galleryUrls: List<String> = emptyList(),
        val fullDescription: String = ""
    )

    private val dp = activity.resources.displayMetrics.density
    private val mainHandler = Handler(Looper.getMainLooper())
    private val ioExecutor = Executors.newFixedThreadPool(4)
    private val imgCache = LruCache<String, Bitmap>(48)

    private var activeTab = Tab.SHADERS
    private var modalOpen = false
    private var selectedDetail: CatalogItem? = null

    // Recorder preferences
    private var rec1080p = false
    private var rec60fps = false
    private var recAudio = false

    // QoL states (persisted in SharedPreferences)
    private val qolPrefs = activity.getSharedPreferences("silk_qol_mods", Context.MODE_PRIVATE)

    // Root views attached to GameActivity's root FrameLayout
    val triggerContainer: FrameLayout
    val modalBackdrop: FrameLayout
    private val recPill: TextView
    private val sidebarTabs = LinkedHashMap<Tab, TextView>()
    private val contentHost: FrameLayout
    private val headerTitle: TextView
    private val versionPill: TextView

    // Periodic timer for REC pill
    private val recTimerRunnable = object : Runnable {
        override fun run() {
            updateRecorderPill()
            if (GameRecorderService.isRecording) {
                mainHandler.postDelayed(this, 500L)
            }
        }
    }

    init {
        // ---- 1. Floating Draggable Trigger Pill + Live REC Badge ----
        triggerContainer = FrameLayout(activity).apply {
            visibility = if (AndroidSettings.load(activity).showSilkOrb) View.VISIBLE else View.GONE
            layoutParams = FrameLayout.LayoutParams(
                FrameLayout.LayoutParams.WRAP_CONTENT,
                FrameLayout.LayoutParams.WRAP_CONTENT,
                Gravity.TOP or Gravity.END
            ).apply {
                topMargin = (10 * dp).toInt()
                rightMargin = (12 * dp).toInt()
            }
        }

        val triggerRow = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }

        recPill = TextView(activity).apply {
            text = "● REC 00:00"
            setTextColor(Color.WHITE)
            textSize = 11f
            typeface = Typeface.DEFAULT_BOLD
            setPadding((9 * dp).toInt(), (5 * dp).toInt(), (9 * dp).toInt(), (5 * dp).toInt())
            background = pillDrawable(Color.argb(215, 220, 38, 38), Color.argb(180, 255, 160, 160), 18f)
            visibility = View.GONE
            setOnClickListener {
                host.onRequestStopRecording()
                Toast.makeText(activity, "Stopping recording…", Toast.LENGTH_SHORT).show()
            }
        }
        triggerRow.addView(recPill, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { rightMargin = (6 * dp).toInt() })

        val silkBtn = TextView(activity).apply {
            text = "✦ Silk"
            setTextColor(Color.parseColor("#E0F2FE"))
            textSize = 12f
            typeface = Typeface.DEFAULT_BOLD
            setPadding((12 * dp).toInt(), (6 * dp).toInt(), (12 * dp).toInt(), (6 * dp).toInt())
            background = pillDrawable(Color.argb(185, 12, 22, 38), Color.argb(160, 125, 211, 252), 20f)
        }
        var downX = 0f
        var downY = 0f
        var origX = 0f
        var origY = 0f
        var moved = false
        silkBtn.setOnTouchListener { _, ev ->
            when (ev.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    downX = ev.rawX
                    downY = ev.rawY
                    origX = triggerContainer.translationX
                    origY = triggerContainer.translationY
                    moved = false
                    true
                }
                MotionEvent.ACTION_MOVE -> {
                    val dx = ev.rawX - downX
                    val dy = ev.rawY - downY
                    if (abs(dx) > 8 * dp || abs(dy) > 8 * dp) moved = true
                    if (moved) {
                        triggerContainer.translationX = origX + dx
                        triggerContainer.translationY = origY + dy
                    }
                    true
                }
                MotionEvent.ACTION_UP -> {
                    if (!moved) toggleModal()
                    true
                }
                else -> false
            }
        }
        triggerRow.addView(silkBtn)
        triggerContainer.addView(triggerRow)

        // ---- 2. Liquid Glass Modal Popup Window ----
        modalBackdrop = FrameLayout(activity).apply {
            setBackgroundColor(Color.argb(150, 4, 8, 16))
            visibility = View.GONE
            isClickable = true
            isFocusable = true
            setOnClickListener { closeModal() }
        }

        val modalCard = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            background = panelDrawable(Color.argb(238, 11, 18, 30), Color.argb(135, 125, 211, 252), 18f)
            isClickable = true
            setPadding((12 * dp).toInt(), (10 * dp).toInt(), (12 * dp).toInt(), (10 * dp).toInt())
        }

        // Top Header Bar
        val header = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding((4 * dp).toInt(), 0, (4 * dp).toInt(), (8 * dp).toInt())
        }
        headerTitle = TextView(activity).apply {
            text = "✦ Silk In-Game Hub"
            setTextColor(Color.WHITE)
            textSize = 15f
            typeface = Typeface.DEFAULT_BOLD
        }
        versionPill = TextView(activity).apply {
            text = "MC $gameVersion • Hot Reload"
            setTextColor(Color.parseColor("#7DD3FC"))
            textSize = 11f
            typeface = Typeface.DEFAULT_BOLD
            setPadding((8 * dp).toInt(), (3 * dp).toInt(), (8 * dp).toInt(), (3 * dp).toInt())
            background = pillDrawable(Color.argb(90, 56, 189, 248), Color.argb(130, 125, 211, 252), 12f)
        }
        val closeBtn = TextView(activity).apply {
            text = "✕"
            setTextColor(Color.parseColor("#E2E8F0"))
            textSize = 14f
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            setPadding((10 * dp).toInt(), (4 * dp).toInt(), (10 * dp).toInt(), (4 * dp).toInt())
            background = pillDrawable(Color.argb(120, 30, 41, 59), Color.argb(90, 148, 163, 184), 12f)
            setOnClickListener { closeModal() }
        }
        header.addView(headerTitle)
        header.addView(versionPill, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { leftMargin = (10 * dp).toInt() })
        header.addView(View(activity), LinearLayout.LayoutParams(0, 1, 1f))
        header.addView(closeBtn)
        modalCard.addView(header)

        // Body: Left Sidebar + Right Content Area
        val body = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
        }

        val sidebarScroll = ScrollView(activity).apply {
            isVerticalScrollBarEnabled = false
        }
        val sidebar = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(0, 0, (10 * dp).toInt(), 0)
        }

        val tabSpecs = listOf(
            Tab.SHADERS to "✨ Shaders",
            Tab.RESOURCE_PACKS to "🎨 Resource Packs",
            Tab.WORLDS to "🌍 World Control",
            Tab.SENSITIVITY to "🎯 Sensitivity",
            Tab.RECORDER to "⏺ Recorder",
            Tab.MODS to "⚡ QoL & Mods"
        )
        for ((tab, label) in tabSpecs) {
            val tv = TextView(activity).apply {
                text = label
                textSize = 12f
                typeface = Typeface.DEFAULT_BOLD
                setPadding((10 * dp).toInt(), (9 * dp).toInt(), (10 * dp).toInt(), (9 * dp).toInt())
                setOnClickListener {
                    selectedDetail = null
                    selectTab(tab)
                }
            }
            sidebarTabs[tab] = tv
            sidebar.addView(tv, LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = (6 * dp).toInt() })
        }
        sidebarScroll.addView(sidebar)
        body.addView(sidebarScroll, LinearLayout.LayoutParams((138 * dp).toInt(), LinearLayout.LayoutParams.MATCH_PARENT))

        contentHost = FrameLayout(activity)
        body.addView(contentHost, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 1f))

        modalCard.addView(body, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f))

        val modalLp = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.MATCH_PARENT,
            Gravity.CENTER
        ).apply {
            val mh = (26 * dp).toInt()
            val mv = (16 * dp).toInt()
            setMargins(mh, mv, mh, mv)
        }
        modalBackdrop.addView(modalCard, modalLp)

        GameRecorderService.onStateChanged = { recording, msg ->
            mainHandler.post {
                updateRecorderPill()
                if (recording) mainHandler.post(recTimerRunnable)
                if (msg.isNotBlank()) Toast.makeText(activity, msg, Toast.LENGTH_SHORT).show()
                if (modalOpen && activeTab == Tab.RECORDER) renderCurrentTab()
            }
        }
    }

    fun setOrbVisible(visible: Boolean) {
        triggerContainer.visibility = if (visible) View.VISIBLE else View.GONE
    }

    fun isOrbVisible(): Boolean = triggerContainer.visibility == View.VISIBLE

    fun isOpen(): Boolean = modalOpen

    fun toggleModal() {
        if (modalOpen) closeModal() else openModal()
    }

    fun openModal() {
        modalOpen = true
        modalBackdrop.visibility = View.VISIBLE
        host.onOverlayVisibilityChanged(true)
        selectTab(activeTab)
    }

    fun closeModal() {
        modalOpen = false
        modalBackdrop.visibility = View.GONE
        host.onOverlayVisibilityChanged(false)
    }

    fun onWorldZipImported(uri: Uri) {
        Toast.makeText(activity, "Importing world zip…", Toast.LENGTH_SHORT).show()
        ioExecutor.execute {
            runCatching {
                val savesDir = File(gameDir, "saves").apply { mkdirs() }
                val folderName = extractWorldZipToSaves(uri, savesDir)
                mainHandler.post {
                    Toast.makeText(activity, "Imported world '$folderName' — ready to play!", Toast.LENGTH_LONG).show()
                    if (modalOpen && activeTab == Tab.WORLDS) renderCurrentTab()
                }
            }.onFailure { err ->
                mainHandler.post {
                    Toast.makeText(activity, "World import failed: ${err.message}", Toast.LENGTH_LONG).show()
                }
            }
        }
    }

    fun shutdown() {
        mainHandler.removeCallbacks(recTimerRunnable)
        GameRecorderService.onStateChanged = null
        ioExecutor.shutdownNow()
    }

    private fun updateRecorderPill() {
        if (GameRecorderService.isRecording) {
            val sec = ((System.currentTimeMillis() - GameRecorderService.recordingStartedAtMs) / 1000L).coerceAtLeast(0L)
            recPill.text = String.format(Locale.US, "● REC %02d:%02d", sec / 60L, sec % 60L)
            recPill.visibility = View.VISIBLE
        } else {
            recPill.visibility = View.GONE
        }
    }

    private fun selectTab(tab: Tab) {
        activeTab = tab
        for ((t, tv) in sidebarTabs) {
            val active = (t == tab)
            tv.setTextColor(if (active) Color.parseColor("#E0F2FE") else Color.parseColor("#94A3B8"))
            tv.background = if (active) {
                pillDrawable(Color.argb(120, 56, 189, 248), Color.argb(170, 125, 211, 252), 11f)
            } else {
                pillDrawable(Color.argb(55, 30, 41, 59), Color.argb(50, 148, 163, 184), 11f)
            }
        }
        renderCurrentTab()
    }

    private fun renderCurrentTab() {
        contentHost.removeAllViews()
        val detail = selectedDetail
        if (detail != null) {
            contentHost.addView(buildDetailView(detail))
            return
        }
        when (activeTab) {
            Tab.SHADERS -> contentHost.addView(buildCatalogTab("shader", "Shaders for MC $gameVersion"))
            Tab.RESOURCE_PACKS -> contentHost.addView(buildCatalogTab("resourcepack", "Resource Packs for MC $gameVersion"))
            Tab.WORLDS -> contentHost.addView(buildWorldsAndControlTab())
            Tab.SENSITIVITY -> contentHost.addView(buildSensitivityTab())
            Tab.RECORDER -> contentHost.addView(buildRecorderTab())
            Tab.MODS -> contentHost.addView(buildModsTab())
        }
    }

    // =========================================================================
    // TAB 1 & 2: SHADERS & RESOURCE PACKS (Picture Cards, Search, Detail, Hot Apply)
    // =========================================================================

    private fun buildCatalogTab(projectType: String, subtitle: String): View {
        val root = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }

        // Top Search Bar + Installed Quick Toggle
        val searchRow = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val searchInput = EditText(activity).apply {
            hint = if (projectType == "shader") "Search $gameVersion shaders (Complementary, BSL, MakeUp…)" else "Search $gameVersion resource packs (Faithful, Bare Bones…)"
            setHintTextColor(Color.parseColor("#64748B"))
            setTextColor(Color.WHITE)
            textSize = 12f
            isSingleLine = true
            imeOptions = EditorInfo.IME_ACTION_SEARCH
            setPadding((10 * dp).toInt(), (7 * dp).toInt(), (10 * dp).toInt(), (7 * dp).toInt())
            background = pillDrawable(Color.argb(145, 15, 23, 42), Color.argb(110, 125, 211, 252), 10f)
        }
        val searchBtn = actionButton("Search", Color.parseColor("#0284C7"))
        searchRow.addView(searchInput, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        searchRow.addView(searchBtn, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { leftMargin = (6 * dp).toInt() })

        if (projectType == "shader") {
            val offBtn = actionButton("Shaders OFF", Color.parseColor("#475569"))
            offBtn.setOnClickListener {
                NativeBridge.nativeOverlayAction("apply_shader", "", "")
                Toast.makeText(activity, "Shaders turned OFF", Toast.LENGTH_SHORT).show()
            }
            searchRow.addView(offBtn, LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { leftMargin = (6 * dp).toInt() })
        }
        root.addView(searchRow, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = (8 * dp).toInt() })

        val scroll = ScrollView(activity)
        val scrollInner = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        scroll.addView(scrollInner)
        root.addView(scroll, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f))

        // Local Installed Strip
        val localDir = File(gameDir, if (projectType == "shader") "shaderpacks" else "resourcepacks").apply { mkdirs() }
        val localFiles = localDir.listFiles()?.filter { it.isFile && it.name.endsWith(".zip", true) || it.isDirectory }
            ?.sortedBy { it.name.lowercase(Locale.US) } ?: emptyList()

        if (localFiles.isNotEmpty()) {
            scrollInner.addView(sectionLabel("Installed (${localFiles.size}) — Tap to Apply Live"))
            val stripScroll = HorizontalScrollView(activity).apply { isHorizontalScrollBarEnabled = false }
            val strip = LinearLayout(activity).apply { orientation = LinearLayout.HORIZONTAL }
            for (f in localFiles) {
                val chip = TextView(activity).apply {
                    text = "✓ ${f.nameWithoutExtension}"
                    setTextColor(Color.parseColor("#E0F2FE"))
                    textSize = 11f
                    typeface = Typeface.DEFAULT_BOLD
                    setPadding((10 * dp).toInt(), (6 * dp).toInt(), (10 * dp).toInt(), (6 * dp).toInt())
                    background = pillDrawable(Color.argb(120, 14, 116, 144), Color.argb(150, 56, 189, 248), 10f)
                    setOnClickListener {
                        if (projectType == "shader") {
                            NativeBridge.nativeOverlayAction("apply_shader", f.name, "")
                            Toast.makeText(activity, "Applying shader: ${f.nameWithoutExtension}", Toast.LENGTH_SHORT).show()
                        } else {
                            NativeBridge.nativeOverlayAction("apply_resource_pack", f.name, "")
                            Toast.makeText(activity, "Applying resource pack: ${f.nameWithoutExtension}", Toast.LENGTH_SHORT).show()
                        }
                    }
                }
                strip.addView(chip, LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply { rightMargin = (6 * dp).toInt() })
            }
            stripScroll.addView(strip)
            scrollInner.addView(stripScroll, LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = (10 * dp).toInt() })
        }

        scrollInner.addView(sectionLabel("$subtitle (Modrinth • Strict $gameVersion Filter)"))
        val gridHost = FrameLayout(activity)
        scrollInner.addView(gridHost, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ))

        fun runSearch(query: String) {
            gridHost.removeAllViews()
            gridHost.addView(loadingBadge("Loading $gameVersion ${if (projectType == "shader") "shaders" else "resource packs"}…"))
            ioExecutor.execute {
                val result = runCatching { fetchModrinthCatalog(projectType, query, gameVersion) }
                mainHandler.post {
                    if (!modalOpen) return@post
                    gridHost.removeAllViews()
                    result.onSuccess { items ->
                        if (items.isEmpty()) {
                            gridHost.addView(loadingBadge("No $gameVersion results for \"$query\". Try another search term."))
                        } else {
                            gridHost.addView(buildPictureCardGrid(items))
                        }
                    }.onFailure { err ->
                        gridHost.addView(loadingBadge("Could not load catalog: ${err.message}"))
                    }
                }
            }
        }

        searchBtn.setOnClickListener { runSearch(searchInput.text.toString().trim()) }
        searchInput.setOnEditorActionListener { _, actionId, _ ->
            if (actionId == EditorInfo.IME_ACTION_SEARCH) {
                runSearch(searchInput.text.toString().trim())
                true
            } else false
        }
        runSearch("")
        return root
    }

    // =========================================================================
    // TAB 3: WORLD CONTROL + BROWSE/IMPORT WORLDS (Picture Cards, Search, Detail)
    // =========================================================================

    private fun buildWorldsAndControlTab(): View {
        val scroll = ScrollView(activity)
        val root = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        scroll.addView(root)

        // Live World Controls Panel
        root.addView(sectionLabel("Live World Controls (Instant • No Restart)"))
        val ctrlCard = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            background = panelDrawable(Color.argb(145, 15, 23, 42), Color.argb(85, 125, 211, 252), 12f)
            setPadding((10 * dp).toInt(), (8 * dp).toInt(), (10 * dp).toInt(), (8 * dp).toInt())
        }

        ctrlCard.addView(controlRow("Gamemode", listOf(
            "Survival" to "gamemode survival",
            "Creative" to "gamemode creative",
            "Adventure" to "gamemode adventure",
            "Spectator" to "gamemode spectator"
        )))
        ctrlCard.addView(controlRow("Time", listOf(
            "Day" to "time set day",
            "Noon" to "time set noon",
            "Sunset" to "time set 12500",
            "Night" to "time set night"
        )))
        ctrlCard.addView(controlRow("Weather", listOf(
            "Clear" to "weather clear",
            "Rain" to "weather rain",
            "Thunder" to "weather thunder"
        )))
        ctrlCard.addView(controlRow("Difficulty", listOf(
            "Peaceful" to "difficulty peaceful",
            "Easy" to "difficulty easy",
            "Normal" to "difficulty normal",
            "Hard" to "difficulty hard"
        )))
        ctrlCard.addView(controlRow("Rules", listOf(
            "KeepInv ON" to "gamerule keepInventory true",
            "KeepInv OFF" to "gamerule keepInventory false",
            "DayCycle ON" to "gamerule doDaylightCycle true",
            "DayCycle OFF" to "gamerule doDaylightCycle false"
        )))
        root.addView(ctrlCard, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = (10 * dp).toInt() })

        // Search + Import External Launcher World (.zip)
        val topRow = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }
        val searchInput = EditText(activity).apply {
            hint = "Search worlds & $gameVersion maps / datapacks…"
            setHintTextColor(Color.parseColor("#64748B"))
            setTextColor(Color.WHITE)
            textSize = 12f
            isSingleLine = true
            imeOptions = EditorInfo.IME_ACTION_SEARCH
            setPadding((10 * dp).toInt(), (7 * dp).toInt(), (10 * dp).toInt(), (7 * dp).toInt())
            background = pillDrawable(Color.argb(145, 15, 23, 42), Color.argb(110, 125, 211, 252), 10f)
        }
        val searchBtn = actionButton("Search", Color.parseColor("#0284C7"))
        val importBtn = actionButton("Import .zip World", Color.parseColor("#0D9488"))
        importBtn.setOnClickListener { host.onRequestImportWorldZip() }

        topRow.addView(searchInput, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        topRow.addView(searchBtn, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { leftMargin = (6 * dp).toInt() })
        topRow.addView(importBtn, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { leftMargin = (6 * dp).toInt() })
        root.addView(topRow, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = (8 * dp).toInt() })

        // Local Saved Worlds (100% compatible with Silk, Vanilla, Pojav, Zalith, Prism, Modrinth!)
        val savesDir = File(gameDir, "saves").apply { mkdirs() }
        val localWorlds = savesDir.listFiles()?.filter { it.isDirectory && File(it, "level.dat").exists() }
            ?.sortedByDescending { it.lastModified() } ?: emptyList()

        root.addView(sectionLabel("Your Worlds (${localWorlds.size}) — Silk & Other Launchers"))
        val localGridHost = FrameLayout(activity)
        root.addView(localGridHost, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = (10 * dp).toInt() })

        // Online Browseable World Packs / Datapacks filtered strictly by active MC version
        root.addView(sectionLabel("Browse World Packs for MC $gameVersion"))
        val onlineGridHost = FrameLayout(activity)
        root.addView(onlineGridHost, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ))

        fun refreshWorlds(query: String) {
            val filteredLocal = localWorlds.filter {
                query.isBlank() || it.name.contains(query, true)
            }.map { dir ->
                val icon = File(dir, "icon.png")
                val hasMca = File(dir, "region").listFiles()?.any { it.extension == "mca" } == true
                CatalogItem(
                    id = "local_${dir.name}",
                    slug = dir.name,
                    title = dir.name,
                    author = if (hasMca) "Anvil Java World (.mca)" else "Silk World",
                    summary = "Tap to inspect or open live without restarting.",
                    iconUrl = if (icon.exists()) "file://${icon.absolutePath}" else "",
                    coverUrl = if (icon.exists()) "file://${icon.absolutePath}" else "",
                    downloads = 0L,
                    projectType = "world_local",
                    localWorldFolder = dir.name,
                    fullDescription = "World folder: saves/${dir.name}\nAnvil .mca region support: Enabled (100% compatible with Vanilla/Mojang, PojavLauncher, Prism, Zalith, Modrinth)."
                )
            }
            localGridHost.removeAllViews()
            if (filteredLocal.isEmpty()) {
                localGridHost.addView(loadingBadge("No matching local worlds yet. Tap 'Import .zip World' to add worlds from other launchers."))
            } else {
                localGridHost.addView(buildPictureCardGrid(filteredLocal))
            }

            onlineGridHost.removeAllViews()
            onlineGridHost.addView(loadingBadge("Loading $gameVersion world generation & map packs…"))
            ioExecutor.execute {
                val result = runCatching { fetchModrinthCatalog("datapack", query, gameVersion) }
                mainHandler.post {
                    if (!modalOpen) return@post
                    onlineGridHost.removeAllViews()
                    result.onSuccess { items ->
                        if (items.isEmpty()) {
                            onlineGridHost.addView(loadingBadge("No $gameVersion world packs matched \"$query\"."))
                        } else {
                            onlineGridHost.addView(buildPictureCardGrid(items))
                        }
                    }.onFailure { err ->
                        onlineGridHost.addView(loadingBadge("Could not load world packs: ${err.message}"))
                    }
                }
            }
        }

        searchBtn.setOnClickListener { refreshWorlds(searchInput.text.toString().trim()) }
        searchInput.setOnEditorActionListener { _, actionId, _ ->
            if (actionId == EditorInfo.IME_ACTION_SEARCH) {
                refreshWorlds(searchInput.text.toString().trim())
                true
            } else false
        }
        refreshWorlds("")
        return scroll
    }

    private fun controlRow(label: String, actions: List<Pair<String, String>>): View {
        val row = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, (3 * dp).toInt(), 0, (3 * dp).toInt())
        }
        val title = TextView(activity).apply {
            text = label
            setTextColor(Color.parseColor("#94A3B8"))
            textSize = 11f
            typeface = Typeface.DEFAULT_BOLD
        }
        row.addView(title, LinearLayout.LayoutParams((72 * dp).toInt(), LinearLayout.LayoutParams.WRAP_CONTENT))

        val hScroll = HorizontalScrollView(activity).apply { isHorizontalScrollBarEnabled = false }
        val btnRow = LinearLayout(activity).apply { orientation = LinearLayout.HORIZONTAL }
        for ((text, cmd) in actions) {
            val btn = TextView(activity).apply {
                this.text = text
                setTextColor(Color.WHITE)
                textSize = 11f
                typeface = Typeface.DEFAULT_BOLD
                setPadding((9 * dp).toInt(), (5 * dp).toInt(), (9 * dp).toInt(), (5 * dp).toInt())
                background = pillDrawable(Color.argb(145, 30, 58, 138), Color.argb(130, 96, 165, 250), 9f)
                setOnClickListener {
                    NativeBridge.nativeOverlayAction("world_command", cmd, "")
                    Toast.makeText(activity, "Ran /$cmd", Toast.LENGTH_SHORT).show()
                }
            }
            btnRow.addView(btn, LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { rightMargin = (5 * dp).toInt() })
        }
        hScroll.addView(btnRow)
        row.addView(hScroll, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        return row
    }

    // =========================================================================
    // PICTURE CARD GRID + FULL DETAIL PAGE (Logo, Info, Screenshots, Live Apply)
    // =========================================================================

    private fun buildPictureCardGrid(items: List<CatalogItem>): View {
        val grid = GridLayout(activity).apply {
            columnCount = 3
            useDefaultMargins = false
        }
        for (item in items) {
            val card = LinearLayout(activity).apply {
                orientation = LinearLayout.VERTICAL
                background = panelDrawable(Color.argb(160, 15, 23, 42), Color.argb(95, 125, 211, 252), 12f)
                setPadding((6 * dp).toInt(), (6 * dp).toInt(), (6 * dp).toInt(), (7 * dp).toInt())
                setOnClickListener {
                    selectedDetail = item
                    renderCurrentTab()
                }
            }

            val thumb = ImageView(activity).apply {
                scaleType = ImageView.ScaleType.CENTER_CROP
                setBackgroundColor(Color.parseColor("#1E293B"))
            }
            val thumbUrl = item.coverUrl.ifBlank { item.iconUrl }
            if (thumbUrl.isNotBlank()) loadBitmapInto(thumbUrl, thumb)
            card.addView(thumb, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, (68 * dp).toInt()))

            val titleTv = TextView(activity).apply {
                text = item.title
                setTextColor(Color.WHITE)
                textSize = 11.5f
                typeface = Typeface.DEFAULT_BOLD
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
                setPadding(0, (5 * dp).toInt(), 0, 0)
            }
            val metaTv = TextView(activity).apply {
                text = if (item.downloads > 0) "${item.author} • ${formatCount(item.downloads)}" else item.author
                setTextColor(Color.parseColor("#94A3B8"))
                textSize = 9.5f
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
            }
            card.addView(titleTv)
            card.addView(metaTv)

            val lp = GridLayout.LayoutParams().apply {
                width = 0
                height = GridLayout.LayoutParams.WRAP_CONTENT
                columnSpec = GridLayout.spec(GridLayout.UNDEFINED, 1f)
                setMargins((3 * dp).toInt(), (3 * dp).toInt(), (3 * dp).toInt(), (5 * dp).toInt())
            }
            grid.addView(card, lp)
        }
        return grid
    }

    private fun buildDetailView(item: CatalogItem): View {
        val scroll = ScrollView(activity)
        val root = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        scroll.addView(root)

        val backBtn = actionButton("← Back", Color.parseColor("#334155"))
        backBtn.setOnClickListener {
            selectedDetail = null
            renderCurrentTab()
        }
        root.addView(backBtn, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = (8 * dp).toInt() })

        // Header Row: Logo + Info + Primary Download/Apply Button
        val top = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            background = panelDrawable(Color.argb(165, 15, 23, 42), Color.argb(110, 125, 211, 252), 14f)
            setPadding((10 * dp).toInt(), (10 * dp).toInt(), (10 * dp).toInt(), (10 * dp).toInt())
        }
        val logo = ImageView(activity).apply {
            scaleType = ImageView.ScaleType.CENTER_CROP
            setBackgroundColor(Color.parseColor("#1E293B"))
        }
        if (item.iconUrl.isNotBlank()) loadBitmapInto(item.iconUrl, logo)
        top.addView(logo, LinearLayout.LayoutParams((56 * dp).toInt(), (56 * dp).toInt()))

        val infoCol = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setPadding((10 * dp).toInt(), 0, (10 * dp).toInt(), 0)
        }
        infoCol.addView(TextView(activity).apply {
            text = item.title
            setTextColor(Color.WHITE)
            textSize = 15f
            typeface = Typeface.DEFAULT_BOLD
        })
        infoCol.addView(TextView(activity).apply {
            text = buildString {
                append("by ${item.author} • MC $gameVersion")
                if (item.downloads > 0) append(" • ${formatCount(item.downloads)} downloads")
            }
            setTextColor(Color.parseColor("#7DD3FC"))
            textSize = 11f
        })
        infoCol.addView(TextView(activity).apply {
            text = item.summary
            setTextColor(Color.parseColor("#CBD5E1"))
            textSize = 11f
            maxLines = 2
            ellipsize = TextUtils.TruncateAt.END
        })
        top.addView(infoCol, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))

        val actionCol = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
        }
        val actionBtn = actionButton(
            when (item.projectType) {
                "world_local" -> "Play World Live"
                "shader" -> "Download & Apply"
                "resourcepack" -> "Download & Apply"
                else -> "Download Pack"
            },
            Color.parseColor("#0284C7")
        )
        val statusTv = TextView(activity).apply {
            setTextColor(Color.parseColor("#7DD3FC"))
            textSize = 10f
            visibility = View.GONE
        }
        val progress = ProgressBar(activity, null, android.R.attr.progressBarStyleHorizontal).apply {
            max = 100
            visibility = View.GONE
        }
        actionCol.addView(actionBtn)
        actionCol.addView(progress, LinearLayout.LayoutParams((116 * dp).toInt(), (10 * dp).toInt()).apply { topMargin = (4 * dp).toInt() })
        actionCol.addView(statusTv)
        top.addView(actionCol)
        root.addView(top, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = (10 * dp).toInt() })

        // Screenshots Gallery
        root.addView(sectionLabel("Screenshots"))
        val galleryScroll = HorizontalScrollView(activity).apply { isHorizontalScrollBarEnabled = false }
        val galleryRow = LinearLayout(activity).apply { orientation = LinearLayout.HORIZONTAL }
        galleryScroll.addView(galleryRow)
        root.addView(galleryScroll, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = (10 * dp).toInt() })

        // Full Info / Description
        root.addView(sectionLabel("About"))
        val descTv = TextView(activity).apply {
            text = item.fullDescription.ifBlank { item.summary }
            setTextColor(Color.parseColor("#CBD5E1"))
            textSize = 11.5f
            background = panelDrawable(Color.argb(125, 15, 23, 42), Color.argb(65, 148, 163, 184), 10f)
            setPadding((10 * dp).toInt(), (8 * dp).toInt(), (10 * dp).toInt(), (8 * dp).toInt())
        }
        root.addView(descTv)

        fun populateGallery(urls: List<String>) {
            galleryRow.removeAllViews()
            if (urls.isEmpty()) {
                galleryRow.addView(loadingBadge("No screenshots provided"))
                return
            }
            for (u in urls.take(8)) {
                val iv = ImageView(activity).apply {
                    scaleType = ImageView.ScaleType.CENTER_CROP
                    setBackgroundColor(Color.parseColor("#1E293B"))
                }
                loadBitmapInto(u, iv)
                galleryRow.addView(iv, LinearLayout.LayoutParams((185 * dp).toInt(), (104 * dp).toInt()).apply {
                    rightMargin = (8 * dp).toInt()
                })
            }
        }

        // Load full Modrinth project metadata (screenshots + detailed body) asynchronously
        if (item.projectType != "world_local") {
            populateGallery(listOfNotNull(item.coverUrl.takeIf { it.isNotBlank() }))
            ioExecutor.execute {
                runCatching { fetchModrinthProjectDetails(item.id) }.onSuccess { (bodyText, shots) ->
                    mainHandler.post {
                        if (!modalOpen || selectedDetail?.id != item.id) return@post
                        if (bodyText.isNotBlank()) descTv.text = bodyText.take(1200)
                        if (shots.isNotEmpty()) populateGallery(shots)
                    }
                }
            }
        } else {
            populateGallery(listOfNotNull(item.coverUrl.takeIf { it.isNotBlank() }))
        }

        actionBtn.setOnClickListener {
            if (item.projectType == "world_local") {
                NativeBridge.nativeOverlayAction("open_world", item.localWorldFolder, "")
                closeModal()
                return@setOnClickListener
            }
            actionBtn.isEnabled = false
            progress.visibility = View.VISIBLE
            progress.progress = 8
            statusTv.visibility = View.VISIBLE
            statusTv.text = "Resolving $gameVersion file…"
            ioExecutor.execute {
                runCatching {
                    val (dlUrl, fileName) = resolveModrinthVersionDownload(item.id, gameVersion)
                    val targetSubdir = when (item.projectType) {
                        "shader" -> "shaderpacks"
                        "resourcepack" -> "resourcepacks"
                        else -> "datapacks"
                    }
                    val dir = File(gameDir, targetSubdir).apply { mkdirs() }
                    val outFile = File(dir, fileName)
                    downloadFileWithProgress(dlUrl, outFile) { pct ->
                        mainHandler.post {
                            progress.progress = pct
                            statusTv.text = "Downloading… $pct%"
                        }
                    }
                    fileName
                }.onSuccess { fileName ->
                    mainHandler.post {
                        progress.progress = 100
                        actionBtn.isEnabled = true
                        actionBtn.text = "✓ Applied Live"
                        statusTv.text = "Active now (no restart!)"
                        when (item.projectType) {
                            "shader" -> NativeBridge.nativeOverlayAction("apply_shader", fileName, "")
                            "resourcepack" -> NativeBridge.nativeOverlayAction("apply_resource_pack", fileName, "")
                            else -> Toast.makeText(activity, "Downloaded world pack: $fileName", Toast.LENGTH_LONG).show()
                        }
                    }
                }.onFailure { err ->
                    mainHandler.post {
                        actionBtn.isEnabled = true
                        progress.visibility = View.GONE
                        statusTv.text = "Failed: ${err.message}"
                    }
                }
            }
        }
        return scroll
    }

    // =========================================================================
    // TAB 4: UNIVERSAL SENSITIVITY (Touch + Engine Synced Live)
    // =========================================================================

    private fun buildSensitivityTab(): View {
        val root = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        root.addView(sectionLabel("Universal Look Sensitivity (Touch + Mouse + Engine)"))

        val card = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            background = panelDrawable(Color.argb(160, 15, 23, 42), Color.argb(100, 125, 211, 252), 14f)
            setPadding((14 * dp).toInt(), (12 * dp).toInt(), (14 * dp).toInt(), (12 * dp).toInt())
        }

        val curSettings = AndroidSettings.load(activity)
        var sens = curSettings.sensitivity.coerceIn(0.2f, 3.0f)

        val valueTv = TextView(activity).apply {
            text = String.format(Locale.US, "Universal Sensitivity: %d%% (%.2fx)", (sens * 100).toInt(), sens)
            setTextColor(Color.WHITE)
            textSize = 14f
            typeface = Typeface.DEFAULT_BOLD
        }
        card.addView(valueTv)

        fun applySens(v: Float) {
            sens = v.coerceIn(0.2f, 3.0f)
            valueTv.text = String.format(Locale.US, "Universal Sensitivity: %d%% (%.2fx)", (sens * 100).toInt(), sens)
            val updated = AndroidSettings.load(activity).copy(sensitivity = sens)
            AndroidSettings.save(activity, updated)
            host.onApplyTouchSensitivity(sens)
            // Sync native C++ gameOptions.mouseSensitivity cleanly (0.5 = 100% vanilla)
            val engineSens = (sens * 0.5f).coerceIn(0.05f, 3.0f)
            NativeBridge.nativeOverlayAction("set_sensitivity", String.format(Locale.US, "%.3f", engineSens), "")
        }

        val seek = SeekBar(activity).apply {
            max = 56 // 0.20 .. 3.00 in 0.05 steps
            progress = (((sens - 0.20f) / 0.05f).toInt()).coerceIn(0, 56)
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, fromUser: Boolean) {
                    if (fromUser) applySens(0.20f + p * 0.05f)
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        card.addView(seek, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = (10 * dp).toInt(); bottomMargin = (12 * dp).toInt() })

        val presetRow = LinearLayout(activity).apply { orientation = LinearLayout.HORIZONTAL }
        for (pVal in listOf(0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 2.5f)) {
            val btn = actionButton("${(pVal * 100).toInt()}%", Color.parseColor("#1E3A8A"))
            btn.setOnClickListener {
                seek.progress = (((pVal - 0.20f) / 0.05f).toInt()).coerceIn(0, 56)
                applySens(pVal)
            }
            presetRow.addView(btn, LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { rightMargin = (6 * dp).toInt() })
        }
        card.addView(presetRow)
        root.addView(card)
        return root
    }

    // =========================================================================
    // TAB 5: GAME RECORDER (HD Gameplay MP4 Capture)
    // =========================================================================

    private fun buildRecorderTab(): View {
        val root = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        root.addView(sectionLabel("Silk Game Recorder (MP4 → Movies/SilkLauncher)"))

        val card = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            background = panelDrawable(Color.argb(160, 15, 23, 42), Color.argb(100, 125, 211, 252), 14f)
            setPadding((14 * dp).toInt(), (12 * dp).toInt(), (14 * dp).toInt(), (12 * dp).toInt())
        }

        val status = TextView(activity).apply {
            text = if (GameRecorderService.isRecording) "● Recording active — tap Stop to save MP4"
            else if (GameRecorderService.lastSavedPath.isNotBlank()) "Last recording: ${GameRecorderService.lastSavedPath}"
            else "Ready to record smooth gameplay directly to your gallery."
            setTextColor(if (GameRecorderService.isRecording) Color.parseColor("#FCA5A5") else Color.parseColor("#CBD5E1"))
            textSize = 12f
        }
        card.addView(status, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = (10 * dp).toInt() })

        val cb1080 = CheckBox(activity).apply {
            text = "1080p Full HD (unchecked = 720p HD, higher FPS)"
            setTextColor(Color.WHITE)
            isChecked = rec1080p
            setOnCheckedChangeListener { _, c -> rec1080p = c }
        }
        val cb60 = CheckBox(activity).apply {
            text = "60 FPS Smooth Capture (unchecked = 30 FPS)"
            setTextColor(Color.WHITE)
            isChecked = rec60fps
            setOnCheckedChangeListener { _, c -> rec60fps = c }
        }
        val cbAudio = CheckBox(activity).apply {
            text = "Record Microphone Audio"
            setTextColor(Color.WHITE)
            isChecked = recAudio
            setOnCheckedChangeListener { _, c -> recAudio = c }
        }
        card.addView(cb1080)
        card.addView(cb60)
        card.addView(cbAudio)

        val btn = actionButton(
            if (GameRecorderService.isRecording) "■ Stop & Save Recording" else "● Start Recording",
            if (GameRecorderService.isRecording) Color.parseColor("#DC2626") else Color.parseColor("#0284C7")
        )
        btn.setOnClickListener {
            if (GameRecorderService.isRecording) {
                host.onRequestStopRecording()
            } else {
                val w = if (rec1080p) 1920 else 1280
                val h = if (rec1080p) 1080 else 720
                val fps = if (rec60fps) 60 else 30
                host.onRequestStartRecording(w, h, fps, recAudio)
                closeModal()
            }
        }
        card.addView(btn, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { topMargin = (12 * dp).toInt() })

        root.addView(card)
        return root
    }

    // =========================================================================
    // TAB 6: INSTALLED & BUILT-IN QOL MODS (Live Toggles + Installed Mods List)
    // =========================================================================

    private fun buildModsTab(): View {
        val scroll = ScrollView(activity)
        val root = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        scroll.addView(root)

        root.addView(sectionLabel("Built-in Silk QoL Mods (Instant Live Toggle)"))
        val qolCard = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            background = panelDrawable(Color.argb(160, 15, 23, 42), Color.argb(100, 125, 211, 252), 14f)
            setPadding((12 * dp).toInt(), (8 * dp).toInt(), (12 * dp).toInt(), (8 * dp).toInt())
        }

        val qolSpecs = listOf(
            Triple("fullbright", "Fullbright (Gamma 1000%)", false),
            Triple("lods", "Distant Horizon LODs", true),
            Triple("zoom_reach", "Ultra Spyglass Zoom Chunk Cone", false),
            Triple("lod_overlay", "LOD & Performance Telemetry", true),
            Triple("entity_shadows", "Entity Ground Shadows", true),
            Triple("clouds", "3D Fancy Clouds", true),
            Triple("auto_jump", "Auto-Jump", false),
            Triple("vignette", "Cinematic Vignette", true),
            Triple("vsync", "VSync Frame Pacing", true),
        )
        for ((key, title, defVal) in qolSpecs) {
            val cb = CheckBox(activity).apply {
                text = title
                setTextColor(Color.WHITE)
                textSize = 12f
                isChecked = qolPrefs.getBoolean(key, defVal)
                setOnCheckedChangeListener { _, checked ->
                    qolPrefs.edit().putBoolean(key, checked).apply()
                    NativeBridge.nativeOverlayAction("qol_toggle", key, if (checked) "1" else "0")
                }
            }
            qolCard.addView(cb)
        }
        root.addView(qolCard, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = (10 * dp).toInt() })

        // Installed User Mods
        val modsDir = File(gameDir, "mods").apply { mkdirs() }
        val modFiles = modsDir.listFiles()?.filter { it.isFile || it.isDirectory }
            ?.sortedBy { it.name.lowercase(Locale.US) } ?: emptyList()

        root.addView(sectionLabel("Installed Mods (${modFiles.size}) — $gameVersion"))
        val modsCard = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            background = panelDrawable(Color.argb(145, 15, 23, 42), Color.argb(75, 148, 163, 184), 12f)
            setPadding((12 * dp).toInt(), (8 * dp).toInt(), (12 * dp).toInt(), (8 * dp).toInt())
        }
        if (modFiles.isEmpty()) {
            modsCard.addView(loadingBadge("No external mods installed in mods/ yet. Built-in Silk QoL Mods above are ready!"))
        } else {
            for (mf in modFiles) {
                val kb = (mf.length() / 1024L).coerceAtLeast(1L)
                modsCard.addView(TextView(activity).apply {
                    text = "⚡ ${mf.name}  (${kb} KB)"
                    setTextColor(Color.parseColor("#E0F2FE"))
                    textSize = 11.5f
                    setPadding(0, (4 * dp).toInt(), 0, (4 * dp).toInt())
                })
            }
        }
        root.addView(modsCard)
        return scroll
    }

    // =========================================================================
    // MODRINTH API v2 (STRICT 26.3 / 26.4 VERSION FILTERING) + DOWNLOAD HELPERS
    // =========================================================================

    private fun fetchModrinthCatalog(projectType: String, query: String, version: String): List<CatalogItem> {
        // Strict version facet: 26.3 ONLY gets 26.3, 26.4 ONLY gets 26.4!
        val facets = """[["project_type:$projectType"],["versions:$version"]]"""
        val encFacets = URLEncoder.encode(facets, "UTF-8")
        val encQuery = URLEncoder.encode(query, "UTF-8")
        val url = "https://api.modrinth.com/v2/search?limit=24&index=downloads&query=$encQuery&facets=$encFacets"
        val json = JSONObject(httpGet(url))
        val hits = json.optJSONArray("hits") ?: JSONArray()
        val out = ArrayList<CatalogItem>(hits.length())
        for (i in 0 until hits.length()) {
            val h = hits.optJSONObject(i) ?: continue
            val gallery = h.optJSONArray("gallery")
            val firstShot = if (gallery != null && gallery.length() > 0) gallery.optString(0, "") else ""
            val icon = h.optString("icon_url", "")
            val featured = h.optString("featured_gallery", "")
            out.add(
                CatalogItem(
                    id = h.optString("project_id", ""),
                    slug = h.optString("slug", ""),
                    title = h.optString("title", "Untitled"),
                    author = h.optString("author", "Community"),
                    summary = h.optString("description", ""),
                    iconUrl = icon,
                    coverUrl = featured.ifBlank { firstShot.ifBlank { icon } },
                    downloads = h.optLong("downloads", 0L),
                    projectType = projectType
                )
            )
        }
        return out
    }

    private fun fetchModrinthProjectDetails(projectId: String): Pair<String, List<String>> {
        val obj = JSONObject(httpGet("https://api.modrinth.com/v2/project/$projectId"))
        val body = obj.optString("body", "").replace(Regex("[#*_`>]+"), "").trim()
        val shots = ArrayList<String>()
        val gallery = obj.optJSONArray("gallery")
        if (gallery != null) {
            for (i in 0 until gallery.length()) {
                val u = gallery.optJSONObject(i)?.optString("url", "") ?: ""
                if (u.startsWith("https://")) shots.add(u)
            }
        }
        return body to shots
    }

    private fun resolveModrinthVersionDownload(projectId: String, version: String): Pair<String, String> {
        val encVer = URLEncoder.encode("""["$version"]""", "UTF-8")
        val arr = JSONArray(httpGet("https://api.modrinth.com/v2/project/$projectId/version?game_versions=$encVer"))
        if (arr.length() == 0) throw IllegalStateException("No $version release available for this item")
        val ver = arr.getJSONObject(0)
        val files = ver.optJSONArray("files") ?: throw IllegalStateException("No files in release")
        var chosen: JSONObject? = null
        for (i in 0 until files.length()) {
            val f = files.getJSONObject(i)
            if (f.optBoolean("primary", false)) {
                chosen = f
                break
            }
        }
        val f = chosen ?: files.getJSONObject(0)
        val url = f.getString("url")
        val name = f.getString("filename")
        return url to name
    }

    private fun extractWorldZipToSaves(uri: Uri, savesDir: File): String {
        val tmpRoot = File(savesDir, "_import_${System.currentTimeMillis()}").apply { mkdirs() }
        val input = activity.contentResolver.openInputStream(uri)
            ?: throw IllegalStateException("Cannot open selected zip")
        ZipInputStream(BufferedInputStream(input)).use { zis ->
            val buf = ByteArray(16 * 1024)
            while (true) {
                val entry = zis.nextEntry ?: break
                val clean = entry.name.replace('\\', '/').trimStart('/')
                if (clean.contains("..")) continue
                val dest = File(tmpRoot, clean)
                if (entry.isDirectory) {
                    dest.mkdirs()
                } else {
                    dest.parentFile?.mkdirs()
                    FileOutputStream(dest).use { fos ->
                        while (true) {
                            val n = zis.read(buf)
                            if (n <= 0) break
                            fos.write(buf, 0, n)
                        }
                    }
                }
                zis.closeEntry()
            }
        }
        // Locate level.dat at root or one folder deep (standard Pojav/Mojang/CurseForge/PlanetMC world zip)
        val levelDir = when {
            File(tmpRoot, "level.dat").exists() -> tmpRoot
            else -> tmpRoot.listFiles()?.firstOrNull { it.isDirectory && File(it, "level.dat").exists() }
        } ?: run {
            tmpRoot.deleteRecursively()
            throw IllegalStateException("No level.dat found inside zip")
        }
        val baseName = (if (levelDir == tmpRoot) "ImportedWorld" else levelDir.name)
            .replace(Regex("[^a-zA-Z0-9 _-]"), "_").trim().ifBlank { "ImportedWorld" }
        var finalDir = File(savesDir, baseName)
        var idx = 2
        while (finalDir.exists()) {
            finalDir = File(savesDir, "${baseName}_$idx")
            idx++
        }
        if (levelDir == tmpRoot) {
            tmpRoot.renameTo(finalDir)
        } else {
            levelDir.renameTo(finalDir)
            tmpRoot.deleteRecursively()
        }
        return finalDir.name
    }

    private fun httpGet(urlStr: String): String {
        val conn = (URL(urlStr).openConnection() as HttpURLConnection).apply {
            connectTimeout = 10_000
            readTimeout = 12_000
            setRequestProperty("User-Agent", "SilkLauncher/1.8.0 (Android)")
            setRequestProperty("Accept", "application/json")
        }
        return try {
            if (conn.responseCode !in 200..299) throw IllegalStateException("HTTP ${conn.responseCode}")
            conn.inputStream.bufferedReader().use { it.readText() }
        } finally {
            conn.disconnect()
        }
    }

    private fun downloadFileWithProgress(urlStr: String, outFile: File, onPct: (Int) -> Unit) {
        val conn = (URL(urlStr).openConnection() as HttpURLConnection).apply {
            connectTimeout = 15_000
            readTimeout = 30_000
            instanceFollowRedirects = true
            setRequestProperty("User-Agent", "SilkLauncher/1.8.0 (Android)")
        }
        val tmp = File(outFile.parentFile, "${outFile.name}.part")
        try {
            if (conn.responseCode !in 200..299) throw IllegalStateException("HTTP ${conn.responseCode}")
            val total = conn.contentLengthLong
            var done = 0L
            val buf = ByteArray(16 * 1024)
            conn.inputStream.use { inp ->
                FileOutputStream(tmp).use { out ->
                    while (true) {
                        val n = inp.read(buf)
                        if (n <= 0) break
                        out.write(buf, 0, n)
                        done += n
                        if (total > 0) onPct(((done * 100L) / total).toInt().coerceIn(5, 99))
                    }
                }
            }
            if (outFile.exists()) outFile.delete()
            tmp.renameTo(outFile)
        } finally {
            conn.disconnect()
            if (tmp.exists()) tmp.delete()
        }
    }

    private fun loadBitmapInto(urlStr: String, target: ImageView) {
        target.tag = urlStr
        imgCache.get(urlStr)?.let {
            target.setImageBitmap(it)
            return
        }
        ioExecutor.execute {
            val bmp = runCatching {
                if (urlStr.startsWith("file://")) {
                    BitmapFactory.decodeFile(urlStr.removePrefix("file://"))
                } else {
                    val conn = (URL(urlStr).openConnection() as HttpURLConnection).apply {
                        connectTimeout = 8_000
                        readTimeout = 10_000
                        setRequestProperty("User-Agent", "SilkLauncher/1.8.0 (Android)")
                    }
                    try {
                        if (conn.responseCode in 200..299) {
                            conn.inputStream.use { BitmapFactory.decodeStream(it) }
                        } else null
                    } finally {
                        conn.disconnect()
                    }
                }
            }.getOrNull()
            if (bmp != null) {
                imgCache.put(urlStr, bmp)
                mainHandler.post {
                    if (target.tag == urlStr) target.setImageBitmap(bmp)
                }
            }
        }
    }

    // ---- UI Styling Helpers ----

    private fun sectionLabel(text: String): TextView = TextView(activity).apply {
        this.text = text
        setTextColor(Color.parseColor("#7DD3FC"))
        textSize = 11.5f
        typeface = Typeface.DEFAULT_BOLD
        setPadding(0, (2 * dp).toInt(), 0, (5 * dp).toInt())
    }

    private fun loadingBadge(text: String): TextView = TextView(activity).apply {
        this.text = text
        setTextColor(Color.parseColor("#94A3B8"))
        textSize = 11.5f
        setPadding((10 * dp).toInt(), (12 * dp).toInt(), (10 * dp).toInt(), (12 * dp).toInt())
    }

    private fun actionButton(label: String, fillColor: Int): Button = Button(activity).apply {
        text = label
        isAllCaps = false
        setTextColor(Color.WHITE)
        textSize = 11.5f
        typeface = Typeface.DEFAULT_BOLD
        minHeight = 0
        minimumHeight = 0
        minWidth = 0
        minimumWidth = 0
        setPadding((12 * dp).toInt(), (7 * dp).toInt(), (12 * dp).toInt(), (7 * dp).toInt())
        background = pillDrawable(fillColor, Color.argb(140, 224, 242, 254), 10f)
    }

    private fun pillDrawable(fill: Int, stroke: Int, radiusDp: Float): GradientDrawable = GradientDrawable().apply {
        shape = GradientDrawable.RECTANGLE
        cornerRadius = radiusDp * dp
        setColor(fill)
        setStroke((1 * dp).toInt().coerceAtLeast(1), stroke)
    }

    private fun panelDrawable(fill: Int, stroke: Int, radiusDp: Float): GradientDrawable = GradientDrawable().apply {
        shape = GradientDrawable.RECTANGLE
        cornerRadius = radiusDp * dp
        setColor(fill)
        setStroke((1 * dp).toInt().coerceAtLeast(1), stroke)
    }

    private fun formatCount(n: Long): String = when {
        n >= 1_000_000L -> String.format(Locale.US, "%.1fM", n / 1_000_000.0)
        n >= 1_000L -> String.format(Locale.US, "%.1fK", n / 1_000.0)
        else -> n.toString()
    }
}

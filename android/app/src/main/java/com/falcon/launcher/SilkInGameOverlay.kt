package com.falcon.launcher

import android.app.Activity
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Color
import android.graphics.Outline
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
import android.view.ViewOutlineProvider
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
 * Silk Launcher In-Game Hub — Dark Bento (Mockup #2 / Modrinth Pro Gaming aesthetic).
 * Works identically on Minecraft Java 26.3 and 26.4.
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

    // ---- Dark Bento Design Tokens (exact match to Mockup #2) ----
    private val colBackdrop = Color.argb(158, 4, 7, 12)
    private val colPanel = Color.argb(245, 14, 19, 25)       // #0E1319
    private val colPanelBorder = Color.parseColor("#222C37")
    private val colRail = Color.parseColor("#0A0F14")
    private val colHairline = Color.parseColor("#1E2731")
    private val colCard = Color.parseColor("#151C24")
    private val colCardBorder = Color.parseColor("#24303D")
    private val colInputBg = Color.parseColor("#182029")
    private val colInputBorder = Color.parseColor("#283442")
    private val colIconWell = Color.parseColor("#1F2933")
    private val colIconWellBorder = Color.parseColor("#2E3A47")
    private val colEmerald = Color.parseColor("#10B981")
    private val colEmeraldBright = Color.parseColor("#22C55E")
    private val colEmeraldLight = Color.parseColor("#34D399")
    private val colEmeraldBg = Color.parseColor("#102C24")
    private val colEmeraldBadgeBg = Color.parseColor("#0F2E28")
    private val colTealPillBg = Color.parseColor("#0F2D2E")
    private val colTealPillText = Color.parseColor("#2DD4BF")
    private val colMuted = Color.parseColor("#94A3B8")
    private val colSubtle = Color.parseColor("#64748B")
    private val colSwitchOff = Color.parseColor("#334155")
    private val colStar = Color.parseColor("#F59E0B")
    private val colBtnDarkText = Color.parseColor("#052E16")

    private val dp = activity.resources.displayMetrics.density
    private val mainHandler = Handler(Looper.getMainLooper())
    private val ioExecutor = Executors.newFixedThreadPool(4)
    private val imgCache = LruCache<String, Bitmap>(48)

    private var activeTab = Tab.SHADERS
    private var modalOpen = false
    private var selectedDetail: CatalogItem? = null
    private var currentSearchHandler: ((String) -> Unit)? = null

    // Recorder preferences
    private var rec1080p = false
    private var rec60fps = false
    private var recAudio = false

    // Persisted QoL + active pack/shader UI state
    private val qolPrefs = activity.getSharedPreferences("silk_qol_mods", Context.MODE_PRIVATE)
    private val statePrefs = activity.getSharedPreferences("silk_overlay_state", Context.MODE_PRIVATE)
    private var activeShaderFile: String = statePrefs.getString("active_shader", "") ?: ""
    private val activeResourcePacks: MutableSet<String> =
        (statePrefs.getStringSet("active_resourcepacks", emptySet()) ?: emptySet()).toMutableSet()

    // Root views attached to GameActivity's root FrameLayout
    val triggerContainer: FrameLayout
    val modalBackdrop: FrameLayout
    private val fpsPill: TextView
    private val recPill: TextView
    private var showFpsCounter: Boolean = qolPrefs.getBoolean("show_fps", true)
    private val sidebarRows = LinkedHashMap<Tab, LinearLayout>()
    private val sidebarBars = LinkedHashMap<Tab, View>()
    private val sidebarIcons = LinkedHashMap<Tab, TextView>()
    private val sidebarLabels = LinkedHashMap<Tab, TextView>()
    private val contentHost: FrameLayout
    private val headerSearch: EditText
    private val shaderStatusPill: LinearLayout
    private val shaderStatusDot: View
    private val shaderStatusText: TextView
    private val telemetryText: TextView

    private val recTimerRunnable = object : Runnable {
        override fun run() {
            updateRecorderPill()
            if (GameRecorderService.isRecording) {
                mainHandler.postDelayed(this, 500L)
            }
        }
    }

    private val telemetryRunnable = object : Runnable {
        override fun run() {
            updateTelemetry()
            if (modalOpen) mainHandler.postDelayed(this, 1000L)
        }
    }

    private val fpsRunnable = object : Runnable {
        override fun run() {
            updateFpsPill()
            if (showFpsCounter && triggerContainer.isAttachedToWindow) {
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
                topMargin = px(10)
                rightMargin = px(12)
            }
        }

        val triggerRow = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
        }

        fpsPill = TextView(activity).apply {
            text = "-- FPS"
            setTextColor(colMuted)
            textSize = 11f
            typeface = Typeface.MONOSPACE
            setPadding(px(9), px(5), px(9), px(5))
            background = boxDrawable(Color.argb(220, 14, 19, 25), Color.parseColor("#2F3C4A"), 18f)
            visibility = if (showFpsCounter) View.VISIBLE else View.GONE
            setOnClickListener { toggleModal() }
        }
        triggerRow.addView(fpsPill, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { rightMargin = px(6) })

        recPill = TextView(activity).apply {
            text = "● REC 00:00"
            setTextColor(Color.WHITE)
            textSize = 11f
            typeface = Typeface.DEFAULT_BOLD
            setPadding(px(9), px(5), px(9), px(5))
            background = boxDrawable(Color.argb(225, 220, 38, 38), Color.argb(190, 255, 160, 160), 18f)
            visibility = View.GONE
            setOnClickListener {
                host.onRequestStopRecording()
                Toast.makeText(activity, "Stopping recording…", Toast.LENGTH_SHORT).show()
            }
        }
        triggerRow.addView(recPill, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { rightMargin = px(6) })

        val silkBtn = TextView(activity).apply {
            text = "✦ Silk"
            setTextColor(colEmeraldLight)
            textSize = 12f
            typeface = Typeface.DEFAULT_BOLD
            setPadding(px(12), px(6), px(12), px(6))
            background = boxDrawable(Color.argb(228, 14, 19, 25), colEmerald, 20f)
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
        triggerContainer.addOnAttachStateChangeListener(object : View.OnAttachStateChangeListener {
            override fun onViewAttachedToWindow(v: View) {
                mainHandler.removeCallbacks(fpsRunnable)
                if (showFpsCounter) mainHandler.post(fpsRunnable)
            }

            override fun onViewDetachedFromWindow(v: View) {
                mainHandler.removeCallbacks(fpsRunnable)
            }
        })

        // ---- 2. Dark Bento Modal Popup Window ----
        modalBackdrop = FrameLayout(activity).apply {
            setBackgroundColor(colBackdrop)
            visibility = View.GONE
            isClickable = true
            isFocusable = true
            setOnClickListener { closeModal() }
        }

        val modalCard = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            background = boxDrawable(colPanel, colPanelBorder, 16f)
            isClickable = true
            clipToOutline = true
            outlineProvider = roundedOutline(16f)
        }

        // Top Header Bar
        val header = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(px(14), px(9), px(12), px(9))
        }

        val badgeIcon = TextView(activity).apply {
            text = "⌘"
            setTextColor(colEmeraldLight)
            textSize = 14f
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            background = boxDrawable(colEmeraldBadgeBg, colEmerald, 8f)
        }
        header.addView(badgeIcon, LinearLayout.LayoutParams(px(28), px(28)))

        val titleTv = TextView(activity).apply {
            text = "Silk In-Game Hub"
            setTextColor(Color.WHITE)
            textSize = 14.5f
            typeface = Typeface.DEFAULT_BOLD
        }
        header.addView(titleTv, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { leftMargin = px(9) })

        val versionPill = TextView(activity).apply {
            text = "MC $gameVersion"
            setTextColor(colTealPillText)
            textSize = 10.5f
            typeface = Typeface.DEFAULT_BOLD
            setPadding(px(8), px(3), px(8), px(3))
            background = boxDrawable(colTealPillBg, Color.parseColor("#14534E"), 10f)
        }
        header.addView(versionPill, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { leftMargin = px(8) })

        // Center Search Bar
        headerSearch = EditText(activity).apply {
            hint = "⌕ Search..."
            setHintTextColor(colSubtle)
            setTextColor(Color.WHITE)
            textSize = 11.5f
            isSingleLine = true
            imeOptions = EditorInfo.IME_ACTION_SEARCH
            setPadding(px(10), px(5), px(10), px(5))
            background = boxDrawable(colInputBg, colInputBorder, 8f)
            setOnEditorActionListener { _, actionId, _ ->
                if (actionId == EditorInfo.IME_ACTION_SEARCH) {
                    val q = text.toString().trim()
                    selectedDetail = null
                    currentSearchHandler?.invoke(q)
                    true
                } else false
            }
        }
        header.addView(headerSearch, LinearLayout.LayoutParams(0, px(30), 1f).apply {
            leftMargin = px(12)
            rightMargin = px(10)
        })

        // Shaders ON/OFF status pill
        shaderStatusPill = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(px(9), px(5), px(10), px(5))
            background = boxDrawable(colInputBg, Color.parseColor("#2F3C4A"), 16f)
            setOnClickListener {
                activeShaderFile = ""
                saveOverlayState()
                NativeBridge.nativeOverlayAction("apply_shader", "", "")
                updateShaderPill()
                Toast.makeText(activity, "Shaders turned OFF", Toast.LENGTH_SHORT).show()
                if (modalOpen && activeTab == Tab.SHADERS && selectedDetail == null) renderCurrentTab()
            }
        }
        shaderStatusDot = View(activity).apply {
            background = circleDrawable(colSubtle)
        }
        shaderStatusText = TextView(activity).apply {
            text = "Shaders OFF"
            setTextColor(colMuted)
            textSize = 10.5f
            typeface = Typeface.DEFAULT_BOLD
        }
        shaderStatusPill.addView(shaderStatusDot, LinearLayout.LayoutParams(px(7), px(7)).apply {
            rightMargin = px(6)
        })
        shaderStatusPill.addView(shaderStatusText)
        header.addView(shaderStatusPill, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, px(28)
        ))

        // Compact live telemetry readout (RAM usage)
        telemetryText = TextView(activity).apply {
            setTextColor(colMuted)
            textSize = 10f
            typeface = Typeface.MONOSPACE
            maxLines = 1
        }
        header.addView(telemetryText, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { leftMargin = px(10); rightMargin = px(8) })

        // Close button
        val closeBtn = TextView(activity).apply {
            text = "✕"
            setTextColor(Color.parseColor("#CBD5E1"))
            textSize = 13f
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            background = boxDrawable(colInputBg, Color.parseColor("#2F3C4A"), 8f)
            setOnClickListener { closeModal() }
        }
        header.addView(closeBtn, LinearLayout.LayoutParams(px(28), px(28)))

        modalCard.addView(header)
        // Header bottom hairline
        modalCard.addView(View(activity).apply { setBackgroundColor(colHairline) },
            LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 1.coerceAtLeast(px(1))))

        // Body: Left dark nav rail + Right Bento content pane
        val body = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
        }

        val railBg = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setBackgroundColor(colRail)
            setPadding(px(8), px(10), px(8), px(10))
        }
        val railScroll = ScrollView(activity).apply {
            isVerticalScrollBarEnabled = false
            setBackgroundColor(colRail)
        }

        val tabSpecs = listOf(
            Triple(Tab.SHADERS, "✦", "Shaders"),
            Triple(Tab.RESOURCE_PACKS, "⬡", "Resource Packs"),
            Triple(Tab.WORLDS, "⊕", "World Control"),
            Triple(Tab.SENSITIVITY, "◎", "Sensitivity"),
            Triple(Tab.RECORDER, "◉", "Recorder"),
            Triple(Tab.MODS, "⚙", "QoL & Mods")
        )
        for ((tab, icon, label) in tabSpecs) {
            val row = LinearLayout(activity).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setOnClickListener {
                    selectedDetail = null
                    headerSearch.setText("")
                    selectTab(tab)
                }
            }
            val accent = View(activity).apply {
                background = boxDrawable(colEmerald, colEmerald, 2f)
            }
            val iconTv = TextView(activity).apply {
                text = icon
                textSize = 13.5f
                gravity = Gravity.CENTER
            }
            val labelTv = TextView(activity).apply {
                text = label
                textSize = 12f
                typeface = Typeface.DEFAULT_BOLD
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
            }
            row.addView(accent, LinearLayout.LayoutParams(px(3), px(22)))
            row.addView(iconTv, LinearLayout.LayoutParams(px(22), LinearLayout.LayoutParams.WRAP_CONTENT).apply {
                leftMargin = px(8)
            })
            row.addView(labelTv, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f).apply {
                leftMargin = px(6)
                rightMargin = px(8)
            })
            sidebarRows[tab] = row
            sidebarBars[tab] = accent
            sidebarIcons[tab] = iconTv
            sidebarLabels[tab] = labelTv
            railBg.addView(row, LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, px(36)
            ).apply { bottomMargin = px(4) })
        }
        railScroll.addView(railBg)
        body.addView(railScroll, LinearLayout.LayoutParams(px(148), LinearLayout.LayoutParams.MATCH_PARENT))
        // Rail right hairline
        body.addView(View(activity).apply { setBackgroundColor(colHairline) },
            LinearLayout.LayoutParams(1.coerceAtLeast(px(1)), LinearLayout.LayoutParams.MATCH_PARENT))

        contentHost = FrameLayout(activity).apply {
            setBackgroundColor(colPanel)
            setPadding(px(14), px(12), px(14), px(12))
        }
        body.addView(contentHost, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.MATCH_PARENT, 1f))

        modalCard.addView(body, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, 0, 1f))

        val modalLp = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.MATCH_PARENT,
            FrameLayout.LayoutParams.MATCH_PARENT,
            Gravity.CENTER
        ).apply {
            setMargins(px(22), px(14), px(22), px(14))
        }
        modalBackdrop.addView(modalCard, modalLp)

        updateShaderPill()
        updateTelemetry()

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
        updateShaderPill()
        mainHandler.removeCallbacks(telemetryRunnable)
        mainHandler.post(telemetryRunnable)
        selectTab(activeTab)
    }

    fun closeModal() {
        modalOpen = false
        modalBackdrop.visibility = View.GONE
        mainHandler.removeCallbacks(telemetryRunnable)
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
        mainHandler.removeCallbacks(telemetryRunnable)
        GameRecorderService.onStateChanged = null
        ioExecutor.shutdownNow()
    }

    private fun saveOverlayState() {
        statePrefs.edit()
            .putString("active_shader", activeShaderFile)
            .putStringSet("active_resourcepacks", activeResourcePacks.toSet())
            .apply()
    }

    private fun updateShaderPill() {
        val on = activeShaderFile.isNotBlank()
        shaderStatusDot.background = circleDrawable(if (on) colEmerald else colSubtle)
        shaderStatusText.text = if (on) "Shaders ON" else "Shaders OFF"
        shaderStatusText.setTextColor(if (on) colEmeraldLight else colMuted)
        shaderStatusPill.background = boxDrawable(
            if (on) colEmeraldBg else colInputBg,
            if (on) colEmerald else Color.parseColor("#2F3C4A"),
            16f
        )
    }

    private fun updateFpsPill() {
        fpsPill.visibility = if (showFpsCounter) View.VISIBLE else View.GONE
        if (!showFpsCounter) return
        val fps = runCatching { NativeBridge.nativeGetFps() }.getOrDefault(0)
        if (fps <= 0) {
            fpsPill.text = "-- FPS"
            fpsPill.setTextColor(colMuted)
            fpsPill.background = boxDrawable(Color.argb(220, 14, 19, 25), Color.parseColor("#2F3C4A"), 18f)
        } else {
            fpsPill.text = "$fps FPS"
            val fg = when {
                fps >= 50 -> colEmeraldLight
                fps >= 30 -> colStar
                else -> Color.parseColor("#F87171")
            }
            val border = when {
                fps >= 50 -> colEmerald
                fps >= 30 -> Color.parseColor("#B45309")
                else -> Color.parseColor("#DC2626")
            }
            fpsPill.setTextColor(fg)
            fpsPill.background = boxDrawable(Color.argb(220, 14, 19, 25), border, 18f)
        }
    }

    private fun updateTelemetry() {
        val fps = runCatching { NativeBridge.nativeGetFps() }.getOrDefault(0)
        val fpsStr = if (fps > 0) "$fps FPS" else "-- FPS"
        val rt = Runtime.getRuntime()
        val usedMb = (rt.totalMemory() - rt.freeMemory()) / (1024L * 1024L)
        val maxMb = rt.maxMemory() / (1024L * 1024L)
        telemetryText.text = String.format(Locale.US, "%s • RAM: %dM/%dM", fpsStr, usedMb, maxMb)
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
        for (t in Tab.values()) {
            val active = (t == tab)
            sidebarRows[t]?.background = if (active) {
                boxDrawable(colEmeraldBg, Color.TRANSPARENT, 8f)
            } else null
            sidebarBars[t]?.visibility = if (active) View.VISIBLE else View.INVISIBLE
            sidebarIcons[t]?.setTextColor(if (active) colEmeraldLight else colMuted)
            sidebarLabels[t]?.setTextColor(if (active) Color.WHITE else colMuted)
        }
        renderCurrentTab()
    }

    private fun renderCurrentTab() {
        contentHost.removeAllViews()
        currentSearchHandler = null
        val detail = selectedDetail
        if (detail != null) {
            headerSearch.visibility = View.INVISIBLE
            contentHost.addView(buildDetailView(detail))
            return
        }
        val searchable = activeTab == Tab.SHADERS || activeTab == Tab.RESOURCE_PACKS || activeTab == Tab.WORLDS
        headerSearch.visibility = if (searchable) View.VISIBLE else View.INVISIBLE
        when (activeTab) {
            Tab.SHADERS -> contentHost.addView(buildCatalogTab("shader"))
            Tab.RESOURCE_PACKS -> contentHost.addView(buildCatalogTab("resourcepack"))
            Tab.WORLDS -> contentHost.addView(buildWorldsAndControlTab())
            Tab.SENSITIVITY -> contentHost.addView(buildSensitivityTab())
            Tab.RECORDER -> contentHost.addView(buildRecorderTab())
            Tab.MODS -> contentHost.addView(buildModsTab())
        }
    }

    // =========================================================================
    // TAB 1 & 2: SHADERS & RESOURCE PACKS (Dark Bento Installed + 3-Col Modrinth)
    // =========================================================================

    private fun buildCatalogTab(projectType: String): View {
        val scroll = ScrollView(activity).apply { isVerticalScrollBarEnabled = false }
        val inner = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        scroll.addView(inner)

        val isShader = projectType == "shader"
        headerSearch.hint = if (isShader) "⌕ Search shaders..." else "⌕ Search resource packs..."

        val localDir = File(gameDir, if (isShader) "shaderpacks" else "resourcepacks").apply { mkdirs() }
        val installedHost = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        inner.addView(installedHost)

        fun renderInstalled() {
            installedHost.removeAllViews()
            val files = localDir.listFiles()?.filter { (it.isFile && it.name.endsWith(".zip", true)) || it.isDirectory }
                ?.sortedBy { it.name.lowercase(Locale.US) } ?: emptyList()

            val hdr = LinearLayout(activity).apply {
                orientation = LinearLayout.HORIZONTAL
                gravity = Gravity.CENTER_VERTICAL
                setPadding(0, 0, 0, px(7))
            }
            hdr.addView(TextView(activity).apply {
                text = "Installed"
                setTextColor(Color.WHITE)
                textSize = 13.5f
                typeface = Typeface.DEFAULT_BOLD
            })
            hdr.addView(View(activity), LinearLayout.LayoutParams(0, 1, 1f))
            hdr.addView(TextView(activity).apply {
                text = "(${files.size})"
                setTextColor(colSubtle)
                textSize = 11.5f
            })
            installedHost.addView(hdr)

            if (files.isEmpty()) {
                val emptyCard = TextView(activity).apply {
                    text = if (isShader) "No shaders installed yet. Pick one below from Browse Modrinth!"
                    else "No resource packs installed yet. Pick one below from Browse Modrinth!"
                    setTextColor(colMuted)
                    textSize = 11f
                    setPadding(px(12), px(12), px(12), px(12))
                    background = boxDrawable(colCard, colCardBorder, 12f)
                }
                installedHost.addView(emptyCard, LinearLayout.LayoutParams(
                    LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
                ).apply { bottomMargin = px(12) })
                return
            }

            val grid = GridLayout(activity).apply {
                columnCount = 2
                useDefaultMargins = false
            }
            for (f in files) {
                val isOn = if (isShader) activeShaderFile == f.name else activeResourcePacks.contains(f.name)
                val card = buildInstalledCard(
                    icon = if (isShader) "✦" else "⬡",
                    title = f.nameWithoutExtension,
                    subtitle = if (isOn) "Active • Live" else "Tap to apply",
                    isOn = isOn
                ) { nextState ->
                    if (isShader) {
                        if (nextState) {
                            activeShaderFile = f.name
                            NativeBridge.nativeOverlayAction("apply_shader", f.name, "")
                            Toast.makeText(activity, "Applying shader: ${f.nameWithoutExtension}", Toast.LENGTH_SHORT).show()
                        } else {
                            activeShaderFile = ""
                            NativeBridge.nativeOverlayAction("apply_shader", "", "")
                            Toast.makeText(activity, "Shaders turned OFF", Toast.LENGTH_SHORT).show()
                        }
                        saveOverlayState()
                        updateShaderPill()
                    } else {
                        if (nextState) {
                            activeResourcePacks.add(f.name)
                            NativeBridge.nativeOverlayAction("apply_resource_pack", f.name, "")
                            Toast.makeText(activity, "Applied resource pack: ${f.nameWithoutExtension}", Toast.LENGTH_SHORT).show()
                        } else {
                            activeResourcePacks.remove(f.name)
                            NativeBridge.nativeOverlayAction("disable_resource_pack", f.name, "")
                            Toast.makeText(activity, "Disabled: ${f.nameWithoutExtension}", Toast.LENGTH_SHORT).show()
                        }
                        saveOverlayState()
                    }
                    renderInstalled()
                }
                val lp = GridLayout.LayoutParams().apply {
                    width = 0
                    height = GridLayout.LayoutParams.WRAP_CONTENT
                    columnSpec = GridLayout.spec(GridLayout.UNDEFINED, 1f)
                    setMargins(px(3), px(2), px(3), px(6))
                }
                grid.addView(card, lp)
            }
            installedHost.addView(grid, LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { bottomMargin = px(10) })
        }

        renderInstalled()

        // Browse Modrinth section header
        val browseHdr = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, px(4), 0, px(8))
        }
        val mBadge = TextView(activity).apply {
            text = "◎"
            setTextColor(colEmeraldLight)
            textSize = 12f
            typeface = Typeface.DEFAULT_BOLD
            gravity = Gravity.CENTER
            background = circleDrawable(colEmeraldBadgeBg, colEmerald)
        }
        browseHdr.addView(mBadge, LinearLayout.LayoutParams(px(20), px(20)))
        browseHdr.addView(TextView(activity).apply {
            text = "Browse Modrinth"
            setTextColor(Color.WHITE)
            textSize = 13.5f
            typeface = Typeface.DEFAULT_BOLD
        }, LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply {
            leftMargin = px(7)
        })
        browseHdr.addView(View(activity), LinearLayout.LayoutParams(0, 1, 1f))
        browseHdr.addView(TextView(activity).apply {
            text = "MC $gameVersion"
            setTextColor(colSubtle)
            textSize = 10.5f
        })
        inner.addView(browseHdr)

        val gridHost = FrameLayout(activity)
        inner.addView(gridHost, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ))

        fun runSearch(query: String) {
            gridHost.removeAllViews()
            gridHost.addView(loadingBadge("Loading ${if (isShader) "shaders" else "resource packs"} from Modrinth…"))
            ioExecutor.execute {
                val result = runCatching { fetchModrinthCatalog(projectType, query, gameVersion) }
                mainHandler.post {
                    if (!modalOpen || selectedDetail != null) return@post
                    gridHost.removeAllViews()
                    result.onSuccess { items ->
                        if (items.isEmpty()) {
                            gridHost.addView(loadingBadge("No results for \"$query\". Try another search term."))
                        } else {
                            gridHost.addView(buildBentoCatalogGrid(items) { renderInstalled() })
                        }
                    }.onFailure { err ->
                        gridHost.addView(loadingBadge("Could not load catalog: ${err.message}"))
                    }
                }
            }
        }

        currentSearchHandler = { q -> runSearch(q) }
        runSearch(headerSearch.text.toString().trim())
        return scroll
    }

    private fun buildInstalledCard(
        icon: String,
        title: String,
        subtitle: String,
        isOn: Boolean,
        onToggle: (Boolean) -> Unit
    ): View {
        val card = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            background = boxDrawable(colCard, if (isOn) Color.parseColor("#1D4B3B") else colCardBorder, 12f)
            setPadding(px(10), px(9), px(10), px(9))
            setOnClickListener { onToggle(!isOn) }
        }

        val iconBox = TextView(activity).apply {
            text = icon
            setTextColor(if (isOn) colEmeraldLight else colMuted)
            textSize = 15f
            gravity = Gravity.CENTER
            background = boxDrawable(if (isOn) colEmeraldBadgeBg else colIconWell, if (isOn) colEmerald else colIconWellBorder, 8f)
        }
        card.addView(iconBox, LinearLayout.LayoutParams(px(34), px(34)))

        val textCol = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(px(10), 0, px(8), 0)
        }
        textCol.addView(TextView(activity).apply {
            text = title
            setTextColor(Color.WHITE)
            textSize = 11.5f
            typeface = Typeface.DEFAULT_BOLD
            maxLines = 1
            ellipsize = TextUtils.TruncateAt.END
        })
        textCol.addView(TextView(activity).apply {
            text = subtitle
            setTextColor(if (isOn) colEmeraldLight else colSubtle)
            textSize = 9.5f
            maxLines = 1
            ellipsize = TextUtils.TruncateAt.END
        })
        card.addView(textCol, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))

        card.addView(buildPillSwitch(isOn))
        return card
    }

    private fun buildPillSwitch(isOn: Boolean): View {
        val track = FrameLayout(activity).apply {
            background = boxDrawable(if (isOn) colEmerald else colSwitchOff, Color.TRANSPARENT, 12f)
        }
        val thumb = View(activity).apply {
            background = circleDrawable(Color.WHITE)
        }
        track.addView(thumb, FrameLayout.LayoutParams(px(16), px(16), if (isOn) (Gravity.END or Gravity.CENTER_VERTICAL) else (Gravity.START or Gravity.CENTER_VERTICAL)).apply {
            setMargins(px(3), 0, px(3), 0)
        })
        track.layoutParams = LinearLayout.LayoutParams(px(40), px(22))
        return track
    }

    // =========================================================================
    // TAB 3: WORLD CONTROL + WORLDS (Dark Bento)
    // =========================================================================

    private fun buildWorldsAndControlTab(): View {
        val scroll = ScrollView(activity).apply { isVerticalScrollBarEnabled = false }
        val root = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        scroll.addView(root)
        headerSearch.hint = "⌕ Search worlds & maps..."

        root.addView(sectionLabel("Live World Controls"))
        val ctrlCard = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            background = boxDrawable(colCard, colCardBorder, 12f)
            setPadding(px(12), px(9), px(12), px(9))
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
        ).apply { bottomMargin = px(12) })

        val worldsHdr = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, 0, 0, px(6))
        }
        val savesDir = File(gameDir, "saves").apply { mkdirs() }
        val localWorlds = savesDir.listFiles()?.filter { it.isDirectory && File(it, "level.dat").exists() }
            ?.sortedByDescending { it.lastModified() } ?: emptyList()

        worldsHdr.addView(TextView(activity).apply {
            text = "Your Worlds (${localWorlds.size})"
            setTextColor(Color.WHITE)
            textSize = 13f
            typeface = Typeface.DEFAULT_BOLD
        })
        worldsHdr.addView(View(activity), LinearLayout.LayoutParams(0, 1, 1f))
        val importBtn = emeraldButton("Import .zip World")
        importBtn.setOnClickListener { host.onRequestImportWorldZip() }
        worldsHdr.addView(importBtn)
        root.addView(worldsHdr)

        val localGridHost = FrameLayout(activity)
        root.addView(localGridHost, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = px(12) })

        root.addView(sectionLabel("Browse World Packs (MC $gameVersion)"))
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
                    author = if (hasMca) "Anvil Java World" else "Silk World",
                    summary = "Tap to inspect or open live without restarting.",
                    iconUrl = if (icon.exists()) "file://${icon.absolutePath}" else "",
                    coverUrl = if (icon.exists()) "file://${icon.absolutePath}" else "",
                    downloads = 0L,
                    projectType = "world_local",
                    localWorldFolder = dir.name,
                    fullDescription = "World folder: saves/${dir.name}\nAnvil .mca region support enabled."
                )
            }
            localGridHost.removeAllViews()
            if (filteredLocal.isEmpty()) {
                localGridHost.addView(loadingBadge("No matching local worlds yet. Tap 'Import .zip World' to add one."))
            } else {
                localGridHost.addView(buildBentoCatalogGrid(filteredLocal) {})
            }

            onlineGridHost.removeAllViews()
            onlineGridHost.addView(loadingBadge("Loading $gameVersion world packs…"))
            ioExecutor.execute {
                val result = runCatching { fetchModrinthCatalog("datapack", query, gameVersion) }
                mainHandler.post {
                    if (!modalOpen || selectedDetail != null) return@post
                    onlineGridHost.removeAllViews()
                    result.onSuccess { items ->
                        if (items.isEmpty()) {
                            onlineGridHost.addView(loadingBadge("No $gameVersion world packs matched \"$query\"."))
                        } else {
                            onlineGridHost.addView(buildBentoCatalogGrid(items) {})
                        }
                    }.onFailure { err ->
                        onlineGridHost.addView(loadingBadge("Could not load world packs: ${err.message}"))
                    }
                }
            }
        }

        currentSearchHandler = { q -> refreshWorlds(q) }
        refreshWorlds(headerSearch.text.toString().trim())
        return scroll
    }

    private fun controlRow(label: String, actions: List<Pair<String, String>>): View {
        val row = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(0, px(3), 0, px(3))
        }
        row.addView(TextView(activity).apply {
            text = label
            setTextColor(colMuted)
            textSize = 11f
            typeface = Typeface.DEFAULT_BOLD
        }, LinearLayout.LayoutParams(px(70), LinearLayout.LayoutParams.WRAP_CONTENT))

        val hScroll = HorizontalScrollView(activity).apply { isHorizontalScrollBarEnabled = false }
        val btnRow = LinearLayout(activity).apply { orientation = LinearLayout.HORIZONTAL }
        for ((text, cmd) in actions) {
            val btn = TextView(activity).apply {
                this.text = text
                setTextColor(Color.WHITE)
                textSize = 10.5f
                typeface = Typeface.DEFAULT_BOLD
                setPadding(px(10), px(5), px(10), px(5))
                background = boxDrawable(colInputBg, Color.parseColor("#2B3947"), 8f)
                setOnClickListener {
                    NativeBridge.nativeOverlayAction("world_command", cmd, "")
                    Toast.makeText(activity, "Ran /$cmd", Toast.LENGTH_SHORT).show()
                }
            }
            btnRow.addView(btn, LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { rightMargin = px(5) })
        }
        hScroll.addView(btnRow)
        row.addView(hScroll, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))
        return row
    }

    // =========================================================================
    // 3-COLUMN DARK BENTO CATALOG GRID + DIRECT INSTALL + FULL DETAIL VIEW
    // =========================================================================

    private fun buildBentoCatalogGrid(items: List<CatalogItem>, onInstalledChanged: () -> Unit): View {
        val grid = GridLayout(activity).apply {
            columnCount = 3
            useDefaultMargins = false
        }
        for (item in items) {
            val card = LinearLayout(activity).apply {
                orientation = LinearLayout.VERTICAL
                background = boxDrawable(colCard, colCardBorder, 12f)
                clipToOutline = true
                outlineProvider = roundedOutline(12f)
                setOnClickListener {
                    selectedDetail = item
                    renderCurrentTab()
                }
            }

            // Full-bleed cover thumbnail (top corners clipped by card outlineProvider)
            val thumb = ImageView(activity).apply {
                scaleType = ImageView.ScaleType.CENTER_CROP
                setBackgroundColor(colIconWell)
            }
            val thumbUrl = item.coverUrl.ifBlank { item.iconUrl }
            if (thumbUrl.isNotBlank()) loadBitmapInto(thumbUrl, thumb)
            card.addView(thumb, LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT, px(84)))

            val body = LinearLayout(activity).apply {
                orientation = LinearLayout.VERTICAL
                setPadding(px(9), px(8), px(9), px(9))
            }

            body.addView(TextView(activity).apply {
                text = item.title
                setTextColor(Color.WHITE)
                textSize = 11.5f
                typeface = Typeface.DEFAULT_BOLD
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
            })

            body.addView(TextView(activity).apply {
                text = if (item.downloads > 0) "By ${item.author} • ${formatCount(item.downloads)} downloads"
                else item.author
                setTextColor(colMuted)
                textSize = 9.5f
                maxLines = 1
                ellipsize = TextUtils.TruncateAt.END
                setPadding(0, px(2), 0, 0)
            })

            // Amber rating stars row
            body.addView(TextView(activity).apply {
                text = when {
                    item.projectType == "world_local" -> "Local Save"
                    item.downloads >= 10_000_000L -> "★★★★★"
                    item.downloads >= 1_000_000L -> "★★★★★"
                    item.downloads >= 100_000L -> "★★★★☆"
                    else -> "★★★★☆"
                }
                setTextColor(if (item.projectType == "world_local") colTealPillText else colStar)
                textSize = 10f
                setPadding(0, px(2), 0, px(6))
            })

            val installBtn = emeraldButton(
                when (item.projectType) {
                    "world_local" -> "Play World"
                    else -> "Install"
                }
            )
            installBtn.setOnClickListener {
                if (item.projectType == "world_local") {
                    NativeBridge.nativeOverlayAction("open_world", item.localWorldFolder, "")
                    closeModal()
                    return@setOnClickListener
                }
                downloadAndApply(item, installBtn, null) {
                    onInstalledChanged()
                }
            }
            body.addView(installBtn, LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.MATCH_PARENT, px(28)
            ))

            card.addView(body)

            val lp = GridLayout.LayoutParams().apply {
                width = 0
                height = GridLayout.LayoutParams.WRAP_CONTENT
                columnSpec = GridLayout.spec(GridLayout.UNDEFINED, 1f)
                setMargins(px(4), px(2), px(4), px(8))
            }
            grid.addView(card, lp)
        }
        return grid
    }

    private fun downloadAndApply(
        item: CatalogItem,
        btn: Button,
        progressCb: ((Int, String) -> Unit)?,
        onDone: () -> Unit
    ) {
        btn.isEnabled = false
        btn.text = "Downloading…"
        progressCb?.invoke(8, "Resolving release…")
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
                        btn.text = "Downloading $pct%"
                        progressCb?.invoke(pct, "Downloading… $pct%")
                    }
                }
                fileName
            }.onSuccess { fileName ->
                mainHandler.post {
                    btn.isEnabled = true
                    btn.text = "✓ Applied"
                    progressCb?.invoke(100, "Active now (no restart!)")
                    when (item.projectType) {
                        "shader" -> {
                            activeShaderFile = fileName
                            saveOverlayState()
                            updateShaderPill()
                            NativeBridge.nativeOverlayAction("apply_shader", fileName, "")
                            Toast.makeText(activity, "Shader applied: ${item.title}", Toast.LENGTH_SHORT).show()
                        }
                        "resourcepack" -> {
                            activeResourcePacks.add(fileName)
                            saveOverlayState()
                            NativeBridge.nativeOverlayAction("apply_resource_pack", fileName, "")
                            Toast.makeText(activity, "Resource pack applied: ${item.title}", Toast.LENGTH_SHORT).show()
                        }
                        else -> Toast.makeText(activity, "Downloaded world pack: $fileName", Toast.LENGTH_LONG).show()
                    }
                    onDone()
                }
            }.onFailure { err ->
                mainHandler.post {
                    btn.isEnabled = true
                    btn.text = "Retry"
                    progressCb?.invoke(-1, "Failed: ${err.message}")
                    Toast.makeText(activity, "Install failed: ${err.message}", Toast.LENGTH_LONG).show()
                }
            }
        }
    }

    private fun buildDetailView(item: CatalogItem): View {
        val scroll = ScrollView(activity).apply { isVerticalScrollBarEnabled = false }
        val root = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        scroll.addView(root)

        val backBtn = subtleButton("← Back")
        backBtn.setOnClickListener {
            selectedDetail = null
            renderCurrentTab()
        }
        root.addView(backBtn, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = px(8) })

        val top = LinearLayout(activity).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            background = boxDrawable(colCard, colCardBorder, 12f)
            setPadding(px(12), px(12), px(12), px(12))
        }
        val logo = ImageView(activity).apply {
            scaleType = ImageView.ScaleType.CENTER_CROP
            setBackgroundColor(colIconWell)
            clipToOutline = true
            outlineProvider = roundedOutline(10f)
        }
        if (item.iconUrl.isNotBlank()) loadBitmapInto(item.iconUrl, logo)
        top.addView(logo, LinearLayout.LayoutParams(px(56), px(56)))

        val infoCol = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(px(12), 0, px(12), 0)
        }
        infoCol.addView(TextView(activity).apply {
            text = item.title
            setTextColor(Color.WHITE)
            textSize = 15f
            typeface = Typeface.DEFAULT_BOLD
        })
        infoCol.addView(TextView(activity).apply {
            text = buildString {
                append("By ${item.author} • MC $gameVersion")
                if (item.downloads > 0) append(" • ${formatCount(item.downloads)} downloads")
            }
            setTextColor(colEmeraldLight)
            textSize = 11f
        })
        infoCol.addView(TextView(activity).apply {
            text = item.summary
            setTextColor(colMuted)
            textSize = 11f
            maxLines = 2
            ellipsize = TextUtils.TruncateAt.END
        })
        top.addView(infoCol, LinearLayout.LayoutParams(0, LinearLayout.LayoutParams.WRAP_CONTENT, 1f))

        val actionCol = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            gravity = Gravity.CENTER_HORIZONTAL
        }
        val actionBtn = emeraldButton(
            when (item.projectType) {
                "world_local" -> "Play World Live"
                else -> "Install & Apply"
            }
        )
        val statusTv = TextView(activity).apply {
            setTextColor(colEmeraldLight)
            textSize = 10f
            visibility = View.GONE
        }
        val progress = ProgressBar(activity, null, android.R.attr.progressBarStyleHorizontal).apply {
            max = 100
            visibility = View.GONE
        }
        actionCol.addView(actionBtn, LinearLayout.LayoutParams(px(126), px(32)))
        actionCol.addView(progress, LinearLayout.LayoutParams(px(126), px(8)).apply { topMargin = px(5) })
        actionCol.addView(statusTv)
        top.addView(actionCol)
        root.addView(top, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = px(10) })

        root.addView(sectionLabel("Screenshots"))
        val galleryScroll = HorizontalScrollView(activity).apply { isHorizontalScrollBarEnabled = false }
        val galleryRow = LinearLayout(activity).apply { orientation = LinearLayout.HORIZONTAL }
        galleryScroll.addView(galleryRow)
        root.addView(galleryScroll, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = px(10) })

        root.addView(sectionLabel("About"))
        val descTv = TextView(activity).apply {
            text = item.fullDescription.ifBlank { item.summary }
            setTextColor(Color.parseColor("#CBD5E1"))
            textSize = 11.5f
            background = boxDrawable(colCard, colCardBorder, 12f)
            setPadding(px(12), px(10), px(12), px(10))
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
                    setBackgroundColor(colIconWell)
                    clipToOutline = true
                    outlineProvider = roundedOutline(10f)
                }
                loadBitmapInto(u, iv)
                galleryRow.addView(iv, LinearLayout.LayoutParams(px(195), px(110)).apply {
                    rightMargin = px(8)
                })
            }
        }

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
            progress.visibility = View.VISIBLE
            statusTv.visibility = View.VISIBLE
            downloadAndApply(item, actionBtn, { pct, msg ->
                if (pct < 0) progress.visibility = View.GONE else progress.progress = pct
                statusTv.text = msg
            }) {}
        }
        return scroll
    }

    // =========================================================================
    // TAB 4: UNIVERSAL SENSITIVITY (Dark Bento)
    // =========================================================================

    private fun buildSensitivityTab(): View {
        val root = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        root.addView(sectionLabel("Universal Look Sensitivity (Touch + Mouse + Engine)"))

        val card = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            background = boxDrawable(colCard, colCardBorder, 12f)
            setPadding(px(14), px(14), px(14), px(14))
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
            val engineSens = (sens * 0.5f).coerceIn(0.05f, 3.0f)
            NativeBridge.nativeOverlayAction("set_sensitivity", String.format(Locale.US, "%.3f", engineSens), "")
        }

        val seek = SeekBar(activity).apply {
            max = 56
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
        ).apply { topMargin = px(12); bottomMargin = px(12) })

        val presetRow = LinearLayout(activity).apply { orientation = LinearLayout.HORIZONTAL }
        for (pVal in listOf(0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 2.5f)) {
            val btn = subtleButton("${(pVal * 100).toInt()}%")
            btn.setOnClickListener {
                seek.progress = (((pVal - 0.20f) / 0.05f).toInt()).coerceIn(0, 56)
                applySens(pVal)
            }
            presetRow.addView(btn, LinearLayout.LayoutParams(
                LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT
            ).apply { rightMargin = px(6) })
        }
        card.addView(presetRow)
        root.addView(card)
        return root
    }

    // =========================================================================
    // TAB 5: GAME RECORDER (Dark Bento)
    // =========================================================================

    private fun buildRecorderTab(): View {
        val root = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        root.addView(sectionLabel("Silk Game Recorder (MP4 → Movies/SilkLauncher)"))

        val card = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            background = boxDrawable(colCard, colCardBorder, 12f)
            setPadding(px(14), px(14), px(14), px(14))
        }

        val status = TextView(activity).apply {
            text = if (GameRecorderService.isRecording) "● Recording active — tap Stop to save MP4"
            else if (GameRecorderService.lastSavedPath.isNotBlank()) "Last recording: ${GameRecorderService.lastSavedPath}"
            else "Ready to record smooth gameplay directly to your gallery."
            setTextColor(if (GameRecorderService.isRecording) Color.parseColor("#FCA5A5") else colMuted)
            textSize = 12f
        }
        card.addView(status, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = px(10) })

        card.addView(CheckBox(activity).apply {
            text = "1080p Full HD (unchecked = 720p HD, higher FPS)"
            setTextColor(Color.WHITE)
            isChecked = rec1080p
            setOnCheckedChangeListener { _, c -> rec1080p = c }
        })
        card.addView(CheckBox(activity).apply {
            text = "60 FPS Smooth Capture (unchecked = 30 FPS)"
            setTextColor(Color.WHITE)
            isChecked = rec60fps
            setOnCheckedChangeListener { _, c -> rec60fps = c }
        })
        card.addView(CheckBox(activity).apply {
            text = "Record Microphone Audio"
            setTextColor(Color.WHITE)
            isChecked = recAudio
            setOnCheckedChangeListener { _, c -> recAudio = c }
        })

        val btn = if (GameRecorderService.isRecording) {
            subtleButton("■ Stop & Save Recording").apply {
                background = boxDrawable(Color.parseColor("#DC2626"), Color.parseColor("#F87171"), 8f)
            }
        } else {
            emeraldButton("● Start Recording")
        }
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
            LinearLayout.LayoutParams.WRAP_CONTENT, px(34)
        ).apply { topMargin = px(12) })

        root.addView(card)
        return root
    }

    // =========================================================================
    // TAB 6: INSTALLED & BUILT-IN QOL MODS (Dark Bento Toggle Cards)
    // =========================================================================

    private fun buildModsTab(): View {
        val scroll = ScrollView(activity).apply { isVerticalScrollBarEnabled = false }
        val root = LinearLayout(activity).apply { orientation = LinearLayout.VERTICAL }
        scroll.addView(root)

        root.addView(sectionLabel("Built-in Silk QoL Mods (Instant Live Toggle)"))
        val qolGridHost = FrameLayout(activity)
        root.addView(qolGridHost, LinearLayout.LayoutParams(
            LinearLayout.LayoutParams.MATCH_PARENT, LinearLayout.LayoutParams.WRAP_CONTENT
        ).apply { bottomMargin = px(12) })

        val qolSpecs = listOf(
            Triple("show_fps", "FPS Counter Overlay", true),
            Triple("fullbright", "Fullbright (Gamma 1000%)", false),
            Triple("lods", "Distant Horizon LODs", true),
            Triple("zoom_reach", "Ultra Spyglass Zoom Cone", false),
            Triple("lod_overlay", "LOD & Perf Telemetry", true),
            Triple("entity_shadows", "Entity Ground Shadows", true),
            Triple("clouds", "3D Fancy Clouds", true),
            Triple("auto_jump", "Auto-Jump", false),
            Triple("vignette", "Cinematic Vignette", true),
            Triple("vsync", "VSync Frame Pacing", true)
        )

        fun renderQolGrid() {
            qolGridHost.removeAllViews()
            val grid = GridLayout(activity).apply {
                columnCount = 2
                useDefaultMargins = false
            }
            for ((key, title, defVal) in qolSpecs) {
                val on = qolPrefs.getBoolean(key, defVal)
                val card = buildInstalledCard("⚡", title, if (on) "Enabled" else "Disabled", on) { next ->
                    qolPrefs.edit().putBoolean(key, next).apply()
                    if (key == "show_fps") {
                        showFpsCounter = next
                        mainHandler.removeCallbacks(fpsRunnable)
                        updateFpsPill()
                        if (next && triggerContainer.isAttachedToWindow) mainHandler.post(fpsRunnable)
                    } else {
                        NativeBridge.nativeOverlayAction("qol_toggle", key, if (next) "1" else "0")
                    }
                    renderQolGrid()
                }
                val lp = GridLayout.LayoutParams().apply {
                    width = 0
                    height = GridLayout.LayoutParams.WRAP_CONTENT
                    columnSpec = GridLayout.spec(GridLayout.UNDEFINED, 1f)
                    setMargins(px(3), px(2), px(3), px(6))
                }
                grid.addView(card, lp)
            }
            qolGridHost.addView(grid)
        }
        renderQolGrid()

        val modsDir = File(gameDir, "mods").apply { mkdirs() }
        val modFiles = modsDir.listFiles()?.filter { it.isFile || it.isDirectory }
            ?.sortedBy { it.name.lowercase(Locale.US) } ?: emptyList()

        root.addView(sectionLabel("Installed Mods (${modFiles.size}) — MC $gameVersion"))
        val modsCard = LinearLayout(activity).apply {
            orientation = LinearLayout.VERTICAL
            background = boxDrawable(colCard, colCardBorder, 12f)
            setPadding(px(12), px(10), px(12), px(10))
        }
        if (modFiles.isEmpty()) {
            modsCard.addView(loadingBadge("No external mods installed in mods/ yet. Built-in Silk QoL Mods above are ready!"))
        } else {
            for (mf in modFiles) {
                val kb = (mf.length() / 1024L).coerceAtLeast(1L)
                modsCard.addView(TextView(activity).apply {
                    text = "⚡ ${mf.name}  (${kb} KB)"
                    setTextColor(Color.WHITE)
                    textSize = 11.5f
                    setPadding(0, px(4), 0, px(4))
                })
            }
        }
        root.addView(modsCard)
        return scroll
    }

    // =========================================================================
    // MODRINTH API v2 (Version-first with graceful fallback for shader packs)
    // =========================================================================

    private fun fetchModrinthCatalog(projectType: String, query: String, version: String): List<CatalogItem> {
        val strictFacets = """[["project_type:$projectType"],["versions:$version"]]"""
        val encStrict = URLEncoder.encode(strictFacets, "UTF-8")
        val encQuery = URLEncoder.encode(query, "UTF-8")
        val strictJson = JSONObject(httpGet("https://api.modrinth.com/v2/search?limit=24&index=downloads&query=$encQuery&facets=$encStrict"))
        val hits = strictJson.optJSONArray("hits") ?: JSONArray()
        val out = ArrayList<CatalogItem>(hits.length())
        val seenIds = HashSet<String>()
        fun appendHits(arr: JSONArray) {
            for (i in 0 until arr.length()) {
                val h = arr.optJSONObject(i) ?: continue
                val pid = h.optString("project_id", "")
                if (pid.isBlank() || !seenIds.add(pid)) continue
                val gallery = h.optJSONArray("gallery")
                val firstShot = if (gallery != null && gallery.length() > 0) gallery.optString(0, "") else ""
                val icon = h.optString("icon_url", "")
                val featured = h.optString("featured_gallery", "")
                out.add(
                    CatalogItem(
                        id = pid,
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
        }
        appendHits(hits)
        // Many shader packs (and some packs) lag behind new minor MC tags (26.3/26.4) on Modrinth yet run natively.
        if (projectType == "shader" || out.isEmpty()) {
            if (out.size < 6) {
                val broadFacets = URLEncoder.encode("""[["project_type:$projectType"]]""", "UTF-8")
                val broadJson = JSONObject(httpGet("https://api.modrinth.com/v2/search?limit=24&index=downloads&query=$encQuery&facets=$broadFacets"))
                appendHits(broadJson.optJSONArray("hits") ?: JSONArray())
            }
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
        var arr = JSONArray(httpGet("https://api.modrinth.com/v2/project/$projectId/version?game_versions=$encVer"))
        if (arr.length() == 0) {
            // Fall back to latest release when pack hasn't tagged this exact MC minor version yet.
            arr = JSONArray(httpGet("https://api.modrinth.com/v2/project/$projectId/version"))
        }
        if (arr.length() == 0) throw IllegalStateException("No downloadable release available for this item")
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
        return f.getString("url") to f.getString("filename")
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
            setRequestProperty("User-Agent", "SilkLauncher/1.8.1 (Android)")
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
            setRequestProperty("User-Agent", "SilkLauncher/1.8.1 (Android)")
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
                        setRequestProperty("User-Agent", "SilkLauncher/1.8.1 (Android)")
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

    // ---- Dark Bento UI Helpers ----

    private fun px(v: Int): Int = (v * dp).toInt()

    private fun sectionLabel(text: String): TextView = TextView(activity).apply {
        this.text = text
        setTextColor(Color.WHITE)
        textSize = 13f
        typeface = Typeface.DEFAULT_BOLD
        setPadding(0, px(2), 0, px(6))
    }

    private fun loadingBadge(text: String): TextView = TextView(activity).apply {
        this.text = text
        setTextColor(colMuted)
        textSize = 11.5f
        setPadding(px(10), px(12), px(10), px(12))
    }

    private fun emeraldButton(label: String): Button = Button(activity).apply {
        text = label
        isAllCaps = false
        setTextColor(colBtnDarkText)
        textSize = 11.5f
        typeface = Typeface.DEFAULT_BOLD
        minHeight = 0
        minimumHeight = 0
        minWidth = 0
        minimumWidth = 0
        setPadding(px(12), px(4), px(12), px(4))
        background = boxDrawable(colEmeraldBright, Color.parseColor("#16A34A"), 8f)
    }

    private fun subtleButton(label: String): Button = Button(activity).apply {
        text = label
        isAllCaps = false
        setTextColor(Color.WHITE)
        textSize = 11f
        typeface = Typeface.DEFAULT_BOLD
        minHeight = 0
        minimumHeight = 0
        minWidth = 0
        minimumWidth = 0
        setPadding(px(11), px(6), px(11), px(6))
        background = boxDrawable(colInputBg, Color.parseColor("#2F3C4A"), 8f)
    }

    private fun boxDrawable(fill: Int, stroke: Int, radiusDp: Float): GradientDrawable = GradientDrawable().apply {
        shape = GradientDrawable.RECTANGLE
        cornerRadius = radiusDp * dp
        setColor(fill)
        if (stroke != Color.TRANSPARENT) {
            setStroke((1 * dp).toInt().coerceAtLeast(1), stroke)
        }
    }

    private fun circleDrawable(fill: Int, stroke: Int = Color.TRANSPARENT): GradientDrawable = GradientDrawable().apply {
        shape = GradientDrawable.OVAL
        setColor(fill)
        if (stroke != Color.TRANSPARENT) {
            setStroke((1 * dp).toInt().coerceAtLeast(1), stroke)
        }
    }

    private fun roundedOutline(radiusDp: Float): ViewOutlineProvider = object : ViewOutlineProvider() {
        override fun getOutline(view: View, outline: Outline) {
            outline.setRoundRect(0, 0, view.width, view.height, radiusDp * dp)
        }
    }

    private fun formatCount(n: Long): String = when {
        n >= 1_000_000L -> String.format(Locale.US, "%.1fM", n / 1_000_000.0)
        n >= 1_000L -> String.format(Locale.US, "%.1fK", n / 1_000.0)
        else -> n.toString()
    }
}

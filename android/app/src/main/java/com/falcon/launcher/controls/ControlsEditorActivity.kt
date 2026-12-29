package com.falcon.launcher.controls

import android.content.Context
import android.content.Intent
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.view.Gravity
import android.view.MotionEvent
import android.view.View
import android.view.WindowManager
import android.widget.ArrayAdapter
import android.widget.CheckBox
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.Spinner
import android.widget.TextView
import android.widget.Toast
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import com.falcon.launcher.AndroidSettings
import com.falcon.launcher.GlfwKeys
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.roundToInt

/**
 * Full 1:1 MJLauncher / MojoLauncher Visual Touch Controls Studio:
 *  - Drag to move, corner handle to resize, optional grid snap
 *  - Add / Edit / Duplicate / Delete standard Buttons, collapsible Drawers (+ sub-buttons), and Joysticks
 *  - Up to 4 simultaneous keycodes per button + all SpecialKeycodes (-1..-10)
 *  - Custom bgColor, strokeColor, strokeWidth, cornerRadius, opacity, toggle/passThru/swipeable/hideable/visibility
 *  - Load / Save / Save As / Set Default / Delete / Reset / Universal JSON Import / Export
 */
class ControlsEditorActivity : AppCompatActivity() {

    companion object {
        const val EXTRA_LAYOUT_FILE = "layout_file"
    }

    private lateinit var canvasView: EditorCanvasView
    private var currentFileName: String = ControlLayoutManager.DEFAULT_FILE
    private var currentLayout: MojoControlLayout = ControlLayoutManager.builtinDefaultMojoLayout()
    private var settings: AndroidSettings = AndroidSettings()
    private var gridSnap = true
    private var previewInGame = true

    private sealed class Selection {
        data class Btn(val index: Int) : Selection()
        data class Drawer(val index: Int) : Selection()
        data class Joy(val index: Int) : Selection()
    }

    private var selected: Selection? = null

    private val importPicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        runCatching {
            val raw = contentResolver.openInputStream(uri)?.bufferedReader()?.use { it.readText() }
                ?: throw IllegalArgumentException("Could not read file")
            val guessedName = uri.lastPathSegment?.substringAfterLast('/')?.substringBeforeLast('.') ?: "Imported"
            val (fileName, res) = ControlLayoutManager.importFromJson(this, raw, guessedName, activate = true)
            currentFileName = fileName
            currentLayout = res.layout
            selected = null
            canvasView.invalidate()
            Toast.makeText(
                this,
                "Imported ${res.detectedFormat}: ${res.layout.buttons.size} buttons, ${res.layout.drawers.size} drawers, ${res.layout.joysticks.size} joysticks",
                Toast.LENGTH_LONG
            ).show()
        }.onFailure { err ->
            Toast.makeText(this, "Import failed: ${err.message}", Toast.LENGTH_LONG).show()
        }
    }

    private val exportPicker = registerForActivityResult(ActivityResultContracts.CreateDocument("application/json")) { uri: Uri? ->
        if (uri == null) return@registerForActivityResult
        runCatching {
            contentResolver.openOutputStream(uri)?.bufferedWriter()?.use {
                it.write(currentLayout.toMojoJson().toString(2))
            }
            Toast.makeText(this, "Exported MJLauncher v8 JSON!", Toast.LENGTH_SHORT).show()
        }.onFailure { err ->
            Toast.makeText(this, "Export failed: ${err.message}", Toast.LENGTH_LONG).show()
        }
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        applyImmersiveMode()

        settings = AndroidSettings.load(this)
        currentFileName = intent.getStringExtra(EXTRA_LAYOUT_FILE)?.takeIf { it.isNotBlank() }
            ?: ControlLayoutManager.activeFileName(this)
        currentLayout = ControlLayoutManager.loadLayout(this, currentFileName)

        val root = FrameLayout(this).apply {
            setBackgroundColor(Color.parseColor("#0D101B"))
        }

        canvasView = EditorCanvasView(this)
        root.addView(canvasView, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))

        // Top-center floating glass Editor Pill (MJLauncher style)
        val dp = resources.displayMetrics.density
        val bar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding((10 * dp).toInt(), (6 * dp).toInt(), (10 * dp).toInt(), (6 * dp).toInt())
            background = android.graphics.drawable.GradientDrawable().apply {
                setColor(Color.argb(215, 16, 20, 32))
                setStroke((1 * dp).toInt(), Color.argb(110, 255, 224, 160))
                cornerRadius = 22 * dp
            }
        }

        fun pillBtn(label: String, accent: Boolean = false, onClick: () -> Unit): TextView = TextView(this).apply {
            text = label
            textSize = 12f
            typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
            setTextColor(if (accent) Color.parseColor("#1A1208") else Color.WHITE)
            setPadding((10 * dp).toInt(), (6 * dp).toInt(), (10 * dp).toInt(), (6 * dp).toInt())
            background = android.graphics.drawable.GradientDrawable().apply {
                setColor(if (accent) Color.parseColor("#F0B85A") else Color.argb(80, 255, 255, 255))
                cornerRadius = 14 * dp
            }
            val lp = LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT)
            lp.marginEnd = (6 * dp).toInt()
            layoutParams = lp
            setOnClickListener { onClick() }
        }

        bar.addView(pillBtn("MENU") { showEditorMainMenu() })
        bar.addView(pillBtn("+ ADD") { showAddControlMenu() })
        bar.addView(pillBtn("EDIT") { openInspectorForSelection() })
        bar.addView(pillBtn("IMPORT") { importPicker.launch(arrayOf("application/json", "text/*", "*/*")) })
        bar.addView(pillBtn("SAVE", accent = true) {
            ControlLayoutManager.saveLayout(this, currentFileName, currentLayout)
            ControlLayoutManager.setActive(this, currentFileName)
            Toast.makeText(this, "Saved '${currentLayout.name}'", Toast.LENGTH_SHORT).show()
            finish()
        })

        val barLp = FrameLayout.LayoutParams(FrameLayout.LayoutParams.WRAP_CONTENT, FrameLayout.LayoutParams.WRAP_CONTENT).apply {
            gravity = Gravity.TOP or Gravity.CENTER_HORIZONTAL
            topMargin = (10 * dp).toInt()
        }
        root.addView(bar, barLp)
        setContentView(root)
    }

    private fun applyImmersiveMode() {
        WindowCompat.setDecorFitsSystemWindows(window, false)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            window.attributes.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
        }
        WindowInsetsControllerCompat(window, window.decorView).apply {
            hide(WindowInsetsCompat.Type.systemBars())
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }
    }

    // ---- Editor Menus ---------------------------------------------------------------------------------------------------------------------------------

    private fun showEditorMainMenu() {
        val items = arrayOf(
            "Add Button / Drawer / Joystick",
            "Edit Selected Control",
            "Load Layout (${currentLayout.name})",
            "Save Layout",
            "Save As New Layout…",
            "Set as Active Default",
            "Import JSON (MJLauncher / Pojav / Zalith / FCL / HMCL-PE)",
            "Export as MJLauncher v8 JSON",
            "Grid Snap: ${if (gridSnap) "ON" else "OFF"}",
            "Preview Mode: ${if (previewInGame) "In-Game" else "Menu / Inventory"}",
            "Reset to Default MJLauncher Layout",
            "Exit Without Saving"
        )
        AlertDialog.Builder(this)
            .setTitle("Silk Controls Studio — ${currentLayout.name}")
            .setItems(items) { _, which ->
                when (which) {
                    0 -> showAddControlMenu()
                    1 -> openInspectorForSelection()
                    2 -> showLoadLayoutDialog()
                    3 -> {
                        ControlLayoutManager.saveLayout(this, currentFileName, currentLayout)
                        Toast.makeText(this, "Saved '${currentLayout.name}'", Toast.LENGTH_SHORT).show()
                    }
                    4 -> showSaveAsDialog()
                    5 -> {
                        ControlLayoutManager.saveLayout(this, currentFileName, currentLayout)
                        ControlLayoutManager.setActive(this, currentFileName)
                        Toast.makeText(this, "'${currentLayout.name}' set as active layout", Toast.LENGTH_SHORT).show()
                    }
                    6 -> importPicker.launch(arrayOf("application/json", "text/*", "*/*"))
                    7 -> exportPicker.launch(ControlLayoutManager.sanitizeFileName(currentLayout.name))
                    8 -> { gridSnap = !gridSnap; canvasView.invalidate() }
                    9 -> { previewInGame = !previewInGame; canvasView.invalidate() }
                    10 -> {
                        currentLayout = ControlLayoutManager.builtinDefaultMojoLayout()
                        selected = null
                        canvasView.invalidate()
                    }
                    11 -> finish()
                }
            }
            .show()
    }

    private fun showAddControlMenu() {
        val opts = arrayOf(
            "Add Standard Button (up to 4 keys)",
            "Add Collapsible Drawer (MJLauncher)",
            "Add 8-Way Thumbstick Joystick",
            "Add Full D-Pad Cluster (WASD + Sneak)"
        )
        AlertDialog.Builder(this)
            .setTitle("Add Control")
            .setItems(opts) { _, which ->
                when (which) {
                    0 -> {
                        val b = MojoControlButton(name = "KEY", keycodes = listOf(GlfwKeys.KEY_F, 0, 0, 0), xFrac = 0.5f, yFrac = 0.5f)
                        currentLayout = currentLayout.copy(buttons = currentLayout.buttons + b)
                        selected = Selection.Btn(currentLayout.buttons.lastIndex)
                        canvasView.invalidate()
                        openInspectorForSelection()
                    }
                    1 -> {
                        val drw = MojoControlDrawer(
                            properties = MojoControlButton(name = "DRAWER", keycodes = listOf(0, 0, 0, 0), xFrac = 0.5f, yFrac = 0.45f, widthDp = 64f, heightDp = 36f),
                            buttonProperties = listOf(
                                MojoControlButton(name = "F5", keycodes = listOf(GlfwKeys.KEY_F5, 0, 0, 0), widthDp = 56f, heightDp = 34f),
                                MojoControlButton(name = "F3", keycodes = listOf(GlfwKeys.KEY_F3, 0, 0, 0), widthDp = 56f, heightDp = 34f)
                            ),
                            orientation = DrawerOrientation.DOWN
                        )
                        currentLayout = currentLayout.copy(drawers = currentLayout.drawers + drw)
                        selected = Selection.Drawer(currentLayout.drawers.lastIndex)
                        canvasView.invalidate()
                        openInspectorForSelection()
                    }
                    2 -> {
                        val joy = MojoControlJoystick(name = "MOVE", xFrac = 0.16f, yFrac = 0.72f, sizeDp = 152f)
                        currentLayout = currentLayout.copy(joysticks = currentLayout.joysticks + joy)
                        selected = Selection.Joy(currentLayout.joysticks.lastIndex)
                        canvasView.invalidate()
                    }
                    3 -> {
                        val dpad = ControlFormatImporter.createDpadButtons(0.15f, 0.70f, 54f, "dpad_${System.currentTimeMillis() % 1000}")
                        currentLayout = currentLayout.copy(buttons = currentLayout.buttons + dpad)
                        canvasView.invalidate()
                    }
                }
            }
            .show()
    }

    private fun showLoadLayoutDialog() {
        val list = ControlLayoutManager.listLayouts(this)
        val labels = list.map { "${it.name}${if (it.active) " (Active)" else ""} — ${it.buttonCount}B/${it.drawerCount}D/${it.joystickCount}J" }.toTypedArray()
        AlertDialog.Builder(this)
            .setTitle("Load Control Layout")
            .setItems(labels) { _, i ->
                currentFileName = list[i].fileName
                currentLayout = ControlLayoutManager.loadLayout(this, currentFileName)
                selected = null
                canvasView.invalidate()
            }
            .show()
    }

    private fun showSaveAsDialog() {
        val input = EditText(this).apply {
            hint = "Layout name (e.g. Bedwars 4-Finger)"
            setText(currentLayout.name)
        }
        AlertDialog.Builder(this)
            .setTitle("Save Layout As")
            .setView(input)
            .setPositiveButton("Save") { _, _ ->
                val title = input.text.toString().trim().ifEmpty { "Custom Layout" }
                val file = ControlLayoutManager.sanitizeFileName(title.lowercase().replace(' ', '_'))
                currentLayout = currentLayout.copy(name = title)
                currentFileName = ControlLayoutManager.saveLayout(this, file, currentLayout)
                ControlLayoutManager.setActive(this, currentFileName)
                Toast.makeText(this, "Saved & activated '$title'", Toast.LENGTH_SHORT).show()
            }
            .setNegativeButton("Cancel", null)
            .show()
    }

    // ---- Property Inspector (Buttons, Drawers, Joysticks) ---------------------------------------------------------------------------------------------

    private fun openInspectorForSelection() {
        when (val s = selected) {
            null -> Toast.makeText(this, "Tap any button, drawer, or joystick first", Toast.LENGTH_SHORT).show()
            is Selection.Btn -> if (s.index in currentLayout.buttons.indices) showButtonInspector(s.index)
            is Selection.Drawer -> if (s.index in currentLayout.drawers.indices) showDrawerInspector(s.index)
            is Selection.Joy -> if (s.index in currentLayout.joysticks.indices) showJoystickInspector(s.index)
        }
    }

    private fun allKeyOptions(): List<Pair<Int, String>> {
        val list = mutableListOf<Pair<Int, String>>()
        SpecialKeycodes.allOptions.forEach { list.add(it.code to it.name) }
        GlfwKeys.bindableKeys.forEach { list.add(it.code to it.name) }
        return list
    }

    private fun showButtonInspector(index: Int) {
        val btn = currentLayout.buttons[index]
        val dp = resources.displayMetrics.density
        val keyOpts = allKeyOptions()
        val keyLabels = keyOpts.map { it.second }

        val form = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding((18 * dp).toInt(), (10 * dp).toInt(), (18 * dp).toInt(), (10 * dp).toInt())
        }
        fun label(t: String) = TextView(this).apply { text = t; textSize = 12f; setPadding(0, (8 * dp).toInt(), 0, (2 * dp).toInt()) }

        val nameInput = EditText(this).apply { setText(btn.name); hint = "Button Label" }
        form.addView(label("Label"))
        form.addView(nameInput)

        // Up to 4 simultaneous keycodes (MJLauncher 1:1)
        val padded = btn.paddedKeycodes()
        val keySpinners = Array(4) { slot ->
            form.addView(label(if (slot == 0) "Primary Keycode / Action" else "Simultaneous Keycode #${slot + 1} (Optional)"))
            Spinner(this).apply {
                adapter = ArrayAdapter(this@ControlsEditorActivity, android.R.layout.simple_spinner_dropdown_item, keyLabels)
                val idx = keyOpts.indexOfFirst { it.first == padded[slot] }.coerceAtLeast(0)
                setSelection(idx)
                form.addView(this)
            }
        }

        val widthSeek = SeekBar(this).apply { max = 156; progress = (btn.widthDp - 24f).roundToInt().coerceIn(0, 156) }
        val heightSeek = SeekBar(this).apply { max = 160; progress = (btn.heightDp - 20f).roundToInt().coerceIn(0, 160) }
        val opacitySeek = SeekBar(this).apply { max = 95; progress = ((btn.opacity * 100f) - 5f).roundToInt().coerceIn(0, 95) }
        val radiusSeek = SeekBar(this).apply { max = 60; progress = btn.cornerRadiusDp.roundToInt().coerceIn(0, 60) }

        form.addView(label("Width (${btn.widthDp.roundToInt()} dp)"))
        form.addView(widthSeek)
        form.addView(label("Height (${btn.heightDp.roundToInt()} dp)"))
        form.addView(heightSeek)
        form.addView(label("Opacity (${(btn.opacity * 100).roundToInt()}%)"))
        form.addView(opacitySeek)
        form.addView(label("Corner Radius (${btn.cornerRadiusDp.roundToInt()} dp)"))
        form.addView(radiusSeek)

        val colorPresets = listOf(
            "Smoked Glass" to Color.argb(128, 18, 22, 34),
            "Warm Amber" to Color.argb(150, 232, 168, 72),
            "Crimson PvP" to Color.argb(150, 200, 64, 88),
            "Indigo Glow" to Color.argb(145, 76, 98, 210),
            "Emerald" to Color.argb(145, 48, 168, 112),
            "Transparent" to Color.argb(30, 0, 0, 0)
        )
        form.addView(label("Background Color"))
        val colorSpinner = Spinner(this).apply {
            adapter = ArrayAdapter(this@ControlsEditorActivity, android.R.layout.simple_spinner_dropdown_item, colorPresets.map { it.first })
            val idx = colorPresets.indexOfFirst { it.second == btn.bgColor }.coerceAtLeast(0)
            setSelection(idx)
            form.addView(this)
        }

        val toggleBox = CheckBox(this).apply { text = "Toggleable (latch on/off)"; isChecked = btn.isToggle }
        val passBox = CheckBox(this).apply { text = "Pass-through camera drag while held"; isChecked = btn.passThruEnabled }
        val swipeBox = CheckBox(this).apply { text = "Swipeable (slide finger across buttons)"; isChecked = btn.isSwipeable }
        val hideBox = CheckBox(this).apply { text = "Hideable by GUI toggle"; isChecked = btn.isHideable }
        val inGameBox = CheckBox(this).apply { text = "Display In-Game"; isChecked = btn.displayInGame }
        val inMenuBox = CheckBox(this).apply { text = "Display In Menus / Inventory"; isChecked = btn.displayInMenu }
        listOf(toggleBox, passBox, swipeBox, hideBox, inGameBox, inMenuBox).forEach { form.addView(it) }

        val scroll = ScrollView(this).apply { addView(form) }

        AlertDialog.Builder(this)
            .setTitle("Edit Button: ${btn.name}")
            .setView(scroll)
            .setPositiveButton("Apply") { _, _ ->
                val updated = btn.copy(
                    name = nameInput.text.toString().trim().ifEmpty { "KEY" },
                    keycodes = keySpinners.map { keyOpts[it.selectedItemPosition].first },
                    widthDp = (widthSeek.progress + 24).toFloat(),
                    heightDp = (heightSeek.progress + 20).toFloat(),
                    opacity = (opacitySeek.progress + 5) / 100f,
                    cornerRadiusDp = radiusSeek.progress.toFloat(),
                    bgColor = colorPresets[colorSpinner.selectedItemPosition].second,
                    isToggle = toggleBox.isChecked,
                    passThruEnabled = passBox.isChecked,
                    isSwipeable = swipeBox.isChecked,
                    isHideable = hideBox.isChecked,
                    displayInGame = inGameBox.isChecked,
                    displayInMenu = inMenuBox.isChecked
                )
                val next = currentLayout.buttons.toMutableList().also { it[index] = updated }
                currentLayout = currentLayout.copy(buttons = next)
                canvasView.invalidate()
            }
            .setNeutralButton("Duplicate") { _, _ ->
                val copy = btn.copy(id = "btn_${System.nanoTime()}", dynamicX = "", dynamicY = "", xFrac = (btn.xFrac + 0.06f).coerceAtMost(0.94f))
                currentLayout = currentLayout.copy(buttons = currentLayout.buttons + copy)
                selected = Selection.Btn(currentLayout.buttons.lastIndex)
                canvasView.invalidate()
            }
            .setNegativeButton("Delete") { _, _ ->
                val next = currentLayout.buttons.toMutableList().also { it.removeAt(index) }
                currentLayout = currentLayout.copy(buttons = next)
                selected = null
                canvasView.invalidate()
            }
            .show()
    }

    private fun showDrawerInspector(index: Int) {
        val drw = currentLayout.drawers[index]
        val dp = resources.displayMetrics.density
        val form = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding((18 * dp).toInt(), (10 * dp).toInt(), (18 * dp).toInt(), (10 * dp).toInt())
        }
        val nameInput = EditText(this).apply { setText(drw.properties.name); hint = "Drawer Label" }
        val orientSpinner = Spinner(this).apply {
            adapter = ArrayAdapter(this@ControlsEditorActivity, android.R.layout.simple_spinner_dropdown_item, DrawerOrientation.entries.map { it.displayName })
            setSelection(DrawerOrientation.entries.indexOf(drw.orientation).coerceAtLeast(0))
        }
        val subInfo = TextView(this).apply {
            text = "Sub-buttons (${drw.buttonProperties.size}): " + drw.buttonProperties.joinToString(", ") { it.name }
            setPadding(0, (10 * dp).toInt(), 0, (6 * dp).toInt())
        }
        form.addView(nameInput)
        form.addView(orientSpinner)
        form.addView(subInfo)

        AlertDialog.Builder(this)
            .setTitle("Edit Drawer: ${drw.properties.name}")
            .setView(form)
            .setPositiveButton("Apply") { _, _ ->
                val updated = drw.copy(
                    properties = drw.properties.copy(name = nameInput.text.toString().trim().ifEmpty { "TOOLS" }),
                    orientation = DrawerOrientation.entries[orientSpinner.selectedItemPosition]
                )
                val next = currentLayout.drawers.toMutableList().also { it[index] = updated }
                currentLayout = currentLayout.copy(drawers = next)
                canvasView.invalidate()
            }
            .setNeutralButton("+ Sub-Button") { _, _ ->
                val keyOpts = allKeyOptions()
                AlertDialog.Builder(this)
                    .setTitle("Pick Key for New Sub-Button")
                    .setItems(keyOpts.map { it.second }.toTypedArray()) { _, kIdx ->
                        val (code, label) = keyOpts[kIdx]
                        val shortName = label.substringBefore(' ').take(5).uppercase()
                        val sub = MojoControlButton(name = shortName, keycodes = listOf(code, 0, 0, 0), widthDp = 54f, heightDp = 34f)
                        val updated = drw.copy(buttonProperties = drw.buttonProperties + sub)
                        val next = currentLayout.drawers.toMutableList().also { it[index] = updated }
                        currentLayout = currentLayout.copy(drawers = next)
                        canvasView.invalidate()
                    }.show()
            }
            .setNegativeButton("Delete") { _, _ ->
                val next = currentLayout.drawers.toMutableList().also { it.removeAt(index) }
                currentLayout = currentLayout.copy(drawers = next)
                selected = null
                canvasView.invalidate()
            }
            .show()
    }

    private fun showJoystickInspector(index: Int) {
        val joy = currentLayout.joysticks[index]
        val dp = resources.displayMetrics.density
        val form = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding((18 * dp).toInt(), (10 * dp).toInt(), (18 * dp).toInt(), (10 * dp).toInt())
        }
        val sizeSeek = SeekBar(this).apply { max = 140; progress = (joy.sizeDp - 96f).roundToInt().coerceIn(0, 140) }
        val lockBox = CheckBox(this).apply { text = "Forward Sprint Lock (push up to lock W+Sprint)"; isChecked = joy.forwardLock }
        val absBox = CheckBox(this).apply { text = "Fixed Anchor Position"; isChecked = joy.absolute }
        form.addView(TextView(this).apply { text = "Joystick Diameter (${joy.sizeDp.roundToInt()} dp)" })
        form.addView(sizeSeek)
        form.addView(lockBox)
        form.addView(absBox)

        AlertDialog.Builder(this)
            .setTitle("Edit Joystick")
            .setView(form)
            .setPositiveButton("Apply") { _, _ ->
                val updated = joy.copy(
                    sizeDp = (sizeSeek.progress + 96).toFloat(),
                    forwardLock = lockBox.isChecked,
                    absolute = absBox.isChecked
                )
                val next = currentLayout.joysticks.toMutableList().also { it[index] = updated }
                currentLayout = currentLayout.copy(joysticks = next)
                canvasView.invalidate()
            }
            .setNegativeButton("Delete") { _, _ ->
                val next = currentLayout.joysticks.toMutableList().also { it.removeAt(index) }
                currentLayout = currentLayout.copy(joysticks = next)
                selected = null
                canvasView.invalidate()
            }
            .show()
    }

    // ---- Interactive Drag & Resize Canvas -------------------------------------------------------------------------------------------------------------

    private inner class EditorCanvasView(context: Context) : View(context) {
        private val gridPaint = Paint().apply { color = Color.argb(30, 255, 255, 255); strokeWidth = 1f }
        private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
        private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE }
        private val selPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.STROKE
            color = Color.parseColor("#F5C26B")
            strokeWidth = 3f * resources.displayMetrics.density
        }
        private val handlePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            style = Paint.Style.FILL
            color = Color.parseColor("#F5C26B")
        }
        private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
            color = Color.WHITE
            textAlign = Paint.Align.CENTER
            typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
        }

        private var dragging = false
        private var resizing = false
        private var dragOffsetX = 0f
        private var dragOffsetY = 0f
        private var downX = 0f
        private var downY = 0f
        private var lastTapTime = 0L

        private val dp get() = resources.displayMetrics.density

        override fun onDraw(canvas: Canvas) {
            super.onDraw(canvas)
            val w = width.toFloat()
            val h = height.toFloat()
            val scale = settings.buttonScale.coerceIn(0.6f, 1.6f)

            // Draw subtle alignment grid
            if (gridSnap) {
                val step = 16f * dp
                var gx = step
                while (gx < w) { canvas.drawLine(gx, 0f, gx, h, gridPaint); gx += step }
                var gy = step
                while (gy < h) { canvas.drawLine(0f, gy, w, gy, gridPaint); gy += step }
            }

            // Joysticks
            currentLayout.joysticks.forEachIndexed { idx, joy ->
                val r = joy.resolveRectPx(w, h, dp, scale)
                val rect = RectF(r[0], r[1], r[2], r[3])
                fillPaint.color = joy.bgColor
                canvas.drawCircle(rect.centerX(), rect.centerY(), rect.width() * 0.5f, fillPaint)
                strokePaint.color = joy.strokeColor
                strokePaint.strokeWidth = 1.6f * dp
                canvas.drawCircle(rect.centerX(), rect.centerY(), rect.width() * 0.5f, strokePaint)
                fillPaint.color = Color.argb(190, 255, 240, 210)
                canvas.drawCircle(rect.centerX(), rect.centerY(), rect.width() * 0.16f, fillPaint)
                if (selected == Selection.Joy(idx)) {
                    canvas.drawRect(rect, selPaint)
                    canvas.drawCircle(rect.right, rect.bottom, 7f * dp, handlePaint)
                }
            }

            // Drawers
            currentLayout.drawers.forEachIndexed { idx, drw ->
                val r = drw.properties.resolveRectPx(w, h, dp, scale)
                val rect = RectF(r[0], r[1], r[2], r[3])
                drawBtnRect(canvas, drw.properties, rect, "${drw.properties.name} ▸", selected == Selection.Drawer(idx))
            }

            // Buttons
            currentLayout.buttons.forEachIndexed { idx, btn ->
                val visible = if (previewInGame) btn.displayInGame else btn.displayInMenu
                val r = btn.resolveRectPx(w, h, dp, scale)
                val rect = RectF(r[0], r[1], r[2], r[3])
                drawBtnRect(canvas, btn, rect, btn.name, selected == Selection.Btn(idx), dimmed = !visible)
            }
        }

        private fun drawBtnRect(canvas: Canvas, btn: MojoControlButton, rect: RectF, label: String, isSel: Boolean, dimmed: Boolean = false) {
            val halfMin = min(rect.width(), rect.height()) * 0.5f
            val radius = if (btn.isCircle) halfMin else min(btn.cornerRadiusDp * dp, halfMin)
            val alphaMult = if (dimmed) 0.25f else 1f
            fillPaint.color = Color.argb((Color.alpha(btn.bgColor) * alphaMult).toInt(), Color.red(btn.bgColor), Color.green(btn.bgColor), Color.blue(btn.bgColor))
            if (radius <= 0.5f) canvas.drawRect(rect, fillPaint) else canvas.drawRoundRect(rect, radius, radius, fillPaint)
            if (isSel || btn.strokeWidthDp > 0.05f) {
                strokePaint.color = if (isSel) Color.parseColor("#F5C26B") else btn.strokeColor
                strokePaint.strokeWidth = (if (isSel) 2.5f else btn.strokeWidthDp) * dp
                if (radius <= 0.5f) canvas.drawRect(rect, strokePaint) else canvas.drawRoundRect(rect, radius, radius, strokePaint)
            }
            textPaint.color = btn.textColor
            textPaint.textSize = min(rect.height() * 0.36f, 13f * dp).coerceAtLeast(8.5f * dp)
            textPaint.alpha = (255 * alphaMult).toInt()
            val fm = textPaint.fontMetrics
            canvas.drawText(label, rect.centerX(), rect.centerY() - (fm.ascent + fm.descent) * 0.5f, textPaint)
            if (isSel) {
                canvas.drawCircle(rect.right, rect.bottom, 7f * dp, handlePaint)
            }
        }

        override fun onTouchEvent(event: MotionEvent): Boolean {
            val w = width.toFloat().coerceAtLeast(1f)
            val h = height.toFloat().coerceAtLeast(1f)
            val scale = settings.buttonScale.coerceIn(0.6f, 1.6f)
            val x = event.x
            val y = event.y

            when (event.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    downX = x; downY = y
                    dragging = false; resizing = false

                    // Check resize corner of currently selected control
                    val selRect = selectedRect(w, h, scale)
                    if (selRect != null && hypot(x - selRect.right, y - selRect.bottom) <= 22f * dp) {
                        resizing = true
                        return true
                    }

                    // Hit test buttons -> drawers -> joysticks
                    var hit: Selection? = null
                    var hitRect: RectF? = null
                    for (i in currentLayout.buttons.lastIndex downTo 0) {
                        val r = currentLayout.buttons[i].resolveRectPx(w, h, dp, scale)
                        val rf = RectF(r[0], r[1], r[2], r[3])
                        if (rf.contains(x, y)) { hit = Selection.Btn(i); hitRect = rf; break }
                    }
                    if (hit == null) {
                        for (i in currentLayout.drawers.lastIndex downTo 0) {
                            val r = currentLayout.drawers[i].properties.resolveRectPx(w, h, dp, scale)
                            val rf = RectF(r[0], r[1], r[2], r[3])
                            if (rf.contains(x, y)) { hit = Selection.Drawer(i); hitRect = rf; break }
                        }
                    }
                    if (hit == null) {
                        for (i in currentLayout.joysticks.lastIndex downTo 0) {
                            val r = currentLayout.joysticks[i].resolveRectPx(w, h, dp, scale)
                            val rf = RectF(r[0], r[1], r[2], r[3])
                            if (rf.contains(x, y)) { hit = Selection.Joy(i); hitRect = rf; break }
                        }
                    }

                    val now = System.currentTimeMillis()
                    if (hit != null && hit == selected && now - lastTapTime < 340L) {
                        openInspectorForSelection()
                        lastTapTime = 0L
                        return true
                    }
                    lastTapTime = now
                    selected = hit
                    if (hit != null && hitRect != null) {
                        dragging = true
                        dragOffsetX = x - hitRect.centerX()
                        dragOffsetY = y - hitRect.centerY()
                    }
                    invalidate()
                }
                MotionEvent.ACTION_MOVE -> {
                    val s = selected ?: return true
                    val snapPx = if (gridSnap) 8f * dp else 1f
                    fun snap(v: Float) = (v / snapPx).roundToInt() * snapPx

                    if (resizing) {
                        val r = selectedRect(w, h, scale) ?: return true
                        val newW = ((x - r.left) / (dp * scale)).coerceIn(28f, 220f)
                        val newH = ((y - r.top) / (dp * scale)).coerceIn(24f, 220f)
                        when (s) {
                            is Selection.Btn -> {
                                val next = currentLayout.buttons.toMutableList()
                                next[s.index] = next[s.index].copy(widthDp = newW, heightDp = newH)
                                currentLayout = currentLayout.copy(buttons = next)
                            }
                            is Selection.Drawer -> {
                                val next = currentLayout.drawers.toMutableList()
                                next[s.index] = next[s.index].copy(properties = next[s.index].properties.copy(widthDp = newW, heightDp = newH))
                                currentLayout = currentLayout.copy(drawers = next)
                            }
                            is Selection.Joy -> {
                                val next = currentLayout.joysticks.toMutableList()
                                next[s.index] = next[s.index].copy(sizeDp = maxOf(newW, newH).coerceIn(96f, 240f))
                                currentLayout = currentLayout.copy(joysticks = next)
                            }
                        }
                        invalidate()
                    } else if (dragging) {
                        val cx = snap((x - dragOffsetX).coerceIn(16f, w - 16f))
                        val cy = snap((y - dragOffsetY).coerceIn(16f, h - 16f))
                        val xf = (cx / w).coerceIn(0.02f, 0.98f)
                        val yf = (cy / h).coerceIn(0.03f, 0.97f)
                        when (s) {
                            is Selection.Btn -> {
                                val next = currentLayout.buttons.toMutableList()
                                next[s.index] = next[s.index].copy(dynamicX = "", dynamicY = "", xFrac = xf, yFrac = yf)
                                currentLayout = currentLayout.copy(buttons = next)
                            }
                            is Selection.Drawer -> {
                                val next = currentLayout.drawers.toMutableList()
                                next[s.index] = next[s.index].copy(properties = next[s.index].properties.copy(dynamicX = "", dynamicY = "", xFrac = xf, yFrac = yf))
                                currentLayout = currentLayout.copy(drawers = next)
                            }
                            is Selection.Joy -> {
                                val next = currentLayout.joysticks.toMutableList()
                                next[s.index] = next[s.index].copy(dynamicX = "", dynamicY = "", xFrac = xf, yFrac = yf)
                                currentLayout = currentLayout.copy(joysticks = next)
                            }
                        }
                        invalidate()
                    }
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> {
                    dragging = false
                    resizing = false
                }
            }
            return true
        }

        private fun selectedRect(w: Float, h: Float, scale: Float): RectF? = when (val s = selected) {
            is Selection.Btn -> currentLayout.buttons.getOrNull(s.index)?.resolveRectPx(w, h, dp, scale)?.let { RectF(it[0], it[1], it[2], it[3]) }
            is Selection.Drawer -> currentLayout.drawers.getOrNull(s.index)?.properties?.resolveRectPx(w, h, dp, scale)?.let { RectF(it[0], it[1], it[2], it[3]) }
            is Selection.Joy -> currentLayout.joysticks.getOrNull(s.index)?.resolveRectPx(w, h, dp, scale)?.let { RectF(it[0], it[1], it[2], it[3]) }
            null -> null
        }
    }
}

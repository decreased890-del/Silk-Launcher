package com.falcon.launcher

import android.content.Context
import android.content.Intent
import android.graphics.Color
import android.media.projection.MediaProjectionManager
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.widget.Toast
import androidx.core.content.ContextCompat
import java.io.File
import android.text.Editable
import android.text.InputType
import android.text.TextWatcher
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.view.View
import android.view.WindowManager
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputMethodManager
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.SeekBar
import android.widget.TextView
import androidx.activity.OnBackPressedCallback
import androidx.activity.result.contract.ActivityResultContracts
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import com.falcon.launcher.controls.ControlLayoutManager
import com.falcon.launcher.controls.ControlsEditorActivity
import com.falcon.launcher.controls.TouchControlsOverlayView
import com.falcon.launcher.controls.TouchLayoutConfig
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.math.abs

/**
 * Hosts the native Falcon C++20 Minecraft: Java Edition client in its own isolated `:game` process.
 * Layers full Pojav/FCL-style customizable touch controls, soft keyboard bridge, and hardware
 * keyboard / mouse / gamepad input directly over the native EGL / Vulkan / Software SurfaceView.
 */
class GameActivity : AppCompatActivity(), SurfaceHolder.Callback {

    companion object {
        const val EXTRA_ARGS = "falcon_args"
        const val EXTRA_ACCESS_TOKEN = "falcon_access_token"
    }

    private lateinit var surfaceView: SurfaceView
    private lateinit var touchOverlay: TouchControlsOverlayView
    private lateinit var softKeyboardInput: EditText
    private lateinit var silkOverlay: SilkInGameOverlay

    private var pendingRecWidth = 1280
    private var pendingRecHeight = 720
    private var pendingRecFps = 30
    private var pendingRecAudio = false

    private val clientStarted = AtomicBoolean(false)
    private var gameThread: Thread? = null
    private var softKeyboardOpen = false
    private var updatingKeyboardField = false

    // Gamepad state tracking
    private var padW = false
    private var padA = false
    private var padS = false
    private var padD = false
    private var padL2 = false
    private var padR2 = false

    private val editorLauncher = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) {
        touchOverlay.setLayoutConfig(TouchLayoutConfig.load(this))
        val cfg = AndroidSettings.load(this)
        cachedAndroidSettings = cfg
        touchOverlay.setAndroidSettings(cfg)
        applyImmersiveMode()
    }

    @Volatile
    private var cachedAndroidSettings: AndroidSettings = AndroidSettings()

    private val screenCaptureLauncher = registerForActivityResult(ActivityResultContracts.StartActivityForResult()) { res ->
        if (res.resultCode == RESULT_OK && res.data != null) {
            val svc = Intent(this, GameRecorderService::class.java).apply {
                action = GameRecorderService.ACTION_START
                putExtra(GameRecorderService.EXTRA_RESULT_CODE, res.resultCode)
                putExtra(GameRecorderService.EXTRA_RESULT_DATA, res.data)
                putExtra(GameRecorderService.EXTRA_WIDTH, pendingRecWidth)
                putExtra(GameRecorderService.EXTRA_HEIGHT, pendingRecHeight)
                putExtra(GameRecorderService.EXTRA_DPI, resources.displayMetrics.densityDpi)
                putExtra(GameRecorderService.EXTRA_FPS, pendingRecFps)
                putExtra(GameRecorderService.EXTRA_AUDIO, pendingRecAudio)
            }
            ContextCompat.startForegroundService(this, svc)
        } else {
            Toast.makeText(this, "Screen recording permission cancelled", Toast.LENGTH_SHORT).show()
        }
        applyImmersiveMode()
    }

    private val importWorldZipPicker = registerForActivityResult(ActivityResultContracts.OpenDocument()) { uri: Uri? ->
        if (uri != null && ::silkOverlay.isInitialized) {
            silkOverlay.onWorldZipImported(uri)
        }
        applyImmersiveMode()
    }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        applyImmersiveMode()

        val dataDir = NativeBridge.falconDataDir(this).absolutePath
        val cacheDir = (externalCacheDir ?: cacheDir).absolutePath
        NativeBridge.nativeInitHost(dataDir, cacheDir, object : NativeBridge.DefaultHostCallbacks(this) {
            override fun onCursorCapturedChanged(captured: Boolean) {
                runOnUiThread {
                    touchOverlay.setCursorCaptured(captured)
                    if (captured && softKeyboardOpen) {
                        setSoftKeyboardVisible(false)
                    }
                }
            }

            override fun onSoftKeyboardRequested(show: Boolean) {
                runOnUiThread { setSoftKeyboardVisible(show) }
            }
        })

        val root = FrameLayout(this).apply {
            setBackgroundColor(Color.BLACK)
        }

        surfaceView = SurfaceView(this).apply {
            holder.addCallback(this@GameActivity)
            isFocusable = true
            isFocusableInTouchMode = true
        }
        root.addView(surfaceView, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))

        // Hidden 1px EditText for seamless Android Soft Keyboard (IME) input in Chat, Signs, Anvils, Search
        softKeyboardInput = buildSoftKeyboardBridge()
        root.addView(softKeyboardInput, FrameLayout.LayoutParams(1, 1))

        touchOverlay = TouchControlsOverlayView(this).apply {
            setAndroidSettings(AndroidSettings.load(this@GameActivity))
            setLayoutConfig(TouchLayoutConfig.load(this@GameActivity))
            hostListener = object : TouchControlsOverlayView.HostListener {
                override fun onToggleSoftKeyboard() {
                    setSoftKeyboardVisible(!softKeyboardOpen)
                }

                override fun onOpenQuickMenu() {
                    showQuickControlsMenu()
                }

                override fun onVirtualMouseChanged(enabled: Boolean) {
                    val cur = AndroidSettings.load(this@GameActivity)
                    AndroidSettings.save(this@GameActivity, cur.copy(virtualMouseInMenus = enabled))
                }
            }
        }
        root.addView(touchOverlay, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))

        // Silk In-Game Overlay Hub (works identically in Minecraft 26.3 and 26.4!)
        val launchArgs = intent.getStringArrayExtra(EXTRA_ARGS) ?: emptyArray()
        val activeGameVersion = detectActiveGameVersion(launchArgs)
        val activeGameDir = detectActiveGameDir(launchArgs, dataDir)
        silkOverlay = SilkInGameOverlay(this, activeGameVersion, activeGameDir, object : SilkInGameOverlay.OverlayHost {
            override fun onApplyTouchSensitivity(sensitivity: Float) {
                val updated = AndroidSettings.load(this@GameActivity).copy(sensitivity = sensitivity)
                cachedAndroidSettings = updated
                touchOverlay.setAndroidSettings(updated)
            }

            override fun onRequestStartRecording(width: Int, height: Int, fps: Int, withAudio: Boolean) {
                pendingRecWidth = width
                pendingRecHeight = height
                pendingRecFps = fps
                pendingRecAudio = withAudio
                val mpm = getSystemService(Context.MEDIA_PROJECTION_SERVICE) as MediaProjectionManager
                screenCaptureLauncher.launch(mpm.createScreenCaptureIntent())
            }

            override fun onRequestStopRecording() {
                startService(Intent(this@GameActivity, GameRecorderService::class.java).apply {
                    action = GameRecorderService.ACTION_STOP
                })
            }

            override fun onRequestImportWorldZip() {
                importWorldZipPicker.launch(arrayOf("application/zip", "application/x-zip-compressed", "*/*"))
            }

            override fun onOverlayVisibilityChanged(open: Boolean) {
                if (open) {
                    touchOverlay.releaseAllInputs()
                } else {
                    applyImmersiveMode()
                }
            }
        })
        root.addView(silkOverlay.triggerContainer)
        root.addView(silkOverlay.modalBackdrop, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))

        setContentView(root)

        // Android Back button closes Silk Overlay first, else soft keyboard, else sends Escape to Minecraft!
        onBackPressedDispatcher.addCallback(this, object : OnBackPressedCallback(true) {
            override fun handleOnBackPressed() {
                if (::silkOverlay.isInitialized && silkOverlay.isOpen()) {
                    silkOverlay.closeModal()
                    return
                }
                if (softKeyboardOpen) {
                    setSoftKeyboardVisible(false)
                    return
                }
                NativeBridge.nativeInputKey(GlfwKeys.KEY_ESCAPE, GlfwKeys.PRESS, 0)
                NativeBridge.nativeInputKey(GlfwKeys.KEY_ESCAPE, GlfwKeys.RELEASE, 0)
            }
        })
    }

    private fun detectActiveGameVersion(args: Array<String>): String {
        for (i in args.indices) {
            val a = args[i]
            if ((a == "--version" || a == "--mc-version" || a == "--game-version") && i + 1 < args.size) {
                val v = args[i + 1]
                if (v.contains("26.4")) return "26.4"
                if (v.contains("26.3")) return "26.3"
            }
            if (a.contains("26.4")) return "26.4"
            if (a.contains("26.3")) return "26.3"
        }
        return "26.3"
    }

    private fun detectActiveGameDir(args: Array<String>, fallbackDataDir: String): File {
        for (i in args.indices) {
            if ((args[i] == "--game-dir" || args[i] == "--gameDir") && i + 1 < args.size) {
                val f = File(args[i + 1])
                if (f.exists() || f.mkdirs()) return f
            }
        }
        // Must match C++ minecraftDir() -> falconDataDir() / "minecraft" so shaders, resource packs & saves line up.
        val mcDir = File(fallbackDataDir, "minecraft").apply { mkdirs() }
        val legacyRoot = File(fallbackDataDir)
        for (sub in listOf("shaderpacks", "resourcepacks")) {
            val src = File(legacyRoot, sub)
            val dst = File(mcDir, sub).apply { mkdirs() }
            if (src.isDirectory) {
                src.listFiles()?.forEach { f ->
                    val target = File(dst, f.name)
                    if (!target.exists() && f.isFile) {
                        runCatching { f.copyTo(target, overwrite = false) }
                    }
                }
            }
        }
        return mcDir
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

    private fun buildSoftKeyboardBridge(): EditText {
        val sentinel = "\u200B"  // zero-width space allows detecting Backspace even when buffer is empty
        return EditText(this).apply {
            alpha = 0f
            inputType = InputType.TYPE_CLASS_TEXT or InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
            imeOptions = EditorInfo.IME_ACTION_SEND or EditorInfo.IME_FLAG_NO_EXTRACT_UI or EditorInfo.IME_FLAG_NO_FULLSCREEN
            updatingKeyboardField = true
            setText(sentinel)
            setSelection(1)
            updatingKeyboardField = false

            setOnEditorActionListener { _, actionId, _ ->
                if (actionId == EditorInfo.IME_ACTION_SEND || actionId == EditorInfo.IME_ACTION_DONE) {
                    NativeBridge.nativeInputKey(GlfwKeys.KEY_ENTER, GlfwKeys.PRESS, 0)
                    NativeBridge.nativeInputKey(GlfwKeys.KEY_ENTER, GlfwKeys.RELEASE, 0)
                    setSoftKeyboardVisible(false)
                    true
                } else {
                    false
                }
            }

            setOnKeyListener { _, keyCode, event ->
                if (event.action == KeyEvent.ACTION_DOWN) {
                    when (keyCode) {
                        KeyEvent.KEYCODE_DEL -> {
                            NativeBridge.nativeInputKey(GlfwKeys.KEY_BACKSPACE, GlfwKeys.PRESS, 0)
                            NativeBridge.nativeInputKey(GlfwKeys.KEY_BACKSPACE, GlfwKeys.RELEASE, 0)
                            return@setOnKeyListener true
                        }
                        KeyEvent.KEYCODE_ENTER -> {
                            NativeBridge.nativeInputKey(GlfwKeys.KEY_ENTER, GlfwKeys.PRESS, 0)
                            NativeBridge.nativeInputKey(GlfwKeys.KEY_ENTER, GlfwKeys.RELEASE, 0)
                            setSoftKeyboardVisible(false)
                            return@setOnKeyListener true
                        }
                    }
                }
                false
            }

            addTextChangedListener(object : TextWatcher {
                override fun beforeTextChanged(s: CharSequence?, start: Int, count: Int, after: Int) {}
                override fun onTextChanged(s: CharSequence?, start: Int, before: Int, count: Int) {}
                override fun afterTextChanged(s: Editable?) {
                    if (updatingKeyboardField || s == null) return
                    val text = s.toString()
                    if (text.isEmpty()) {
                        NativeBridge.nativeInputKey(GlfwKeys.KEY_BACKSPACE, GlfwKeys.PRESS, 0)
                        NativeBridge.nativeInputKey(GlfwKeys.KEY_BACKSPACE, GlfwKeys.RELEASE, 0)
                    } else {
                        val stripped = text.replace(sentinel, "")
                        var i = 0
                        while (i < stripped.length) {
                            val cp = stripped.codePointAt(i)
                            if (cp == '\n'.code) {
                                NativeBridge.nativeInputKey(GlfwKeys.KEY_ENTER, GlfwKeys.PRESS, 0)
                                NativeBridge.nativeInputKey(GlfwKeys.KEY_ENTER, GlfwKeys.RELEASE, 0)
                            } else if (cp >= 0x20) {
                                NativeBridge.nativeInputChar(cp)
                            }
                            i += Character.charCount(cp)
                        }
                    }
                    updatingKeyboardField = true
                    s.replace(0, s.length, sentinel)
                    setSelection(1)
                    updatingKeyboardField = false
                }
            })
        }
    }

    private fun setSoftKeyboardVisible(show: Boolean) {
        softKeyboardOpen = show
        val imm = getSystemService(Context.INPUT_METHOD_SERVICE) as? InputMethodManager ?: return
        if (show) {
            softKeyboardInput.requestFocus()
            imm.showSoftInput(softKeyboardInput, InputMethodManager.SHOW_IMPLICIT)
        } else {
            imm.hideSoftInputFromWindow(softKeyboardInput.windowToken, 0)
            surfaceView.requestFocus()
            applyImmersiveMode()
        }
    }

    private fun showQuickControlsMenu() {
        val cfg = AndroidSettings.load(this)
        val activeName = ControlLayoutManager.loadActive(this).name
        val orbVisible = if (::silkOverlay.isInitialized) silkOverlay.isOrbVisible() else cfg.showSilkOrb
        val items = arrayOf(
            "Customize Touch Controls Studio…",
            "Switch Control Layout ($activeName)…",
            if (touchOverlay.controlsVisible) "Hide Touch Controls" else "Show Touch Controls",
            if (orbVisible) "Hide Silk Hub Orb (Vanilla HUD)" else "Show Silk Hub Orb",
            if (touchOverlay.isVirtualMouseEnabled()) "Switch Menus to Direct Touch" else "Switch Menus to Virtual Mouse",
            "Sensitivity & Opacity…",
            "Toggle Soft Keyboard",
            "Quit Silk to Launcher"
        )
        AlertDialog.Builder(this)
            .setTitle("Silk Touch Controls")
            .setItems(items) { _, which ->
                when (which) {
                    0 -> editorLauncher.launch(Intent(this, ControlsEditorActivity::class.java))
                    1 -> showSwitchLayoutDialog()
                    2 -> touchOverlay.controlsVisible = !touchOverlay.controlsVisible
                    3 -> {
                        val next = !orbVisible
                        if (::silkOverlay.isInitialized) silkOverlay.setOrbVisible(next)
                        AndroidSettings.save(this, cfg.copy(showSilkOrb = next))
                    }
                    4 -> touchOverlay.toggleVirtualMouse()
                    5 -> showSensitivityOpacityDialog(cfg)
                    6 -> setSoftKeyboardVisible(!softKeyboardOpen)
                    7 -> NativeBridge.nativeGameRequestClose()
                }
                applyImmersiveMode()
            }
            .setOnDismissListener { applyImmersiveMode() }
            .show()
    }

    private fun showSwitchLayoutDialog() {
        val layouts = ControlLayoutManager.listLayouts(this)
        val labels = layouts.map { "${it.name}${if (it.active) " ✓" else ""}" }.toTypedArray()
        AlertDialog.Builder(this)
            .setTitle("Select Control Layout")
            .setItems(labels) { _, idx ->
                ControlLayoutManager.setActive(this, layouts[idx].fileName)
                touchOverlay.setLayoutConfig(ControlLayoutManager.loadActive(this))
                applyImmersiveMode()
            }
            .setOnDismissListener { applyImmersiveMode() }
            .show()
    }

    private fun showSensitivityOpacityDialog(initial: AndroidSettings) {
        val dp = resources.displayMetrics.density
        val box = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding((20 * dp).toInt(), (12 * dp).toInt(), (20 * dp).toInt(), (8 * dp).toInt())
        }
        var current = initial

        val sensLabel = TextView(this).apply { text = "Look Sensitivity: ${(current.sensitivity * 100).toInt()}%" }
        val sensSeek = SeekBar(this).apply {
            max = 55
            progress = (((current.sensitivity - 0.25f) / 0.05f).toInt()).coerceIn(0, 55)
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, fromUser: Boolean) {
                    current = current.copy(sensitivity = 0.25f + p * 0.05f)
                    sensLabel.text = "Look Sensitivity: ${(current.sensitivity * 100).toInt()}%"
                    touchOverlay.setAndroidSettings(current)
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }

        val opLabel = TextView(this).apply {
            text = "Control Opacity: ${(current.buttonOpacity * 100).toInt()}%"
            setPadding(0, (12 * dp).toInt(), 0, 0)
        }
        val opSeek = SeekBar(this).apply {
            max = 16
            progress = (((current.buttonOpacity - 0.20f) / 0.05f).toInt()).coerceIn(0, 16)
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, fromUser: Boolean) {
                    current = current.copy(buttonOpacity = 0.20f + p * 0.05f)
                    opLabel.text = "Control Opacity: ${(current.buttonOpacity * 100).toInt()}%"
                    touchOverlay.setAndroidSettings(current)
                }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }

        box.addView(sensLabel)
        box.addView(sensSeek)
        box.addView(opLabel)
        box.addView(opSeek)

        AlertDialog.Builder(this)
            .setTitle("Sensitivity & Opacity")
            .setView(box)
            .setPositiveButton("Save") { _, _ ->
                AndroidSettings.save(this, current)
                touchOverlay.setAndroidSettings(current)
                applyImmersiveMode()
            }
            .setNegativeButton("Cancel") { _, _ ->
                touchOverlay.setAndroidSettings(initial)
                applyImmersiveMode()
            }
            .show()
    }

    // ---- SurfaceHolder.Callback -------------------------------------------------------------------------------------------------------------------------

    override fun surfaceCreated(holder: SurfaceHolder) {
        val frame = holder.surfaceFrame
        NativeBridge.nativeGameSetSurface(holder.surface, frame.width().coerceAtLeast(1), frame.height().coerceAtLeast(1))
        if (clientStarted.compareAndSet(false, true)) {
            val args = intent.getStringArrayExtra(EXTRA_ARGS) ?: arrayOf("Falcon")
            val token = intent.getStringExtra(EXTRA_ACCESS_TOKEN) ?: ""
            gameThread = Thread(null, {
                val exitCode = NativeBridge.nativeGameRun(args, token)
                runOnUiThread {
                    setResult(if (exitCode == 0) RESULT_OK else RESULT_CANCELED)
                    finish()
                }
            }, "FalconClient", 8L * 1024L * 1024L).apply {
                priority = Thread.MAX_PRIORITY
                start()
            }
        }
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        NativeBridge.nativeGameSetSurface(holder.surface, width.coerceAtLeast(1), height.coerceAtLeast(1))
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        NativeBridge.nativeGameSetSurface(null, 0, 0)
    }

    // ---- Hardware Keyboard, Mouse & Gamepad Support -----------------------------------------------------------------------------------------------------

    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean {
        if (keyCode == KeyEvent.KEYCODE_VOLUME_UP || keyCode == KeyEvent.KEYCODE_VOLUME_DOWN || keyCode == KeyEvent.KEYCODE_VOLUME_MUTE) {
            return super.onKeyDown(keyCode, event)
        }
        // Gamepad bumper hotbar cycling
        if (keyCode == KeyEvent.KEYCODE_BUTTON_L1) {
            NativeBridge.nativeInputScroll(0.0, 1.0)
            return true
        }
        if (keyCode == KeyEvent.KEYCODE_BUTTON_R1) {
            NativeBridge.nativeInputScroll(0.0, -1.0)
            return true
        }
        val glfw = GlfwKeys.fromAndroidKeyCode(keyCode)
        if (glfw != GlfwKeys.KEY_UNKNOWN) {
            val action = if (event.repeatCount > 0) GlfwKeys.REPEAT else GlfwKeys.PRESS
            val mods = GlfwKeys.modifiersFromAndroid(event.metaState)
            NativeBridge.nativeInputKey(glfw, action, mods)
            val uni = event.unicodeChar
            if (uni >= 0x20 && (mods and (GlfwKeys.MOD_CONTROL or GlfwKeys.MOD_ALT)) == 0) {
                NativeBridge.nativeInputChar(uni)
            }
            return true
        }
        return super.onKeyDown(keyCode, event)
    }

    override fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean {
        if (keyCode == KeyEvent.KEYCODE_VOLUME_UP || keyCode == KeyEvent.KEYCODE_VOLUME_DOWN || keyCode == KeyEvent.KEYCODE_VOLUME_MUTE) {
            return super.onKeyUp(keyCode, event)
        }
        val glfw = GlfwKeys.fromAndroidKeyCode(keyCode)
        if (glfw != GlfwKeys.KEY_UNKNOWN) {
            NativeBridge.nativeInputKey(glfw, GlfwKeys.RELEASE, GlfwKeys.modifiersFromAndroid(event.metaState))
            return true
        }
        return super.onKeyUp(keyCode, event)
    }

    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        val src = event.source
        // Hardware USB / Bluetooth Mouse
        if ((src and InputDevice.SOURCE_MOUSE) == InputDevice.SOURCE_MOUSE) {
            when (event.actionMasked) {
                MotionEvent.ACTION_HOVER_MOVE -> {
                    NativeBridge.nativeInputCursorPos(event.x.toDouble(), event.y.toDouble())
                    return true
                }
                MotionEvent.ACTION_SCROLL -> {
                    val vScroll = event.getAxisValue(MotionEvent.AXIS_VSCROLL).toDouble()
                    val hScroll = event.getAxisValue(MotionEvent.AXIS_HSCROLL).toDouble()
                    NativeBridge.nativeInputScroll(hScroll, vScroll)
                    return true
                }
                MotionEvent.ACTION_BUTTON_PRESS -> {
                    val btn = mapMouseButton(event.actionButton)
                    if (btn >= 0) NativeBridge.nativeInputMouseButton(btn, GlfwKeys.PRESS)
                    return true
                }
                MotionEvent.ACTION_BUTTON_RELEASE -> {
                    val btn = mapMouseButton(event.actionButton)
                    if (btn >= 0) NativeBridge.nativeInputMouseButton(btn, GlfwKeys.RELEASE)
                    return true
                }
            }
        }

        // Gamepad analog sticks & triggers
        if ((src and InputDevice.SOURCE_JOYSTICK) == InputDevice.SOURCE_JOYSTICK && event.action == MotionEvent.ACTION_MOVE) {
            val lx = event.getAxisValue(MotionEvent.AXIS_X)
            val ly = event.getAxisValue(MotionEvent.AXIS_Y)
            val dead = 0.25f
            updateGamepadKey(GlfwKeys.KEY_W, ly < -dead, padW) { padW = it }
            updateGamepadKey(GlfwKeys.KEY_S, ly > dead, padS) { padS = it }
            updateGamepadKey(GlfwKeys.KEY_A, lx < -dead, padA) { padA = it }
            updateGamepadKey(GlfwKeys.KEY_D, lx > dead, padD) { padD = it }

            val rx = event.getAxisValue(MotionEvent.AXIS_Z)
            val ry = event.getAxisValue(MotionEvent.AXIS_RZ)
            if (abs(rx) > 0.14f || abs(ry) > 0.14f) {
                val cfg = cachedAndroidSettings
                val sens = cfg.sensitivity * 14.0
                val lookY = if (cfg.invertLookY) -ry else ry
                NativeBridge.nativeInputCursorDelta(rx * sens, lookY * sens)
            }

            val l2 = event.getAxisValue(MotionEvent.AXIS_LTRIGGER) > 0.4f || event.getAxisValue(MotionEvent.AXIS_BRAKE) > 0.4f
            val r2 = event.getAxisValue(MotionEvent.AXIS_RTRIGGER) > 0.4f || event.getAxisValue(MotionEvent.AXIS_GAS) > 0.4f
            if (l2 != padL2) {
                padL2 = l2
                NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_RIGHT, if (l2) GlfwKeys.PRESS else GlfwKeys.RELEASE)
            }
            if (r2 != padR2) {
                padR2 = r2
                NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, if (r2) GlfwKeys.PRESS else GlfwKeys.RELEASE)
            }
            return true
        }
        return super.onGenericMotionEvent(event)
    }

    private fun updateGamepadKey(glfwKey: Int, down: Boolean, prev: Boolean, setter: (Boolean) -> Unit) {
        if (down != prev) {
            setter(down)
            NativeBridge.nativeInputKey(glfwKey, if (down) GlfwKeys.PRESS else GlfwKeys.RELEASE, 0)
        }
    }

    private fun mapMouseButton(androidButton: Int): Int = when (androidButton) {
        MotionEvent.BUTTON_PRIMARY -> GlfwKeys.MOUSE_BUTTON_LEFT
        MotionEvent.BUTTON_SECONDARY -> GlfwKeys.MOUSE_BUTTON_RIGHT
        MotionEvent.BUTTON_TERTIARY -> GlfwKeys.MOUSE_BUTTON_MIDDLE
        else -> -1
    }

    // ---- Lifecycle --------------------------------------------------------------------------------------------------------------------------------------

    override fun onResume() {
        super.onResume()
        cachedAndroidSettings = AndroidSettings.load(this)
        applyImmersiveMode()
        NativeBridge.nativeGameSetPaused(false)
    }

    override fun onPause() {
        touchOverlay.releaseAllInputs()
        NativeBridge.nativeOverlayAction("flush_save", "", "")
        NativeBridge.nativeGameSetPaused(true)
        super.onPause()
    }

    override fun onDestroy() {
        if (GameRecorderService.isRecording) {
            runCatching {
                startService(Intent(this, GameRecorderService::class.java).apply {
                    action = GameRecorderService.ACTION_STOP
                })
            }
        }
        if (::silkOverlay.isInitialized) silkOverlay.shutdown()
        touchOverlay.releaseAllInputs()
        NativeBridge.nativeOverlayAction("flush_save", "", "")
        NativeBridge.nativeGameRequestClose()
        runCatching { gameThread?.join(2500) }
        super.onDestroy()
        // Exit the isolated :game process so every launch starts with 100% clean native state
        System.exit(0)
    }
}

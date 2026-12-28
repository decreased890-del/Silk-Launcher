package com.falcon.launcher.controls

import android.graphics.Color
import android.graphics.drawable.GradientDrawable
import android.os.Build
import android.os.Bundle
import android.view.Gravity
import android.view.View
import android.view.WindowManager
import android.widget.ArrayAdapter
import android.widget.Button
import android.widget.CheckBox
import android.widget.EditText
import android.widget.FrameLayout
import android.widget.LinearLayout
import android.widget.ScrollView
import android.widget.SeekBar
import android.widget.Spinner
import android.widget.TextView
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import androidx.appcompat.app.AppCompatActivity
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import com.falcon.launcher.AndroidSettings
import com.falcon.launcher.GlfwKeys

class ControlsEditorActivity : AppCompatActivity() {

    private lateinit var overlay: TouchControlsOverlayView
    private lateinit var editBtn: Button
    private lateinit var padModeBtn: Button
    private var selectedButton: TouchButtonConfig? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        WindowCompat.setDecorFitsSystemWindows(window, false)
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            window.attributes.layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_SHORT_EDGES
        }
        WindowInsetsControllerCompat(window, window.decorView).apply {
            hide(WindowInsetsCompat.Type.systemBars())
            systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        }

        val root = FrameLayout(this).apply {
            setBackgroundColor(Color.rgb(16, 12, 16))
        }

        overlay = TouchControlsOverlayView(this).apply {
            setAndroidSettings(AndroidSettings.load(this@ControlsEditorActivity))
            setLayoutConfig(TouchLayoutConfig.load(this@ControlsEditorActivity))
            editMode = true
            hostListener = object : TouchControlsOverlayView.HostListener {
                override fun onToggleSoftKeyboard() {}
                override fun onOpenQuickMenu() {}
                override fun onVirtualMouseChanged(enabled: Boolean) {}
                override fun onButtonSelectedInEditor(button: TouchButtonConfig?) {
                    selectedButton = button
                    editBtn.isEnabled = button != null
                    editBtn.alpha = if (button != null) 1.0f else 0.45f
                }
                override fun onLayoutEdited(layout: TouchLayoutConfig) {}
            }
        }
        root.addView(overlay, FrameLayout.LayoutParams(FrameLayout.LayoutParams.MATCH_PARENT, FrameLayout.LayoutParams.MATCH_PARENT))

        val toolbar = buildToolbar()
        val barParams = FrameLayout.LayoutParams(
            FrameLayout.LayoutParams.WRAP_CONTENT,
            FrameLayout.LayoutParams.WRAP_CONTENT,
            Gravity.TOP or Gravity.CENTER_HORIZONTAL
        ).apply {
            topMargin = dp(10)
        }
        root.addView(toolbar, barParams)

        setContentView(root)
    }

    private fun dp(v: Int): Int = (v * resources.displayMetrics.density).toInt()

    private fun styledBarButton(text: String, accent: Boolean = false, onClick: () -> Unit): Button {
        return Button(this).apply {
            this.text = text
            isAllCaps = false
            textSize = 12f
            setTextColor(Color.WHITE)
            setPadding(dp(12), dp(6), dp(12), dp(6))
            minHeight = 0
            minimumHeight = 0
            minWidth = 0
            minimumWidth = 0
            background = GradientDrawable().apply {
                cornerRadius = dp(8).toFloat()
                setColor(if (accent) Color.rgb(214, 59, 73) else Color.rgb(34, 24, 30))
                setStroke(dp(1), if (accent) Color.rgb(255, 138, 148) else Color.rgb(74, 50, 60))
            }
            setOnClickListener { onClick() }
        }
    }

    private fun buildToolbar(): View {
        val bar = LinearLayout(this).apply {
            orientation = LinearLayout.HORIZONTAL
            gravity = Gravity.CENTER_VERTICAL
            setPadding(dp(8), dp(6), dp(8), dp(6))
            background = GradientDrawable().apply {
                cornerRadius = dp(12).toFloat()
                setColor(Color.argb(232, 20, 14, 18))
                setStroke(dp(1), Color.rgb(66, 44, 54))
            }
        }

        fun addItem(view: View) {
            val lp = LinearLayout.LayoutParams(LinearLayout.LayoutParams.WRAP_CONTENT, LinearLayout.LayoutParams.WRAP_CONTENT).apply {
                marginEnd = dp(6)
            }
            bar.addView(view, lp)
        }

        addItem(styledBarButton("+ Add") { showAddButtonDialog() })

        editBtn = styledBarButton("Edit") {
            selectedButton?.let { showEditButtonDialog(it) }
        }.apply {
            isEnabled = false
            alpha = 0.45f
        }
        addItem(editBtn)

        padModeBtn = styledBarButton(if (overlay.getLayoutConfig().useJoystick) "Pad: Stick" else "Pad: D-Pad") {
            val cur = overlay.getLayoutConfig()
            val next = cur.copy(useJoystick = !cur.useJoystick)
            overlay.setLayoutConfig(next)
            padModeBtn.text = if (next.useJoystick) "Pad: Stick" else "Pad: D-Pad"
        }
        addItem(padModeBtn)

        addItem(styledBarButton("Presets") { showPresetsDialog() })
        addItem(styledBarButton("Reset") {
            val def = TouchLayoutConfig.presetDefault()
            overlay.setLayoutConfig(def)
            selectedButton = null
            editBtn.isEnabled = false
            editBtn.alpha = 0.45f
            padModeBtn.text = "Pad: D-Pad"
            Toast.makeText(this, "Restored default layout", Toast.LENGTH_SHORT).show()
        })

        val saveBtn = styledBarButton("Save", accent = true) {
            TouchLayoutConfig.save(this, overlay.getLayoutConfig())
            Toast.makeText(this, "Touch controls saved", Toast.LENGTH_SHORT).show()
            setResult(RESULT_OK)
            finish()
        }
        bar.addView(saveBtn)

        return bar
    }

    private fun showPresetsDialog() {
        val names = arrayOf("Default (Pojav / FCL)", "Modern Thumbstick", "PvP 4-Finger Claw")
        AlertDialog.Builder(this)
            .setTitle("Choose Control Preset")
            .setItems(names) { _, which ->
                val preset = when (which) {
                    1 -> TouchLayoutConfig.presetJoystick()
                    2 -> TouchLayoutConfig.presetPvpClaw()
                    else -> TouchLayoutConfig.presetDefault()
                }
                overlay.setLayoutConfig(preset)
                padModeBtn.text = if (preset.useJoystick) "Pad: Stick" else "Pad: D-Pad"
                selectedButton = null
                editBtn.isEnabled = false
                editBtn.alpha = 0.45f
            }
            .show()
    }

    private fun showAddButtonDialog() {
        val newBtn = TouchButtonConfig(
            id = "custom_${System.currentTimeMillis()}",
            label = "BTN",
            xFrac = 0.5f,
            yFrac = 0.5f,
            widthDp = 56f,
            heightDp = 56f,
            shape = ControlShape.ROUNDED,
            action = ControlAction.KEY,
            code = GlfwKeys.KEY_C,
            toggleable = false,
            visibility = ControlVisibility.IN_GAME,
            passThroughLook = false
        )
        val cur = overlay.getLayoutConfig()
        val updated = cur.copy(presetName = "Custom", buttons = cur.buttons + newBtn)
        overlay.setLayoutConfig(updated)
        overlay.selectedEditId = newBtn.id
        selectedButton = newBtn
        editBtn.isEnabled = true
        editBtn.alpha = 1.0f
        showEditButtonDialog(newBtn)
    }

    private fun showEditButtonDialog(btn: TouchButtonConfig) {
        val container = LinearLayout(this).apply {
            orientation = LinearLayout.VERTICAL
            setPadding(dp(20), dp(12), dp(20), dp(8))
        }

        fun label(text: String) = TextView(this).apply {
            this.text = text
            textSize = 12f
            setPadding(0, dp(8), 0, dp(2))
        }

        val nameInput = EditText(this).apply { setText(btn.label) }
        container.addView(label("Label"))
        container.addView(nameInput)

        val actions = ControlAction.entries
        val actionSpinner = Spinner(this).apply {
            adapter = ArrayAdapter(this@ControlsEditorActivity, android.R.layout.simple_spinner_dropdown_item, actions.map { it.displayName })
            setSelection(actions.indexOf(btn.action).coerceAtLeast(0))
        }
        container.addView(label("Action"))
        container.addView(actionSpinner)

        val keyOptions = GlfwKeys.bindableKeys
        val keySpinner = Spinner(this).apply {
            adapter = ArrayAdapter(this@ControlsEditorActivity, android.R.layout.simple_spinner_dropdown_item, keyOptions.map { it.name })
            setSelection(keyOptions.indexOfFirst { it.code == btn.code }.coerceAtLeast(0))
        }
        container.addView(label("Keyboard Key (when Action = Keyboard Key)"))
        container.addView(keySpinner)

        val mouseLabels = listOf("Left Click (Attack / Primary)", "Right Click (Use / Secondary)", "Middle Click (Pick Block)")
        val mouseSpinner = Spinner(this).apply {
            adapter = ArrayAdapter(this@ControlsEditorActivity, android.R.layout.simple_spinner_dropdown_item, mouseLabels)
            setSelection(btn.code.coerceIn(0, 2))
        }
        container.addView(label("Mouse Button (when Action = Mouse Button)"))
        container.addView(mouseSpinner)

        val shapes = ControlShape.entries
        val shapeSpinner = Spinner(this).apply {
            adapter = ArrayAdapter(this@ControlsEditorActivity, android.R.layout.simple_spinner_dropdown_item, shapes.map { it.displayName })
            setSelection(shapes.indexOf(btn.shape).coerceAtLeast(0))
        }
        container.addView(label("Shape"))
        container.addView(shapeSpinner)

        val visList = ControlVisibility.entries
        val visSpinner = Spinner(this).apply {
            adapter = ArrayAdapter(this@ControlsEditorActivity, android.R.layout.simple_spinner_dropdown_item, visList.map { it.displayName })
            setSelection(visList.indexOf(btn.visibility).coerceAtLeast(0))
        }
        container.addView(label("Visibility"))
        container.addView(visSpinner)

        val widthLabel = label("Width: ${btn.widthDp.toInt()} dp")
        val widthSeek = SeekBar(this).apply {
            max = 128
            progress = (btn.widthDp.toInt() - 32).coerceIn(0, 128)
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, fromUser: Boolean) { widthLabel.text = "Width: ${p + 32} dp" }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        container.addView(widthLabel)
        container.addView(widthSeek)

        val heightLabel = label("Height: ${btn.heightDp.toInt()} dp")
        val heightSeek = SeekBar(this).apply {
            max = 128
            progress = (btn.heightDp.toInt() - 28).coerceIn(0, 128)
            setOnSeekBarChangeListener(object : SeekBar.OnSeekBarChangeListener {
                override fun onProgressChanged(sb: SeekBar?, p: Int, fromUser: Boolean) { heightLabel.text = "Height: ${p + 28} dp" }
                override fun onStartTrackingTouch(sb: SeekBar?) {}
                override fun onStopTrackingTouch(sb: SeekBar?) {}
            })
        }
        container.addView(heightLabel)
        container.addView(heightSeek)

        val toggleBox = CheckBox(this).apply {
            text = "Toggleable (tap to hold on/off)"
            isChecked = btn.toggleable
        }
        container.addView(toggleBox)

        val passLookBox = CheckBox(this).apply {
            text = "Pass-through camera drag while held"
            isChecked = btn.passThroughLook
        }
        container.addView(passLookBox)

        val scroll = ScrollView(this).apply { addView(container) }

        AlertDialog.Builder(this)
            .setTitle("Edit Button: ${btn.label}")
            .setView(scroll)
            .setPositiveButton("Apply") { _, _ ->
                val chosenAction = actions[actionSpinner.selectedItemPosition]
                val chosenCode = when (chosenAction) {
                    ControlAction.KEY -> keyOptions[keySpinner.selectedItemPosition].code
                    ControlAction.MOUSE_BUTTON -> mouseSpinner.selectedItemPosition
                    else -> 0
                }
                val edited = btn.copy(
                    label = nameInput.text.toString().trim().ifEmpty { btn.label },
                    action = chosenAction,
                    code = chosenCode,
                    shape = shapes[shapeSpinner.selectedItemPosition],
                    visibility = visList[visSpinner.selectedItemPosition],
                    widthDp = (widthSeek.progress + 32).toFloat(),
                    heightDp = (heightSeek.progress + 28).toFloat(),
                    toggleable = toggleBox.isChecked,
                    passThroughLook = passLookBox.isChecked
                )
                val cur = overlay.getLayoutConfig()
                val updated = cur.copy(presetName = "Custom", buttons = cur.buttons.map { if (it.id == btn.id) edited else it })
                overlay.setLayoutConfig(updated)
                selectedButton = edited
            }
            .setNeutralButton("Delete") { _, _ ->
                val cur = overlay.getLayoutConfig()
                val updated = cur.copy(presetName = "Custom", buttons = cur.buttons.filterNot { it.id == btn.id })
                overlay.setLayoutConfig(updated)
                selectedButton = null
                overlay.selectedEditId = null
                editBtn.isEnabled = false
                editBtn.alpha = 0.45f
            }
            .setNegativeButton("Cancel", null)
            .show()
    }
}

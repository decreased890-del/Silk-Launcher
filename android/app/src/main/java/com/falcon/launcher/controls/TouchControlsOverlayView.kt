package com.falcon.launcher.controls

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Path
import android.graphics.RectF
import android.util.AttributeSet
import android.view.HapticFeedbackConstants
import android.view.MotionEvent
import android.view.View
import com.falcon.launcher.AndroidSettings
import com.falcon.launcher.GlfwKeys
import com.falcon.launcher.NativeBridge
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.min
import kotlin.math.roundToInt
import kotlin.math.sin

class TouchControlsOverlayView @JvmOverloads constructor(
    context: Context,
    attrs: AttributeSet? = null
) : View(context, attrs) {

    interface HostListener {
        fun onToggleSoftKeyboard()
        fun onOpenQuickMenu()
        fun onVirtualMouseChanged(enabled: Boolean)
        fun onButtonSelectedInEditor(button: TouchButtonConfig?) {}
        fun onLayoutEdited(layout: TouchLayoutConfig) {}
    }

    var hostListener: HostListener? = null
    var editMode: Boolean = false
        set(value) {
            field = value
            if (value) releaseAllInputs()
            invalidate()
        }

    var controlsVisible: Boolean = true
        set(value) {
            field = value
            invalidate()
        }

    var selectedEditId: String? = null
        set(value) {
            field = value
            invalidate()
        }

    private var layoutConfig: TouchLayoutConfig = TouchLayoutConfig.presetDefault()
    private var settings: AndroidSettings = AndroidSettings()
    private var cursorCaptured: Boolean = false
    private var virtualMouseEnabled: Boolean = false

    // Virtual mouse cursor position in view pixels
    private var vMouseX: Float = -1f
    private var vMouseY: Float = -1f

    // Current movement pad key states
    private var padW = false
    private var padA = false
    private var padS = false
    private var padD = false
    private var joyOffsetX = 0f
    private var joyOffsetY = 0f

    // Active states for toggleable & held buttons
    private val activeButtons = mutableSetOf<String>()
    private val toggledButtons = mutableSetOf<String>()

    // Pointer tracking
    private sealed class PointerRole {
        data object MovePad : PointerRole()
        data class Button(val cfg: TouchButtonConfig, var lastX: Float, var lastY: Float) : PointerRole()
        data class Hotbar(var startX: Float, var lastX: Float, var swiped: Boolean, var slot: Int) : PointerRole()
        data class CameraLook(var lastX: Float, var lastY: Float, val downX: Float, val downY: Float, val downTime: Long) : PointerRole()
        data class MenuDirect(var downX: Float, var downY: Float) : PointerRole()
        data class MenuVirtualMouse(var lastX: Float, var lastY: Float, val downX: Float, val downY: Float, val downTime: Long, var moved: Boolean) : PointerRole()
        data class EditDragButton(val id: String, var offsetX: Float, var offsetY: Float) : PointerRole()
        data class EditDragMovePad(var offsetX: Float, var offsetY: Float) : PointerRole()
    }

    private val pointers = mutableMapOf<Int, PointerRole>()

    // Paints
    private val density = resources.displayMetrics.density
    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE }
    private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE
        textAlign = Paint.Align.CENTER
        isFakeBoldText = true
    }
    private val gridPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.argb(42, 255, 255, 255)
        strokeWidth = 1f
    }
    private val cursorPath = Path()
    private val tmpRect = RectF()

    fun setLayoutConfig(cfg: TouchLayoutConfig) {
        releaseAllInputs()
        layoutConfig = cfg
        invalidate()
    }

    fun getLayoutConfig(): TouchLayoutConfig = layoutConfig

    fun setAndroidSettings(newSettings: AndroidSettings) {
        settings = newSettings
        virtualMouseEnabled = newSettings.virtualMouseInMenus
        invalidate()
    }

    fun setCursorCaptured(captured: Boolean) {
        if (cursorCaptured == captured) return
        releaseAllInputs()
        cursorCaptured = captured
        if (!captured && vMouseX < 0f && width > 0 && height > 0) {
            vMouseX = width * 0.5f
            vMouseY = height * 0.5f
            NativeBridge.nativeInputCursorPos(vMouseX.toDouble(), vMouseY.toDouble())
        }
        invalidate()
    }

    fun isVirtualMouseEnabled(): Boolean = virtualMouseEnabled

    fun toggleVirtualMouse() {
        virtualMouseEnabled = !virtualMouseEnabled
        if (vMouseX < 0f && width > 0 && height > 0) {
            vMouseX = width * 0.5f
            vMouseY = height * 0.5f
        }
        hostListener?.onVirtualMouseChanged(virtualMouseEnabled)
        invalidate()
    }

    fun releaseAllInputs() {
        setMoveKeys(false, false, false, false)
        joyOffsetX = 0f
        joyOffsetY = 0f
        for (btnId in activeButtons.toList()) {
            layoutConfig.buttons.firstOrNull { it.id == btnId }?.let { releaseButtonInput(it) }
        }
        activeButtons.clear()
        for (btnId in toggledButtons.toList()) {
            layoutConfig.buttons.firstOrNull { it.id == btnId }?.let { releaseButtonInput(it) }
        }
        toggledButtons.clear()
        pointers.clear()
        invalidate()
    }

    private fun dp(value: Float): Float = value * density * settings.buttonScale

    private fun buttonRect(btn: TouchButtonConfig): RectF {
        val cx = btn.xFrac * width
        val cy = btn.yFrac * height
        val w = dp(btn.widthDp)
        val h = dp(btn.heightDp)
        return RectF(cx - w * 0.5f, cy - h * 0.5f, cx + w * 0.5f, cy + h * 0.5f)
    }

    private fun movePadRect(): RectF {
        val cx = layoutConfig.movePadXFrac * width
        val cy = layoutConfig.movePadYFrac * height
        val s = dp(layoutConfig.movePadSizeDp)
        return RectF(cx - s * 0.5f, cy - s * 0.5f, cx + s * 0.5f, cy + s * 0.5f)
    }

    private fun hotbarRect(): RectF {
        // Matches Minecraft Java's centered bottom 9-slot hotbar footprint
        val barW = min(width * 0.48f, 380f * density)
        val barH = 44f * density
        val left = (width - barW) * 0.5f
        val bottom = height - 4f * density
        return RectF(left, bottom - barH, left + barW, bottom)
    }

    private fun isButtonVisible(btn: TouchButtonConfig): Boolean {
        if (editMode) return true
        if (!controlsVisible && btn.action != ControlAction.OPEN_MENU) return false
        return when (btn.visibility) {
            ControlVisibility.ALWAYS -> true
            ControlVisibility.IN_GAME -> cursorCaptured
            ControlVisibility.IN_MENU -> !cursorCaptured
        }
    }

    private fun isMovePadVisible(): Boolean = editMode || (controlsVisible && cursorCaptured)

    private fun isHotbarVisible(): Boolean = !editMode && controlsVisible && cursorCaptured && layoutConfig.showHotbarStrip && settings.showHotbarTouch

    private fun performHaptic() {
        if (settings.hapticFeedback) {
            performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY)
        }
    }

    // ---- Drawing ----------------------------------------------------------------------------------------------------------------------------------------

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        if (width <= 0 || height <= 0) return

        val baseAlpha = if (editMode) 0.92f else settings.buttonOpacity

        if (editMode) {
            drawEditorGrid(canvas)
        }

        if (isMovePadVisible()) {
            drawMovePad(canvas, baseAlpha)
        }

        if (isHotbarVisible()) {
            drawHotbarOverlay(canvas, baseAlpha * 0.45f)
        }

        for (btn in layoutConfig.buttons) {
            if (!isButtonVisible(btn)) continue
            drawControlButton(canvas, btn, baseAlpha)
        }

        if (!editMode && !cursorCaptured && virtualMouseEnabled && vMouseX >= 0f && vMouseY >= 0f) {
            drawVirtualCursor(canvas, vMouseX, vMouseY)
        }
    }

    private fun drawEditorGrid(canvas: Canvas) {
        val cols = 20
        val rows = 12
        for (i in 1 until cols) {
            val x = width * i / cols.toFloat()
            canvas.drawLine(x, 0f, x, height.toFloat(), gridPaint)
        }
        for (j in 1 until rows) {
            val y = height * j / rows.toFloat()
            canvas.drawLine(0f, y, width.toFloat(), y, gridPaint)
        }
    }

    private fun drawMovePad(canvas: Canvas, alpha: Float) {
        val rect = movePadRect()
        val selected = editMode && selectedEditId == "__movepad__"

        if (layoutConfig.useJoystick) {
            val cx = rect.centerX()
            val cy = rect.centerY()
            val outerR = rect.width() * 0.48f
            val knobR = outerR * 0.36f

            fillPaint.color = Color.argb((alpha * 110).roundToInt(), 18, 12, 16)
            canvas.drawCircle(cx, cy, outerR, fillPaint)

            strokePaint.strokeWidth = (if (selected) 3f else 1.5f) * density
            strokePaint.color = if (selected) Color.rgb(214, 59, 73) else Color.argb((alpha * 185).roundToInt(), 255, 255, 255)
            canvas.drawCircle(cx, cy, outerR, strokePaint)

            // Direction ticks
            textPaint.textSize = 11f * density
            textPaint.color = Color.argb((alpha * 150).roundToInt(), 240, 235, 238)
            val tickDist = outerR * 0.72f
            canvas.drawText("▲", cx, cy - tickDist + 4f * density, textPaint)
            canvas.drawText("▼", cx, cy + tickDist + 4f * density, textPaint)
            canvas.drawText("◀", cx - tickDist, cy + 4f * density, textPaint)
            canvas.drawText("▶", cx + tickDist, cy + 4f * density, textPaint)

            // Knob
            val kx = cx + joyOffsetX * (outerR - knobR)
            val ky = cy + joyOffsetY * (outerR - knobR)
            val active = padW || padA || padS || padD
            fillPaint.color = if (active) Color.argb((alpha * 220).roundToInt(), 214, 59, 73) else Color.argb((alpha * 185).roundToInt(), 235, 228, 232)
            canvas.drawCircle(kx, ky, knobR, fillPaint)
            strokePaint.strokeWidth = 1.5f * density
            strokePaint.color = Color.argb((alpha * 220).roundToInt(), 255, 255, 255)
            canvas.drawCircle(kx, ky, knobR, strokePaint)
        } else {
            val cell = rect.width() / 3f
            val gap = 3f * density
            val r = 10f * density
            fun drawCell(col: Int, row: Int, label: String, pressed: Boolean) {
                tmpRect.set(
                    rect.left + col * cell + gap,
                    rect.top + row * cell + gap,
                    rect.left + (col + 1) * cell - gap,
                    rect.top + (row + 1) * cell - gap
                )
                fillPaint.color = if (pressed) {
                    Color.argb((alpha * 215).roundToInt(), 214, 59, 73)
                } else {
                    Color.argb((alpha * 135).roundToInt(), 18, 12, 16)
                }
                canvas.drawRoundRect(tmpRect, r, r, fillPaint)
                strokePaint.strokeWidth = (if (selected) 2.5f else 1.3f) * density
                strokePaint.color = if (selected) {
                    Color.rgb(214, 59, 73)
                } else if (pressed) {
                    Color.argb((alpha * 245).roundToInt(), 255, 190, 196)
                } else {
                    Color.argb((alpha * 165).roundToInt(), 255, 255, 255)
                }
                canvas.drawRoundRect(tmpRect, r, r, strokePaint)
                textPaint.textSize = (cell * 0.34f).coerceIn(11f * density, 18f * density)
                textPaint.color = Color.argb((alpha * 255).roundToInt().coerceIn(80, 255), 255, 255, 255)
                val baseline = tmpRect.centerY() - (textPaint.descent() + textPaint.ascent()) * 0.5f
                canvas.drawText(label, tmpRect.centerX(), baseline, textPaint)
            }
            drawCell(1, 0, "▲", padW)
            drawCell(0, 1, "◀", padA)
            drawCell(2, 1, "▶", padD)
            drawCell(1, 2, "▼", padS)
            // Subtle center badge
            tmpRect.set(rect.left + cell + gap, rect.top + cell + gap, rect.left + 2 * cell - gap, rect.top + 2 * cell - gap)
            fillPaint.color = Color.argb((alpha * 70).roundToInt(), 18, 12, 16)
            canvas.drawRoundRect(tmpRect, r, r, fillPaint)
        }
    }

    private fun drawHotbarOverlay(canvas: Canvas, alpha: Float) {
        val rect = hotbarRect()
        val slotW = rect.width() / 9f
        strokePaint.strokeWidth = 1f * density
        strokePaint.color = Color.argb((alpha * 120).roundToInt(), 255, 255, 255)
        canvas.drawRoundRect(rect, 6f * density, 6f * density, strokePaint)
        for (i in 1 until 9) {
            val x = rect.left + i * slotW
            canvas.drawLine(x, rect.top + 4f * density, x, rect.bottom - 4f * density, strokePaint)
        }
    }

    private fun drawControlButton(canvas: Canvas, btn: TouchButtonConfig, alpha: Float) {
        val rect = buttonRect(btn)
        val pressed = activeButtons.contains(btn.id) || toggledButtons.contains(btn.id) ||
            (btn.action == ControlAction.TOGGLE_MOUSE_MODE && virtualMouseEnabled)
        val selected = editMode && selectedEditId == btn.id

        fillPaint.color = when {
            selected -> Color.argb(210, 214, 59, 73)
            pressed -> Color.argb((alpha * 220).roundToInt(), 214, 59, 73)
            else -> Color.argb((alpha * 140).roundToInt(), 18, 12, 16)
        }
        strokePaint.strokeWidth = (if (selected) 2.6f else 1.4f) * density
        strokePaint.color = when {
            selected -> Color.WHITE
            pressed -> Color.argb((alpha * 250).roundToInt(), 255, 196, 202)
            else -> Color.argb((alpha * 170).roundToInt(), 255, 255, 255)
        }

        when (btn.shape) {
            ControlShape.CIRCLE -> {
                val radius = min(rect.width(), rect.height()) * 0.5f
                canvas.drawCircle(rect.centerX(), rect.centerY(), radius, fillPaint)
                canvas.drawCircle(rect.centerX(), rect.centerY(), radius, strokePaint)
            }
            ControlShape.PILL -> {
                val radius = rect.height() * 0.5f
                canvas.drawRoundRect(rect, radius, radius, fillPaint)
                canvas.drawRoundRect(rect, radius, radius, strokePaint)
            }
            ControlShape.ROUNDED -> {
                val radius = 10f * density
                canvas.drawRoundRect(rect, radius, radius, fillPaint)
                canvas.drawRoundRect(rect, radius, radius, strokePaint)
            }
        }

        val maxTextSize = min(rect.height() * 0.42f, rect.width() * 0.34f).coerceIn(10f * density, 16f * density)
        textPaint.textSize = maxTextSize
        textPaint.color = Color.argb((alpha * 255).roundToInt().coerceIn(95, 255), 255, 255, 255)
        val baseline = rect.centerY() - (textPaint.descent() + textPaint.ascent()) * 0.5f
        canvas.drawText(btn.label, rect.centerX(), baseline, textPaint)
    }

    private fun drawVirtualCursor(canvas: Canvas, x: Float, y: Float) {
        val s = 18f * density
        cursorPath.reset()
        cursorPath.moveTo(x, y)
        cursorPath.lineTo(x, y + s)
        cursorPath.lineTo(x + s * 0.32f, y + s * 0.72f)
        cursorPath.lineTo(x + s * 0.68f, y + s * 0.72f)
        cursorPath.close()

        fillPaint.color = Color.WHITE
        canvas.drawPath(cursorPath, fillPaint)
        strokePaint.color = Color.rgb(18, 12, 16)
        strokePaint.strokeWidth = 1.6f * density
        canvas.drawPath(cursorPath, strokePaint)
    }

    // ---- Touch Input Dispatch ---------------------------------------------------------------------------------------------------------------------------

    override fun onTouchEvent(event: MotionEvent): Boolean {
        val action = event.actionMasked
        val idx = event.actionIndex
        val pointerId = event.getPointerId(idx)

        when (action) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val x = event.getX(idx)
                val y = event.getY(idx)
                if (editMode) {
                    handleEditorDown(pointerId, x, y)
                } else {
                    handleGameDown(pointerId, x, y, event.eventTime)
                }
            }
            MotionEvent.ACTION_MOVE -> {
                for (i in 0 until event.pointerCount) {
                    val pid = event.getPointerId(i)
                    val x = event.getX(i)
                    val y = event.getY(i)
                    if (editMode) {
                        handleEditorMove(pid, x, y)
                    } else {
                        handleGameMove(pid, x, y)
                    }
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP, MotionEvent.ACTION_CANCEL -> {
                val x = event.getX(idx)
                val y = event.getY(idx)
                if (editMode) {
                    handleEditorUp(pointerId)
                } else {
                    handleGameUp(pointerId, x, y, event.eventTime, action == MotionEvent.ACTION_CANCEL)
                }
            }
        }
        invalidate()
        return true
    }

    private fun handleGameDown(pid: Int, x: Float, y: Float, timeMs: Long) {
        // 1. Check visible control buttons (topmost last-drawn first)
        for (i in layoutConfig.buttons.indices.reversed()) {
            val btn = layoutConfig.buttons[i]
            if (!isButtonVisible(btn)) continue
            if (buttonRect(btn).contains(x, y)) {
                performHaptic()
                pressButton(btn)
                pointers[pid] = PointerRole.Button(btn, x, y)
                return
            }
        }

        // 2. Check Move Pad (D-Pad / Joystick)
        if (isMovePadVisible() && movePadRect().contains(x, y)) {
            performHaptic()
            updateMovePadFromPoint(x, y)
            pointers[pid] = PointerRole.MovePad
            return
        }

        // 3. Check 9-slot Hotbar strip
        if (isHotbarVisible() && hotbarRect().contains(x, y)) {
            val rect = hotbarRect()
            val slot = (((x - rect.left) / rect.width()) * 9f).toInt().coerceIn(0, 8)
            pointers[pid] = PointerRole.Hotbar(x, x, false, slot)
            return
        }

        // 4. Open screen area: In-Game Camera Look vs Menu Direct/Virtual Mouse
        if (cursorCaptured) {
            pointers[pid] = PointerRole.CameraLook(x, y, x, y, timeMs)
        } else if (virtualMouseEnabled) {
            if (vMouseX < 0f || vMouseY < 0f) {
                vMouseX = width * 0.5f
                vMouseY = height * 0.5f
            }
            pointers[pid] = PointerRole.MenuVirtualMouse(x, y, x, y, timeMs, false)
        } else {
            // Direct touch in menu / inventory
            NativeBridge.nativeInputCursorPos(x.toDouble(), y.toDouble())
            NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, GlfwKeys.PRESS)
            pointers[pid] = PointerRole.MenuDirect(x, y)
        }
    }

    private fun handleGameMove(pid: Int, x: Float, y: Float) {
        when (val role = pointers[pid] ?: return) {
            is PointerRole.MovePad -> updateMovePadFromPoint(x, y)
            is PointerRole.Button -> {
                if (role.cfg.passThroughLook && cursorCaptured) {
                    sendCameraDelta(x - role.lastX, y - role.lastY)
                }
                role.lastX = x
                role.lastY = y
            }
            is PointerRole.Hotbar -> {
                val dx = x - role.lastX
                if (abs(x - role.startX) > 22f * density) {
                    role.swiped = true
                    if (abs(dx) > 24f * density) {
                        NativeBridge.nativeInputScroll(0.0, if (dx > 0) -1.0 else 1.0)
                        role.lastX = x
                    }
                }
            }
            is PointerRole.CameraLook -> {
                sendCameraDelta(x - role.lastX, y - role.lastY)
                role.lastX = x
                role.lastY = y
            }
            is PointerRole.MenuDirect -> {
                NativeBridge.nativeInputCursorPos(x.toDouble(), y.toDouble())
            }
            is PointerRole.MenuVirtualMouse -> {
                val dx = x - role.lastX
                val dy = y - role.lastY
                if (hypot((x - role.downX).toDouble(), (y - role.downY).toDouble()) > 6f * density) {
                    role.moved = true
                }
                vMouseX = (vMouseX + dx * 1.25f).coerceIn(0f, width.toFloat())
                vMouseY = (vMouseY + dy * 1.25f).coerceIn(0f, height.toFloat())
                NativeBridge.nativeInputCursorPos(vMouseX.toDouble(), vMouseY.toDouble())
                role.lastX = x
                role.lastY = y
            }
            else -> {}
        }
    }

    private fun handleGameUp(pid: Int, x: Float, y: Float, timeMs: Long, cancelled: Boolean) {
        when (val role = pointers.remove(pid) ?: return) {
            is PointerRole.MovePad -> {
                setMoveKeys(false, false, false, false)
                joyOffsetX = 0f
                joyOffsetY = 0f
            }
            is PointerRole.Button -> {
                releaseButton(role.cfg)
            }
            is PointerRole.Hotbar -> {
                if (!cancelled && !role.swiped) {
                    performHaptic()
                    val key = GlfwKeys.KEY_1 + role.slot
                    NativeBridge.nativeInputKey(key, GlfwKeys.PRESS, 0)
                    NativeBridge.nativeInputKey(key, GlfwKeys.RELEASE, 0)
                }
            }
            is PointerRole.CameraLook -> {
                // Quick tap on open screen in-game performs a single primary swing (like Bedrock/Pojav)
                if (!cancelled) {
                    val dist = hypot((x - role.downX).toDouble(), (y - role.downY).toDouble())
                    val elapsed = timeMs - role.downTime
                    if (dist < 10f * density && elapsed < 220L) {
                        NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, GlfwKeys.PRESS)
                        NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, GlfwKeys.RELEASE)
                    }
                }
            }
            is PointerRole.MenuDirect -> {
                NativeBridge.nativeInputCursorPos(x.toDouble(), y.toDouble())
                NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, GlfwKeys.RELEASE)
            }
            is PointerRole.MenuVirtualMouse -> {
                if (!cancelled && !role.moved && (timeMs - role.downTime) < 260L) {
                    NativeBridge.nativeInputCursorPos(vMouseX.toDouble(), vMouseY.toDouble())
                    NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, GlfwKeys.PRESS)
                    NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, GlfwKeys.RELEASE)
                }
            }
            else -> {}
        }
    }

    private fun sendCameraDelta(dxPx: Float, dyPx: Float) {
        // Normalize against screen density so look speed feels consistent across 1080p and 4K displays
        val scale = (0.55f / (density / 2.5f).coerceIn(0.6f, 2.2f)) * settings.sensitivity
        val finalDy = if (settings.invertLookY) -dyPx * scale else dyPx * scale
        NativeBridge.nativeInputCursorDelta((dxPx * scale).toDouble(), finalDy.toDouble())
    }

    private fun updateMovePadFromPoint(x: Float, y: Float) {
        val rect = movePadRect()
        val cx = rect.centerX()
        val cy = rect.centerY()
        val dx = x - cx
        val dy = y - cy
        val maxR = rect.width() * 0.45f
        val dist = hypot(dx.toDouble(), dy.toDouble()).toFloat()

        if (layoutConfig.useJoystick) {
            val clamped = min(dist, maxR)
            val angle = atan2(dy.toDouble(), dx.toDouble())
            joyOffsetX = if (maxR > 0f) (cos(angle) * clamped / maxR).toFloat() else 0f
            joyOffsetY = if (maxR > 0f) (sin(angle) * clamped / maxR).toFloat() else 0f
            val dead = 0.22f
            setMoveKeys(
                w = joyOffsetY < -dead,
                a = joyOffsetX < -dead,
                s = joyOffsetY > dead,
                d = joyOffsetX > dead
            )
        } else {
            val cell = rect.width() / 3f
            val relX = x - rect.left
            val relY = y - rect.top
            val w = relY < cell * 1.15f && relX > cell * 0.4f && relX < cell * 2.6f
            val s = relY > cell * 1.85f && relX > cell * 0.4f && relX < cell * 2.6f
            val a = relX < cell * 1.15f && relY > cell * 0.4f && relY < cell * 2.6f
            val d = relX > cell * 1.85f && relY > cell * 0.4f && relY < cell * 2.6f
            setMoveKeys(w, a, s, d)
        }
    }

    private fun setMoveKeys(w: Boolean, a: Boolean, s: Boolean, d: Boolean) {
        if (w != padW) {
            padW = w
            NativeBridge.nativeInputKey(GlfwKeys.KEY_W, if (w) GlfwKeys.PRESS else GlfwKeys.RELEASE, 0)
        }
        if (a != padA) {
            padA = a
            NativeBridge.nativeInputKey(GlfwKeys.KEY_A, if (a) GlfwKeys.PRESS else GlfwKeys.RELEASE, 0)
        }
        if (s != padS) {
            padS = s
            NativeBridge.nativeInputKey(GlfwKeys.KEY_S, if (s) GlfwKeys.PRESS else GlfwKeys.RELEASE, 0)
        }
        if (d != padD) {
            padD = d
            NativeBridge.nativeInputKey(GlfwKeys.KEY_D, if (d) GlfwKeys.PRESS else GlfwKeys.RELEASE, 0)
        }
    }

    private fun pressButton(btn: TouchButtonConfig) {
        when (btn.action) {
            ControlAction.OPEN_KEYBOARD -> {
                activeButtons.add(btn.id)
                hostListener?.onToggleSoftKeyboard()
                return
            }
            ControlAction.TOGGLE_MOUSE_MODE -> {
                activeButtons.add(btn.id)
                toggleVirtualMouse()
                return
            }
            ControlAction.OPEN_MENU -> {
                activeButtons.add(btn.id)
                hostListener?.onOpenQuickMenu()
                return
            }
            ControlAction.CHAT_AND_KEYBOARD -> {
                activeButtons.add(btn.id)
                NativeBridge.nativeInputKey(GlfwKeys.KEY_T, GlfwKeys.PRESS, 0)
                NativeBridge.nativeInputKey(GlfwKeys.KEY_T, GlfwKeys.RELEASE, 0)
                hostListener?.onToggleSoftKeyboard()
                return
            }
            ControlAction.SCROLL_UP -> {
                activeButtons.add(btn.id)
                NativeBridge.nativeInputScroll(0.0, 1.0)
                return
            }
            ControlAction.SCROLL_DOWN -> {
                activeButtons.add(btn.id)
                NativeBridge.nativeInputScroll(0.0, -1.0)
                return
            }
            ControlAction.KEY, ControlAction.MOUSE_BUTTON -> {
                if (btn.toggleable) {
                    if (toggledButtons.contains(btn.id)) {
                        toggledButtons.remove(btn.id)
                        releaseButtonInput(btn)
                    } else {
                        toggledButtons.add(btn.id)
                        pressButtonInput(btn)
                    }
                } else {
                    activeButtons.add(btn.id)
                    pressButtonInput(btn)
                }
            }
        }
    }

    private fun releaseButton(btn: TouchButtonConfig) {
        activeButtons.remove(btn.id)
        if (!btn.toggleable && (btn.action == ControlAction.KEY || btn.action == ControlAction.MOUSE_BUTTON)) {
            releaseButtonInput(btn)
        }
    }

    private fun pressButtonInput(btn: TouchButtonConfig) {
        when (btn.action) {
            ControlAction.KEY -> NativeBridge.nativeInputKey(btn.code, GlfwKeys.PRESS, 0)
            ControlAction.MOUSE_BUTTON -> NativeBridge.nativeInputMouseButton(btn.code, GlfwKeys.PRESS)
            else -> {}
        }
    }

    private fun releaseButtonInput(btn: TouchButtonConfig) {
        when (btn.action) {
            ControlAction.KEY -> NativeBridge.nativeInputKey(btn.code, GlfwKeys.RELEASE, 0)
            ControlAction.MOUSE_BUTTON -> NativeBridge.nativeInputMouseButton(btn.code, GlfwKeys.RELEASE)
            else -> {}
        }
    }

    // ---- Visual Editor Drag-and-Drop --------------------------------------------------------------------------------------------------------------------

    private fun handleEditorDown(pid: Int, x: Float, y: Float) {
        for (i in layoutConfig.buttons.indices.reversed()) {
            val btn = layoutConfig.buttons[i]
            val rect = buttonRect(btn)
            if (rect.contains(x, y)) {
                selectedEditId = btn.id
                hostListener?.onButtonSelectedInEditor(btn)
                pointers[pid] = PointerRole.EditDragButton(btn.id, x - rect.centerX(), y - rect.centerY())
                return
            }
        }
        val pad = movePadRect()
        if (pad.contains(x, y)) {
            selectedEditId = "__movepad__"
            hostListener?.onButtonSelectedInEditor(null)
            pointers[pid] = PointerRole.EditDragMovePad(x - pad.centerX(), y - pad.centerY())
            return
        }
        selectedEditId = null
        hostListener?.onButtonSelectedInEditor(null)
    }

    private fun handleEditorMove(pid: Int, x: Float, y: Float) {
        if (width <= 0 || height <= 0) return
        when (val role = pointers[pid] ?: return) {
            is PointerRole.EditDragButton -> {
                val nx = ((x - role.offsetX) / width).coerceIn(0.03f, 0.97f)
                val ny = ((y - role.offsetY) / height).coerceIn(0.04f, 0.96f)
                val updated = layoutConfig.buttons.map {
                    if (it.id == role.id) it.copy(xFrac = nx, yFrac = ny) else it
                }
                layoutConfig = layoutConfig.copy(presetName = "Custom", buttons = updated)
                hostListener?.onLayoutEdited(layoutConfig)
            }
            is PointerRole.EditDragMovePad -> {
                val nx = ((x - role.offsetX) / width).coerceIn(0.08f, 0.92f)
                val ny = ((y - role.offsetY) / height).coerceIn(0.16f, 0.88f)
                layoutConfig = layoutConfig.copy(presetName = "Custom", movePadXFrac = nx, movePadYFrac = ny)
                hostListener?.onLayoutEdited(layoutConfig)
            }
            else -> {}
        }
    }

    private fun handleEditorUp(pid: Int) {
        pointers.remove(pid)
    }
}

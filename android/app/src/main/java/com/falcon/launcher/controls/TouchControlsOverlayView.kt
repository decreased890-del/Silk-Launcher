package com.falcon.launcher.controls

import android.content.Context
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Typeface
import android.os.SystemClock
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
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/**
 * Full 1:1 MJLauncher / MojoLauncher touch controls runtime overlay:
 *  - Standard buttons with up to 4 simultaneous keycodes + all negative SpecialKeycodes (-1..-10)
 *  - Collapsible Drawers (UP / DOWN / LEFT / RIGHT / FREE)
 *  - 8-way Joysticks with deadzone + forward sprint-lock
 *  - Toggle latch, swipe-across (for D-pad), pass-through camera drag (for PvP PRI/SEC),
 *    hideable HUD toggle (-2), displayInGame / displayInMenu filtering, custom bgColor/stroke/radius/opacity
 *  - Bottom Hotbar 1-9 touch strip, Virtual Mouse pointer in menus, and smooth multi-touch camera look
 */
class TouchControlsOverlayView @JvmOverloads constructor(
    context: Context,
    attrs: AttributeSet? = null
) : View(context, attrs) {

    interface HostListener {
        fun onToggleSoftKeyboard()
        fun onOpenQuickMenu()
        fun onVirtualMouseChanged(enabled: Boolean)
    }

    var hostListener: HostListener? = null

    private var layoutConfig: MojoControlLayout = ControlLayoutManager.builtinDefaultMojoLayout()
    private var settings: AndroidSettings = AndroidSettings()
    private var cursorCaptured: Boolean = false
    private var controlsHidden: Boolean = false

    var controlsVisible: Boolean
        get() = !controlsHidden
        set(value) {
            controlsHidden = !value
            rebuildRects()
            invalidate()
        }

    fun isVirtualMouseEnabled(): Boolean = settings.virtualMouseInMenus

    fun toggleVirtualMouse() {
        val next = !settings.virtualMouseInMenus
        settings = settings.copy(virtualMouseInMenus = next)
        hostListener?.onVirtualMouseChanged(next)
        invalidate()
    }

    // Resolved screen rects (rebuilt on layout/config/drawer toggle)
    private data class LiveButton(
        val config: MojoControlButton,
        val rect: RectF,
        val isDrawerToggle: Boolean = false,
        val drawerId: String? = null
    )

    private data class LiveJoystick(
        val config: MojoControlJoystick,
        val rect: RectF
    )

    private val liveButtons = mutableListOf<LiveButton>()
    private val liveJoysticks = mutableListOf<LiveJoystick>()
    private val openDrawers = mutableSetOf<String>()

    // Active pointer tracking
    private val pointerToButton = mutableMapOf<Int, LiveButton>()
    private val pointerToJoystick = mutableMapOf<Int, LiveJoystick>()
    private val pointerPassThruLook = mutableMapOf<Int, Pair<Float, Float>>()
    private var lookPointerId: Int = MotionEvent.INVALID_POINTER_ID
    private var lookLastX = 0f
    private var lookLastY = 0f
    private var lookDownX = 0f
    private var lookDownY = 0f
    private var lookDownTime = 0L
    private var lookMoved = false
    private var lookLongPressFired = false

    // Toggle states & joystick WASD state
    private val toggledButtons = mutableSetOf<String>()
    private val toggledButtonConfigs = mutableMapOf<String, MojoControlButton>()
    private val pressedButtonIds = mutableSetOf<String>()
    private val activeJoyOffsets = mutableMapOf<String, Pair<Float, Float>>()
    private val joyForwardLocked = mutableSetOf<String>()
    private var joyW = false
    private var joyA = false
    private var joyS = false
    private var joyD = false
    private var joySprint = false

    // Reference-counted held inputs currently sent to native bridge.
    // Diffing against the union of all active pointers + toggled buttons + joystick prevents
    // swiping from W -> W+A or strafing on the joystick from sending spurious RELEASE events that break sprint.
    private val sentKeys = mutableSetOf<Int>()
    private val sentMouseButtons = mutableSetOf<Int>()
    private var visualDirty = false

    // Virtual mouse & direct menu touch state
    private var vMouseX = 0f
    private var vMouseY = 0f
    private var vMousePointerId = MotionEvent.INVALID_POINTER_ID
    private var vMouseLastX = 0f
    private var vMouseLastY = 0f
    private var vMouseDownX = 0f
    private var vMouseDownY = 0f
    private var vMouseMoved = false
    private var menuLongPressRightFired = false
    private var directTouchLeftDown = false

    // Hotbar strip (aligned to Minecraft's exact 182x22 * guiScale hotbar)
    private val hotbarRects = Array(9) { RectF() }
    private var selectedHotbarSlot = 0

    private val fillPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val strokePaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.STROKE }
    private val textPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = Color.WHITE
        textAlign = Paint.Align.CENTER
        typeface = Typeface.create(Typeface.SANS_SERIF, Typeface.BOLD)
    }
    private val cursorPaint = Paint(Paint.ANTI_ALIAS_FLAG).apply { style = Paint.Style.FILL }
    private val dp get() = resources.displayMetrics.density

    private val longPressRunnable = Runnable {
        if (lookPointerId != MotionEvent.INVALID_POINTER_ID && !lookMoved && cursorCaptured) {
            lookLongPressFired = true
            NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, GlfwKeys.PRESS)
            hapticTick()
        }
    }

    // Direct-touch menu long-press = Right-Click (split stack / place single item) just like Java launchers
    private val menuRightClickRunnable = Runnable {
        if (vMousePointerId != MotionEvent.INVALID_POINTER_ID && !cursorCaptured && !vMouseMoved && !settings.virtualMouseInMenus) {
            menuLongPressRightFired = true
            if (directTouchLeftDown) {
                NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, GlfwKeys.RELEASE)
                directTouchLeftDown = false
            }
            NativeBridge.nativeInputCursorPos(vMouseDownX.toDouble(), vMouseDownY.toDouble())
            NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_RIGHT, GlfwKeys.PRESS)
            NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_RIGHT, GlfwKeys.RELEASE)
            hapticTick()
        }
    }

    fun setLayoutConfig(cfg: MojoControlLayout) {
        releaseAllInputs()
        layoutConfig = cfg
        controlsHidden = false
        rebuildRects()
        invalidate()
    }

    fun setAndroidSettings(s: AndroidSettings) {
        settings = s
        rebuildRects()
        invalidate()
    }

    fun setCursorCaptured(captured: Boolean) {
        if (cursorCaptured == captured) return
        releaseAllInputs()
        cursorCaptured = captured
        if (!captured && width > 0 && height > 0) {
            vMouseX = width * 0.5f
            vMouseY = height * 0.5f
            NativeBridge.nativeInputCursorPos(vMouseX.toDouble(), vMouseY.toDouble())
        }
        rebuildRects()
        invalidate()
    }

    override fun onSizeChanged(w: Int, h: Int, oldw: Int, oldh: Int) {
        super.onSizeChanged(w, h, oldw, oldh)
        if (vMouseX == 0f && vMouseY == 0f) {
            vMouseX = w * 0.5f
            vMouseY = h * 0.5f
        }
        rebuildRects()
    }

    private fun shouldDisplay(inGame: Boolean, inMenu: Boolean, hideable: Boolean): Boolean {
        if (controlsHidden && hideable) return false
        return if (cursorCaptured) inGame else inMenu
    }

    private fun rebuildRects() {
        liveButtons.clear()
        liveJoysticks.clear()
        val w = width.toFloat()
        val h = height.toFloat()
        if (w <= 0f || h <= 0f) return
        val scale = settings.buttonScale.coerceIn(0.6f, 1.6f)

        // Standard buttons
        for (btn in layoutConfig.buttons) {
            if (!shouldDisplay(btn.displayInGame, btn.displayInMenu, btn.isHideable)) continue
            val r = btn.resolveRectPx(w, h, dp, scale)
            liveButtons.add(LiveButton(btn, RectF(r[0], r[1], r[2], r[3])))
        }

        // Collapsible Drawers + their expanded child buttons
        val gap = 6f * dp * scale
        for (drawer in layoutConfig.drawers) {
            val parent = drawer.properties
            if (!shouldDisplay(parent.displayInGame, parent.displayInMenu, parent.isHideable)) continue
            val pr = parent.resolveRectPx(w, h, dp, scale)
            val parentRect = RectF(pr[0], pr[1], pr[2], pr[3])
            liveButtons.add(LiveButton(parent, parentRect, isDrawerToggle = true, drawerId = drawer.id))

            if (openDrawers.contains(drawer.id)) {
                var curX = parentRect.left
                var curY = parentRect.top
                for (sub in drawer.buttonProperties) {
                    if (!shouldDisplay(sub.displayInGame, sub.displayInMenu, sub.isHideable)) continue
                    val subRect = if (drawer.orientation == DrawerOrientation.FREE) {
                        val sr = sub.resolveRectPx(w, h, dp, scale)
                        RectF(sr[0], sr[1], sr[2], sr[3])
                    } else {
                        val sw = (sub.widthDp * dp * scale).coerceAtLeast(24f * dp)
                        val sh = (sub.heightDp * dp * scale).coerceAtLeast(20f * dp)
                        when (drawer.orientation) {
                            DrawerOrientation.UP -> {
                                curY -= (sh + gap)
                                RectF(parentRect.centerX() - sw * 0.5f, curY, parentRect.centerX() + sw * 0.5f, curY + sh)
                            }
                            DrawerOrientation.DOWN -> {
                                curY = (if (curY == parentRect.top) parentRect.bottom else curY) + gap
                                val r = RectF(parentRect.centerX() - sw * 0.5f, curY, parentRect.centerX() + sw * 0.5f, curY + sh)
                                curY = r.bottom
                                r
                            }
                            DrawerOrientation.LEFT -> {
                                curX -= (sw + gap)
                                RectF(curX, parentRect.centerY() - sh * 0.5f, curX + sw, parentRect.centerY() + sh * 0.5f)
                            }
                            DrawerOrientation.RIGHT -> {
                                curX = (if (curX == parentRect.left) parentRect.right else curX) + gap
                                val r = RectF(curX, parentRect.centerY() - sh * 0.5f, curX + sw, parentRect.centerY() + sh * 0.5f)
                                curX = r.right
                                r
                            }
                            DrawerOrientation.FREE -> RectF()
                        }
                    }
                    // Keep sub-buttons on-screen
                    val dx = when {
                        subRect.left < 2f -> 2f - subRect.left
                        subRect.right > w - 2f -> (w - 2f) - subRect.right
                        else -> 0f
                    }
                    val dy = when {
                        subRect.top < 2f -> 2f - subRect.top
                        subRect.bottom > h - 2f -> (h - 2f) - subRect.bottom
                        else -> 0f
                    }
                    subRect.offset(dx, dy)
                    liveButtons.add(LiveButton(sub, subRect))
                }
            }
        }

        // Joysticks
        for (joy in layoutConfig.joysticks) {
            if (!shouldDisplay(joy.displayInGame, joy.displayInMenu, joy.isHideable)) continue
            val r = joy.resolveRectPx(w, h, dp, scale)
            liveJoysticks.add(LiveJoystick(joy, RectF(r[0], r[1], r[2], r[3])))
        }

        // Bottom Hotbar 1-9 touch strip aligned pixel-for-pixel to Minecraft Java's exact 182x22 * guiScale hotbar
        val mcGuiScale = max(1, min((w / 320f).toInt(), (h / 240f).toInt())).toFloat()
        val totalW = 180f * mcGuiScale
        val slotW = totalW / 9f
        val barH = max(24f * mcGuiScale, 36f * dp)
        val left = (w - totalW) * 0.5f
        val bottom = h
        val top = (bottom - barH).coerceAtLeast(0f)
        for (i in 0 until 9) {
            hotbarRects[i].set(left + i * slotW, top, left + (i + 1) * slotW, bottom)
        }
    }

    // ---- Drawing --------------------------------------------------------------------------------------------------------------------------------------

    override fun onDraw(canvas: Canvas) {
        super.onDraw(canvas)
        val globalAlpha = settings.buttonOpacity.coerceIn(0.15f, 1.0f)

        // Draw Joysticks
        for (joy in liveJoysticks) {
            val c = joy.config
            val alpha = (globalAlpha * c.opacity).coerceIn(0.08f, 1f)
            val cx = joy.rect.centerX()
            val cy = joy.rect.centerY()
            val radius = min(joy.rect.width(), joy.rect.height()) * 0.5f

            fillPaint.color = scaleAlpha(c.bgColor, alpha)
            canvas.drawCircle(cx, cy, radius, fillPaint)

            strokePaint.strokeWidth = c.strokeWidthDp * dp
            strokePaint.color = scaleAlpha(if (joyForwardLocked.contains(c.id)) Color.rgb(255, 200, 96) else c.strokeColor, alpha)
            canvas.drawCircle(cx, cy, radius, strokePaint)

            // Forward lock notch at top of ring
            if (c.forwardLock) {
                fillPaint.color = scaleAlpha(if (joyForwardLocked.contains(c.id)) Color.rgb(255, 200, 96) else Color.argb(180, 255, 255, 255), alpha)
                canvas.drawCircle(cx, cy - radius * 0.86f, 3.5f * dp, fillPaint)
            }

            // Thumb puck
            val offset = activeJoyOffsets[c.id] ?: (0f to 0f)
            val puckX = cx + offset.first * radius * 0.65f
            val puckY = cy + offset.second * radius * 0.65f
            fillPaint.color = scaleAlpha(Color.argb(215, 255, 245, 224), alpha)
            canvas.drawCircle(puckX, puckY, radius * 0.30f, fillPaint)
        }

        // Draw Buttons & Drawer Triggers
        for (btn in liveButtons) {
            val c = btn.config
            val isPressed = pressedButtonIds.contains(c.id)
            val isToggled = toggledButtons.contains(c.id) || (btn.isDrawerToggle && openDrawers.contains(btn.drawerId))
            val active = isPressed || isToggled
            val alpha = (globalAlpha * c.opacity).coerceIn(0.05f, 1f)
            val halfMin = min(btn.rect.width(), btn.rect.height()) * 0.5f
            val radius = if (c.isCircle) halfMin else min(c.cornerRadiusDp * dp, halfMin)

            val baseBg = when {
                isPressed && c.pressedBgColor != 0 -> c.pressedBgColor
                isToggled && c.toggledBgColor != 0 -> c.toggledBgColor
                active -> Color.argb(200, 238, 174, 78)
                else -> c.bgColor
            }
            fillPaint.color = scaleAlpha(baseBg, alpha)
            if (radius <= 0.5f) {
                canvas.drawRect(btn.rect, fillPaint)
            } else {
                canvas.drawRoundRect(btn.rect, radius, radius, fillPaint)
            }

            if (c.strokeWidthDp > 0.05f) {
                strokePaint.strokeWidth = c.strokeWidthDp * dp
                strokePaint.color = scaleAlpha(if (active && c.pressedBgColor == 0 && c.toggledBgColor == 0) Color.rgb(255, 236, 190) else c.strokeColor, alpha)
                if (radius <= 0.5f) {
                    canvas.drawRect(btn.rect, strokePaint)
                } else {
                    canvas.drawRoundRect(btn.rect, radius, radius, strokePaint)
                }
            }

            // Label: keep crisp luminance contrast against pressed/toggled/default background
            val labelBaseColor = if (active && c.pressedBgColor == 0 && c.toggledBgColor == 0) {
                Color.rgb(26, 18, 8)
            } else {
                c.textColor
            }
            textPaint.color = scaleAlpha(labelBaseColor, (alpha * 1.2f).coerceIn(0.35f, 1f))
            val targetText = min(btn.rect.height() * 0.36f, 13.5f * dp)
            textPaint.textSize = targetText.coerceAtLeast(8.5f * dp)
            val fm = textPaint.fontMetrics
            val ty = btn.rect.centerY() - (fm.ascent + fm.descent) * 0.5f
            val displayLabel = if (btn.isDrawerToggle) {
                if (openDrawers.contains(btn.drawerId)) "${c.name} ▾" else "${c.name} ▸"
            } else c.name
            canvas.drawText(displayLabel, btn.rect.centerX(), ty, textPaint)
        }

        // Subtle Hotbar touch target indicators in-game
        if (cursorCaptured && !controlsHidden && settings.showHotbarTouch && layoutConfig.showHotbarStrip) {
            strokePaint.strokeWidth = 1f * dp
            for (i in 0 until 9) {
                strokePaint.color = if (i == selectedHotbarSlot) Color.argb(120, 255, 212, 130) else Color.argb(45, 255, 255, 255)
                canvas.drawRoundRect(hotbarRects[i], 4f * dp, 4f * dp, strokePaint)
            }
        }

        // Virtual mouse pointer when in menus with virtual mouse enabled
        if (!cursorCaptured && settings.virtualMouseInMenus) {
            cursorPaint.color = Color.WHITE
            canvas.drawCircle(vMouseX, vMouseY, 6f * dp, cursorPaint)
            strokePaint.strokeWidth = 2f * dp
            strokePaint.color = Color.rgb(232, 168, 72)
            canvas.drawCircle(vMouseX, vMouseY, 6f * dp, strokePaint)
        }
    }

    private fun scaleAlpha(color: Int, factor: Float): Int {
        val a = (Color.alpha(color) * factor).toInt().coerceIn(0, 255)
        return Color.argb(a, Color.red(color), Color.green(color), Color.blue(color))
    }

    // ---- Touch Dispatch -------------------------------------------------------------------------------------------------------------------------------

    override fun onTouchEvent(event: MotionEvent): Boolean {
        val actionMasked = event.actionMasked
        val actionIndex = event.actionIndex
        val pointerId = event.getPointerId(actionIndex)
        visualDirty = false

        when (actionMasked) {
            MotionEvent.ACTION_DOWN, MotionEvent.ACTION_POINTER_DOWN -> {
                val x = event.getX(actionIndex)
                val y = event.getY(actionIndex)
                handlePointerDown(pointerId, x, y)
            }
            MotionEvent.ACTION_MOVE -> {
                for (i in 0 until event.pointerCount) {
                    handlePointerMove(event.getPointerId(i), event.getX(i), event.getY(i))
                }
            }
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP, MotionEvent.ACTION_CANCEL -> {
                if (actionMasked == MotionEvent.ACTION_CANCEL) {
                    releaseAllInputs()
                } else {
                    handlePointerUp(pointerId, event.getX(actionIndex), event.getY(actionIndex))
                }
            }
        }
        if (visualDirty) invalidate()
        return true
    }

    private fun findButtonAt(x: Float, y: Float): LiveButton? {
        for (i in liveButtons.lastIndex downTo 0) {
            if (liveButtons[i].rect.contains(x, y)) return liveButtons[i]
        }
        return null
    }

    private fun findJoystickAt(x: Float, y: Float): LiveJoystick? {
        for (i in liveJoysticks.lastIndex downTo 0) {
            if (liveJoysticks[i].rect.contains(x, y)) return liveJoysticks[i]
        }
        return null
    }

    private fun handlePointerDown(pointerId: Int, x: Float, y: Float) {
        // 1. Check buttons & drawer triggers (topmost first)
        val hitBtn = findButtonAt(x, y)
        if (hitBtn != null) {
            hapticTick()
            if (hitBtn.isDrawerToggle && hitBtn.drawerId != null) {
                if (openDrawers.contains(hitBtn.drawerId)) openDrawers.remove(hitBtn.drawerId)
                else openDrawers.add(hitBtn.drawerId)
                rebuildRects()
                visualDirty = true
                return
            }
            pointerToButton[pointerId] = hitBtn
            pressButton(hitBtn.config)
            visualDirty = true
            if (hitBtn.config.passThruEnabled && cursorCaptured) {
                pointerPassThruLook[pointerId] = x to y
            }
            return
        }

        // 2. Check joysticks
        val hitJoy = findJoystickAt(x, y)
        if (hitJoy != null) {
            hapticTick()
            joyForwardLocked.remove(hitJoy.config.id)
            pointerToJoystick[pointerId] = hitJoy
            updateJoystickFromTouch(hitJoy, x, y)
            visualDirty = true
            return
        }

        // 3. Check hotbar strip in-game
        if (cursorCaptured && !controlsHidden && settings.showHotbarTouch && layoutConfig.showHotbarStrip) {
            for (i in 0 until 9) {
                if (hotbarRects[i].contains(x, y)) {
                    selectedHotbarSlot = i
                    val key = GlfwKeys.KEY_1 + i
                    val mods = currentKeyMods()
                    NativeBridge.nativeInputKey(key, GlfwKeys.PRESS, mods)
                    NativeBridge.nativeInputKey(key, GlfwKeys.RELEASE, mods)
                    hapticTick()
                    visualDirty = true
                    return
                }
            }
        }

        // 4. Empty screen: camera look in-game, or menu click/virtual mouse
        if (cursorCaptured) {
            if (lookPointerId == MotionEvent.INVALID_POINTER_ID) {
                lookPointerId = pointerId
                lookLastX = x; lookLastY = y
                lookDownX = x; lookDownY = y
                lookDownTime = SystemClock.uptimeMillis()
                lookMoved = false
                lookLongPressFired = false
                removeCallbacks(longPressRunnable)
                postDelayed(longPressRunnable, 340L)
            }
        } else {
            if (settings.virtualMouseInMenus) {
                if (vMousePointerId == MotionEvent.INVALID_POINTER_ID) {
                    vMousePointerId = pointerId
                    vMouseLastX = x; vMouseLastY = y
                    vMouseDownX = x; vMouseDownY = y
                    vMouseMoved = false
                }
            } else {
                // Direct Java-launcher touch in Minecraft menus / inventory:
                // tap = Left-Click, drag = distribute/drag stack, long-press (360ms) = Right-Click (split stack)
                vMousePointerId = pointerId
                vMouseLastX = x; vMouseLastY = y
                vMouseDownX = x; vMouseDownY = y
                vMouseMoved = false
                menuLongPressRightFired = false
                directTouchLeftDown = true
                NativeBridge.nativeInputCursorPos(x.toDouble(), y.toDouble())
                NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, GlfwKeys.PRESS)
                removeCallbacks(menuRightClickRunnable)
                postDelayed(menuRightClickRunnable, 360L)
            }
        }
    }

    private fun handlePointerMove(pointerId: Int, x: Float, y: Float) {
        // Pass-through camera drag while holding a button (PvP PRI/SEC)
        val passPrev = pointerPassThruLook[pointerId]
        if (passPrev != null && cursorCaptured) {
            val dx = (x - passPrev.first) * settings.sensitivity * 0.55f
            val dy = (y - passPrev.second) * settings.sensitivity * 0.55f * (if (settings.invertLookY) -1f else 1f)
            pointerPassThruLook[pointerId] = x to y
            if (dx != 0f || dy != 0f) NativeBridge.nativeInputCursorDelta(dx.toDouble(), dy.toDouble())
        }

        // Swipeable button transition (e.g. sliding across D-pad arrows).
        // Swap pointer ownership BEFORE syncing held keys so overlapping keycodes (e.g. W -> W+A)
        // stay continuously held without ever breaking sprint.
        val activeBtn = pointerToButton[pointerId]
        if (activeBtn != null && activeBtn.config.isSwipeable && !activeBtn.rect.contains(x, y)) {
            val newBtn = findButtonAt(x, y)
            if (newBtn != null && !newBtn.isDrawerToggle && newBtn.config.isSwipeable && newBtn.config.id != activeBtn.config.id) {
                if (!activeBtn.config.isToggle) pressedButtonIds.remove(activeBtn.config.id)
                pointerToButton[pointerId] = newBtn
                pressButton(newBtn.config)
                syncHeldInputs()
                visualDirty = true
                hapticTick()
            }
            return
        }

        // Active joystick drag
        val activeJoy = pointerToJoystick[pointerId]
        if (activeJoy != null) {
            updateJoystickFromTouch(activeJoy, x, y)
            visualDirty = true
            return
        }

        // Camera look drag
        if (pointerId == lookPointerId && cursorCaptured) {
            val dx = x - lookLastX
            val dy = y - lookLastY
            lookLastX = x; lookLastY = y
            if (!lookMoved && hypot(x - lookDownX, y - lookDownY) > 10f * dp) {
                lookMoved = true
                removeCallbacks(longPressRunnable)
            }
            val sens = settings.sensitivity * 0.55f
            val sy = if (settings.invertLookY) -dy * sens else dy * sens
            NativeBridge.nativeInputCursorDelta((dx * sens).toDouble(), sy.toDouble())
            return
        }

        // Menu cursor drag
        if (pointerId == vMousePointerId && !cursorCaptured) {
            if (settings.virtualMouseInMenus) {
                val dx = x - vMouseLastX
                val dy = y - vMouseLastY
                vMouseLastX = x; vMouseLastY = y
                if (abs(dx) > 2f || abs(dy) > 2f) vMouseMoved = true
                vMouseX = (vMouseX + dx * 1.15f).coerceIn(0f, width.toFloat())
                vMouseY = (vMouseY + dy * 1.15f).coerceIn(0f, height.toFloat())
                NativeBridge.nativeInputCursorPos(vMouseX.toDouble(), vMouseY.toDouble())
                visualDirty = true
            } else {
                if (hypot((x - vMouseDownX).toDouble(), (y - vMouseDownY).toDouble()) > 10f * dp) {
                    vMouseMoved = true
                    removeCallbacks(menuRightClickRunnable)
                }
                NativeBridge.nativeInputCursorPos(x.toDouble(), y.toDouble())
            }
        }
    }

    private fun handlePointerUp(pointerId: Int, x: Float, y: Float) {
        pointerPassThruLook.remove(pointerId)

        val btn = pointerToButton.remove(pointerId)
        if (btn != null) {
            releaseButton(btn.config)
            visualDirty = true
            return
        }

        val joy = pointerToJoystick.remove(pointerId)
        if (joy != null) {
            val offset = activeJoyOffsets[joy.config.id]
            if (joy.config.forwardLock && offset != null && offset.second < -0.78f && abs(offset.first) < 0.35f) {
                joyForwardLocked.add(joy.config.id)
                activeJoyOffsets[joy.config.id] = 0f to -0.92f
                applyJoystickKeys(w = true, a = false, s = false, d = false, sprint = true)
            } else {
                activeJoyOffsets.remove(joy.config.id)
                applyJoystickKeys(w = false, a = false, s = false, d = false, sprint = false)
            }
            visualDirty = true
            return
        }

        if (pointerId == lookPointerId) {
            removeCallbacks(longPressRunnable)
            if (lookLongPressFired) {
                NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, GlfwKeys.RELEASE)
            } else if (!lookMoved && SystemClock.uptimeMillis() - lookDownTime < 260L && cursorCaptured) {
                // Quick tap on world = Secondary use/place (just like Bedrock / Pojav tap-to-use)
                NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_RIGHT, GlfwKeys.PRESS)
                NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_RIGHT, GlfwKeys.RELEASE)
            }
            lookPointerId = MotionEvent.INVALID_POINTER_ID
            lookLongPressFired = false
            return
        }

        if (pointerId == vMousePointerId && !cursorCaptured) {
            removeCallbacks(menuRightClickRunnable)
            if (settings.virtualMouseInMenus) {
                if (!vMouseMoved) {
                    NativeBridge.nativeInputCursorPos(vMouseX.toDouble(), vMouseY.toDouble())
                    NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, GlfwKeys.PRESS)
                    NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, GlfwKeys.RELEASE)
                }
            } else {
                NativeBridge.nativeInputCursorPos(x.toDouble(), y.toDouble())
                if (directTouchLeftDown) {
                    NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, GlfwKeys.RELEASE)
                    directTouchLeftDown = false
                }
            }
            menuLongPressRightFired = false
            vMousePointerId = MotionEvent.INVALID_POINTER_ID
        }
    }

    // ---- Button Keycode Execution (Up to 4 simultaneous keycodes + SpecialKeycodes) -------------------------------------------------------------------

    private fun pressButton(cfg: MojoControlButton) {
        if (cfg.isToggle) {
            val nowOn = if (toggledButtons.contains(cfg.id)) {
                toggledButtons.remove(cfg.id)
                toggledButtonConfigs.remove(cfg.id)
                false
            } else {
                toggledButtons.add(cfg.id)
                toggledButtonConfigs[cfg.id] = cfg
                true
            }
            if (nowOn) fireInstantActions(cfg)
            syncHeldInputs()
            return
        }
        pressedButtonIds.add(cfg.id)
        fireInstantActions(cfg)
        syncHeldInputs()
    }

    private fun releaseButton(cfg: MojoControlButton) {
        if (cfg.isToggle) return
        // Only clear visual pressed state if no other pointer is still holding this button.
        val stillHeld = pointerToButton.values.any { it.config.id == cfg.id }
        if (!stillHeld) pressedButtonIds.remove(cfg.id)
        syncHeldInputs()
    }

    private fun fireInstantActions(cfg: MojoControlButton) {
        if (cfg.outputText.isNotEmpty()) {
            for (ch in cfg.outputText) {
                NativeBridge.nativeInputChar(ch.code)
            }
        }
        for (code in cfg.activeKeycodes()) {
            when (code) {
                SpecialKeycodes.SPECIAL_SCROLLUP ->
                    NativeBridge.nativeInputScroll(0.0, 1.0)
                SpecialKeycodes.SPECIAL_SCROLLDOWN ->
                    NativeBridge.nativeInputScroll(0.0, -1.0)
                SpecialKeycodes.SPECIAL_KEYBOARD ->
                    hostListener?.onToggleSoftKeyboard()
                SpecialKeycodes.SPECIAL_TOGGLECTRL -> {
                    controlsHidden = !controlsHidden
                    rebuildRects()
                    visualDirty = true
                }
                SpecialKeycodes.SPECIAL_VIRTUALMOUSE -> {
                    val next = !settings.virtualMouseInMenus
                    settings = settings.copy(virtualMouseInMenus = next)
                    hostListener?.onVirtualMouseChanged(next)
                    visualDirty = true
                }
                SpecialKeycodes.SPECIAL_MENU ->
                    hostListener?.onOpenQuickMenu()
                SpecialKeycodes.SPECIAL_CHAT -> {
                    NativeBridge.nativeInputKey(GlfwKeys.KEY_T, GlfwKeys.PRESS, 0)
                    NativeBridge.nativeInputKey(GlfwKeys.KEY_T, GlfwKeys.RELEASE, 0)
                    hostListener?.onToggleSoftKeyboard()
                }
            }
        }
    }

    private fun collectHeldCodes(cfg: MojoControlButton, keysOut: MutableSet<Int>, mouseOut: MutableSet<Int>) {
        for (code in cfg.activeKeycodes()) {
            when (code) {
                SpecialKeycodes.SPECIAL_MOUSEPRI -> mouseOut.add(GlfwKeys.MOUSE_BUTTON_LEFT)
                SpecialKeycodes.SPECIAL_MOUSESEC -> mouseOut.add(GlfwKeys.MOUSE_BUTTON_RIGHT)
                SpecialKeycodes.SPECIAL_MOUSEMID -> mouseOut.add(GlfwKeys.MOUSE_BUTTON_MIDDLE)
                else -> if (code > 0) keysOut.add(code)
            }
        }
    }

    private fun currentKeyMods(keys: Set<Int> = sentKeys): Int {
        var mods = 0
        if (GlfwKeys.KEY_LEFT_SHIFT in keys || GlfwKeys.KEY_RIGHT_SHIFT in keys) mods = mods or 0x0001
        if (GlfwKeys.KEY_LEFT_CONTROL in keys || GlfwKeys.KEY_RIGHT_CONTROL in keys) mods = mods or 0x0002
        if (GlfwKeys.KEY_LEFT_ALT in keys || GlfwKeys.KEY_RIGHT_ALT in keys) mods = mods or 0x0004
        return mods
    }

    private fun syncHeldInputs() {
        val desiredKeys = mutableSetOf<Int>()
        val desiredMouse = mutableSetOf<Int>()

        for (btn in pointerToButton.values) {
            if (!btn.config.isToggle) collectHeldCodes(btn.config, desiredKeys, desiredMouse)
        }
        for (cfg in toggledButtonConfigs.values) {
            collectHeldCodes(cfg, desiredKeys, desiredMouse)
        }
        if (joyW) desiredKeys.add(GlfwKeys.KEY_W)
        if (joyA) desiredKeys.add(GlfwKeys.KEY_A)
        if (joyS) desiredKeys.add(GlfwKeys.KEY_S)
        if (joyD) desiredKeys.add(GlfwKeys.KEY_D)
        if (joySprint) desiredKeys.add(GlfwKeys.KEY_LEFT_CONTROL)

        val keysToRelease = sentKeys.filter { it !in desiredKeys }
        for (k in keysToRelease) {
            sentKeys.remove(k)
            NativeBridge.nativeInputKey(k, GlfwKeys.RELEASE, currentKeyMods(sentKeys))
        }
        val keysToPress = desiredKeys.filter { it !in sentKeys }
        // Press modifiers first so combos like Shift+Click or Ctrl+Q always carry exact Java modifier bits!
        val sortedPress = keysToPress.sortedBy {
            when (it) {
                GlfwKeys.KEY_LEFT_SHIFT, GlfwKeys.KEY_RIGHT_SHIFT,
                GlfwKeys.KEY_LEFT_CONTROL, GlfwKeys.KEY_RIGHT_CONTROL,
                GlfwKeys.KEY_LEFT_ALT, GlfwKeys.KEY_RIGHT_ALT -> 0
                else -> 1
            }
        }
        for (k in sortedPress) {
            sentKeys.add(k)
            NativeBridge.nativeInputKey(k, GlfwKeys.PRESS, currentKeyMods(sentKeys))
        }

        val mouseToRelease = sentMouseButtons.filter { it !in desiredMouse }
        for (m in mouseToRelease) {
            sentMouseButtons.remove(m)
            NativeBridge.nativeInputMouseButton(m, GlfwKeys.RELEASE)
        }
        val mouseToPress = desiredMouse.filter { it !in sentMouseButtons }
        for (m in mouseToPress) {
            sentMouseButtons.add(m)
            NativeBridge.nativeInputMouseButton(m, GlfwKeys.PRESS)
        }
    }

    // ---- 8-Way Joystick Mapping -----------------------------------------------------------------------------------------------------------------------

    private fun updateJoystickFromTouch(joy: LiveJoystick, x: Float, y: Float) {
        val cx = joy.rect.centerX()
        val cy = joy.rect.centerY()
        val radius = (min(joy.rect.width(), joy.rect.height()) * 0.5f).coerceAtLeast(1f)
        val rawDx = (x - cx) / radius
        val rawDy = (y - cy) / radius
        val mag = hypot(rawDx, rawDy)
        val clampedMag = mag.coerceAtMost(1f)
        val nx = if (mag > 1e-4f) (rawDx / mag) * clampedMag else 0f
        val ny = if (mag > 1e-4f) (rawDy / mag) * clampedMag else 0f
        activeJoyOffsets[joy.config.id] = nx to ny

        if (clampedMag < 0.20f) {
            applyJoystickKeys(w = false, a = false, s = false, d = false, sprint = false)
            return
        }
        val angleDeg = Math.toDegrees(atan2(ny.toDouble(), nx.toDouble()))
        // Up = -90°, Down = +90°, Left = ±180°, Right = 0°
        val w = angleDeg in -157.5..-22.5
        val s = angleDeg in 22.5..157.5
        val d = angleDeg in -67.5..67.5
        val a = angleDeg <= -112.5 || angleDeg >= 112.5
        // Keep sprinting smoothly even when slightly strafing while running forward!
        val sprint = joy.config.forwardLock && w && !s && mag > 0.78f
        applyJoystickKeys(w, a, s, d, sprint)
    }

    private fun applyJoystickKeys(w: Boolean, a: Boolean, s: Boolean, d: Boolean, sprint: Boolean) {
        if (w == joyW && a == joyA && s == joyS && d == joyD && sprint == joySprint) return
        joyW = w
        joyA = a
        joyS = s
        joyD = d
        joySprint = sprint
        syncHeldInputs()
    }

    fun releaseAllInputs() {
        removeCallbacks(longPressRunnable)
        removeCallbacks(menuRightClickRunnable)
        pointerToButton.clear()
        pressedButtonIds.clear()
        pointerPassThruLook.clear()
        pointerToJoystick.clear()
        activeJoyOffsets.clear()
        joyForwardLocked.clear()
        joyW = false; joyA = false; joyS = false; joyD = false; joySprint = false
        syncHeldInputs()
        if (lookLongPressFired || directTouchLeftDown) {
            NativeBridge.nativeInputMouseButton(GlfwKeys.MOUSE_BUTTON_LEFT, GlfwKeys.RELEASE)
            lookLongPressFired = false
            directTouchLeftDown = false
        }
        menuLongPressRightFired = false
        lookPointerId = MotionEvent.INVALID_POINTER_ID
        vMousePointerId = MotionEvent.INVALID_POINTER_ID
        visualDirty = true
    }

    private fun hapticTick() {
        if (settings.hapticFeedback) {
            performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP, HapticFeedbackConstants.FLAG_IGNORE_GLOBAL_SETTING)
        }
    }
}

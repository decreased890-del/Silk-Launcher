package com.falcon.launcher

import android.view.KeyEvent

/**
 * GLFW 3.4 key, mouse button, action, and modifier constants + Android KeyEvent translation.
 * Matches android/cpp/include/GLFW/glfw3.h 1:1.
 */
object GlfwKeys {
    const val RELEASE = 0
    const val PRESS = 1
    const val REPEAT = 2

    const val MOUSE_BUTTON_LEFT = 0
    const val MOUSE_BUTTON_RIGHT = 1
    const val MOUSE_BUTTON_MIDDLE = 2

    const val MOD_SHIFT = 0x0001
    const val MOD_CONTROL = 0x0002
    const val MOD_ALT = 0x0004
    const val MOD_SUPER = 0x0008

    const val KEY_UNKNOWN = -1
    const val KEY_SPACE = 32
    const val KEY_APOSTROPHE = 39
    const val KEY_COMMA = 44
    const val KEY_MINUS = 45
    const val KEY_PERIOD = 46
    const val KEY_SLASH = 47
    const val KEY_0 = 48
    const val KEY_1 = 49
    const val KEY_2 = 50
    const val KEY_3 = 51
    const val KEY_4 = 52
    const val KEY_5 = 53
    const val KEY_6 = 54
    const val KEY_7 = 55
    const val KEY_8 = 56
    const val KEY_9 = 57
    const val KEY_SEMICOLON = 59
    const val KEY_EQUAL = 61
    const val KEY_A = 65
    const val KEY_B = 66
    const val KEY_C = 67
    const val KEY_D = 68
    const val KEY_E = 69
    const val KEY_F = 70
    const val KEY_G = 71
    const val KEY_H = 72
    const val KEY_I = 73
    const val KEY_J = 74
    const val KEY_K = 75
    const val KEY_L = 76
    const val KEY_M = 77
    const val KEY_N = 78
    const val KEY_O = 79
    const val KEY_P = 80
    const val KEY_Q = 81
    const val KEY_R = 82
    const val KEY_S = 83
    const val KEY_T = 84
    const val KEY_U = 85
    const val KEY_V = 86
    const val KEY_W = 87
    const val KEY_X = 88
    const val KEY_Y = 89
    const val KEY_Z = 90
    const val KEY_LEFT_BRACKET = 91
    const val KEY_BACKSLASH = 92
    const val KEY_RIGHT_BRACKET = 93
    const val KEY_GRAVE_ACCENT = 96

    const val KEY_ESCAPE = 256
    const val KEY_ENTER = 257
    const val KEY_TAB = 258
    const val KEY_BACKSPACE = 259
    const val KEY_INSERT = 260
    const val KEY_DELETE = 261
    const val KEY_RIGHT = 262
    const val KEY_LEFT = 263
    const val KEY_DOWN = 264
    const val KEY_UP = 265
    const val KEY_PAGE_UP = 266
    const val KEY_PAGE_DOWN = 267
    const val KEY_HOME = 268
    const val KEY_END = 269
    const val KEY_CAPS_LOCK = 280
    const val KEY_F1 = 290
    const val KEY_F2 = 291
    const val KEY_F3 = 292
    const val KEY_F4 = 293
    const val KEY_F5 = 294
    const val KEY_F6 = 295
    const val KEY_F7 = 296
    const val KEY_F8 = 297
    const val KEY_F9 = 298
    const val KEY_F10 = 299
    const val KEY_F11 = 300
    const val KEY_F12 = 301
    const val KEY_LEFT_SHIFT = 340
    const val KEY_LEFT_CONTROL = 341
    const val KEY_LEFT_ALT = 342
    const val KEY_LEFT_SUPER = 343
    const val KEY_RIGHT_SHIFT = 344
    const val KEY_RIGHT_CONTROL = 345
    const val KEY_RIGHT_ALT = 346

    data class KeyOption(val code: Int, val name: String)

    val bindableKeys: List<KeyOption> = listOf(
        KeyOption(KEY_W, "W (Forward)"),
        KeyOption(KEY_A, "A (Strafe Left)"),
        KeyOption(KEY_S, "S (Backward)"),
        KeyOption(KEY_D, "D (Strafe Right)"),
        KeyOption(KEY_SPACE, "Space (Jump)"),
        KeyOption(KEY_LEFT_SHIFT, "Left Shift (Sneak)"),
        KeyOption(KEY_LEFT_CONTROL, "Left Ctrl (Sprint)"),
        KeyOption(KEY_E, "E (Inventory)"),
        KeyOption(KEY_Q, "Q (Drop)"),
        KeyOption(KEY_F, "F (Swap Offhand)"),
        KeyOption(KEY_T, "T (Chat)"),
        KeyOption(KEY_SLASH, "/ (Command)"),
        KeyOption(KEY_TAB, "Tab (Player List)"),
        KeyOption(KEY_ESCAPE, "Escape (Pause / Back)"),
        KeyOption(KEY_F1, "F1 (Hide HUD)"),
        KeyOption(KEY_F2, "F2 (Screenshot)"),
        KeyOption(KEY_F3, "F3 (Debug Screen)"),
        KeyOption(KEY_F5, "F5 (Perspective)"),
        KeyOption(KEY_F11, "F11 (Fullscreen)"),
        KeyOption(KEY_L, "L (Advancements)"),
        KeyOption(KEY_B, "B"),
        KeyOption(KEY_C, "C (Zoom)"),
        KeyOption(KEY_G, "G"),
        KeyOption(KEY_H, "H"),
        KeyOption(KEY_I, "I"),
        KeyOption(KEY_J, "J"),
        KeyOption(KEY_K, "K"),
        KeyOption(KEY_M, "M"),
        KeyOption(KEY_N, "N"),
        KeyOption(KEY_O, "O"),
        KeyOption(KEY_P, "P"),
        KeyOption(KEY_R, "R"),
        KeyOption(KEY_U, "U"),
        KeyOption(KEY_V, "V"),
        KeyOption(KEY_X, "X"),
        KeyOption(KEY_Y, "Y"),
        KeyOption(KEY_Z, "Z"),
        KeyOption(KEY_1, "1 (Hotbar 1)"),
        KeyOption(KEY_2, "2 (Hotbar 2)"),
        KeyOption(KEY_3, "3 (Hotbar 3)"),
        KeyOption(KEY_4, "4 (Hotbar 4)"),
        KeyOption(KEY_5, "5 (Hotbar 5)"),
        KeyOption(KEY_6, "6 (Hotbar 6)"),
        KeyOption(KEY_7, "7 (Hotbar 7)"),
        KeyOption(KEY_8, "8 (Hotbar 8)"),
        KeyOption(KEY_9, "9 (Hotbar 9)"),
        KeyOption(KEY_ENTER, "Enter"),
        KeyOption(KEY_BACKSPACE, "Backspace"),
        KeyOption(KEY_UP, "Arrow Up"),
        KeyOption(KEY_DOWN, "Arrow Down"),
        KeyOption(KEY_LEFT, "Arrow Left"),
        KeyOption(KEY_RIGHT, "Arrow Right")
    )

    fun modifiersFromAndroid(metaState: Int): Int {
        var mods = 0
        if ((metaState and KeyEvent.META_SHIFT_ON) != 0) mods = mods or MOD_SHIFT
        if ((metaState and KeyEvent.META_CTRL_ON) != 0) mods = mods or MOD_CONTROL
        if ((metaState and KeyEvent.META_ALT_ON) != 0) mods = mods or MOD_ALT
        if ((metaState and KeyEvent.META_META_ON) != 0) mods = mods or MOD_SUPER
        return mods
    }

    fun fromAndroidKeyCode(keyCode: Int): Int = when (keyCode) {
        KeyEvent.KEYCODE_A -> KEY_A
        KeyEvent.KEYCODE_B -> KEY_B
        KeyEvent.KEYCODE_C -> KEY_C
        KeyEvent.KEYCODE_D -> KEY_D
        KeyEvent.KEYCODE_E -> KEY_E
        KeyEvent.KEYCODE_F -> KEY_F
        KeyEvent.KEYCODE_G -> KEY_G
        KeyEvent.KEYCODE_H -> KEY_H
        KeyEvent.KEYCODE_I -> KEY_I
        KeyEvent.KEYCODE_J -> KEY_J
        KeyEvent.KEYCODE_K -> KEY_K
        KeyEvent.KEYCODE_L -> KEY_L
        KeyEvent.KEYCODE_M -> KEY_M
        KeyEvent.KEYCODE_N -> KEY_N
        KeyEvent.KEYCODE_O -> KEY_O
        KeyEvent.KEYCODE_P -> KEY_P
        KeyEvent.KEYCODE_Q -> KEY_Q
        KeyEvent.KEYCODE_R -> KEY_R
        KeyEvent.KEYCODE_S -> KEY_S
        KeyEvent.KEYCODE_T -> KEY_T
        KeyEvent.KEYCODE_U -> KEY_U
        KeyEvent.KEYCODE_V -> KEY_V
        KeyEvent.KEYCODE_W -> KEY_W
        KeyEvent.KEYCODE_X -> KEY_X
        KeyEvent.KEYCODE_Y -> KEY_Y
        KeyEvent.KEYCODE_Z -> KEY_Z
        KeyEvent.KEYCODE_0 -> KEY_0
        KeyEvent.KEYCODE_1 -> KEY_1
        KeyEvent.KEYCODE_2 -> KEY_2
        KeyEvent.KEYCODE_3 -> KEY_3
        KeyEvent.KEYCODE_4 -> KEY_4
        KeyEvent.KEYCODE_5 -> KEY_5
        KeyEvent.KEYCODE_6 -> KEY_6
        KeyEvent.KEYCODE_7 -> KEY_7
        KeyEvent.KEYCODE_8 -> KEY_8
        KeyEvent.KEYCODE_9 -> KEY_9
        KeyEvent.KEYCODE_SPACE -> KEY_SPACE
        KeyEvent.KEYCODE_APOSTROPHE -> KEY_APOSTROPHE
        KeyEvent.KEYCODE_COMMA -> KEY_COMMA
        KeyEvent.KEYCODE_MINUS -> KEY_MINUS
        KeyEvent.KEYCODE_PERIOD -> KEY_PERIOD
        KeyEvent.KEYCODE_SLASH -> KEY_SLASH
        KeyEvent.KEYCODE_SEMICOLON -> KEY_SEMICOLON
        KeyEvent.KEYCODE_EQUALS -> KEY_EQUAL
        KeyEvent.KEYCODE_LEFT_BRACKET -> KEY_LEFT_BRACKET
        KeyEvent.KEYCODE_BACKSLASH -> KEY_BACKSLASH
        KeyEvent.KEYCODE_RIGHT_BRACKET -> KEY_RIGHT_BRACKET
        KeyEvent.KEYCODE_GRAVE -> KEY_GRAVE_ACCENT
        KeyEvent.KEYCODE_ESCAPE, KeyEvent.KEYCODE_BACK -> KEY_ESCAPE
        KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> KEY_ENTER
        KeyEvent.KEYCODE_TAB -> KEY_TAB
        KeyEvent.KEYCODE_DEL -> KEY_BACKSPACE
        KeyEvent.KEYCODE_FORWARD_DEL -> KEY_DELETE
        KeyEvent.KEYCODE_INSERT -> KEY_INSERT
        KeyEvent.KEYCODE_DPAD_RIGHT -> KEY_RIGHT
        KeyEvent.KEYCODE_DPAD_LEFT -> KEY_LEFT
        KeyEvent.KEYCODE_DPAD_DOWN -> KEY_DOWN
        KeyEvent.KEYCODE_DPAD_UP -> KEY_UP
        KeyEvent.KEYCODE_PAGE_UP -> KEY_PAGE_UP
        KeyEvent.KEYCODE_PAGE_DOWN -> KEY_PAGE_DOWN
        KeyEvent.KEYCODE_MOVE_HOME -> KEY_HOME
        KeyEvent.KEYCODE_MOVE_END -> KEY_END
        KeyEvent.KEYCODE_CAPS_LOCK -> KEY_CAPS_LOCK
        KeyEvent.KEYCODE_F1 -> KEY_F1
        KeyEvent.KEYCODE_F2 -> KEY_F2
        KeyEvent.KEYCODE_F3 -> KEY_F3
        KeyEvent.KEYCODE_F4 -> KEY_F4
        KeyEvent.KEYCODE_F5 -> KEY_F5
        KeyEvent.KEYCODE_F6 -> KEY_F6
        KeyEvent.KEYCODE_F7 -> KEY_F7
        KeyEvent.KEYCODE_F8 -> KEY_F8
        KeyEvent.KEYCODE_F9 -> KEY_F9
        KeyEvent.KEYCODE_F10 -> KEY_F10
        KeyEvent.KEYCODE_F11 -> KEY_F11
        KeyEvent.KEYCODE_F12 -> KEY_F12
        KeyEvent.KEYCODE_SHIFT_LEFT -> KEY_LEFT_SHIFT
        KeyEvent.KEYCODE_SHIFT_RIGHT -> KEY_RIGHT_SHIFT
        KeyEvent.KEYCODE_CTRL_LEFT -> KEY_LEFT_CONTROL
        KeyEvent.KEYCODE_CTRL_RIGHT -> KEY_RIGHT_CONTROL
        KeyEvent.KEYCODE_ALT_LEFT -> KEY_LEFT_ALT
        KeyEvent.KEYCODE_ALT_RIGHT -> KEY_RIGHT_ALT
        KeyEvent.KEYCODE_META_LEFT -> KEY_LEFT_SUPER
        // Standard Android gamepad buttons mapped to Minecraft Java actions
        KeyEvent.KEYCODE_BUTTON_A -> KEY_SPACE
        KeyEvent.KEYCODE_BUTTON_B -> KEY_Q
        KeyEvent.KEYCODE_BUTTON_X -> KEY_E
        KeyEvent.KEYCODE_BUTTON_Y -> KEY_F
        KeyEvent.KEYCODE_BUTTON_START -> KEY_ESCAPE
        KeyEvent.KEYCODE_BUTTON_SELECT -> KEY_F5
        KeyEvent.KEYCODE_BUTTON_THUMBL -> KEY_LEFT_CONTROL
        KeyEvent.KEYCODE_BUTTON_THUMBR -> KEY_LEFT_SHIFT
        else -> KEY_UNKNOWN
    }
}

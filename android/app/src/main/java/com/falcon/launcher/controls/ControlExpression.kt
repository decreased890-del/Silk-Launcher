package com.falcon.launcher.controls

import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min

/**
 * Lightweight recursive-descent math expression evaluator compatible with
 * MJLauncher / MojoLauncher / PojavLauncher `dynamicX` and `dynamicY` strings.
 *
 * Supported variables:
 *   ${screen_width}, ${screen_height}, ${margin}, ${preferred_scale},
 *   ${right}, ${bottom}, ${width}, ${height}
 * Supported operators & functions:
 *   + - * / % ( ) unary +/- min(a,b) max(a,b) abs(a) clamp(v,lo,hi)
 */
object ControlExpression {

    data class Vars(
        val screenWidth: Float,
        val screenHeight: Float,
        val width: Float,
        val height: Float,
        val margin: Float = 8f,
        val preferredScale: Float = 1f
    ) {
        val right: Float get() = (screenWidth - width).coerceAtLeast(0f)
        val bottom: Float get() = (screenHeight - height).coerceAtLeast(0f)
    }

    fun evaluate(expr: String?, vars: Vars, fallback: Float): Float {
        if (expr.isNullOrBlank()) return fallback
        val substituted = substituteVars(expr.trim(), vars)
        return try {
            val parser = Parser(substituted)
            val result = parser.parseExpression()
            if (result.isNaN() || result.isInfinite()) fallback else result.toFloat()
        } catch (_: Throwable) {
            fallback
        }
    }

    private fun substituteVars(raw: String, v: Vars): String {
        val sb = StringBuilder(raw.length + 16)
        var i = 0
        while (i < raw.length) {
            if (raw[i] == '$' && i + 1 < raw.length && raw[i + 1] == '{') {
                val close = raw.indexOf('}', i + 2)
                if (close > i + 2) {
                    val name = raw.substring(i + 2, close).trim().lowercase()
                    val value = when (name) {
                        "screen_width", "screenwidth" -> v.screenWidth
                        "screen_height", "screenheight" -> v.screenHeight
                        "width" -> v.width
                        "height" -> v.height
                        "right" -> v.right
                        "bottom" -> v.bottom
                        "margin" -> v.margin
                        "preferred_scale", "scale" -> v.preferredScale
                        else -> 0f
                    }
                    sb.append(value)
                    i = close + 1
                    continue
                }
            }
            sb.append(raw[i])
            i++
        }
        return sb.toString()
    }

    private class Parser(private val s: String) {
        private var pos = 0

        private fun skipSpaces() {
            while (pos < s.length && s[pos].isWhitespace()) pos++
        }

        private fun peek(): Char {
            skipSpaces()
            return if (pos < s.length) s[pos] else '\u0000'
        }

        fun parseExpression(): Double {
            var left = parseTerm()
            while (true) {
                when (peek()) {
                    '+' -> { pos++; left += parseTerm() }
                    '-' -> { pos++; left -= parseTerm() }
                    else -> return left
                }
            }
        }

        private fun parseTerm(): Double {
            var left = parseUnary()
            while (true) {
                when (peek()) {
                    '*' -> { pos++; left *= parseUnary() }
                    '/' -> {
                        pos++
                        val d = parseUnary()
                        left = if (abs(d) < 1e-9) 0.0 else left / d
                    }
                    '%' -> {
                        pos++
                        val d = parseUnary()
                        left = if (abs(d) < 1e-9) 0.0 else left % d
                    }
                    else -> return left
                }
            }
        }

        private fun parseUnary(): Double {
            return when (peek()) {
                '+' -> { pos++; parseUnary() }
                '-' -> { pos++; -parseUnary() }
                else -> parsePrimary()
            }
        }

        private fun parsePrimary(): Double {
            skipSpaces()
            if (pos >= s.length) return 0.0
            val c = s[pos]
            if (c == '(') {
                pos++
                val v = parseExpression()
                if (peek() == ')') pos++
                return v
            }
            if (c.isLetter() || c == '_') {
                val start = pos
                while (pos < s.length && (s[pos].isLetterOrDigit() || s[pos] == '_')) pos++
                val ident = s.substring(start, pos).lowercase()
                if (peek() == '(') {
                    pos++
                    val args = mutableListOf<Double>()
                    if (peek() != ')') {
                        args.add(parseExpression())
                        while (peek() == ',') {
                            pos++
                            args.add(parseExpression())
                        }
                    }
                    if (peek() == ')') pos++
                    return when (ident) {
                        "min" -> if (args.size >= 2) min(args[0], args[1]) else args.firstOrNull() ?: 0.0
                        "max" -> if (args.size >= 2) max(args[0], args[1]) else args.firstOrNull() ?: 0.0
                        "abs" -> abs(args.firstOrNull() ?: 0.0)
                        "clamp" -> if (args.size >= 3) args[0].coerceIn(args[1], args[2]) else args.firstOrNull() ?: 0.0
                        else -> args.firstOrNull() ?: 0.0
                    }
                }
                return 0.0
            }
            val start = pos
            while (pos < s.length && (s[pos].isDigit() || s[pos] == '.')) pos++
            return if (pos > start) s.substring(start, pos).toDoubleOrNull() ?: 0.0 else 0.0
        }
    }
}

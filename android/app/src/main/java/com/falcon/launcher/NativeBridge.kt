package com.falcon.launcher

import android.app.Activity
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.view.Surface
import android.widget.Toast
import androidx.appcompat.app.AlertDialog
import java.io.File
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit

object NativeBridge {
    init {
        System.loadLibrary("falcon_android")
    }

    interface HostCallbacks {
        fun getClipboardText(): String
        fun setClipboardText(text: String)
        fun openUrl(url: String)
        fun openFolder(path: String)
        fun showErrorDialog(title: String, message: String)
        fun onCursorCapturedChanged(captured: Boolean)
        fun onSoftKeyboardRequested(show: Boolean)
    }

    interface LauncherHostCallbacks {
        fun onLauncherEvent(json: String)
        fun onLauncherGameRunning(running: Boolean)
        fun onLauncherQuit()
        fun onBeginSignIn(requestId: Long, startUrl: String, redirectPrefix: String)
        fun onCancelSignIn()
        fun onLaunchClient(args: Array<String>, accessToken: String): String
    }

    @JvmStatic
    external fun nativeInitHost(dataDir: String, cacheDir: String, host: HostCallbacks)

    @JvmStatic
    external fun nativeLauncherStart(host: LauncherHostCallbacks, mock: Boolean, mockState: String): Boolean

    @JvmStatic
    external fun nativeLauncherHandleMessage(messageJson: String): String

    @JvmStatic
    external fun nativeLauncherCompleteSignIn(requestId: Long, redirectedUrl: String, error: String)

    @JvmStatic
    external fun nativeLauncherNotifyGameExited()

    @JvmStatic
    external fun nativeLauncherShutdown()

    @JvmStatic
    external fun nativeGameSetSurface(surface: Surface?, width: Int, height: Int)

    @JvmStatic
    external fun nativeGameSetPaused(paused: Boolean)

    @JvmStatic
    external fun nativeGameRequestClose()

    @JvmStatic
    external fun nativeGameRun(args: Array<String>, accessToken: String): Int

    @JvmStatic
    external fun nativeInputKey(glfwKey: Int, action: Int, mods: Int)

    @JvmStatic
    external fun nativeInputChar(codePoint: Int)

    @JvmStatic
    external fun nativeInputMouseButton(glfwButton: Int, action: Int)

    @JvmStatic
    external fun nativeInputCursorPos(x: Double, y: Double)

    @JvmStatic
    external fun nativeInputCursorDelta(dx: Double, dy: Double)

    @JvmStatic
    external fun nativeInputScroll(dx: Double, dy: Double)

    @JvmStatic
    external fun nativeInputHeldKey(glfwKey: Int, down: Boolean)

    @JvmStatic
    external fun nativeInputHeldMouseButton(glfwButton: Int, down: Boolean)

    @JvmStatic
    external fun nativeOverlayAction(kind: String, arg1: String, arg2: String)

    fun falconDataDir(context: Context): File {
        val dir = context.getExternalFilesDir(null) ?: context.filesDir
        if (!dir.exists()) dir.mkdirs()
        return dir
    }

    open class DefaultHostCallbacks(private val activity: Activity) : HostCallbacks {
        override fun getClipboardText(): String {
            var text = ""
            val latch = CountDownLatch(1)
            activity.runOnUiThread {
                try {
                    val cm = activity.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
                    val clip = cm?.primaryClip
                    if (clip != null && clip.itemCount > 0) {
                        text = clip.getItemAt(0).coerceToText(activity)?.toString() ?: ""
                    }
                } catch (_: Throwable) {
                } finally {
                    latch.countDown()
                }
            }
            latch.await(500, TimeUnit.MILLISECONDS)
            return text
        }

        override fun setClipboardText(text: String) {
            activity.runOnUiThread {
                try {
                    val cm = activity.getSystemService(Context.CLIPBOARD_SERVICE) as? ClipboardManager
                    cm?.setPrimaryClip(ClipData.newPlainText("Falcon", text))
                } catch (_: Throwable) {
                }
            }
        }

        override fun openUrl(url: String) {
            activity.runOnUiThread {
                try {
                    val intent = Intent(Intent.ACTION_VIEW, Uri.parse(url))
                    intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                    activity.startActivity(intent)
                } catch (_: Throwable) {
                    Toast.makeText(activity, "Could not open browser for URL", Toast.LENGTH_SHORT).show()
                }
            }
        }

        override fun openFolder(path: String) {
            activity.runOnUiThread {
                try {
                    val folder = File(path)
                    if (!folder.exists()) folder.mkdirs()
                    val intent = Intent(Intent.ACTION_VIEW).apply {
                        setDataAndType(Uri.parse("content://com.android.externalstorage.documents/root/primary"), "vnd.android.document/directory")
                        addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
                    }
                    if (intent.resolveActivity(activity.packageManager) != null) {
                        activity.startActivity(intent)
                    } else {
                        Toast.makeText(activity, "Folder: $path", Toast.LENGTH_LONG).show()
                    }
                } catch (_: Throwable) {
                    Toast.makeText(activity, "Folder: $path", Toast.LENGTH_LONG).show()
                }
            }
        }

        override fun showErrorDialog(title: String, message: String) {
            activity.runOnUiThread {
                if (activity.isFinishing || activity.isDestroyed) return@runOnUiThread
                AlertDialog.Builder(activity)
                    .setTitle(title)
                    .setMessage(message)
                    .setPositiveButton(android.R.string.ok, null)
                    .show()
            }
        }

        override fun onCursorCapturedChanged(captured: Boolean) {}

        override fun onSoftKeyboardRequested(show: Boolean) {}
    }
}

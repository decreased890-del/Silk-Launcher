package com.falcon.launcher

import android.app.Activity
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.Service
import android.content.ContentValues
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.hardware.display.DisplayManager
import android.hardware.display.VirtualDisplay
import android.media.MediaRecorder
import android.media.projection.MediaProjection
import android.media.projection.MediaProjectionManager
import android.os.Build
import android.os.Environment
import android.os.IBinder
import android.os.ParcelFileDescriptor
import android.provider.MediaStore
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

/**
 * Foreground MediaProjection screen recorder for Silk Launcher gameplay.
 * Runs in `:game` alongside GameActivity and saves MP4 clips into Movies/SilkLauncher.
 */
class GameRecorderService : Service() {

    companion object {
        const val ACTION_START = "com.falcon.launcher.recorder.START"
        const val ACTION_STOP = "com.falcon.launcher.recorder.STOP"
        const val EXTRA_RESULT_CODE = "result_code"
        const val EXTRA_RESULT_DATA = "result_data"
        const val EXTRA_WIDTH = "width"
        const val EXTRA_HEIGHT = "height"
        const val EXTRA_DPI = "dpi"
        const val EXTRA_FPS = "fps"
        const val EXTRA_AUDIO = "audio"

        private const val CHANNEL_ID = "silk_game_recorder"
        private const val NOTIF_ID = 7742

        @Volatile
        var isRecording: Boolean = false
            private set

        @Volatile
        var recordingStartedAtMs: Long = 0L
            private set

        @Volatile
        var lastSavedPath: String = ""
            private set

        @Volatile
        var lastError: String = ""
            private set

        var onStateChanged: ((Boolean, String) -> Unit)? = null
    }

    private var projection: MediaProjection? = null
    private var virtualDisplay: VirtualDisplay? = null
    private var recorder: MediaRecorder? = null
    private var outputPfd: ParcelFileDescriptor? = null

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_START -> {
                startForegroundSafe()
                val code = intent.getIntExtra(EXTRA_RESULT_CODE, Activity.RESULT_CANCELED)
                val data: Intent? = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU) {
                    intent.getParcelableExtra(EXTRA_RESULT_DATA, Intent::class.java)
                } else {
                    @Suppress("DEPRECATION")
                    intent.getParcelableExtra(EXTRA_RESULT_DATA)
                }
                val width = intent.getIntExtra(EXTRA_WIDTH, 1280)
                val height = intent.getIntExtra(EXTRA_HEIGHT, 720)
                val dpi = intent.getIntExtra(EXTRA_DPI, 320)
                val fps = intent.getIntExtra(EXTRA_FPS, 30)
                val audio = intent.getBooleanExtra(EXTRA_AUDIO, false)
                if (code == Activity.RESULT_OK && data != null) {
                    startRecording(code, data, width, height, dpi, fps, audio)
                } else {
                    lastError = "Screen capture permission denied"
                    stopSelf()
                }
            }
            ACTION_STOP -> {
                stopRecording()
                stopSelf()
            }
        }
        return START_NOT_STICKY
    }

    private fun startForegroundSafe() {
        val nm = getSystemService(Context.NOTIFICATION_SERVICE) as NotificationManager
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val ch = NotificationChannel(
                CHANNEL_ID,
                "Silk Game Recorder",
                NotificationManager.IMPORTANCE_LOW
            )
            nm.createNotificationChannel(ch)
        }
        val notif = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            Notification.Builder(this, CHANNEL_ID)
        } else {
            @Suppress("DEPRECATION")
            Notification.Builder(this)
        }
            .setContentTitle("Silk Game Recorder")
            .setContentText("Recording gameplay to Movies/SilkLauncher")
            .setSmallIcon(android.R.drawable.presence_video_online)
            .setOngoing(true)
            .build()

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            startForeground(NOTIF_ID, notif, ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION)
        } else {
            startForeground(NOTIF_ID, notif)
        }
    }

    private fun startRecording(
        resultCode: Int,
        resultData: Intent,
        rawW: Int,
        rawH: Int,
        dpi: Int,
        fps: Int,
        withAudio: Boolean
    ) {
        stopRecording()
        // Keep encoder dimensions even multiples of 16
        val w = (rawW.coerceIn(640, 1920) / 16) * 16
        val h = (rawH.coerceIn(360, 1080) / 16) * 16
        val stamp = SimpleDateFormat("yyyyMMdd_HHmmss", Locale.US).format(Date())
        val fileName = "Silk_$stamp.mp4"

        runCatching {
            val mpm = getSystemService(Context.MEDIA_PROJECTION_SERVICE) as MediaProjectionManager
            val mp = mpm.getMediaProjection(resultCode, resultData)
                ?: throw IllegalStateException("MediaProjection unavailable")
            projection = mp

            val mr = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
                MediaRecorder(this)
            } else {
                @Suppress("DEPRECATION")
                MediaRecorder()
            }
            if (withAudio) {
                mr.setAudioSource(MediaRecorder.AudioSource.MIC)
            }
            mr.setVideoSource(MediaRecorder.VideoSource.SURFACE)
            mr.setOutputFormat(MediaRecorder.OutputFormat.MPEG_4)

            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                val values = ContentValues().apply {
                    put(MediaStore.Video.Media.DISPLAY_NAME, fileName)
                    put(MediaStore.Video.Media.MIME_TYPE, "video/mp4")
                    put(MediaStore.Video.Media.RELATIVE_PATH, "${Environment.DIRECTORY_MOVIES}/SilkLauncher")
                }
                val uri = contentResolver.insert(MediaStore.Video.Media.EXTERNAL_CONTENT_URI, values)
                    ?: throw IllegalStateException("Failed to create MediaStore video entry")
                outputPfd = contentResolver.openFileDescriptor(uri, "w")
                    ?: throw IllegalStateException("Failed to open video file descriptor")
                mr.setOutputFile(outputPfd!!.fileDescriptor)
                lastSavedPath = "Movies/SilkLauncher/$fileName"
            } else {
                val dir = File(getExternalFilesDir(Environment.DIRECTORY_MOVIES), "SilkLauncher").apply { mkdirs() }
                val outFile = File(dir, fileName)
                mr.setOutputFile(outFile.absolutePath)
                lastSavedPath = outFile.absolutePath
            }

            mr.setVideoEncoder(MediaRecorder.VideoEncoder.H264)
            if (withAudio) {
                mr.setAudioEncoder(MediaRecorder.AudioEncoder.AAC)
                mr.setAudioEncodingBitRate(128_000)
                mr.setAudioSamplingRate(44_100)
            }
            mr.setVideoSize(w, h)
            mr.setVideoFrameRate(fps.coerceIn(24, 60))
            mr.setVideoEncodingBitRate(if (w >= 1920) 12_000_000 else 7_000_000)
            mr.prepare()

            virtualDisplay = mp.createVirtualDisplay(
                "SilkRecorder",
                w,
                h,
                dpi.coerceIn(120, 640),
                DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR,
                mr.surface,
                null,
                null
            )
            mr.start()
            recorder = mr
            isRecording = true
            recordingStartedAtMs = System.currentTimeMillis()
            lastError = ""
            onStateChanged?.invoke(true, lastSavedPath)
        }.onFailure { err ->
            lastError = err.message ?: "Recording failed"
            stopRecording()
            onStateChanged?.invoke(false, "Error: $lastError")
            stopSelf()
        }
    }

    private fun stopRecording() {
        val wasRecording = isRecording
        isRecording = false
        runCatching { recorder?.stop() }
        runCatching { recorder?.reset() }
        runCatching { recorder?.release() }
        recorder = null
        runCatching { virtualDisplay?.release() }
        virtualDisplay = null
        runCatching { projection?.stop() }
        projection = null
        runCatching { outputPfd?.close() }
        outputPfd = null
        if (wasRecording) {
            onStateChanged?.invoke(false, "Saved: $lastSavedPath")
        }
    }

    override fun onDestroy() {
        stopRecording()
        super.onDestroy()
    }
}

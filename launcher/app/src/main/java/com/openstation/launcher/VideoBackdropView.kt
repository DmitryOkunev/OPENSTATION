package com.openstation.launcher

import android.content.Context
import android.media.MediaPlayer
import android.net.Uri
import android.util.Log
import android.view.SurfaceHolder
import android.view.SurfaceView

/** Muted hardware-decoded screensaver video rendered directly via SurfaceView HWC plane. */
class VideoBackdropView(context: Context) : SurfaceView(context), SurfaceHolder.Callback {
    // Hardware constraint (Amlogic S905X2): strictly a single simultaneous 4K60 HEVC MediaPlayer with isLooping = true.
    private var player: MediaPlayer? = null
    private var surfaceReady = false
    private var running = false
    private var prepared = false
    private var firstFrameNotified = false
    private var videoResId: Int = R.raw.saver_earth
    private var pendingFirstFrameRunnable: Runnable? = null
    private var pendingSafetyTimeoutRunnable: Runnable? = null

    var onFirstFrameReady: (() -> Unit)? = null
    var onPlaybackError: ((resId: Int) -> Unit)? = null

    init {
        holder.addCallback(this)
    }

    fun setVideoRes(resId: Int) {
        if (videoResId == resId) return
        videoResId = resId
        if (running && surfaceReady) {
            createPlayer(holder)
        } else {
            releasePlayer()
        }
    }

    fun setRunning(enabled: Boolean) {
        running = enabled
        visibility = if (enabled) VISIBLE else GONE
        if (!enabled) {
            releasePlayer()
            return
        }
        val p = player
        if (p != null && prepared && surfaceReady) {
            try {
                if (!p.isPlaying) p.start()
                if (!firstFrameNotified) notifyFirstFrameOnce()
            } catch (_: Exception) {
                releasePlayer()
                if (surfaceReady) createPlayer(holder)
            }
        } else if (surfaceReady && p == null) {
            createPlayer(holder)
        }
    }

    private fun cancelPendingRunnables() {
        pendingFirstFrameRunnable?.let { removeCallbacks(it) }
        pendingFirstFrameRunnable = null
        pendingSafetyTimeoutRunnable?.let { removeCallbacks(it) }
        pendingSafetyTimeoutRunnable = null
    }

    private fun notifyFirstFrameOnce() {
        if (!running || firstFrameNotified) return
        firstFrameNotified = true
        cancelPendingRunnables()
        onFirstFrameReady?.invoke()
    }

    private fun createPlayer(surfaceHolder: SurfaceHolder) {
        releasePlayer()
        if (!running || !surfaceReady) return
        val targetRes = videoResId
        try {
            val p = MediaPlayer()
            player = p
            firstFrameNotified = false
            p.setDisplay(surfaceHolder)
            try {
                p.setVideoScalingMode(MediaPlayer.VIDEO_SCALING_MODE_SCALE_TO_FIT_WITH_CROPPING)
            } catch (_: Exception) {}
            p.setVolume(0f, 0f)
            p.isLooping = true
            p.setDataSource(context, Uri.parse("android.resource://${context.packageName}/$targetRes"))
            p.setOnInfoListener { mp, what, _ ->
                if (mp === player && running && what == MediaPlayer.MEDIA_INFO_VIDEO_RENDERING_START) {
                    notifyFirstFrameOnce()
                }
                false
            }
            p.setOnPreparedListener { mp ->
                if (mp !== player || !running || !surfaceReady) return@setOnPreparedListener
                prepared = true
                Log.i("VideoBackdropView", "Prepared raw=$targetRes ${mp.videoWidth}x${mp.videoHeight} dur=${mp.duration}ms")
                try {
                    mp.start()
                    val r90 = Runnable {
                        if (running && surfaceReady && player === mp) {
                            notifyFirstFrameOnce()
                        }
                    }
                    pendingFirstFrameRunnable = r90
                    postDelayed(r90, 90L)
                    val r350 = Runnable {
                        if (running && surfaceReady && player === mp) {
                            notifyFirstFrameOnce()
                        }
                    }
                    pendingSafetyTimeoutRunnable = r350
                    postDelayed(r350, 350L)
                } catch (e: Exception) {
                    Log.w("VideoBackdropView", "Start failed raw=$targetRes: ${e.message}")
                    if (mp === player) {
                        releasePlayer()
                        onPlaybackError?.invoke(targetRes)
                    }
                }
            }
            p.setOnErrorListener { mp, what, extra ->
                if (mp !== player) return@setOnErrorListener true
                Log.w("VideoBackdropView", "Playback error raw=$targetRes what=$what extra=$extra")
                releasePlayer()
                onPlaybackError?.invoke(targetRes)
                true
            }
            p.prepareAsync()
        } catch (e: Exception) {
            Log.w("VideoBackdropView", "Failed to create player for raw=$targetRes: ${e.message}")
            releasePlayer()
            onPlaybackError?.invoke(targetRes)
        }
    }

    private fun releasePlayer() {
        cancelPendingRunnables()
        prepared = false
        firstFrameNotified = false
        val old = player
        player = null
        if (old != null) {
            try { old.setOnPreparedListener(null) } catch (_: Exception) {}
            try { old.setOnInfoListener(null) } catch (_: Exception) {}
            try { old.setOnErrorListener(null) } catch (_: Exception) {}
            try { old.release() } catch (_: Exception) {}
        }
    }

    override fun surfaceCreated(surfaceHolder: SurfaceHolder) {
        surfaceReady = true
        if (running) createPlayer(surfaceHolder)
    }

    override fun surfaceChanged(surfaceHolder: SurfaceHolder, format: Int, width: Int, height: Int) = Unit

    override fun surfaceDestroyed(surfaceHolder: SurfaceHolder) {
        surfaceReady = false
        releasePlayer()
    }

    override fun onDetachedFromWindow() {
        releasePlayer()
        super.onDetachedFromWindow()
    }
}

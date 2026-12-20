package com.openstation.launcher

import android.app.Activity
import android.graphics.drawable.BitmapDrawable
import android.os.Bundle
import android.view.Gravity
import android.widget.FrameLayout
import kotlin.math.roundToInt

/** A distinct focused window lets the station reserve held arrows for the light controls. */
class ZigbeeActivity : Activity() {
    private lateinit var screen: ZigbeeScreen

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        LiquidGlassKit.ensureInitialized(this)
        LiquidGlassKit.sharpWallpaper?.let { window.setBackgroundDrawable(BitmapDrawable(resources, it)) }
        val metrics = resources.displayMetrics
        val width = minOf((820 * metrics.density).roundToInt(), metrics.widthPixels)
        val height = minOf((450 * metrics.density).roundToInt(), metrics.heightPixels)
        screen = ZigbeeScreen(this, onClose = { finish() })
        setContentView(FrameLayout(this).apply {
            setBackgroundColor(0x99030711.toInt())
            addView(screen, FrameLayout.LayoutParams(width, height, Gravity.CENTER))
        })
        screen.focusFirst()
    }

    override fun onBackPressed() {
        if (!screen.backToDevices()) finish()
    }
}

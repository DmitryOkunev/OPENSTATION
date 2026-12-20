package com.openstation.launcher

/** Match the daemon's effective output without changing Android's stream index. */
internal object AudioRoutePolicy {
    // Android 9's external-media curve drops to -40 dB at index 20. Lift
    // mid-range PCM by at most 12 index steps, leave mute and full scale alone.
    // The logical UI/AVRCP index must not be fed back through this conversion.
    fun hdmiIndex(index: Int, max: Int): Int {
        val safe = index.coerceIn(0, max.coerceAtLeast(1))
        if (max != 100 || safe <= 1) return safe
        return safe + minOf(12, (safe - 1) / 2, (100 - safe) / 3)
    }

    fun halParameters(route: String, hdmiActive: Boolean, percent: Int): String {
        // "both" normally means speakers + jack. With the optional HDMI Max
        // service it means speakers + HDMI, which only the daemon can resolve.
        val hdmi = hdmiActive && (route == "hdmi" || route == "both") && percent > 0
        val speakerMute = route == "hdmi" || route == "headphones"
        return "Audio hdmi-out mute=${if (hdmi) 0 else 1};speaker_mute=${if (speakerMute) 1 else 0}"
    }
}

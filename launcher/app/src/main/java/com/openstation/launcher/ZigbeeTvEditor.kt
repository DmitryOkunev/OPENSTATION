package com.openstation.launcher

/** Unconfirmed TV edits belong to one device. Merely focusing a control is not an edit. */
internal class ZigbeeTvEditor {
    enum class Control(val command: String) {
        BRIGHTNESS("brightness"), TEMPERATURE("color_temp"), HUE("color"), SATURATION("color")
    }

    private var ieee: String? = null
    var brightness = 100
        private set
    var kelvin = 4000
        private set
    var hue = 0
        private set
    var saturation = 100
        private set
    private var lastBrightness = brightness
    private var lastKelvin = kelvin
    private var lastHue = hue
    private var lastSaturation = saturation

    fun sync(
        device: ZigbeeTvDevice,
        reportedHue: Int,
        reportedSaturation: Int,
        reset: Boolean = false,
        confirmedCommand: String? = null
    ) {
        val sameDevice = !reset && device.ieee == ieee
        fun keep(control: Control) = sameDevice && confirmedCommand != control.command && device.allows(control.command)
        // A clamped arrow press or returning to the reported value isn't an edit.
        // Treat hue and saturation as a pair because the command carries one RGB value.
        val keepBrightness = brightness != lastBrightness && keep(Control.BRIGHTNESS)
        val keepKelvin = kelvin != lastKelvin && keep(Control.TEMPERATURE)
        val keepColor = (hue != lastHue || saturation != lastSaturation) && keep(Control.HUE)
        ieee = device.ieee
        lastBrightness = (device.brightness ?: 100).coerceIn(1, 100)
        lastKelvin = device.colorTemp?.let { ZigbeeTvDevice.kelvin(it) } ?: 4000
        lastHue = reportedHue % 360
        lastSaturation = reportedSaturation
        if (!keepBrightness) brightness = lastBrightness
        if (!keepKelvin) kelvin = lastKelvin
        if (!keepColor) {
            hue = lastHue
            saturation = lastSaturation
        }
    }

    fun adjust(control: Control, delta: Int, repeat: Int) {
        val step = if (repeat >= 6) delta * 5 else delta
        when (control) {
            Control.BRIGHTNESS -> brightness = (brightness + step).coerceIn(1, 100)
            Control.TEMPERATURE -> kelvin = (kelvin + step * 50).coerceIn(2000, 6500)
            Control.HUE -> {
                hue = (hue + step + 360) % 360
                if (saturation == 0) saturation = 100
            }
            Control.SATURATION -> saturation = (saturation + step).coerceIn(0, 100)
        }
    }
}

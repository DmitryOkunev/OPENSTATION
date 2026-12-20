package com.openstation.launcher

import org.junit.Assert.*
import org.junit.Test

class ZigbeeTvDeviceTest {
    private val light = ZigbeeTvDevice(
        ieee = "0x0011223344556677", name = "Торшер", model = "", category = "light",
        online = true, on = true, brightness = 37, supportsColor = true,
        supportsColorTemp = true, color = "#00DFFF", colorTemp = 250, colorMode = "rgb"
    )

    @Test fun actionsFollowReportedCapabilities() {
        assertTrue(light.canSwitch && light.canDim && light.canSetRgb && light.canSetWhite)
        val white = light.copy(supportsColor = false, supportsBrightness = false)
        assertFalse(white.canSetRgb || white.canDim)
        assertTrue(white.canSetWhite)
        assertTrue(light.copy(brightness = null, supportsBrightness = true).canDim)
        assertFalse(light.copy(supportsColorTemp = false).canSetWhite)
        val plug = light.copy(category = "plug", supportsColor = false, supportsColorTemp = false)
        assertTrue(plug.canSwitch)
        assertFalse(plug.canDim || plug.canSetRgb || plug.canSetWhite)
        for (type in listOf("sensor", "button", "thermostat", "contact")) {
            assertFalse(plug.copy(category = type).canSwitch)
        }
    }

    @Test fun staleReportsNeverEnableOfflineControls() {
        val offline = light.copy(online = false)
        assertFalse(offline.canSwitch || offline.canDim || offline.canSetRgb || offline.canSetWhite)
        for (command in listOf("off", "brightness", "color", "color_temp")) {
            assertTrue(light.allows(command))
            assertFalse(offline.allows(command))
        }
        assertFalse(light.allows("identify"))
        assertFalse(light.copy(supportsColor = false).allows("color"))
        assertFalse(light.copy(supportsColorTemp = false).allows("color_temp"))
    }

    @Test fun explicitPowerCommandsAvoidAnUnintendedToggleOnStaleState() {
        assertEquals("off", light.powerCommand)
        assertEquals("on", light.copy(on = false).powerCommand)
        assertEquals("toggle", light.copy(on = null).powerCommand)
        assertFalse(light.allows("toggle"))
        assertFalse(light.copy(on = false).allows("off"))
        assertTrue(light.copy(on = false).allows("on"))
    }

    @Test fun onlyTheActiveModeIsShown() {
        assertEquals(light.color, light.activeColor)
        assertNull(light.activeTemperature)
        val warm = light.copy(colorMode = "color_temp")
        assertNull(warm.activeColor)
        assertEquals(250, warm.activeTemperature)
        assertNull(warm.copy(on = false).activeTemperature)
        assertNull(light.copy(on = false).activeColor)
    }

    @Test fun boundedWhiteScaleRoundTripsInFiftyKelvinSteps() {
        assertEquals(500, ZigbeeTvDevice.mireds(2000))
        assertEquals(250, ZigbeeTvDevice.mireds(4000))
        assertEquals(154, ZigbeeTvDevice.mireds(6500))
        assertEquals(6500, ZigbeeTvDevice.kelvin(153))
        assertEquals(2000, ZigbeeTvDevice.kelvin(500))
        for (k in 2000..6500 step 50) {
            val mireds = ZigbeeTvDevice.mireds(k)
            assertTrue(mireds in 153..500)
            assertEquals(k, ZigbeeTvDevice.kelvin(mireds))
        }
    }
}

package com.openstation.launcher

import android.view.KeyEvent
import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class HomePageOrderTest {
    @Test fun dockArrowsStayWithinDockOrOpenTheAdjacentHomePage() {
        for (page in 1..2) {
            assertEquals(HomePageOrder.DockTarget.HOME_BUTTON, HomePageOrder.dockTarget(page, false, true))
            assertEquals(HomePageOrder.DockTarget.BAR, HomePageOrder.dockTarget(page, true, false))
        }
        assertEquals(HomePageOrder.DockTarget.STAY, HomePageOrder.dockTarget(1, false, false))
        assertEquals(HomePageOrder.DockTarget.HOME_PAGE, HomePageOrder.dockTarget(1, true, true))
        assertEquals(HomePageOrder.DockTarget.HOME_PAGE, HomePageOrder.dockTarget(2, false, false))
        assertEquals(HomePageOrder.DockTarget.STAY, HomePageOrder.dockTarget(2, true, true))
    }

    @Test fun navigationKeepsHomeBetweenMusicAndStation() {
        assertEquals(0, HomePageOrder.position(1))
        assertEquals(1, HomePageOrder.position(0))
        assertEquals(2, HomePageOrder.position(2))
        assertEquals(1, HomePageOrder.adjacent(0, -1))
        assertEquals(2, HomePageOrder.adjacent(0, 1))
        assertEquals(0, HomePageOrder.adjacent(1, 1))
        assertEquals(0, HomePageOrder.adjacent(2, -1))
        assertNull(HomePageOrder.adjacent(1, -1))
        assertNull(HomePageOrder.adjacent(2, 1))
    }

    @Test fun sourceButtonAndShortcutsQuicklySwitchBetweenScreens() {
        // Source/Input button cycles Home(0) -> Station(2) -> Music(1) -> Home(0)
        assertEquals(2, HomePageOrder.quickSwitchPage(0, KeyEvent.KEYCODE_TV_INPUT))
        assertEquals(1, HomePageOrder.quickSwitchPage(2, KeyEvent.KEYCODE_TV_INPUT))
        assertEquals(0, HomePageOrder.quickSwitchPage(1, KeyEvent.KEYCODE_TV_INPUT))

        // Unmapped remote Source/Mode scanCodes also cycle
        assertEquals(2, HomePageOrder.quickSwitchPage(0, KeyEvent.KEYCODE_UNKNOWN, scanCode = 227))
        assertEquals(1, HomePageOrder.quickSwitchPage(2, KeyEvent.KEYCODE_UNKNOWN, scanCode = 373))

        // CH+/CH- and L1/R1 step left/right
        assertEquals(2, HomePageOrder.quickSwitchPage(0, KeyEvent.KEYCODE_CHANNEL_UP))
        assertEquals(1, HomePageOrder.quickSwitchPage(0, KeyEvent.KEYCODE_CHANNEL_DOWN))
        assertEquals(2, HomePageOrder.quickSwitchPage(0, KeyEvent.KEYCODE_BUTTON_R1))
        assertEquals(1, HomePageOrder.quickSwitchPage(0, KeyEvent.KEYCODE_BUTTON_L1))

        // Direct numeric shortcuts 1=Music, 2=Alice, 3=Station
        assertEquals(1, HomePageOrder.quickSwitchPage(2, KeyEvent.KEYCODE_1))
        assertEquals(0, HomePageOrder.quickSwitchPage(1, KeyEvent.KEYCODE_2))
        assertEquals(2, HomePageOrder.quickSwitchPage(1, KeyEvent.KEYCODE_3))

        assertNull(HomePageOrder.quickSwitchPage(0, KeyEvent.KEYCODE_DPAD_CENTER))
    }
}

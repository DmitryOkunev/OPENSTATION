package com.openstation.launcher

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class StationAppsPolicyTest {
    @Test
    fun updatesKeepTheFocusedAppOrUseItsNearestRemainingNeighbour() {
        val visible = listOf("market", "music", "radio")
        assertEquals("music", StationAppsPolicy.focusAfterRefresh("music", 5, visible))
        assertEquals("music", StationAppsPolicy.focusAfterRefresh("removed", 1, visible))
        assertEquals("radio", StationAppsPolicy.focusAfterRefresh("removed", 3, visible))
        assertEquals(null, StationAppsPolicy.focusAfterRefresh(null, -1, visible))
        assertEquals(null, StationAppsPolicy.focusAfterRefresh("old", 2, emptyList()))
    }

    @Test
    fun movingAnAppRespectsThePinnedMarketAndLastRow() {
        assertEquals(null, StationAppsPolicy.moveDestination(0, 1, 5))
        assertEquals(null, StationAppsPolicy.moveDestination(1, -1, 5))
        assertEquals(1, StationAppsPolicy.moveDestination(3, -4, 5))
        assertEquals(4, StationAppsPolicy.moveDestination(1, 4, 5))
        assertEquals(3, StationAppsPolicy.moveDestination(4, -1, 5))
        assertEquals(null, StationAppsPolicy.moveDestination(-1, 1, 5))
        assertEquals(null, StationAppsPolicy.moveDestination(4, 1, 5))
    }


    private data class FakeApp(val pkg: String, val label: String)

    private val market = FakeApp(StationAppsPolicy.PKG_OPENSTATION_APPS, StationAppsPolicy.MARKET_LABEL)
    private val music = FakeApp(StationAppsPolicy.PKG_YANDEX_MUSIC, "Музыка")

    @Test
    fun marketIsForciblyInjectedFirstEvenWhenNoAppsInstalled() {
        val visible = StationAppsPolicy.buildVisibleEntries(
            marketEntry = market,
            extraPinnedAfterMarket = emptyList(),
            installedEntries = emptyList(),
            savedOrder = emptyList(),
            hiddenPackages = emptySet(),
            pkgOf = { it.pkg }
        )
        assertEquals(listOf(market), visible)
    }

    @Test
    fun marketCannotBeHiddenOrMovedByUserPrefs() {
        val yt = FakeApp("org.smarttube.stable", "SmartTube")
        val kodi = FakeApp("org.xbmc.kodi", "Kodi")
        val visible = StationAppsPolicy.buildVisibleEntries(
            marketEntry = market,
            extraPinnedAfterMarket = listOf(music),
            installedEntries = listOf(yt, kodi),
            savedOrder = listOf("org.xbmc.kodi", StationAppsPolicy.PKG_OPENSTATION_APPS, "org.smarttube.stable"),
            hiddenPackages = setOf(
                StationAppsPolicy.PKG_OPENSTATION_APPS,
                StationAppsPolicy.PKG_VIRTUAL_MARKET_API,
                "org.smarttube.stable"
            ),
            pkgOf = { it.pkg }
        )
        assertEquals(listOf(market, kodi, music), visible)
        assertFalse(StationAppsPolicy.sanitizeHiddenPackages(setOf(StationAppsPolicy.PKG_OPENSTATION_APPS)).contains(StationAppsPolicy.PKG_OPENSTATION_APPS))
        assertFalse(StationAppsPolicy.sanitizeSavedOrder(listOf("a", StationAppsPolicy.PKG_OPENSTATION_APPS, "b")).contains(StationAppsPolicy.PKG_OPENSTATION_APPS))
    }

    @Test
    fun duplicateAndLegacyMarketPackagesAreSkippedOrDeduped() {
        val dupVirtual = FakeApp(StationAppsPolicy.PKG_VIRTUAL_MARKET_API, "Old Market")
        val app = FakeApp("com.example.tv", "TV Player")
        val visible = StationAppsPolicy.buildVisibleEntries(
            marketEntry = market,
            extraPinnedAfterMarket = listOf(music),
            installedEntries = listOf(dupVirtual, app),
            savedOrder = emptyList(),
            hiddenPackages = emptySet(),
            pkgOf = { it.pkg }
        )
        assertEquals(listOf(market, music, app), visible)
        assertTrue(StationAppsPolicy.shouldSkipDiscoveredPackage("com.openstation.launcher", "com.openstation.launcher"))
        assertTrue(StationAppsPolicy.shouldSkipDiscoveredPackage("com.openstation.market", "com.openstation.launcher"))
        assertTrue(StationAppsPolicy.shouldSkipDiscoveredPackage("com.openstation.radio", "com.openstation.launcher"))
        assertTrue(StationAppsPolicy.isRadioPackage(StationAppsPolicy.PKG_RADIO))
        assertTrue(StationAppsPolicy.isRadioPackage(StationAppsPolicy.PKG_VIRTUAL_RADIO_API))
        assertFalse(StationAppsPolicy.isRadioPackage("org.smarttube.stable"))
        assertTrue(StationAppsPolicy.shouldSkipDiscoveredPackage("com.openstation.ime", "com.openstation.launcher"))
        assertFalse(StationAppsPolicy.shouldSkipDiscoveredPackage("org.smarttube.stable", "com.openstation.launcher"))
    }

    @Test
    fun userInstalledYandexAppsLikeBrowserStayVisibleWhileStockSystemShellStaysHidden() {
        assertFalse(StationAppsPolicy.shouldSkipDiscoveredPackage("com.yandex.browser", "com.openstation.launcher", isSystemApp = false))
        assertFalse(StationAppsPolicy.shouldSkipDiscoveredPackage("com.yandex.browser.beta", "com.openstation.launcher", isSystemApp = false))
        assertFalse(StationAppsPolicy.shouldSkipDiscoveredPackage("com.yandex.browser.tv", "com.openstation.launcher", isSystemApp = false))
        assertFalse(StationAppsPolicy.shouldSkipDiscoveredPackage("com.yandex.browser.tv", "com.openstation.launcher", isSystemApp = true))
        assertFalse(StationAppsPolicy.shouldSkipDiscoveredPackage("ru.yandex.music", "com.openstation.launcher", isSystemApp = false))
        assertFalse(StationAppsPolicy.shouldSkipDiscoveredPackage("com.yandex.customapp", "com.openstation.launcher", isSystemApp = false))

        assertTrue(StationAppsPolicy.shouldSkipDiscoveredPackage("com.yandex.tv.settings", "com.openstation.launcher", isSystemApp = true))
        assertTrue(StationAppsPolicy.shouldSkipDiscoveredPackage("com.yandex.tv.input.efir", "com.openstation.launcher", isSystemApp = true))
        assertTrue(StationAppsPolicy.shouldSkipDiscoveredPackage("com.yandex.tv.vendor.config", "com.openstation.launcher", isSystemApp = true))
        assertTrue(StationAppsPolicy.shouldSkipDiscoveredPackage("ru.yandex.bleremotecontrol", "com.openstation.launcher", isSystemApp = true))
        assertTrue(StationAppsPolicy.shouldSkipDiscoveredPackage("ru.yandex.quasar.app", "com.openstation.launcher", isSystemApp = true))
        assertTrue(StationAppsPolicy.shouldSkipDiscoveredPackage("com.yandex.server.SystemExtensionService", "com.openstation.launcher", isSystemApp = true))
        assertTrue(StationAppsPolicy.shouldSkipDiscoveredPackage("com.yandex.unknown.system", "com.openstation.launcher", isSystemApp = true))
    }
}

package com.openstation.launcher

/**
 * Enforces that OpenStation's built-in App Market (MarketActivity) is always pinned at
 * position #1 in launcher app grids and cannot be hidden, displaced, or filtered out by stale prefs.
 */
object StationAppsPolicy {
    const val PKG_OPENSTATION_APPS = "__openstation_apps__"
    const val PKG_YANDEX_MUSIC = "__ym__"
    const val PKG_RADIO = "__radio__"
    const val PKG_VIRTUAL_MARKET_API = "com.openstation.market"
    const val PKG_VIRTUAL_MUSIC_API = "com.openstation.music"
    const val PKG_VIRTUAL_RADIO_API = "com.openstation.radio"
    const val MARKET_LABEL = "Маркет"
    const val MARKET_SUBTITLE = "OPENSTATION APPS · APK"

    private val NON_HIDEABLE_MARKET_IDS = setOf(
        PKG_OPENSTATION_APPS,
        PKG_VIRTUAL_MARKET_API
    )

    fun isMarketPackage(pkg: String?): Boolean {
        if (pkg.isNullOrBlank()) return false
        return NON_HIDEABLE_MARKET_IDS.contains(pkg.trim())
    }

    fun isRadioPackage(pkg: String?): Boolean {
        val trimmed = pkg?.trim() ?: return false
        return trimmed == PKG_RADIO || trimmed == PKG_VIRTUAL_RADIO_API
    }

    /** Restore the same tile after a package change, or the nearest remaining slot after uninstall. */
    internal fun focusAfterRefresh(previousPkg: String?, previousIndex: Int, visible: List<String>): String? {
        if (previousPkg == null || previousIndex < 0 || visible.isEmpty()) return null
        return if (previousPkg in visible) previousPkg else visible[previousIndex.coerceAtMost(visible.lastIndex)]
    }

    internal fun moveDestination(index: Int, delta: Int, size: Int): Int? {
        if (index !in 1 until size) return null // slot zero belongs to the market
        return (index + delta).coerceIn(1, size - 1).takeIf { it != index }
    }

    private val STOCK_YANDEX_SYSTEM_PREFIXES = listOf(
        "ru.yandex.quasar",
        "com.yandex.quasar",
        "com.yandex.io.",
        "com.yandex.launcher",
        "com.yandex.tv.home",
        "com.yandex.tv.settings",
        "com.yandex.tv.input",
        "com.yandex.tv.vendor",
        "com.yandex.tv.setup",
        "com.yandex.tv.live",
        "com.yandex.tv.services",
        "com.yandex.tv.media",
        "com.yandex.tv.auth",
        "com.yandex.tv.ota",
        "com.yandex.server.",
        "ru.yandex.bleremotecontrol"
    )

    private val ALLOWED_USER_YANDEX_PACKAGES = setOf(
        "com.yandex.browser",
        "com.yandex.browser.beta",
        "com.yandex.browser.alpha",
        "com.yandex.browser.lite",
        "com.yandex.browser.tv",
        "com.yandex.tv.browser",
        "ru.yandex.music",
        "ru.yandex.yandexmaps",
        "ru.yandex.searchplugin",
        "ru.yandex.disk",
        "ru.yandex.mail",
        "com.yandex.aliceapp",
        "com.yandex.books"
    )

    fun shouldSkipDiscoveredPackage(pkg: String?, launcherPackage: String, isSystemApp: Boolean = false): Boolean {
        if (pkg.isNullOrBlank()) return true
        val trimmed = pkg.trim()
        if (trimmed == launcherPackage ||
            trimmed == "com.openstation.ime" ||
            trimmed == PKG_VIRTUAL_MARKET_API ||
            trimmed == PKG_VIRTUAL_MUSIC_API ||
            trimmed == PKG_VIRTUAL_RADIO_API
        ) {
            return true
        }
        if (ALLOWED_USER_YANDEX_PACKAGES.contains(trimmed)) return false
        if (STOCK_YANDEX_SYSTEM_PREFIXES.any { trimmed == it || trimmed.startsWith(it) }) return true
        if (isSystemApp && (trimmed.startsWith("com.yandex.") || trimmed.startsWith("ru.yandex."))) return true
        return false
    }

    fun sanitizeHiddenPackages(raw: Set<String>): MutableSet<String> {
        val clean = HashSet<String>(raw.size)
        for (p in raw) {
            val trimmed = p.trim()
            if (trimmed.isNotEmpty() && !isMarketPackage(trimmed)) {
                clean.add(trimmed)
            }
        }
        return clean
    }

    fun sanitizeSavedOrder(rawOrder: List<String>): MutableList<String> {
        val clean = ArrayList<String>(rawOrder.size)
        val seen = HashSet<String>(rawOrder.size)
        for (p in rawOrder) {
            val trimmed = p.trim()
            if (trimmed.isNotEmpty() && !isMarketPackage(trimmed) && seen.add(trimmed)) {
                clean.add(trimmed)
            }
        }
        return clean
    }

    /**
     * Builds the final visible app list with [marketEntry] forcibly pinned at index 0.
     * [extraPinnedAfterMarket] (such as Yandex Music) and [installedEntries] remain reorderable
     * and hideable without ever displacing or hiding [marketEntry].
     */
    fun <T> buildVisibleEntries(
        marketEntry: T,
        extraPinnedAfterMarket: List<T>,
        installedEntries: List<T>,
        savedOrder: List<String>,
        hiddenPackages: Set<String>,
        pkgOf: (T) -> String
    ): List<T> {
        val cleanHidden = sanitizeHiddenPackages(hiddenPackages)
        val cleanOrder = sanitizeSavedOrder(savedOrder)
        val orderIdx = HashMap<String, Int>(cleanOrder.size)
        cleanOrder.forEachIndexed { idx, p -> orderIdx[p] = idx }

        val reorderable = ArrayList<T>(extraPinnedAfterMarket.size + installedEntries.size)
        val seen = HashSet<String>()
        val marketPkg = pkgOf(marketEntry)
        seen.add(marketPkg)

        for (item in extraPinnedAfterMarket) {
            val p = pkgOf(item)
            if (p.isNotEmpty() && !isMarketPackage(p) && seen.add(p)) {
                reorderable.add(item)
            }
        }
        for (item in installedEntries) {
            val p = pkgOf(item)
            if (p.isNotEmpty() && !isMarketPackage(p) && seen.add(p)) {
                reorderable.add(item)
            }
        }

        val defaultPos = HashMap<String, Int>(reorderable.size)
        reorderable.forEachIndexed { idx, item -> defaultPos[pkgOf(item)] = idx }

        val sortedReorderable = reorderable.sortedWith { a, b ->
            val pa = pkgOf(a)
            val pb = pkgOf(b)
            val ka = orderIdx[pa] ?: (10000 + (defaultPos[pa] ?: 0))
            val kb = orderIdx[pb] ?: (10000 + (defaultPos[pb] ?: 0))
            ka.compareTo(kb)
        }

        val out = ArrayList<T>(1 + sortedReorderable.size)
        out.add(marketEntry)
        for (item in sortedReorderable) {
            if (!cleanHidden.contains(pkgOf(item))) {
                out.add(item)
            }
        }
        return out
    }
}

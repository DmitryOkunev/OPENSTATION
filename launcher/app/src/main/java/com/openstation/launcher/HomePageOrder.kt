package com.openstation.launcher

/** Logical page ids stay stable while their visual order is music, home, station. */
object HomePageOrder {
    private val pages = intArrayOf(1, 0, 2)

    internal enum class DockTarget { BAR, HOME_BUTTON, HOME_PAGE, STAY }

    // The dock sits outside the page's scroll container. At the outer screen edge stop here.
    internal fun dockTarget(page: Int, homeButton: Boolean, right: Boolean) = when {
        right && !homeButton -> DockTarget.HOME_BUTTON
        !right && homeButton -> DockTarget.BAR
        adjacent(page, if (right) 1 else -1) == 0 -> DockTarget.HOME_PAGE
        else -> DockTarget.STAY
    }

    fun position(page: Int): Int = pages.indexOf(page).also { require(it >= 0) }

    fun adjacent(page: Int, direction: Int): Int? {
        require(direction == -1 || direction == 1)
        return pages.getOrNull(position(page) + direction)
    }
}

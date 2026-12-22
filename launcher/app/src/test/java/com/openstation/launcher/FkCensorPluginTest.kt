package com.openstation.launcher

import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test

class FkCensorPluginTest {
    private val settings = JSONObject().put("auto", true).put("badge", true)
    private val plugin = JSONObject().put("enabled", true).put("settings", settings)
    private val local = JSONObject().put("ok", true).put("enabled", false).put("auto", true)
        .put("badge", false).put("state", "ready").put("count", 42).put("played", 9)
    private val commands = mutableListOf<String>()
    private var writes = 0

    private fun sync() = FkCensorPlugin.sync(plugin, { op ->
        if (op != "status") commands += op
        when (op) {
            "enable" -> local.put("enabled", true)
            "show" -> local.put("badge", true)
            "autoOff" -> local.put("auto", false)
            "restoreOff" -> local.put("restore", false)
        }
        local
    }) { path, body ->
        writes++
        if (path == "/toggle") plugin.put("enabled", body.getBoolean("enabled"))
        else body.getJSONObject("settings").let { patch ->
            for (key in patch.keys()) settings.put(key, patch.get(key))
        }
    }

    @Test fun startupPreservesLocalSettingsAndIdlePollingDoesNotWrite() {
        sync()
        assertFalse(plugin.getBoolean("enabled"))
        assertFalse(settings.getBoolean("badge"))
        assertTrue(settings.getString("catalog").contains("42"))
        assertTrue(settings.getString("counts").contains("9"))
        writes = 0
        sync()
        assertEquals(0, writes)
        assertTrue(commands.isEmpty())
    }

    @Test fun webAndTvChangesPropagateBothWays() {
        sync()
        plugin.put("enabled", true)
        settings.put("auto", false).put("badge", true)
        sync()
        assertEquals(listOf("enable", "autoOff", "show"), commands)
        local.put("enabled", false).put("badge", false)
        sync()
        assertFalse(plugin.getBoolean("enabled"))
        assertFalse(settings.getBoolean("badge"))
    }

    @Test fun restorationHasItsOwnSwitchAndCounter() {
        settings.put("restore", true)
        local.put("restore", true).put("restored", 3)
        sync()
        assertEquals("3", settings.getString("restored"))
        settings.put("restore", false)
        sync()
        assertEquals(listOf("restoreOff"), commands)
        local.put("restore", true)
        sync()
        assertTrue(settings.getBoolean("restore"))
        assertFalse(plugin.getBoolean("enabled"))
    }

    @Test fun commandsAreDeferredWhileBusyAndConsumedOnce() {
        sync()
        local.put("state", "busy")
        settings.put("operation", "Очистить кеш")
        sync()
        assertTrue(commands.isEmpty())
        local.put("state", "ready")
        sync()
        sync()
        settings.put("operation", "Обновить базу")
        sync()
        sync()
        assertEquals(listOf("clear", "refresh"), commands)
    }
}

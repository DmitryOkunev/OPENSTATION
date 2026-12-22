package com.openstation.launcher

import android.content.Context
import android.util.Log
import org.json.JSONObject
import java.io.ByteArrayOutputStream
import java.io.File
import java.net.HttpURLConnection
import java.net.URL
import java.nio.file.Files
import java.nio.file.StandardCopyOption
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

internal class FkCensorManager(context: Context) {
    private val prefs = context.getSharedPreferences("fk_censor", Context.MODE_PRIVATE)
    private val cache = File(context.filesDir, "fk-censor-v2.json")
    private val executor = Executors.newSingleThreadScheduledExecutor()
    @Volatile private var catalog = emptyMap<String, FkAudio>()
    @Volatile var enabled = prefs.getBoolean("enabled", false)
        private set
    @Volatile var showBadge = prefs.getBoolean("badge", true)
        private set
    private var state = "empty"
    private var updatedAt = 0L
    private var busy = true
    private var closed = false

    init {
        executor.execute {
            try {
                if (cache.isFile) {
                    val parsed = FkCensorCatalog.parse(cache.readText())
                    val timestamp = cache.lastModified()
                    synchronized(this) {
                        catalog = parsed
                        updatedAt = timestamp
                        state = "cached"
                    }
                }
            } catch (e: Exception) {
                synchronized(this) { state = "error" }
                Log.w("FkCensor", "Cannot read cached catalog", e)
            }
            synchronized(this) {
                busy = false
                if (enabled) refresh()
            }
        }
        executor.scheduleWithFixedDelay({
            synchronized(this) {
                if (enabled && prefs.getBoolean("auto", true)) refresh()
            }
        }, 10, 10, TimeUnit.MINUTES)
    }

    @Synchronized fun command(op: String): JSONObject {
        if (closed) return JSONObject().put("ok", false).put("error", "Плеер остановлен")
        when (op) {
            "status" -> Unit
            "enable", "disable" -> {
                enabled = op == "enable"
                prefs.edit().putBoolean("enabled", enabled).apply()
                if (enabled) refresh()
            }
            "show", "hide" -> {
                showBadge = op == "show"
                prefs.edit().putBoolean("badge", showBadge).apply()
            }
            "autoOn", "autoOff" -> prefs.edit().putBoolean("auto", op == "autoOn").apply()
            "refresh" -> refresh()
            "clear" -> {
                if (busy) return JSONObject().put("ok", false).put("error", "Дождитесь завершения операции")
                busy = true
                executor.execute {
                    val cleared = runCatching { !cache.exists() || cache.delete() }.getOrDefault(false)
                    synchronized(this) {
                        if (cleared) {
                            catalog = emptyMap()
                            updatedAt = 0
                        }
                        state = if (cleared) "empty" else "clearError"
                        busy = false
                    }
                }
            }
            else -> return JSONObject().put("ok", false).put("error", "Неизвестная команда")
        }
        return JSONObject().put("ok", true).put("enabled", enabled).put("badge", showBadge)
            .put("auto", prefs.getBoolean("auto", true)).put("state", if (busy) "busy" else state)
            .put("updatedAt", updatedAt).put("count", catalog.size)
            .put("played", prefs.getLong("played", 0)).put("fallbacks", prefs.getLong("fallbacks", 0))
    }

    @Synchronized fun recordPlayback(fallback: Boolean) {
        val key = if (fallback) "fallbacks" else "played"
        prefs.edit().putLong(key, prefs.getLong(key, 0) + 1).apply()
    }

    fun lookup(track: YmTrack): FkAudio? {
        if (!enabled || track.localPath != null) return null
        val snapshot = catalog
        return snapshot[track.id.substringBefore(':')] ?: snapshot[track.stableId.substringBefore(':')]
    }

    @Synchronized fun close() {
        closed = true
        enabled = false
        executor.shutdownNow()
    }

    // Only the single catalog worker touches files. Never hold a UI lock during I/O.
    private fun refresh() {
        if (busy || closed) return
        busy = true
        executor.execute {
            try {
                val json = download()
                val parsed = FkCensorCatalog.parse(json)
                val temp = File.createTempFile("fkc", ".tmp", cache.parentFile)
                try {
                    temp.writeText(json)
                    Files.move(temp.toPath(), cache.toPath(), StandardCopyOption.ATOMIC_MOVE,
                        StandardCopyOption.REPLACE_EXISTING)
                } finally {
                    temp.delete()
                }
                val timestamp = cache.lastModified()
                synchronized(this) {
                    catalog = parsed
                    updatedAt = timestamp
                    state = "ready"
                }
            } catch (e: Exception) {
                synchronized(this) { state = "error" }
                Log.w("FkCensor", "Catalog refresh failed", e)
            } finally {
                synchronized(this) { busy = false }
            }
        }
    }

    private fun download(): String {
        val url = URL("https://raw.githubusercontent.com/fcensor-data/FkCensorData/refs/heads/main/list_v2.json")
        val connection = url.openConnection() as HttpURLConnection
        try {
            connection.instanceFollowRedirects = false
            connection.connectTimeout = 5000
            connection.readTimeout = 10000
            check(connection.responseCode == 200)
            val output = ByteArrayOutputStream()
            connection.inputStream.use { input ->
                val buffer = ByteArray(16384)
                while (!Thread.currentThread().isInterrupted) {
                    val n = input.read(buffer)
                    if (n < 0) return output.toString("UTF-8")
                    check(output.size() + n <= 4 * 1024 * 1024)
                    output.write(buffer, 0, n)
                }
            }
            error("Refresh cancelled")
        } finally {
            connection.disconnect()
        }
    }
}

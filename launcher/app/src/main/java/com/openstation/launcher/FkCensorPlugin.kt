package com.openstation.launcher

import org.json.JSONObject
import java.net.HttpURLConnection
import java.net.URL
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit

/** Compatibility with the generic plug-in panel embedded in OpenStation 2.0.27. */
internal class FkCensorPlugin(private val command: (String) -> JSONObject) {
    private val worker = Executors.newSingleThreadScheduledExecutor()

    fun start() {
        worker.scheduleWithFixedDelay({
            try {
                val plugins = request().getJSONArray("plugins")
                for (i in 0 until plugins.length()) {
                    val plugin = plugins.getJSONObject(i)
                    if (plugin.optString("id") != "fk-censor" || plugin.optString("version") !in setOf("1.0.0", "1.1.0")) continue
                    sync(plugin, command) { path, body -> request(path, body) }
                    break
                }
            } catch (_: Exception) {
                // The daemon may be restarting. Keep local playback and retry independently.
            }
        }, 2, 6, TimeUnit.SECONDS)
    }

    fun close() { worker.shutdownNow() }

    private fun request(path: String = "", body: JSONObject? = null): JSONObject {
        val conn = URL("http://127.0.0.1:8080/api/plugins$path").openConnection() as HttpURLConnection
        try {
            conn.instanceFollowRedirects = false
            conn.connectTimeout = 1000
            conn.readTimeout = 2500
            if (body != null) {
                conn.requestMethod = "POST"
                conn.doOutput = true
                conn.setRequestProperty("Content-Type", "application/json")
                conn.outputStream.use { it.write(body.toString().toByteArray()) }
            }
            check(conn.responseCode == 200)
            return JSONObject(conn.inputStream.bufferedReader().use { it.readText() }).also {
                if (body != null) check(it.optBoolean("ok"))
            }
        } finally {
            conn.disconnect()
        }
    }

    companion object {
        // Compare both sides with the last acknowledged values. On first install the
        // existing launcher preferences win over the generic plugin's defaults.
        internal fun sync(plugin: JSONObject, command: (String) -> JSONObject,
                          send: (String, JSONObject) -> Unit) {
            val settings = plugin.getJSONObject("settings")
            val patch = JSONObject()
            var local = command("status")
            if (!local.optBoolean("ok")) return
            fun merge(key: String, on: String, off: String) {
                val remote = if (key == "enabled") plugin.getBoolean(key) else settings.getBoolean(key)
                val last = "last_$key"
                if (settings.has(last) && settings.getBoolean(last) != remote && local.getBoolean(key) != remote) {
                    local = command(if (remote) on else off)
                }
                val value = local.getBoolean(key)
                if (value != remote) {
                    if (key == "enabled") send("/toggle", JSONObject().put("id", "fk-censor").put(key, value))
                    else patch.put(key, value)
                }
                if (!settings.has(last) || settings.getBoolean(last) != value) patch.put(last, value)
            }
            merge("enabled", "enable", "disable")
            merge("auto", "autoOn", "autoOff")
            merge("badge", "show", "hide")
            if (settings.has("restore")) merge("restore", "restoreOn", "restoreOff")

            val op = when (settings.optString("operation")) {
                "Обновить базу" -> "refresh"
                "Очистить кеш" -> "clear"
                else -> null
            }
            if (op != null && local.optString("state") != "busy") {
                local = command(op)
                if (local.optBoolean("ok")) patch.put("operation", "Без изменений")
            }
            val count = local.optInt("count")
            val status = when (local.optString("state")) {
                "ready" -> "База загружена"
                "cached" -> "Из кеша"
                "busy" -> "Обработка…"
                "empty" -> "Кеш пуст"
                "clearError" -> "Ошибка очистки"
                else -> if (count > 0) "Сбой обновления, в кеше" else "База недоступна"
            }
            fun display(key: String, value: String) {
                if (settings.optString(key) != value) patch.put(key, value)
            }
            display("catalog", "$status · $count треков")
            display("updated", local.optLong("updatedAt").takeIf { it > 0 }?.let {
                SimpleDateFormat("dd.MM.yyyy HH:mm:ss", Locale.getDefault()).format(Date(it))
            } ?: "—")
            display("counts", "Замен: ${local.optLong("played")} · Возвратов: ${local.optLong("fallbacks")}")
            if (settings.has("restore")) display("restored", local.optLong("restored").toString())
            if (patch.length() > 0) send("/settings", JSONObject().put("id", "fk-censor").put("settings", patch))
        }
    }
}

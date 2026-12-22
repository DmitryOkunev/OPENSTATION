package com.openstation.launcher

import org.json.JSONObject
import java.net.URLEncoder

internal data class FkAudio(val url: String, val durationMs: Long?)

internal object FkCensorCatalog {
    // Restrict media requests to the project's raw audio repositories.
    private val audioPath = Regex("""https://raw\.githubusercontent\.com/fcensor-data/FkCensorData_\d+/(?:refs/heads/)?main/tracks/[\w.-]+""")
    private val constraint = Regex("""(>=|<=|!=|[><=^~])?\s*(\d+(?:\.\d+)*)""")

    // Compatibility version in F_ckCensor's inject.js is 2.0.0.
    private fun supports(value: Any?): Boolean {
        val rules = when (value) {
            null, JSONObject.NULL -> return true
            is org.json.JSONArray -> List(value.length()) { value.getString(it) }
            else -> value.toString().split('&')
        }
        return rules.all { rule ->
            val m = constraint.matchEntire(rule.trim()) ?: return@all false
            val parts = m.groupValues[2].split('.').map { it.toInt() }
            val cmp = 2.compareTo(parts.first()).takeIf { it != 0 }
                ?: if (parts.drop(1).any { it != 0 }) -1 else 0
            when (m.groupValues[1]) {
                ">" -> cmp > 0
                "<" -> cmp < 0
                "<=" -> cmp <= 0
                "!=" -> cmp != 0
                "=", "^", "~" -> cmp == 0
                else -> cmp >= 0
            }
        }
    }

    fun parse(json: String): Map<String, FkAudio> {
        val sources = JSONObject(json).getJSONArray("sources")
        val entries = mutableMapOf<String, FkAudio>()
        for (i in sources.length() - 1 downTo 0) {
            val source = sources.getJSONObject(i)
            if (!supports(source.opt("supportedVersions"))) continue
            val stores = source.optJSONArray("tracksStorages") ?: continue
            for (j in 0 until stores.length()) {
                val store = stores.getJSONObject(j)
                val template = store.optString("urlTemplate", "")
                fun add(id: String, raw: String, obj: JSONObject?) {
                    if (id in entries || id.toLongOrNull() == null) return
                    val path = if ("://" in raw) raw else template.replace("%%", raw)
                    val url = if ("://" in path) path else "https://$path"
                    if (!audioPath.matches(url) || url.endsWith("/..") || url.endsWith("/.")) return
                    val version = obj?.opt("v")?.takeUnless { it == JSONObject.NULL }?.toString().orEmpty()
                    val suffix = if (version.isEmpty()) "" else "?v=" + URLEncoder.encode(version, "UTF-8")
                    entries[id] = FkAudio(url + suffix, obj?.optLong("durationMs")?.takeIf { it > 0 })
                }
                val tracks = store.optJSONObject("tracks")
                if (tracks != null) for (id in tracks.keys()) {
                    val obj = tracks.optJSONObject(id)
                    add(id, (obj?.get("url") ?: tracks.get(id)).toString(), obj)
                }
                val ids = store.optJSONArray("trackIds") ?: continue
                for (k in 0 until ids.length()) {
                    val obj = ids.optJSONObject(k)
                    val id = (obj?.get("id") ?: ids.get(k)).toString()
                    add(id, id, obj)
                }
            }
        }
        require(entries.isNotEmpty()) { "No compatible audio entries" }
        return entries
    }
}

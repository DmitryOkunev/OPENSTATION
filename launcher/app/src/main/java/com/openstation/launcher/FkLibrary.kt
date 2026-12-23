package com.openstation.launcher

import java.util.concurrent.ConcurrentHashMap

/** Audio availability and album order are taken from the same catalog revision. */
internal class FkLibrary(
    val audio: Map<String, FkAudio> = emptyMap(),
    val albums: Map<String, List<String>> = emptyMap(),
    private val titles: Map<String, YmTrack> = emptyMap()
) {
    private val metadata = ConcurrentHashMap<String, YmTrack>()
    private val albumIds = albums.values.flatten().toSet()
    private val synthetic = titles.keys.filter { it.startsWith("600000001") }.toSet()
    fun isSynthetic(id: String) = id in synthetic
    fun needsMetadata(id: String) = !isSynthetic(id) && !metadata.containsKey(id)

    fun remember(track: YmTrack) {
        if (track.id in audio && !track.restored && track.title.isNotBlank() && track.title != "Без названия")
            metadata[track.id] = track.copy(liked = false, batchId = "")
    }

    fun inherit(previous: FkLibrary) {
        previous.metadata.values.forEach(::remember)
    }

    fun unresolved(): List<String> = albumIds.filter {
        it in audio && it !in synthetic && !metadata.containsKey(it)
    }

    fun recover(track: YmTrack): YmTrack {
        if (track.localPath != null || track.restored) return track
        val replacement = audio[track.id] ?: audio[track.stableId] ?: return track
        if (track.available && track.title != "Без названия" && track.title.isNotBlank()) return track
        val known = metadata[track.id] ?: titles[track.id]
        val base = if (track.title.isBlank() || track.title == "Без названия") known ?: track else track
        return base.copy(available = true, restored = true, liked = track.liked, batchId = track.batchId,
            durationMs = replacement.durationMs ?: base.durationMs)
    }

    fun missing(id: String): YmTrack? {
        val entry = audio[id] ?: return null
        val track = metadata[id] ?: titles[id] ?: if (id in albumIds)
            YmTrack(id, id, "Трек $id", "Неизвестный исполнитель", "", "", "", 0L) else return null
        return track.copy(available = true, restored = true, durationMs = entry.durationMs ?: track.durationMs)
    }

    fun merge(albumId: String, original: List<YmTrack>, title: String, artist: String, cover: String): List<YmTrack> {
        val order = albums[albumId]
        original.forEach(::remember)
        val byId = original.associateBy { it.id }
        val ordered = linkedMapOf<String, YmTrack>()
        for (id in order.orEmpty()) {
            val tr = byId[id]?.let(::recover) ?: missing(id) ?: continue
            if (!tr.available) continue
            ordered[id] = tr.copy(albumId = albumId, album = title.ifBlank { tr.album },
                coverUri = tr.coverUri.ifBlank { cover },
                artists = if (tr.artists == "Неизвестный исполнитель" && artist.isNotBlank()) artist else tr.artists)
        }
        for (tr in original) if (tr.id !in ordered) {
            val resolved = recover(tr)
            if (resolved.available) ordered[tr.id] = resolved
        }
        return ordered.values.toList()
    }

    private val punctuation = Regex("[^\\p{L}\\p{N}]+")
    private fun norm(value: String) = value.lowercase().replace('ё', 'е').replace(punctuation, " ").trim()
    fun exact(track: YmTrack, query: String): Boolean {
        val q = norm(query)
        val title = norm(track.title)
        val artist = norm(track.artists)
        return q == title || q == "$artist $title" || q == "$title $artist"
    }

    fun search(query: String): List<YmTrack> {
        val q = norm(query)
        if (q.length < 2) return emptyList()
        val terms = q.split(' ')
        return (metadata.keys + synthetic).asSequence().mapNotNull { id ->
            if (metadata[id]?.available == true) return@mapNotNull null
            val tr = missing(id) ?: return@mapNotNull null
            val title = norm(tr.title)
            val artist = norm(tr.artists)
            if (q == title || q == "$artist $title" || q == "$title $artist") 0 to tr
            else if (terms.any { it.length >= 2 && title.contains(it) } &&
                terms.all { title.contains(it) || artist.contains(it) }) 1 to tr else null
        }.sortedWith(compareBy({ it.first }, { it.second.id })).take(15).map { it.second }.toList()
    }
}

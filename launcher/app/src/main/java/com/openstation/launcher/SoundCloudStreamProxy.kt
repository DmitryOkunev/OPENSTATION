package com.openstation.launcher

import android.util.Log
import java.io.BufferedInputStream
import java.io.BufferedOutputStream
import java.io.ByteArrayOutputStream
import java.io.EOFException
import java.io.InputStream
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.ServerSocket
import java.net.Socket
import java.net.SocketTimeoutException
import java.net.URL
import java.util.UUID
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.concurrent.thread

class SoundCloudStreamProxy {
    companion object {
        private const val TAG = "SoundCloudProxy"
        private const val USER_AGENT =
            "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 " +
                "(KHTML, like Gecko) Chrome/126.0.0.0 Safari/537.36"

        fun resolveUrl(baseUrl: String, ref: String): String {
            val clean = ref.trim()
            if (clean.isEmpty()) return ""
            if (clean.startsWith("http://") || clean.startsWith("https://")) return clean
            if (clean.startsWith("//")) {
                val scheme = if (baseUrl.startsWith("http://")) "http:" else "https:"
                return scheme + clean
            }
            return try {
                URL(URL(baseUrl), clean).toExternalForm()
            } catch (_: Throwable) {
                clean
            }
        }

        fun extractQuotedAttr(line: String, attrName: String): String? {
            val key = "$attrName="
            val idx = line.indexOf(key)
            if (idx < 0) return null
            var i = idx + key.length
            if (i >= line.length) return null
            return if (line[i] == '"' || line[i] == '\'') {
                val quote = line[i++]
                val end = line.indexOf(quote, i)
                if (end > i) line.substring(i, end) else null
            } else {
                val end = line.indexOf(',', i).let { if (it < 0) line.length else it }
                line.substring(i, end).trim().ifEmpty { null }
            }
        }

        fun parseM3u8(playlistUrl: String, body: String): HlsPlaylist {
            var targetDuration = 10
            var mediaSequence = 0L
            var isVod = false
            var mapUri: String? = null
            var mapByteRange: String? = null
            val segments = ArrayList<HlsSegment>()

            var pendingDuration = 0.0
            var pendingByteRange: String? = null
            var lastByteRangeEnd = 0L
            var pendingVariantBandwidth = -1
            var pendingVariantCodec = ""
            var bestVariantUrl: String? = null
            var bestVariantScore = -1
            var expectVariantUrl = false
            var isMaster = false

            val lines = body.replace("\r\n", "\n").replace('\r', '\n').split('\n')
            for (rawLine in lines) {
                val line = rawLine.trim()
                if (line.isEmpty()) continue
                if (line.startsWith("#")) {
                    when {
                        line.startsWith("#EXT-X-TARGETDURATION:") -> {
                            targetDuration = line.substringAfter(':').trim().toIntOrNull()?.coerceAtLeast(1) ?: 10
                        }
                        line.startsWith("#EXT-X-MEDIA-SEQUENCE:") -> {
                            mediaSequence = line.substringAfter(':').trim().toLongOrNull()?.coerceAtLeast(0L) ?: 0L
                        }
                        line.startsWith("#EXT-X-PLAYLIST-TYPE:") -> {
                            val kind = line.substringAfter(':').trim().uppercase()
                            if (kind == "VOD") isVod = true
                        }
                        line == "#EXT-X-ENDLIST" -> {
                            isVod = true
                        }
                        line.startsWith("#EXT-X-MAP:") -> {
                            val rawUri = extractQuotedAttr(line, "URI")
                            if (!rawUri.isNullOrBlank()) {
                                mapUri = resolveUrl(playlistUrl, rawUri)
                            }
                            mapByteRange = extractQuotedAttr(line, "BYTERANGE")
                        }
                        line.startsWith("#EXT-X-BYTERANGE:") -> {
                            val rawRange = line.substringAfter(':').trim()
                            if (rawRange.isNotEmpty()) {
                                val parts = rawRange.split('@')
                                val len = parts.getOrNull(0)?.trim()?.toLongOrNull()
                                val explicitOff = parts.getOrNull(1)?.trim()?.toLongOrNull()
                                if (len != null && len > 0L) {
                                    val off = explicitOff ?: lastByteRangeEnd
                                    lastByteRangeEnd = off + len
                                    pendingByteRange = "$len@$off"
                                } else {
                                    pendingByteRange = rawRange
                                }
                            } else {
                                pendingByteRange = null
                            }
                        }
                        line.startsWith("#EXTINF:") -> {
                            val durStr = line.substringAfter(':').substringBefore(',').trim()
                            pendingDuration = durStr.toDoubleOrNull()?.coerceAtLeast(0.1) ?: targetDuration.toDouble()
                        }
                        line.startsWith("#EXT-X-STREAM-INF:") -> {
                            isMaster = true
                            expectVariantUrl = true
                            pendingVariantBandwidth = extractQuotedAttr(line, "BANDWIDTH")?.toIntOrNull() ?: 64000
                            pendingVariantCodec = extractQuotedAttr(line, "CODECS").orEmpty().lowercase()
                        }
                    }
                    continue
                }

                val resolved = resolveUrl(playlistUrl, line)
                if (resolved.isEmpty()) continue
                if (expectVariantUrl) {
                    expectVariantUrl = false
                    val codecPenalty = if (pendingVariantCodec.contains("opus")) -1_000_000 else 0
                    val score = pendingVariantBandwidth + codecPenalty
                    if (bestVariantUrl == null || score > bestVariantScore) {
                        bestVariantScore = score
                        bestVariantUrl = resolved
                    }
                    continue
                }

                val dur = if (pendingDuration > 0.0) pendingDuration else targetDuration.toDouble()
                segments.add(HlsSegment(durationSec = dur, uri = resolved, byteRange = pendingByteRange))
                pendingDuration = 0.0
                pendingByteRange = null
            }

            return HlsPlaylist(
                targetDurationSec = targetDuration,
                mediaSequence = mediaSequence,
                isVod = isVod,
                mapUri = mapUri,
                mapByteRange = mapByteRange,
                segments = segments,
                isMaster = isMaster,
                variantUrl = bestVariantUrl
            )
        }

        fun rewriteM3u8(parsed: HlsPlaylist, baseLocalUrl: String, token: String): String {
            val base = baseLocalUrl.trimEnd('/')
            val sb = StringBuilder(256 + parsed.segments.size * 64)
            sb.append("#EXTM3U\n")
            sb.append("#EXT-X-VERSION:7\n")
            sb.append("#EXT-X-TARGETDURATION:").append(parsed.targetDurationSec).append('\n')
            sb.append("#EXT-X-MEDIA-SEQUENCE:").append(parsed.mediaSequence).append('\n')
            sb.append("#EXT-X-PLAYLIST-TYPE:VOD\n")
            if (!parsed.mapUri.isNullOrBlank()) {
                // Do not emit BYTERANGE here: /seg/<token>/map already serves the sliced init bytes.
                sb.append("#EXT-X-MAP:URI=\"").append(base).append("/seg/").append(token).append("/map\"\n")
            }
            for (i in parsed.segments.indices) {
                val seg = parsed.segments[i]
                sb.append("#EXTINF:").append(String.format(java.util.Locale.US, "%.3f", seg.durationSec)).append(",\n")
                sb.append(base).append("/seg/").append(token).append('/').append(i).append('\n')
            }
            sb.append("#EXT-X-ENDLIST\n")
            return sb.toString()
        }

        fun parseTrackJson(jsonObjStr: String): ScTrack? {
            return parseObjectMap(jsonObjStr)?.let { mapToTrack(it) }
        }

        fun parseQueueJson(jsonArrStr: String): List<ScTrack> {
            val items = parseArrayObjects(jsonArrStr)
            if (items.isEmpty()) return emptyList()
            val out = ArrayList<ScTrack>(items.size)
            for (m in items) {
                mapToTrack(m)?.let { out.add(it) }
            }
            return out
        }

        fun parseResolveJson(jsonStr: String): ScResolvedStream? {
            val m = parseObjectMap(jsonStr) ?: return null
            if (m["ok"] != "true") return null
            val url = m["streamUrl"] ?: return null
            if (url.isBlank()) return null
            return ScResolvedStream(
                streamUrl = url,
                protocol = m["protocol"].orEmpty().ifBlank { "progressive" },
                mimeType = m["mimeType"].orEmpty(),
                isSnip = m["snip"] == "true"
            )
        }

        private fun mapToTrack(m: Map<String, String>): ScTrack? {
            val id = m["id"]?.trim().orEmpty()
            if (id.isEmpty()) return null
            val title = m["title"].orEmpty().ifBlank { "SoundCloud" }
            val artist = m["artist"].orEmpty().ifBlank { "SoundCloud" }
            val durMs = m["durationMs"]?.toLongOrNull()?.coerceAtLeast(0L) ?: 0L
            val art = m["artworkUrl"].orEmpty()
            val permalink = m["permalinkUrl"].orEmpty()
            val playable = m["playable"] != "false"
            val drm = m["drmProtected"] == "true"
            val liked = m["liked"] == "true"
            return ScTrack(
                id = id,
                title = title,
                artist = artist,
                durationMs = durMs,
                artworkUrl = art,
                permalinkUrl = permalink,
                playable = playable,
                drmProtected = drm,
                liked = liked
            )
        }

        internal fun parseObjectMap(raw: String, startOffset: Int = 0): Map<String, String>? {
            val n = raw.length
            var i = startOffset
            while (i < n && raw[i].isWhitespace()) i++
            if (i >= n || raw[i] != '{') return null
            i++
            val map = LinkedHashMap<String, String>()
            while (i < n) {
                while (i < n && (raw[i].isWhitespace() || raw[i] == ',')) i++
                if (i >= n || raw[i] == '}') break
                if (raw[i] != '"') return null
                val (key, afterKey) = readJsonString(raw, i) ?: return null
                i = afterKey
                while (i < n && raw[i].isWhitespace()) i++
                if (i >= n || raw[i] != ':') return null
                i++
                while (i < n && raw[i].isWhitespace()) i++
                if (i >= n) return null
                when (raw[i]) {
                    '"' -> {
                        val (v, nextIdx) = readJsonString(raw, i) ?: return null
                        map[key] = v
                        i = nextIdx
                    }
                    '{', '[' -> {
                        i = skipJsonValue(raw, i)
                    }
                    else -> {
                        val start = i
                        while (i < n && raw[i] != ',' && raw[i] != '}' && !raw[i].isWhitespace()) i++
                        map[key] = raw.substring(start, i)
                    }
                }
            }
            return map
        }

        internal fun parseArrayObjects(raw: String): List<Map<String, String>> {
            val n = raw.length
            var i = 0
            while (i < n && raw[i].isWhitespace()) i++
            if (i >= n || raw[i] != '[') return emptyList()
            i++
            val out = ArrayList<Map<String, String>>()
            while (i < n) {
                while (i < n && (raw[i].isWhitespace() || raw[i] == ',')) i++
                if (i >= n || raw[i] == ']') break
                if (raw[i] == '{') {
                    val endObj = skipJsonValue(raw, i)
                    parseObjectMap(raw.substring(i, endObj))?.let { out.add(it) }
                    i = endObj
                } else {
                    i = skipJsonValue(raw, i)
                }
            }
            return out
        }

        private fun readJsonString(s: String, quoteIdx: Int): Pair<String, Int>? {
            var i = quoteIdx + 1
            val n = s.length
            val sb = StringBuilder()
            while (i < n) {
                val c = s[i++]
                if (c == '"') return sb.toString() to i
                if (c == '\\') {
                    if (i >= n) return null
                    when (val esc = s[i++]) {
                        '"', '\\', '/' -> sb.append(esc)
                        'b' -> sb.append('\b')
                        'f' -> sb.append('\u000C')
                        'n' -> sb.append('\n')
                        'r' -> sb.append('\r')
                        't' -> sb.append('\t')
                        'u' -> {
                            if (i + 4 > n) return null
                            val cp = s.substring(i, i + 4).toIntOrNull(16) ?: return null
                            sb.append(cp.toChar())
                            i += 4
                        }
                        else -> sb.append(esc)
                    }
                } else {
                    sb.append(c)
                }
            }
            return null
        }

        private fun skipJsonValue(s: String, start: Int): Int {
            val n = s.length
            var i = start
            when (s[i]) {
                '"' -> return readJsonString(s, i)?.second ?: n
                '{', '[' -> {
                    var depth = 0
                    while (i < n) {
                        val c = s[i]
                        if (c == '"') {
                            i = readJsonString(s, i)?.second ?: n
                            continue
                        }
                        if (c == '{' || c == '[') depth++
                        else if (c == '}' || c == ']') {
                            depth--
                            if (depth == 0) return i + 1
                        }
                        i++
                    }
                    return n
                }
                else -> {
                    while (i < n && s[i] != ',' && s[i] != ']' && s[i] != '}') i++
                    return i
                }
            }
        }
    }

    data class ScTrack(
        val id: String,
        val title: String,
        val artist: String,
        val durationMs: Long,
        val artworkUrl: String,
        val permalinkUrl: String,
        val playable: Boolean,
        val drmProtected: Boolean,
        val liked: Boolean
    )

    data class ScResolvedStream(
        val streamUrl: String,
        val protocol: String,
        val mimeType: String,
        val isSnip: Boolean
    )

    data class HlsSegment(
        val durationSec: Double,
        val uri: String,
        val byteRange: String? = null
    )

    data class HlsPlaylist(
        val targetDurationSec: Int,
        val mediaSequence: Long,
        val isVod: Boolean,
        val mapUri: String?,
        val mapByteRange: String?,
        val segments: List<HlsSegment>,
        val isMaster: Boolean,
        val variantUrl: String?
    )

    data class PreparedStream(
        val token: String,
        val playableUrl: String,
        val fallbackConcatUrl: String?,
        val contentType: String
    )

    private class StreamEntry(
        val token: String,
        val upstreamUrl: String,
        val protocol: String,
        val mimeType: String
    ) {
        @Volatile var playlist: HlsPlaylist? = null
        val playlistLock = Any()
    }

    private val running = AtomicBoolean(true)
    @Volatile private var port: Int = 0
    private var serverSocket: ServerSocket? = null
    private val acceptLock = Any()
    private val entries = ConcurrentHashMap<String, StreamEntry>()
    private val segCacheLock = Any()
    private val segCache = object : LinkedHashMap<String, ByteArray>(8, 0.75f, true) {
        override fun removeEldestEntry(eldest: MutableMap.MutableEntry<String, ByteArray>?): Boolean = size > 8
    }
    private val clientPool: ExecutorService = Executors.newCachedThreadPool()
    private val prefetchPool: ExecutorService = Executors.newFixedThreadPool(2)

    fun start(): Int {
        synchronized(acceptLock) {
            if (port > 0 && serverSocket?.isClosed == false) return port
            val ss = ServerSocket(0, 16, InetAddress.getByName("127.0.0.1"))
            ss.soTimeout = 1000
            serverSocket = ss
            port = ss.localPort
            thread(name = "ScStreamProxyAccept", isDaemon = true) {
                while (running.get() && !ss.isClosed) {
                    val client = try {
                        ss.accept()
                    } catch (_: SocketTimeoutException) {
                        continue
                    } catch (_: Throwable) {
                        break
                    }
                    try {
                        clientPool.submit { handleClient(client) }
                    } catch (_: Throwable) {
                        try { client.close() } catch (_: Throwable) {}
                    }
                }
            }
            return port
        }
    }

    fun registerStream(streamUrl: String, protocol: String, mimeType: String): PreparedStream {
        val localPort = start()
        invalidateStreams()
        val token = UUID.randomUUID().toString().replace("-", "").take(16)
        val isHls = protocol.equals("hls", ignoreCase = true) ||
            mimeType.contains("mpegurl", ignoreCase = true) ||
            streamUrl.contains(".m3u8", ignoreCase = true)
        val entry = StreamEntry(token, streamUrl, if (isHls) "hls" else "progressive", mimeType)
        entries[token] = entry

        return if (isHls) {
            PreparedStream(
                token = token,
                playableUrl = "http://127.0.0.1:$localPort/hls/$token.m3u8",
                fallbackConcatUrl = "http://127.0.0.1:$localPort/concat/$token.mp4",
                contentType = "application/vnd.apple.mpegurl"
            )
        } else {
            PreparedStream(
                token = token,
                playableUrl = "http://127.0.0.1:$localPort/prog/$token.mp3",
                fallbackConcatUrl = null,
                contentType = mimeType.ifBlank { "audio/mpeg" }
            )
        }
    }

    fun invalidateStreams() {
        entries.clear()
        synchronized(segCacheLock) { segCache.clear() }
    }

    fun stop() {
        running.set(false)
        invalidateStreams()
        synchronized(acceptLock) {
            try { serverSocket?.close() } catch (_: Throwable) {}
            serverSocket = null
            port = 0
        }
        clientPool.shutdownNow()
        prefetchPool.shutdownNow()
    }

    private fun handleClient(sock: Socket) {
        sock.soTimeout = 15_000
        try {
            val ins = BufferedInputStream(sock.getInputStream())
            val out = BufferedOutputStream(sock.getOutputStream())
            val reqLine = readAsciiLine(ins) ?: return
            val parts = reqLine.split(' ')
            if (parts.size < 2) return
            val method = parts[0].uppercase()
            val path = parts[1].substringBefore('?')

            var rangeHeader: String? = null
            while (true) {
                val line = readAsciiLine(ins) ?: break
                if (line.isEmpty()) break
                val colon = line.indexOf(':')
                if (colon > 0 && line.substring(0, colon).trim().equals("range", ignoreCase = true)) {
                    rangeHeader = line.substring(colon + 1).trim()
                }
            }

            if (method != "GET" && method != "HEAD") {
                sendSimple(out, 405, "Method Not Allowed", "text/plain", ByteArray(0), true)
                return
            }

            val segments = path.trimStart('/').split('/')
            val kind = segments.getOrNull(0).orEmpty()
            val rawTok = segments.getOrNull(1).orEmpty().substringBefore('.')
            val entry = entries[rawTok]
            if (entry == null) {
                sendSimple(out, 404, "Not Found", "text/plain", ByteArray(0), true)
                return
            }

            val headOnly = method == "HEAD"
            when (kind) {
                "prog" -> serveProgressive(entry, rangeHeader, headOnly, out)
                "hls" -> serveRewrittenPlaylist(entry, headOnly, out)
                "seg" -> serveHlsSegment(entry, segments.getOrNull(2).orEmpty(), rangeHeader, headOnly, out)
                "concat" -> serveConcatMp4(entry, headOnly, out)
                else -> sendSimple(out, 404, "Not Found", "text/plain", ByteArray(0), true)
            }
        } catch (_: EOFException) {
        } catch (t: Throwable) {
            Log.d(TAG, "Client stream ended: ${t.message}")
        } finally {
            try { sock.close() } catch (_: Throwable) {}
        }
    }

    private fun serveProgressive(entry: StreamEntry, rangeHeader: String?, headOnly: Boolean, out: BufferedOutputStream) {
        var conn: HttpURLConnection? = null
        try {
            conn = (URL(entry.upstreamUrl).openConnection() as HttpURLConnection).apply {
                requestMethod = if (headOnly) "HEAD" else "GET"
                connectTimeout = 8000
                readTimeout = 15000
                instanceFollowRedirects = true
                setRequestProperty("User-Agent", USER_AGENT)
                if (!rangeHeader.isNullOrBlank()) setRequestProperty("Range", rangeHeader)
            }
            val code = conn.responseCode
            if (code !in 200..299) {
                sendSimple(out, 502, "Bad Gateway", "text/plain", ByteArray(0), true)
                return
            }
            val ct = conn.contentType ?: entry.mimeType.ifBlank { "audio/mpeg" }
            val len = conn.contentLengthLong
            val cr = conn.getHeaderField("Content-Range")
            val ar = conn.getHeaderField("Accept-Ranges") ?: "bytes"
            val hdr = StringBuilder()
            hdr.append("HTTP/1.1 ").append(code).append(if (code == 206) " Partial Content" else " OK").append("\r\n")
            hdr.append("Content-Type: ").append(ct).append("\r\n")
            hdr.append("Accept-Ranges: ").append(ar).append("\r\n")
            if (!cr.isNullOrBlank()) hdr.append("Content-Range: ").append(cr).append("\r\n")
            if (len >= 0) hdr.append("Content-Length: ").append(len).append("\r\n")
            hdr.append("Connection: close\r\n\r\n")
            out.write(hdr.toString().toByteArray(Charsets.US_ASCII))
            out.flush()
            if (headOnly) return

            conn.inputStream.use { up ->
                val buf = ByteArray(16384)
                while (running.get() && entries.containsKey(entry.token)) {
                    val n = up.read(buf)
                    if (n < 0) break
                    out.write(buf, 0, n)
                }
            }
            out.flush()
        } finally {
            try { conn?.disconnect() } catch (_: Throwable) {}
        }
    }

    private fun ensurePlaylist(entry: StreamEntry): HlsPlaylist? {
        entry.playlist?.let { return it }
        synchronized(entry.playlistLock) {
            entry.playlist?.let { return it }
            var currentUrl = entry.upstreamUrl
            repeat(3) {
                val rawBytes = downloadUrlBytes(currentUrl, null) ?: return null
                val body = String(rawBytes, Charsets.UTF_8)
                val parsed = parseM3u8(currentUrl, body)
                if (parsed.isMaster && !parsed.variantUrl.isNullOrBlank()) {
                    currentUrl = parsed.variantUrl
                } else {
                    entry.playlist = parsed
                    return parsed
                }
            }
            return null
        }
    }

    private fun serveRewrittenPlaylist(entry: StreamEntry, headOnly: Boolean, out: BufferedOutputStream) {
        val parsed = ensurePlaylist(entry)
        if (parsed == null || parsed.segments.isEmpty()) {
            sendSimple(out, 502, "Bad Gateway", "text/plain", ByteArray(0), true)
            return
        }
        val localBase = "http://127.0.0.1:$port"
        val body = rewriteM3u8(parsed, localBase, entry.token).toByteArray(Charsets.UTF_8)
        sendSimple(out, 200, "OK", "application/vnd.apple.mpegurl", body, headOnly)

        // Prefetch init map and opening segments so playback starts immediately.
        prefetchSegmentAsync(entry, parsed, "map")
        prefetchSegmentAsync(entry, parsed, "0")
    }

    private fun serveHlsSegment(
        entry: StreamEntry,
        segKey: String,
        rangeHeader: String?,
        headOnly: Boolean,
        out: BufferedOutputStream
    ) {
        val parsed = ensurePlaylist(entry)
        if (parsed == null) {
            sendSimple(out, 404, "Not Found", "text/plain", ByteArray(0), true)
            return
        }
        val data = fetchOrCachedSegment(entry, parsed, segKey)
        if (data == null) {
            sendSimple(out, 502, "Bad Gateway", "text/plain", ByteArray(0), true)
            return
        }

        val idxNum = segKey.toIntOrNull()
        if (idxNum != null && idxNum + 1 < parsed.segments.size) {
            prefetchSegmentAsync(entry, parsed, (idxNum + 1).toString())
        }

        val ct = when {
            segKey == "map" || entry.mimeType.contains("mp4", ignoreCase = true) -> "audio/mp4"
            else -> "video/mp2t"
        }

        if (!rangeHeader.isNullOrBlank() && rangeHeader.lowercase().startsWith("bytes=")) {
            val spec = rangeHeader.substringAfter('=').substringBefore(',').trim()
            val dash = spec.indexOf('-')
            val total = data.size.toLong()
            if (total == 0L || dash < 0) {
                val hdr416 = "HTTP/1.1 416 Range Not Satisfiable\r\n" +
                    "Content-Range: bytes */$total\r\n" +
                    "Content-Length: 0\r\n" +
                    "Connection: close\r\n\r\n"
                out.write(hdr416.toByteArray(Charsets.US_ASCII))
                out.flush()
                return
            }
            val start: Long
            val end: Long
            if (dash == 0) {
                val suffix = spec.substring(1).toLongOrNull() ?: 0L
                if (suffix <= 0L) {
                    val hdr416 = "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */$total\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
                    out.write(hdr416.toByteArray(Charsets.US_ASCII))
                    out.flush()
                    return
                }
                start = (total - suffix).coerceAtLeast(0L)
                end = total - 1L
            } else {
                val s = spec.substring(0, dash).toLongOrNull() ?: 0L
                val e = spec.substring(dash + 1).toLongOrNull()
                if (s < 0L || s >= total) {
                    val hdr416 = "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Range: bytes */$total\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
                    out.write(hdr416.toByteArray(Charsets.US_ASCII))
                    out.flush()
                    return
                }
                start = s
                end = (e ?: (total - 1L)).coerceIn(start, total - 1L)
            }
            val sliceLen = (end - start + 1L).toInt()
            val hdr = "HTTP/1.1 206 Partial Content\r\n" +
                "Content-Type: $ct\r\n" +
                "Accept-Ranges: bytes\r\n" +
                "Content-Range: bytes $start-$end/$total\r\n" +
                "Content-Length: $sliceLen\r\n" +
                "Connection: close\r\n\r\n"
            out.write(hdr.toByteArray(Charsets.US_ASCII))
            if (!headOnly && sliceLen > 0) out.write(data, start.toInt(), sliceLen)
            out.flush()
            return
        }

        sendSimple(out, 200, "OK", ct, data, headOnly)
    }

    private fun serveConcatMp4(entry: StreamEntry, headOnly: Boolean, out: BufferedOutputStream) {
        val parsed = ensurePlaylist(entry)
        if (parsed == null || parsed.segments.isEmpty()) {
            sendSimple(out, 404, "Not Found", "text/plain", ByteArray(0), true)
            return
        }
        val hasMap = !parsed.mapUri.isNullOrBlank()
        val mapBytes = if (hasMap) {
            fetchOrCachedSegment(entry, parsed, "map") ?: run {
                sendSimple(out, 502, "Bad Gateway", "text/plain", ByteArray(0), true)
                return
            }
        } else null
        val ct = if (hasMap || entry.mimeType.contains("mp4", ignoreCase = true)) "audio/mp4" else "audio/mpeg"
        val hdr = "HTTP/1.1 200 OK\r\n" +
            "Content-Type: $ct\r\n" +
            "Connection: close\r\n\r\n"
        out.write(hdr.toByteArray(Charsets.US_ASCII))
        out.flush()
        if (headOnly) return

        if (mapBytes != null) {
            out.write(mapBytes)
            out.flush()
        }
        for (i in parsed.segments.indices) {
            if (!running.get() || !entries.containsKey(entry.token)) break
            val segBytes = fetchOrCachedSegment(entry, parsed, i.toString()) ?: break
            out.write(segBytes)
            out.flush()
            if (i + 1 < parsed.segments.size) {
                prefetchSegmentAsync(entry, parsed, (i + 1).toString())
            }
        }
    }

    private fun prefetchSegmentAsync(entry: StreamEntry, parsed: HlsPlaylist, segKey: String) {
        val cacheKey = "${entry.token}:$segKey"
        synchronized(segCacheLock) {
            if (segCache.containsKey(cacheKey)) return
        }
        try {
            prefetchPool.submit {
                if (running.get() && entries.containsKey(entry.token)) {
                    fetchOrCachedSegment(entry, parsed, segKey)
                }
            }
        } catch (_: Throwable) {}
    }

    private fun fetchOrCachedSegment(entry: StreamEntry, parsed: HlsPlaylist, segKey: String): ByteArray? {
        val cacheKey = "${entry.token}:$segKey"
        synchronized(segCacheLock) {
            segCache[cacheKey]?.let { return it }
        }
        val targetUrl: String
        val byteRange: String?
        if (segKey == "map") {
            targetUrl = parsed.mapUri ?: return null
            byteRange = parsed.mapByteRange
        } else {
            val idx = segKey.toIntOrNull() ?: return null
            val seg = parsed.segments.getOrNull(idx) ?: return null
            targetUrl = seg.uri
            byteRange = seg.byteRange
        }
        val rangeHdr = byteRange?.let { parseExtByteRangeToHttpRange(it) }
        val bytes = downloadUrlBytes(targetUrl, rangeHdr) ?: return null
        synchronized(segCacheLock) {
            if (entries.containsKey(entry.token)) segCache[cacheKey] = bytes
        }
        return bytes
    }

    private fun parseExtByteRangeToHttpRange(extRange: String): String? {
        val parts = extRange.split('@')
        val len = parts.getOrNull(0)?.trim()?.toLongOrNull() ?: return null
        val offset = parts.getOrNull(1)?.trim()?.toLongOrNull() ?: 0L
        if (len <= 0L) return null
        val end = offset + len - 1L
        return "bytes=$offset-$end"
    }

    private fun downloadUrlBytes(urlStr: String, rangeHeader: String?): ByteArray? {
        var conn: HttpURLConnection? = null
        return try {
            conn = (URL(urlStr).openConnection() as HttpURLConnection).apply {
                requestMethod = "GET"
                connectTimeout = 8000
                readTimeout = 12000
                instanceFollowRedirects = true
                setRequestProperty("User-Agent", USER_AGENT)
                if (!rangeHeader.isNullOrBlank()) setRequestProperty("Range", rangeHeader)
            }
            val code = conn.responseCode
            if (code !in 200..299) return null
            conn.inputStream.use { ins ->
                val baos = ByteArrayOutputStream(32768)
                val buf = ByteArray(16384)
                while (true) {
                    val n = ins.read(buf)
                    if (n < 0) break
                    baos.write(buf, 0, n)
                }
                baos.toByteArray()
            }
        } catch (t: Throwable) {
            Log.w(TAG, "downloadUrlBytes error for $urlStr: ${t.message}")
            null
        } finally {
            try { conn?.disconnect() } catch (_: Throwable) {}
        }
    }

    private fun sendSimple(
        out: BufferedOutputStream,
        code: Int,
        reason: String,
        contentType: String,
        body: ByteArray,
        headOnly: Boolean
    ) {
        val hdr = "HTTP/1.1 $code $reason\r\n" +
            "Content-Type: $contentType\r\n" +
            "Accept-Ranges: bytes\r\n" +
            "Content-Length: ${body.size}\r\n" +
            "Connection: close\r\n\r\n"
        out.write(hdr.toByteArray(Charsets.US_ASCII))
        if (!headOnly && body.isNotEmpty()) {
            out.write(body)
        }
        out.flush()
    }

    private fun readAsciiLine(ins: InputStream): String? {
        val baos = ByteArrayOutputStream(64)
        var gotAny = false
        while (true) {
            val b = ins.read()
            if (b < 0) return if (gotAny) baos.toString("US-ASCII") else null
            gotAny = true
            if (b == '\n'.code) break
            if (b != '\r'.code) baos.write(b)
        }
        return baos.toString("US-ASCII")
    }
}

package com.openstation.launcher

import android.content.Context
import android.media.AudioAttributes
import android.media.AudioManager
import android.media.MediaPlayer
import android.os.Handler
import android.os.Looper
import android.speech.tts.TextToSpeech
import android.speech.tts.UtteranceProgressListener
import android.util.Log
import java.io.ByteArrayOutputStream
import java.io.File
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.HttpURLConnection
import java.net.InetAddress
import java.net.URL
import java.net.URLEncoder
import java.util.concurrent.CompletableFuture
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicLong
import kotlin.concurrent.thread

/**
 * Main-thread owner for non-Live spoken replies (PC, Cloud, ChatGPT OAuth fallback, local alerts).
 * Plays instant bundled clips for short system confirmations; for free-form text replies uses
 * offline Android Russian TTS if installed, or natural Russian online TTS (sentence-chunked
 * prefetched MP3 playback via MediaPlayer) when the station has no TTS service installed.
 */
internal class LocalSpeech(private val context: Context) {
    private val handler = Handler(Looper.getMainLooper())
    private var engine: TextToSpeech? = null
    private var ready = false
    private var initializing = false
    private var ttsCheckedUnavailable = false
    @Volatile private var closed = false
    private var player: MediaPlayer? = null
    private var current = 0L
    private var phrase = ""
    private var isPc = false
    private var onlineStartedGen = -1L
    private val generation = AtomicLong(0L)
    private val tempFiles = mutableListOf<File>()
    private val timeout = Runnable { fallbackOrOnline(current) }

    private val assistantAudioAttrs: AudioAttributes = AudioAttributes.Builder()
        .setUsage(AudioAttributes.USAGE_ASSISTANT)
        .setContentType(AudioAttributes.CONTENT_TYPE_SPEECH)
        .build()

    fun say(id: Long, text: String, pc: Boolean) {
        if (closed || id <= 0) return
        stop()
        current = id
        phrase = text
        isPc = pc
        val gen = generation.incrementAndGet()

        // Short local system confirmations play instantaneously from bundled raw clips.
        if (!pc) {
            val canned = matchCannedClip(text)
            if (canned != null) {
                if (canned == 0) return finish(id)
                return playRawClip(id, canned)
            }
        }

        if (ready) return speakOfflineTts(id)
        if (ttsCheckedUnavailable) return startOnlineTts(id, gen, text)
        val service = android.content.Intent(TextToSpeech.Engine.INTENT_ACTION_TTS_SERVICE)
        if (context.packageManager.queryIntentServices(service, 0).isEmpty()) {
            ttsCheckedUnavailable = true
            return startOnlineTts(id, gen, text)
        }
        handler.postDelayed(timeout, 1600)
        if (initializing) return
        initializing = true
        try {
            engine = TextToSpeech(context) { status ->
                handler.post {
                    initializing = false
                    if (closed) return@post
                    val tts = engine
                    ready = try {
                        val voice = tts?.voices?.firstOrNull {
                            it.locale.language == "ru" && !it.isNetworkConnectionRequired &&
                                !it.features.orEmpty().contains(TextToSpeech.Engine.KEY_FEATURE_NOT_INSTALLED)
                        }
                        status == TextToSpeech.SUCCESS && voice != null && tts.setVoice(voice) == TextToSpeech.SUCCESS
                    } catch (_: Exception) { false }
                    if (ready) {
                        tts?.setOnUtteranceProgressListener(object : UtteranceProgressListener() {
                            override fun onStart(utteranceId: String?) {}
                            override fun onDone(utteranceId: String?) { handler.post { finish(utteranceId?.toLongOrNull() ?: 0) } }
                            @Deprecated("Deprecated in Java")
                            override fun onError(utteranceId: String?) { handler.post { fallbackOrOnline(utteranceId?.toLongOrNull() ?: 0) } }
                            override fun onError(utteranceId: String?, errorCode: Int) { handler.post { fallbackOrOnline(utteranceId?.toLongOrNull() ?: 0) } }
                        })
                    } else {
                        ttsCheckedUnavailable = true
                        engine?.shutdown()
                        engine = null
                    }
                    // Do not interrupt or duplicate if online TTS already started for this utterance
                    val curGen = generation.get()
                    if (current != 0L && player == null && onlineStartedGen != curGen) {
                        if (ready) speakOfflineTts(current) else startOnlineTts(current, curGen, phrase)
                    }
                }
            }
        } catch (_: Exception) {
            initializing = false
            ttsCheckedUnavailable = true
            startOnlineTts(id, gen, text)
        }
    }

    private fun speakOfflineTts(id: Long) {
        handler.removeCallbacks(timeout)
        // Advance generation so any superseded async TTS worker exits silently
        generation.incrementAndGet()
        if (engine?.speak(phrase, TextToSpeech.QUEUE_FLUSH, null, id.toString()) != TextToSpeech.SUCCESS) {
            startOnlineTts(id, generation.get(), phrase)
        }
    }

    private fun fallbackOrOnline(id: Long) {
        if (id == 0L || id != current || player != null || closed) return
        startOnlineTts(id, generation.get(), phrase)
    }

    private fun startOnlineTts(id: Long, gen: Long, rawText: String) {
        if (id == 0L || id != current || closed || generation.get() != gen) return
        if (onlineStartedGen == gen) return
        onlineStartedGen = gen
        handler.removeCallbacks(timeout)
        val chunks = splitTtsChunks(rawText)
        if (chunks.isEmpty()) return fallbackClip(id)

        val futures = Array(chunks.size) { CompletableFuture<File?>() }
        thread(isDaemon = true, name = "LocalSpeechTts-$id") {
            try {
                val firstFile = downloadTtsChunk(id, 0, chunks[0], gen)
                futures[0].complete(firstFile)
                if (firstFile == null) {
                    for (i in 1 until futures.size) futures[i].complete(null)
                    handler.post {
                        if (generation.get() == gen && current == id && !closed) {
                            fallbackClip(id)
                        }
                    }
                    return@thread
                }

                handler.post {
                    if (generation.get() != gen || current != id || closed) {
                        runCatching { firstFile.delete() }
                        return@post
                    }
                    playChunkIndex(id, gen, futures, 0)
                }

                // Sequentially prefetch remaining chunks; each slot resolves independently.
                for (i in 1 until chunks.size) {
                    if (generation.get() != gen || closed) break
                    val f = downloadTtsChunk(id, i, chunks[i], gen)
                    futures[i].complete(f)
                }
            } finally {
                for (fut in futures) {
                    if (!fut.isDone) fut.complete(null)
                }
            }
        }
    }

    private fun playChunkIndex(
        id: Long,
        gen: Long,
        futures: Array<CompletableFuture<File?>>,
        index: Int,
    ) {
        if (generation.get() != gen || current != id || closed) return
        if (index >= futures.size) return finish(id)

        val fut = futures[index]
        if (fut.isDone) {
            val file = runCatching { fut.getNow(null) }.getOrNull()
            if (file != null) playFileChunk(id, gen, futures, index, file)
            else if (index == 0) fallbackClip(id)
            else playChunkIndex(id, gen, futures, index + 1)
            return
        }

        thread(isDaemon = true, name = "LocalSpeechWait-$id") {
            val file = try {
                fut.get(10_500L, TimeUnit.MILLISECONDS)
            } catch (_: Exception) {
                null
            }
            handler.post {
                if (generation.get() != gen || current != id || closed) {
                    if (file != null) runCatching { file.delete() }
                    return@post
                }
                if (file != null) playFileChunk(id, gen, futures, index, file)
                else if (index == 0) fallbackClip(id)
                else playChunkIndex(id, gen, futures, index + 1)
            }
        }
    }

    private fun releaseCurrentPlayer() {
        val old = player
        player = null
        if (old != null) {
            runCatching { old.stop() }
            runCatching { old.release() }
        }
    }

    private fun playFileChunk(
        id: Long,
        gen: Long,
        futures: Array<CompletableFuture<File?>>,
        index: Int,
        file: File,
    ) {
        if (generation.get() != gen || current != id || closed) {
            runCatching { file.delete() }
            return
        }
        releaseCurrentPlayer()
        val mp = MediaPlayer()
        try {
            mp.setAudioAttributes(assistantAudioAttrs)
            mp.setDataSource(file.absolutePath)
            mp.setOnPreparedListener { readyMp ->
                if (player !== readyMp || generation.get() != gen || current != id || closed) {
                    if (player === readyMp) player = null
                    runCatching { readyMp.release() }
                    runCatching { file.delete() }
                    return@setOnPreparedListener
                }
                try {
                    readyMp.start()
                } catch (e: Exception) {
                    Log.w(TAG, "Online TTS start failed on chunk $index: ${e.message}")
                    if (player === readyMp) player = null
                    runCatching { readyMp.release() }
                    runCatching { file.delete() }
                    if (generation.get() == gen && current == id && !closed) {
                        if (index == 0) fallbackClip(id) else playChunkIndex(id, gen, futures, index + 1)
                    }
                }
            }
            mp.setOnCompletionListener {
                if (player === mp) player = null
                runCatching { mp.release() }
                runCatching { file.delete() }
                if (generation.get() == gen && current == id && !closed) {
                    playChunkIndex(id, gen, futures, index + 1)
                }
            }
            mp.setOnErrorListener { _, _, _ ->
                if (player === mp) player = null
                runCatching { mp.release() }
                runCatching { file.delete() }
                if (generation.get() == gen && current == id && !closed) {
                    if (index == 0) fallbackClip(id) else playChunkIndex(id, gen, futures, index + 1)
                }
                true
            }
            player = mp
            mp.prepareAsync()
        } catch (e: Exception) {
            Log.w(TAG, "Online TTS playback failed on chunk $index: ${e.message}")
            if (player === mp) player = null
            runCatching { mp.release() }
            runCatching { file.delete() }
            if (generation.get() == gen && current == id && !closed) {
                if (index == 0) fallbackClip(id) else playChunkIndex(id, gen, futures, index + 1)
            }
        }
    }

    private fun downloadTtsChunk(id: Long, index: Int, text: String, gen: Long): File? {
        if (generation.get() != gen || closed) return null
        val encoded = try { URLEncoder.encode(text, "UTF-8") } catch (_: Exception) { return null }
        val lang = if (containsCyrillic(text)) "ru" else "en"
        val urlStr = "https://translate.google.com/translate_tts?ie=UTF-8&client=tw-ob&tl=$lang&q=$encoded"
        var conn: HttpURLConnection? = null
        return try {
            conn = (URL(urlStr).openConnection() as HttpURLConnection).apply {
                requestMethod = "GET"
                connectTimeout = 4000
                readTimeout = 6000
                setRequestProperty("User-Agent", "Mozilla/5.0 (Linux; Android 9; OpenStationMax)")
                setRequestProperty("Accept", "audio/mpeg,*/*;q=0.8")
            }
            if (conn.responseCode != 200) {
                Log.w(TAG, "TTS HTTP ${conn.responseCode} for chunk $index")
                return null
            }
            val ctype = conn.contentType?.lowercase().orEmpty()
            if (ctype.isNotEmpty() && !ctype.contains("audio/") && !ctype.contains("octet-stream")) {
                Log.w(TAG, "TTS unexpected Content-Type '$ctype' on chunk $index")
                return null
            }
            val buf = ByteArrayOutputStream(16 * 1024)
            val tmp = ByteArray(8192)
            conn.inputStream.use { inp ->
                while (true) {
                    if (generation.get() != gen || closed) return null
                    val n = inp.read(tmp)
                    if (n <= 0) break
                    if (buf.size() + n > MAX_MP3_BYTES) {
                        Log.w(TAG, "TTS payload exceeded cap on chunk $index")
                        return null
                    }
                    buf.write(tmp, 0, n)
                }
            }
            val bytes = buf.toByteArray()
            if (bytes.size < 256 || generation.get() != gen || closed) return null
            val out = File(context.cacheDir, "os_tts_${id}_${gen}_${index}.mp3")
            out.writeBytes(bytes)
            val keep = synchronized(tempFiles) {
                if (generation.get() == gen && !closed) {
                    tempFiles.add(out)
                    true
                } else {
                    false
                }
            }
            if (!keep) {
                runCatching { out.delete() }
                return null
            }
            out
        } catch (e: Exception) {
            Log.w(TAG, "TTS fetch failed on chunk $index: ${e.message}")
            null
        } finally {
            conn?.disconnect()
        }
    }

    private fun matchCannedClip(text: String): Int? = when {
        text == "Добро пожаловать домой" -> R.raw.house_arrival
        text == "Спокойной ночи" -> R.raw.house_night
        text == "Режим кино включён" -> R.raw.house_cinema
        text == "Дверь открыта" -> R.raw.house_door
        text == "Обнаружено движение" -> R.raw.house_motion
        text == "В комнате жарко" -> R.raw.house_hot
        text == "В комнате прохладно" -> R.raw.house_cold
        text == "Высокая влажность" -> R.raw.house_humidity
        text == "Высокая потребляемая мощность" -> R.raw.house_power
        text.startsWith("Таймер на ") -> R.raw.os_timer
        text.startsWith("Последний таймер") -> R.raw.os_cancel
        text == "Нет таймеров" -> R.raw.os_empty
        text == "Запомнила" || text == "Уже запомнила" -> R.raw.os_note
        text.startsWith("Не расслышала") -> R.raw.os_unknown
        text.startsWith("Локально доступны") || text.startsWith("Эта команда") -> R.raw.os_local
        text.startsWith("Громкость") || text.startsWith("Сигнал выключен") ||
            text.startsWith("Команда Zigbee") -> R.raw.os_done
        text.startsWith("Ищу в папке") -> 0
        else -> null
    }

    private fun fallbackClip(id: Long) {
        if (id == 0L || id != current || player != null || closed) return
        handler.removeCallbacks(timeout)
        val clip = matchCannedClip(phrase) ?: when {
            phrase.startsWith("Не удалось") || phrase.contains("недоступна") ||
                phrase.startsWith("Укажите") || phrase.contains("не готово") ||
                phrase.startsWith("Выполните вход") -> R.raw.os_error
            isPc -> R.raw.os_pc
            else -> R.raw.os_pc
        }
        if (clip == 0) return finish(id)
        playRawClip(id, clip)
    }

    private fun playRawClip(id: Long, clip: Int) {
        val gen = generation.get()
        releaseCurrentPlayer()
        val afd = try {
            context.resources.openRawResourceFd(clip)
        } catch (_: Exception) {
            return finish(id)
        } ?: return finish(id)
        val mp = MediaPlayer()
        try {
            mp.setAudioAttributes(assistantAudioAttrs)
            mp.setDataSource(afd.fileDescriptor, afd.startOffset, afd.length)
            runCatching { afd.close() }
            mp.setOnPreparedListener { readyMp ->
                if (player !== readyMp || generation.get() != gen || current != id || closed) {
                    if (player === readyMp) player = null
                    runCatching { readyMp.release() }
                    return@setOnPreparedListener
                }
                try {
                    readyMp.start()
                } catch (_: Exception) {
                    finish(id)
                }
            }
            mp.setOnCompletionListener { finish(id) }
            mp.setOnErrorListener { _, _, _ -> finish(id); true }
            player = mp
            mp.prepareAsync()
        } catch (_: Exception) {
            runCatching { afd.close() }
            if (player === mp) player = null
            runCatching { mp.release() }
            finish(id)
        }
    }

    private fun cleanupTempFiles() {
        val snap: List<File>
        synchronized(tempFiles) {
            snap = tempFiles.toList()
            tempFiles.clear()
        }
        for (f in snap) {
            runCatching { if (f.exists()) f.delete() }
        }
    }

    private fun finish(id: Long) {
        if (id <= 0 || current != id) return
        current = 0L
        phrase = ""
        generation.incrementAndGet()
        handler.removeCallbacks(timeout)
        runCatching { engine?.stop() }
        releaseCurrentPlayer()
        cleanupTempFiles()
        thread(isDaemon = true, name = "LocalSpeechDone") {
            try {
                val data = "{\"cmd\":\"local_speech_done\",\"id\":$id}".toByteArray()
                DatagramSocket().use { it.send(DatagramPacket(data, data.size, InetAddress.getByName("127.0.0.1"), 8087)) }
            } catch (_: Exception) {}
        }
    }

    fun stop() {
        generation.incrementAndGet()
        if (current == 0L) {
            cleanupTempFiles()
            return
        }
        runCatching { engine?.stop() }
        finish(current)
    }

    fun close() {
        closed = true
        handler.removeCallbacksAndMessages(null)
        stop()
        engine?.shutdown()
        engine = null
    }

    companion object {
        private const val TAG = "LocalSpeech"
        private const val MAX_CHUNKS = 12
        private const val MAX_MP3_BYTES = 512 * 1024
        private val MD_LINK_RE = Regex("\\[([^\\]]+)]\\([^)]+\\)")
        private val MD_NOISE_RE = Regex("[*_`~#]+")
        private val SPACE_RE = Regex("\\s+")

        internal fun containsCyrillic(text: String): Boolean =
            text.any { it in '\u0400'..'\u04FF' }

        internal fun cleanSpokenText(raw: String): String {
            var s = MD_LINK_RE.replace(raw, "$1")
            s = MD_NOISE_RE.replace(s, "")
            s = s.replace("\r\n", ". ").replace('\n', ' ')
            return SPACE_RE.replace(s, " ").trim()
        }

        internal fun splitTtsChunks(raw: String, maxLen: Int = 180): List<String> {
            val clean = cleanSpokenText(raw)
            if (clean.isEmpty()) return emptyList()
            val limit = maxLen.coerceIn(40, 200)
            val out = mutableListOf<String>()
            var pos = 0
            while (pos < clean.length && out.size < MAX_CHUNKS) {
                while (pos < clean.length && clean[pos] == ' ') pos++
                if (pos >= clean.length) break
                val rem = clean.length - pos
                if (rem <= limit) {
                    val tail = clean.substring(pos).trim()
                    if (tail.isNotEmpty()) out.add(tail)
                    break
                }
                val end = pos + limit
                var cut = -1
                for (i in end downTo pos + limit / 3) {
                    val ch = clean[i - 1]
                    if ((ch == '.' || ch == '!' || ch == '?') && (i >= clean.length || clean[i] == ' ')) {
                        cut = i
                        break
                    }
                }
                if (cut < 0) {
                    for (i in end downTo pos + limit / 2) {
                        val ch = clean[i - 1]
                        if ((ch == ',' || ch == ';' || ch == ':' || ch == '—') && (i >= clean.length || clean[i] == ' ')) {
                            cut = i
                            break
                        }
                    }
                }
                if (cut < 0) {
                    val sp = clean.lastIndexOf(' ', end)
                    if (sp > pos) cut = sp
                }
                if (cut <= pos) cut = end
                val piece = clean.substring(pos, cut).trim()
                if (piece.isNotEmpty()) out.add(piece)
                pos = cut
            }
            return out
        }
    }
}

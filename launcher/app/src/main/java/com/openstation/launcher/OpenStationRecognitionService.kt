package com.openstation.launcher

import android.content.Intent
import android.os.Bundle
import android.os.Handler
import android.os.Looper
import android.os.SystemClock
import android.speech.RecognitionService
import android.speech.RecognizerIntent
import android.speech.SpeechRecognizer
import java.util.concurrent.Executors
import java.util.concurrent.ScheduledExecutorService
import java.util.concurrent.ScheduledFuture
import java.util.concurrent.TimeUnit
import java.util.concurrent.atomic.AtomicBoolean

/**
 * Android TV system RecognitionService bridging standard `SpeechRecognizer` clients
 * (Leanback SearchBar, NUM, browsers, third-party apps) to openstationd's local far-field ASR.
 */
class OpenStationRecognitionService : RecognitionService() {

    private class SessionState(
        val id: String,
        val listener: Callback,
        val wantPartial: Boolean,
        val maxResults: Int
    ) {
        val speechStarted = AtomicBoolean(false)
        val resultDelivered = AtomicBoolean(false)
        val stopping = AtomicBoolean(false)
        var lastPartialText = ""
        var consecutiveStatusErrors = 0
        var firstStatusErrorAtMs = 0L
    }

    private val mainHandler = Handler(Looper.getMainLooper())
    private val io: ScheduledExecutorService = Executors.newSingleThreadScheduledExecutor()

    private val pollLock = Any()
    @Volatile private var currentSession: SessionState? = null
    private var pollFuture: ScheduledFuture<*>? = null

    override fun onStartListening(recognizerIntent: Intent, listener: Callback) {
        stopCurrentSession(cancelDaemon = true)

        val wantPartial = recognizerIntent.getBooleanExtra(RecognizerIntent.EXTRA_PARTIAL_RESULTS, true)
        val maxResults = recognizerIntent.getIntExtra(RecognizerIntent.EXTRA_MAX_RESULTS, 5).coerceAtLeast(1)
        val session = SessionState(
            id = "sr_${System.currentTimeMillis()}_${System.nanoTime() and 0xFFFF}",
            listener = listener,
            wantPartial = wantPartial,
            maxResults = maxResults
        )
        synchronized(pollLock) {
            currentSession = session
        }

        io.execute {
            val startRes = DictationHttpClient.start(session.id)
            if (currentSession !== session) return@execute
            if (!startRes.ok) {
                deliverError(
                    session,
                    SpeechSearchPolicy.mapDictationErrorToSpeechError(startRes.error, "error")
                )
                return@execute
            }
            mainHandler.post {
                if (currentSession === session && !session.resultDelivered.get()) {
                    try { session.listener.readyForSpeech(Bundle()) } catch (_: Throwable) {}
                }
            }
            synchronized(pollLock) {
                if (currentSession === session && !session.resultDelivered.get() && !session.stopping.get()) {
                    pollFuture?.cancel(false)
                    pollFuture = io.scheduleWithFixedDelay({
                        pollTick(session)
                    }, 60L, 80L, TimeUnit.MILLISECONDS)
                }
            }
        }
    }

    override fun onStopListening(listener: Callback) {
        val session = currentSession ?: return
        if (session.listener !== listener || session.resultDelivered.get()) return
        if (!session.stopping.compareAndSet(false, true)) return
        synchronized(pollLock) {
            if (currentSession === session) {
                pollFuture?.cancel(false)
                pollFuture = null
            }
        }
        io.execute {
            val stopRes = DictationHttpClient.stop(session.id)
            if (currentSession !== session || session.resultDelivered.get()) return@execute
            if (stopRes.ok) {
                deliverFinal(session, stopRes.text)
            } else {
                deliverError(session, SpeechRecognizer.ERROR_NO_MATCH)
            }
        }
    }

    override fun onCancel(listener: Callback) {
        val session = currentSession
        if (session != null && session.listener === listener) {
            stopCurrentSession(cancelDaemon = true)
        }
    }

    override fun onDestroy() {
        val sid = stopCurrentSession(cancelDaemon = false)
        mainHandler.removeCallbacksAndMessages(null)
        io.shutdownNow()
        if (sid.isNotBlank()) {
            Thread({ DictationHttpClient.cancel(sid) }, "RecSvcCancel").apply { isDaemon = true }.start()
        }
        super.onDestroy()
    }

    private fun pollTick(session: SessionState) {
        if (currentSession !== session || session.resultDelivered.get() || session.stopping.get()) {
            synchronized(pollLock) {
                if (currentSession !== session || session.stopping.get()) {
                    pollFuture?.cancel(false)
                    pollFuture = null
                }
            }
            return
        }
        val snap = DictationHttpClient.status(session.id)
        if (snap == null) {
            val now = SystemClock.elapsedRealtime()
            if (session.consecutiveStatusErrors == 0) session.firstStatusErrorAtMs = now
            session.consecutiveStatusErrors++
            if (session.consecutiveStatusErrors >= 15 && now - session.firstStatusErrorAtMs >= 2500L) {
                deliverError(session, SpeechRecognizer.ERROR_NETWORK)
            }
            return
        }
        session.consecutiveStatusErrors = 0
        session.firstStatusErrorAtMs = 0L

        if (currentSession !== session || session.resultDelivered.get() || session.stopping.get()) {
            return
        }

        if (snap.state == "listening") {
            if (session.speechStarted.compareAndSet(false, true)) {
                mainHandler.post {
                    if (currentSession === session && !session.resultDelivered.get()) {
                        try { session.listener.beginningOfSpeech() } catch (_: Throwable) {}
                    }
                }
            }
            val rmsDb = SpeechSearchPolicy.levelToSpeechRmsDb(snap.level)
            val cleanPartial = SpeechSearchPolicy.normalizeRecognizedQuery(snap.text)
            mainHandler.post {
                if (currentSession === session && !session.resultDelivered.get()) {
                    try { session.listener.rmsChanged(rmsDb) } catch (_: Throwable) {}
                    if (session.wantPartial && cleanPartial.isNotEmpty() && cleanPartial != session.lastPartialText) {
                        session.lastPartialText = cleanPartial
                        val bundle = Bundle().apply {
                            putStringArrayList(SpeechRecognizer.RESULTS_RECOGNITION, arrayListOf(cleanPartial))
                        }
                        try { session.listener.partialResults(bundle) } catch (_: Throwable) {}
                    }
                }
            }
            return
        }

        when (snap.state) {
            "final" -> deliverFinal(session, snap.text)
            "error" -> deliverError(
                session,
                SpeechSearchPolicy.mapDictationErrorToSpeechError(snap.error, snap.state)
            )
            "cancelled", "idle", "unknown" -> deliverError(session, SpeechRecognizer.ERROR_NO_MATCH)
        }
    }

    private fun deliverFinal(session: SessionState, rawText: String) {
        if (!session.resultDelivered.compareAndSet(false, true)) return
        clearSessionIfCurrent(session)
        val results = SpeechSearchPolicy.buildResultsList(rawText, session.maxResults)
        val hadSpeech = session.speechStarted.get()
        mainHandler.post {
            try {
                if (hadSpeech) session.listener.endOfSpeech()
                if (results.isEmpty()) {
                    session.listener.error(SpeechRecognizer.ERROR_NO_MATCH)
                } else {
                    val bundle = Bundle().apply {
                        putStringArrayList(SpeechRecognizer.RESULTS_RECOGNITION, results)
                        putFloatArray(
                            SpeechRecognizer.CONFIDENCE_SCORES,
                            SpeechSearchPolicy.buildConfidenceArray(results.size)
                        )
                    }
                    session.listener.results(bundle)
                }
            } catch (_: Throwable) {}
        }
    }

    private fun deliverError(session: SessionState, code: Int) {
        if (!session.resultDelivered.compareAndSet(false, true)) return
        clearSessionIfCurrent(session)
        mainHandler.post {
            try { session.listener.error(code) } catch (_: Throwable) {}
        }
    }

    private fun clearSessionIfCurrent(session: SessionState) {
        synchronized(pollLock) {
            if (currentSession === session) {
                pollFuture?.cancel(false)
                pollFuture = null
                currentSession = null
            }
        }
    }

    private fun stopCurrentSession(cancelDaemon: Boolean): String {
        val sid: String
        synchronized(pollLock) {
            pollFuture?.cancel(false)
            pollFuture = null
            val prev = currentSession
            sid = prev?.id ?: ""
            prev?.resultDelivered?.set(true)
            currentSession = null
        }
        if (cancelDaemon && sid.isNotBlank()) {
            try {
                io.execute { DictationHttpClient.cancel(sid) }
            } catch (_: Throwable) {
                Thread({ DictationHttpClient.cancel(sid) }, "RecSvcCancel").apply { isDaemon = true }.start()
            }
        }
        return sid
    }
}

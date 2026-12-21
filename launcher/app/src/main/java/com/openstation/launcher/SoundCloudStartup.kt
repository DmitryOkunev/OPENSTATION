package com.openstation.launcher

/** One deadline from stream resolution to first audio, shared by automatic retries.
 * User requests, seeks and ordinary track transitions get a fresh deadline. */
internal class SoundCloudStartup(private val startedMs: Long) {
    private fun remainingMs(nowMs: Long) =
        (12_000L - (nowMs - startedMs).coerceAtLeast(0L)).coerceAtLeast(0L)

    fun timeoutMs(nowMs: Long, hasAlternative: Boolean): Long =
        if (hasAlternative) minOf(7_000L, remainingMs(nowMs)) else remainingMs(nowMs)

    fun canRetry(nowMs: Long, failures: Int): Boolean =
        failures < 3 && remainingMs(nowMs) >= 2_000L
}

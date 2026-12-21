package com.openstation.launcher

import java.net.InetAddress
import java.net.ServerSocket
import java.util.concurrent.CountDownLatch
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread
import org.junit.Assert.assertArrayEquals
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class SoundCloudStartupTest {
    @Test
    fun retryDoesNotRestartTheClock() {
        val window = SoundCloudStartup(50_000L)
        assertEquals(7_000L, window.timeoutMs(50_000L, hasAlternative = true))
        assertTrue(window.canRetry(57_000L, failures = 1))
        assertEquals(5_000L, window.timeoutMs(57_000L, hasAlternative = true))
        assertEquals(5_000L, window.timeoutMs(57_000L, hasAlternative = false))
        assertFalse(window.canRetry(61_000L, failures = 2))
        assertEquals(0L, window.timeoutMs(65_000L, hasAlternative = false))
    }

    @Test
    fun immediateErrorsAreCappedAndNewRequestsGetFreshBudget() {
        val window = SoundCloudStartup(0L)
        assertTrue(window.canRetry(50L, failures = 2))
        assertFalse(window.canRetry(60L, failures = 3))
        assertEquals(12_000L, SoundCloudStartup(70_000L).timeoutMs(70_000L, hasAlternative = false))
    }

    @Test(timeout = 10_000L)
    fun mapAndFirstFragmentLoadTogetherAndOldTokenCannotResume() {
        val playlist = """
            #EXTM3U
            #EXT-X-TARGETDURATION:5
            #EXT-X-MAP:URI="init.mp4"
            #EXTINF:5,
            seg.m4s
            #EXT-X-ENDLIST
        """.trimIndent()
        val fragmentRequested = CountDownLatch(1)
        val proxy = SoundCloudStreamProxy()
        ServerSocket(0, 4, InetAddress.getByName("127.0.0.1")).use { server ->
            thread(isDaemon = true) {
                repeat(3) {
                    val socket = runCatching { server.accept() }.getOrNull() ?: return@thread
                    thread(isDaemon = true) {
                        socket.use {
                            it.soTimeout = 2_000
                            val reader = it.getInputStream().bufferedReader()
                            val path = reader.readLine().split(" ")[1]
                            while (!reader.readLine().isNullOrEmpty()) { /* drain request */ }
                            val content = when (path) {
                                "/test.m3u8" -> playlist
                                "/seg.m4s" -> { fragmentRequested.countDown(); "media" }
                                // A serial downloader would receive the wrong init data.
                                "/init.mp4" -> if (fragmentRequested.await(1500, TimeUnit.MILLISECONDS)) "init" else "serial"
                                else -> "unknown"
                            }
                            it.getOutputStream().write(
                                ("HTTP/1.1 200 OK\r\nContent-Length: ${content.length}\r\n" +
                                    "Connection: close\r\n\r\n$content").toByteArray()
                            )
                        }
                    }
                }
            }
            try {
                val url = "http://127.0.0.1:${server.localPort}/test.m3u8"
                val token = proxy.registerStream(url, "hls", "audio/mp4").token
                assertArrayEquals("init".toByteArray(), proxy.segment(token, -1))
                assertArrayEquals("media".toByteArray(), proxy.segment(token, 0))
                proxy.invalidateStreams()
                assertNull(proxy.segment(token, 0))
            } finally {
                proxy.stop()
            }
        }
    }
}

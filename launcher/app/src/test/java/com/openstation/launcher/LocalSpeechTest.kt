package com.openstation.launcher

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class LocalSpeechTest {
    @Test
    fun cleanSpokenTextStripsMarkdownAndLinks() {
        val cleaned = LocalSpeech.cleanSpokenText("**Привет**, посмотри [погоду](https://example.com) и `#код`!\nСейчас +5.")
        assertEquals("Привет, посмотри погоду и код! Сейчас +5.", cleaned)
    }

    @Test
    fun splitTtsChunksSplitsAtSentenceAndWordBoundaries() {
        val text = "Сегодня в Москве солнечно и около пяти градусов тепла. " +
            "Ветер слабый, осадков до вечера не ожидается. " +
            "Если пойдёте гулять, возьмите лёгкую куртку, вечером станет немного прохладнее."
        val chunks = LocalSpeech.splitTtsChunks(text, maxLen = 110)
        assertTrue(chunks.size >= 2)
        for (c in chunks) {
            assertTrue("chunk exceeds limit: ${c.length}", c.length <= 110)
            assertTrue(c.isNotBlank())
        }
        assertTrue(chunks.first().endsWith("."))
    }

    @Test
    fun splitTtsChunksHandlesEmptyAndLongToken() {
        assertTrue(LocalSpeech.splitTtsChunks("   \n\t  ").isEmpty())
        val longToken = "а".repeat(250)
        val chunks = LocalSpeech.splitTtsChunks(longToken, maxLen = 100)
        assertEquals(3, chunks.size)
        assertEquals(100, chunks[0].length)
        assertEquals(100, chunks[1].length)
        assertEquals(50, chunks[2].length)
    }

    @Test
    fun containsCyrillicDetectsRussian() {
        assertTrue(LocalSpeech.containsCyrillic("Привет, Алиса"))
        assertFalse(LocalSpeech.containsCyrillic("Hello OpenStation 123"))
    }
}

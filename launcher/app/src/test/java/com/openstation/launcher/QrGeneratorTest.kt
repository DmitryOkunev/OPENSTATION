package com.openstation.launcher

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNotNull
import org.junit.Assert.assertNull
import org.junit.Test

class QrGeneratorTest {
    @Test
    fun encodesVersionsOneThroughSixAndRejectsOversizedPayloads() {
        assertNull(QrGenerator.encodeMatrix(""))

        val v1 = QrGenerator.encodeMatrix("http://1.2.3.4")
        assertNotNull(v1)
        assertEquals(21, v1!!.size)

        val v3 = QrGenerator.encodeMatrix("a".repeat(53))
        assertNotNull(v3)
        assertEquals(29, v3!!.size)

        val v4 = QrGenerator.encodeMatrix("https://oauth.yandex.ru/device?user_code=12345678&extra=abcdefghijklm")
        assertNotNull(v4)
        assertEquals(33, v4!!.size)

        val v5 = QrGenerator.encodeMatrix("x".repeat(106))
        assertNotNull(v5)
        assertEquals(37, v5!!.size)

        val v6 = QrGenerator.encodeMatrix("y".repeat(134))
        assertNotNull(v6)
        assertEquals(41, v6!!.size)

        assertNull(QrGenerator.encodeMatrix("z".repeat(135)))
    }
}

package com.openstation.launcher

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream

class BluetoothRpcFramingTest {

    @Test
    fun roundTripBleSmallAndLargeGzipMessagesAtMtu23AndMtu512() {
        val small = """{"id":1,"m":"GET","p":"/api/bt/hello","b":""}"""
        val largeJson = buildString {
            append("""{"id":42,"s":200,"ct":"application/json","b":""")
            append('"')
            repeat(600) { i ->
                append("OpenStationMax_Status_Block_${i}_РусскийТекст_WiFi_Bluetooth_")
            }
            append(""""}""")
        }

        for (mtuPayload in listOf(20, 185, 509)) {
            val assembler = BluetoothRpcFraming.BleChunkAssembler()

            val smallChunks = BluetoothRpcFraming.encodeBleChunks(small, msgId = 7, maxChunkBytes = mtuPayload)
            if (mtuPayload >= 60) {
                assertEquals(1, smallChunks.size)
            } else {
                assertTrue(smallChunks.size > 1)
            }
            var smallOut: String? = null
            for (c in smallChunks) smallOut = assembler.feed(c)
            assertEquals(small, smallOut)

            val largeChunks = BluetoothRpcFraming.encodeBleChunks(largeJson, msgId = 8, maxChunkBytes = mtuPayload)
            if (mtuPayload == 509) {
                // GZIP compresses repetitive ~36 KB status down to < 3 KB -> well under 10 chunks
                assertTrue("Expected GZIP compression to reduce chunk count", largeChunks.size < 12)
            }
            var out: String? = null
            for (idx in largeChunks.indices) {
                val res = assembler.feed(largeChunks[idx])
                if (idx < largeChunks.lastIndex) {
                    assertNull(res)
                } else {
                    out = res
                }
            }
            assertEquals(largeJson, out)
        }
    }

    @Test
    fun bleAssemblerRecoversCleanlyAfterDroppedMiddleChunk() {
        val assembler = BluetoothRpcFraming.BleChunkAssembler()
        val msg1 = "A".repeat(400)
        val chunks1 = BluetoothRpcFraming.encodeBleChunks(msg1, msgId = 1, maxChunkBytes = 20)
        // Feed first chunk only, drop the rest
        assertNull(assembler.feed(chunks1[0]))

        // Next message with a fresh FIRST chunk must succeed without corruption
        val msg2 = """{"ok":true,"ssid":"HomeWiFi_5G"}"""
        val chunks2 = BluetoothRpcFraming.encodeBleChunks(msg2, msgId = 2, maxChunkBytes = 20)
        var out: String? = null
        for (c in chunks2) out = assembler.feed(c)
        assertEquals(msg2, out)
    }

    @Test
    fun roundTripRfcommMultipleFrames() {
        val bos = ByteArrayOutputStream()
        val m1 = """{"id":1,"m":"GET","p":"/api/wifi/scan"}"""
        val m2 = """{"id":2,"s":200,"b":"${"ТестWi-Fi_".repeat(300)}"}"""
        BluetoothRpcFraming.writeRfcommFrame(bos, m1)
        BluetoothRpcFraming.writeRfcommFrame(bos, m2)

        val bis = ByteArrayInputStream(bos.toByteArray())
        assertEquals(m1, BluetoothRpcFraming.readRfcommFrame(bis))
        assertEquals(m2, BluetoothRpcFraming.readRfcommFrame(bis))
        assertNull(BluetoothRpcFraming.readRfcommFrame(bis))
    }
}

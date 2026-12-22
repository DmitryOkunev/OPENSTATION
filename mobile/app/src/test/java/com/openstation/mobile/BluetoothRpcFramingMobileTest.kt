package com.openstation.mobile

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.ByteArrayInputStream
import java.io.ByteArrayOutputStream

class BluetoothRpcFramingMobileTest {

    @Test
    fun matchesOpenStationAndFreshYandexMaxNamesWithoutMatchingBleRemotes() {
        assertTrue(BluetoothRpcFraming.isStationBluetoothName("OpenStation Max"))
        assertTrue(BluetoothRpcFraming.isStationBluetoothName("OpenStation Max (0ZFNDK)"))
        assertTrue(BluetoothRpcFraming.isStationBluetoothName("Yandex.Max-0ZFNDK"))
        assertTrue(BluetoothRpcFraming.isStationBluetoothName("Yandex.Station.Max"))
        assertFalse(BluetoothRpcFraming.isStationBluetoothName("Yandex Remote 2"))
        assertFalse(BluetoothRpcFraming.isStationBluetoothName("Galaxy S24"))
        assertFalse(BluetoothRpcFraming.isStationBluetoothName(""))
    }

    @Test
    fun bleAndRfcommFramingRoundTripLargeStatusAndWifiPayloads() {
        val payload = buildString {
            append("""{"id":99,"s":200,"ct":"application/json","b":""")
            append('"')
            repeat(500) { i ->
                append("WiFi_Сеть_${i}_OpenStation_Bluetooth_2.4GHz_5GHz_")
            }
            append(""""}""")
        }

        val assembler = BluetoothRpcFraming.BleChunkAssembler()
        val chunks = BluetoothRpcFraming.encodeBleChunks(payload, msgId = 19, maxChunkBytes = 509)
        assertTrue(chunks.size < 12)
        var assembled: String? = null
        for (c in chunks) assembled = assembler.feed(c)
        assertEquals(payload, assembled)

        val bos = ByteArrayOutputStream()
        BluetoothRpcFraming.writeRfcommFrame(bos, payload)
        val bis = ByteArrayInputStream(bos.toByteArray())
        assertEquals(payload, BluetoothRpcFraming.readRfcommFrame(bis))
        assertNull(BluetoothRpcFraming.readRfcommFrame(bis))
    }
}

package com.openstation.launcher

import org.junit.Assert.*
import org.junit.Test

class FkCensorCatalogTest {
    private val base = "raw.githubusercontent.com/fcensor-data/FkCensorData_01/refs/heads/main/tracks/"

    @Test fun resolvesIdsDurationsAndVersions() {
        val entries = FkCensorCatalog.parse("""
            {"sources":[{"tracksStorages":[{"urlTemplate":"${base}%%",
              "trackIds":[1,{"id":2,"durationMs":5678,"v":"a/b"},3],
              "tracks":{"3":{"url":4,"v":6},"5":"https://${base}8"}}]}]}
        """)
        assertEquals(FkAudio("https://${base}1", null), entries["1"])
        assertEquals(FkAudio("https://${base}2?v=a%2Fb", 5678), entries["2"])
        assertEquals("https://${base}4?v=6", entries["3"]?.url)
        assertEquals("https://${base}8", entries["5"]?.url)
        assertNull(entries["6"])
    }

    @Test fun lastCompatibleSourceWins() {
        fun source(rule: String, target: Int) = """
            {"supportedVersions":"$rule","tracksStorages":[
              {"urlTemplate":"${base}%%","tracks":{"1":$target}}]}
        """
        val sources = listOf(source(">=1", 1), source(">=2&<3", 2), source(">2.0.0", 3))
        val entries = FkCensorCatalog.parse("""{"sources":[${sources.joinToString()}]}""")
        assertEquals("https://${base}2", entries["1"]?.url)
    }

    @Test fun rejectsEmptyInvalidAndUntrustedCatalogs() {
        for (input in listOf("broken", """{"sources":[]}""",
            """{"sources":[{"tracksStorages":[{"tracks":{"1":"https://example.org/song"}}]}]}""")) {
            assertTrue(runCatching { FkCensorCatalog.parse(input) }.isFailure)
        }
    }
}

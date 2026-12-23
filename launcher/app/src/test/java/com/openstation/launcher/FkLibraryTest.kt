package com.openstation.launcher

import org.json.JSONObject
import org.junit.Assert.*
import org.junit.Test

class FkLibraryTest {
    private val catalog = FkCensorCatalog.library("""
        {"sources":[{"albums":{"100":{"volumes":[[{"id":"4"},1,2],[3,600000001000001,5]]}},
        "tracks":{"600000001000001":{"title":"Пропавший трек","artists":[{"name":"Тест"}]}},
        "tracksStorages":[{"urlTemplate":"raw.githubusercontent.com/fcensor-data/FkCensorData_01/main/tracks/%%",
          "trackIds":[2,4,600000001000001]}]}]}
    """)
    private fun track(id: String, available: Boolean = true) =
        YmTrack(id, id, "Трек $id", "Тест", "", "", "", 100, available = available)

    @Test fun orderMissingDisabledAndNewTracks() {
        val result = catalog.merge("100", listOf(track("1"), track("2", false), track("3", false),
            track("4"), track("6")), "Альбом", "Тест", "cover")
        assertEquals(listOf("4","1","2","600000001000001","6"), result.map { it.id })
        assertEquals(listOf("2","600000001000001"), result.filter { it.restored }.map { it.id })
        assertEquals("Пропавший трек", result[3].title)
        assertEquals("100", result[3].albumId)
        assertEquals("cover", result[3].coverUri)
        assertTrue(YmTrack.fromSnapshotJson(JSONObject(result[3].toJson().toString()))!!.restored)
    }

    @Test fun missingMetadataCanBeSuppliedByTrackId() {
        catalog.remember(track("2", false).copy(title = "Ода под D", artists = "УННВ"))
        val tr = catalog.search("уннв ода под d").single()
        assertTrue(tr.restored)
        assertTrue(catalog.exact(tr, "Ода под D"))
        assertEquals("2", catalog.merge("100", emptyList(), "", "", "")[1].id)
        assertTrue(catalog.search("совсем другое").isEmpty())
    }

    @Test fun unavailableWithoutReplacementStaysUnavailable() {
        assertFalse(catalog.recover(track("3", false)).available)
        assertNull(catalog.missing("3"))
        assertFalse(catalog.recover(track("4")).restored)
        assertTrue(catalog.recover(track("2", false).copy(liked = true)).liked)
        assertFalse(catalog.recover(track("2", false).copy(localPath = "local")).restored)
    }
}

package com.openstation.launcher

import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Test

class MusicActionRoutingTest {
    @Test fun explicitYandexCommandsReachYandexEvenWhenRadioOwnsPlayback() {
        for (action in listOf("PLAY", "PLAY_PAUSE", "TOGGLE", "RESUME", "PLAY_ONLY", "PAUSE", "STOP",
                              "MOVE_FORWARD", "NEXT", "MOVE_BACKWARD", "PREV", "PREVIOUS", "LIKE")) {
            assertFalse(action, MusicActionRouting.shouldForwardToRadio(action, "yandex", true))
            assertFalse(action, MusicActionRouting.shouldForwardToRadio(action, "soundcloud", true))
            assertFalse(action, MusicActionRouting.shouldForwardToSoundCloud(action, "yandex", true))
            assertFalse(action, MusicActionRouting.shouldForwardToSoundCloud(action, "radio", true))
        }
        assertFalse(MusicActionRouting.shouldForwardToRadio(" next ", " YANDEX ", true))
        assertTrue(MusicActionRouting.shouldForwardToRadio("next", "radio", true))
        assertTrue(MusicActionRouting.shouldForwardToSoundCloud("next", "soundcloud", true))
        assertTrue(MusicActionRouting.shouldForwardToSoundCloud("dislike", "", true))
        assertFalse(MusicActionRouting.shouldForwardToSoundCloud("dislike", "", false))
    }

    @Test fun genericTransportStillFollowsActiveRadio() {
        for (action in listOf("PLAY", "PLAY_PAUSE", "TOGGLE", "RESUME", "PLAY_ONLY", "PAUSE", "STOP",
                              "MOVE_FORWARD", "NEXT", "MOVE_BACKWARD", "PREV", "PREVIOUS", "LIKE")) {
            assertTrue(action, MusicActionRouting.shouldForwardToRadio(action, "", true))
            assertFalse(action, MusicActionRouting.shouldForwardToRadio(action, "", false))
        }
    }

    @Test fun globalPauseAndYandexOnlyActionsAreNeverRadioTransport() {
        for (action in listOf("PAUSE_ALL", "DISLIKE", "PLAY_LIKED", "MY_WAVE", "PLAY_CHART", "UNKNOWN")) {
            assertFalse(action, MusicActionRouting.shouldForwardToRadio(action, "", true))
        }
    }

    @Test fun idleStartActionWhitelistBlocksStopAndDislike() {
        for (action in listOf("PLAY", "PLAY_PAUSE", "TOGGLE", "RESUME", "PLAY_ONLY")) {
            assertTrue(action, MusicActionRouting.isIdleStartAction(action))
        }
        for (action in listOf("STOP", "PAUSE", "DISLIKE", "LIKE", "UNLIKE", "TOGGLE_LIKE", "SEEK_TO", "SEEK_BY", "NEXT", "PREV")) {
            assertFalse(action, MusicActionRouting.isIdleStartAction(action))
        }
    }

    @Test fun explicitSoundCloudAndRadioRouteWhenIdleAndSupportSeekUnlike() {
        assertTrue(MusicActionRouting.shouldForwardToSoundCloud("PLAY", "soundcloud", false))
        assertTrue(MusicActionRouting.shouldForwardToSoundCloud("PLAY_PAUSE", "soundcloud", false))
        assertTrue(MusicActionRouting.shouldForwardToRadio("PLAY", "radio", false))
        assertTrue(MusicActionRouting.shouldForwardToRadio("PLAY_PAUSE", "radio", false))
        assertTrue(MusicActionRouting.shouldForwardToSoundCloud("STOP", "soundcloud", false))
        assertTrue(MusicActionRouting.shouldForwardToRadio("STOP", "radio", false))
        assertFalse(MusicActionRouting.shouldForwardToSoundCloud("STOP", "", false))
        assertFalse(MusicActionRouting.shouldForwardToRadio("STOP", "", false))
        for (action in listOf("SEEK_TO", "SEEK_BY", "UNLIKE", "TOGGLE_LIKE")) {
            assertTrue(action, MusicActionRouting.shouldForwardToSoundCloud(action, "", true))
            assertTrue(action, MusicActionRouting.shouldForwardToSoundCloud(action, "soundcloud", true))
            assertFalse(action, MusicActionRouting.shouldForwardToSoundCloud(action, "", false))
        }
    }
}

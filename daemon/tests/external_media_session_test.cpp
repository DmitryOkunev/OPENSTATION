#include "net/external_media_session.hpp"

#include <cassert>
#include <iostream>
#include <map>
#include <string>

using namespace openstation;

static const char* kSampleDumpsysIdleStation = R"(
MEDIA SESSION SERVICE (dumpsys media_session)
User Records:
Record for full_user=0
  Media button session is com.openstation.launcher/OpenStationMusic (userId=0)
  Sessions Stack - have 3 sessions:
    A2dpMediaBrowserService com.android.bluetooth/A2dpMediaBrowserService (userId=0)
      ownerPid=4010, ownerUid=1002, userId=0
      package=com.android.bluetooth
      active=true
      state=null
      metadata:size=0, description=null

    OpenStationMusic com.openstation.launcher/OpenStationMusic (userId=0)
      ownerPid=24782, ownerUid=10023, userId=0
      package=com.openstation.launcher
      active=false
      state=PlaybackState {state=1, position=0, buffered position=0, speed=0.0, updated=26706036, actions=895}
      metadata:size=4, description=Old Track, Artist, Album
)";

static const char* kSampleDumpsysSmartTubePlaying = R"(
MEDIA SESSION SERVICE (dumpsys media_session)
User Records:
Record for full_user=0
  Media button session is org.smarttube.stable/SmartTubeSession (userId=0)
  Sessions Stack - have 3 sessions:
    SmartTubeSession org.smarttube.stable/SmartTubeSession (userId=0)
      ownerPid=8812, ownerUid=10055, userId=0
      package=org.smarttube.stable
      active=true
      state=PlaybackState {state=3, position=45120, buffered position=60000, speed=1.0, updated=30011223, actions=895}
      metadata:size=3, description=Lofi Hip Hop Radio, Lofi Girl, null

    OpenStationMusic com.openstation.launcher/OpenStationMusic (userId=0)
      ownerPid=24782, ownerUid=10023, userId=0
      package=com.openstation.launcher
      active=false
      state=PlaybackState {state=2, position=12000, buffered position=0, speed=0.0, updated=26706036, actions=895}
      metadata:size=4, description=Old Yandex Track, Old Artist, Old Album
)";

static const char* kSampleDumpsysSpotifyTvAndBtPaused = R"(
MEDIA SESSION SERVICE (dumpsys media_session)
User Records:
Record for full_user=0
  Media button session is com.spotify.tv.android/SpotifySession (userId=0)
  Sessions Stack - have 3 sessions:
    A2dpMediaBrowserService com.android.bluetooth/A2dpMediaBrowserService (userId=0)
      ownerPid=4010, ownerUid=1002, userId=0
      package=com.android.bluetooth
      active=true
      state=PlaybackState {state=2, position=15000, buffered position=0, speed=0.0, updated=29000000}
      metadata:size=3, description=Phone Song, Phone Artist, Phone Album

    SpotifySession com.spotify.tv.android/SpotifySession (userId=0)
      ownerPid=9911, ownerUid=10077, userId=0
      package=com.spotify.tv.android
      active=true
      state=PlaybackState {state=3, position=83200, buffered position=0, speed=1.0, updated=31000000}
      metadata:size=4, description=Blinding Lights, The Weeknd, After Hours
)";

static const char* kSampleDumpsysBtPlaying = R"(
MEDIA SESSION SERVICE (dumpsys media_session)
User Records:
Record for full_user=0
  Media button session is com.android.bluetooth/A2dpMediaBrowserService (userId=0)
  Sessions Stack - have 2 sessions:
    A2dpMediaBrowserService com.android.bluetooth/A2dpMediaBrowserService (userId=0)
      ownerPid=4010, ownerUid=1002, userId=0
      package=com.android.bluetooth
      active=true
      state=PlaybackState {state=3, position=22500, buffered position=0, speed=1.0, updated=35000000}
      metadata:size=3, description=Кино — Группа крови, Виктор Цой, Группа крови
)";

int main() {
    // 1. Idle station (only own launcher + inactive Bluetooth state=null) -> no external session
    {
        ExternalMediaSession s;
        assert(!select_best_external_media_session(kSampleDumpsysIdleStation, s));
        assert(!can_dispatch_media_key_to_external(kSampleDumpsysIdleStation, "org.smarttube.stable"));
    }

    // 2. SmartTube playing -> detected as external with clean title/artist and null album stripped
    {
        ExternalMediaSession s;
        assert(select_best_external_media_session(kSampleDumpsysSmartTubePlaying, s));
        assert(s.playing);
        assert(!s.paused);
        assert(s.package == "org.smarttube.stable");
        assert(s.source_type == "external");
        assert(s.source_label == "SmartTube");
        assert(s.title == "Lofi Hip Hop Radio");
        assert(s.artist == "Lofi Girl");
        assert(s.album.empty());
        assert(s.position_ms == 45120);
        assert(s.is_media_button_target);
        assert(can_dispatch_media_key_to_external(kSampleDumpsysSmartTubePlaying, "org.smarttube.stable"));
        assert(!can_dispatch_media_key_to_external(kSampleDumpsysSmartTubePlaying, "com.vk.music"));
    }

    // 3. Spotify TV playing beats paused Bluetooth session
    {
        ExternalMediaSession s;
        assert(select_best_external_media_session(kSampleDumpsysSpotifyTvAndBtPaused, s));
        assert(s.playing);
        assert(s.package == "com.spotify.tv.android");
        assert(s.source_type == "spotify");
        assert(s.source_label == "Spotify");
        assert(s.title == "Blinding Lights");
        assert(s.artist == "The Weeknd");
        assert(s.album == "After Hours");
        assert(s.track_id == "spotify_tv:Blinding Lights");
    }

    // 3b. Sideloaded Spotify Mobile (com.spotify.music) is also recognized as Spotify
    {
        const std::string dumpsys_mob = R"(
MEDIA SESSION SERVICE (dumpsys media_session)
User Records:
Record for full_user=0
  Media button session is com.spotify.music/SpotifySession (userId=0)
  Sessions Stack - have 1 sessions:
    SpotifySession com.spotify.music/SpotifySession (userId=0)
      ownerPid=7711, ownerUid=10088, userId=0
      package=com.spotify.music
      active=true
      state=PlaybackState {state=3, position=19000, buffered position=0, speed=1.0, updated=41000000}
      metadata:size=3, description=Numb, Linkin Park, Meteora
)";
        ExternalMediaSession s;
        assert(select_best_external_media_session(dumpsys_mob, s));
        assert(s.playing);
        assert(s.package == "com.spotify.music");
        assert(s.source_type == "spotify");
        assert(s.source_label == "Spotify");
        assert(s.track_id == "spotify_app:Numb");
    }

    // 4. Bluetooth AVRCP playing with Cyrillic metadata
    {
        ExternalMediaSession s;
        assert(select_best_external_media_session(kSampleDumpsysBtPlaying, s));
        assert(s.playing);
        assert(s.package == "com.android.bluetooth");
        assert(s.source_type == "external");
        assert(s.source_label == "Bluetooth");
        assert(s.title == "Кино — Группа крови");
        assert(s.artist == "Виктор Цой");
        assert(s.album == "Группа крови");
        assert(can_dispatch_media_key_to_external(kSampleDumpsysBtPlaying, "com.android.bluetooth"));
    }

    // 5. Friendly label lookup uses cached_apps for unknown third-party players
    {
        std::map<std::string, std::string> labels = {{"com.example.customplayer", "Мой Плеер"}};
        assert(friendly_external_media_label("com.example.customplayer", labels) == "Мой Плеер");
        assert(friendly_external_media_label("com.example.foobar") == "Foobar");
        assert(friendly_external_media_label("com.aimp.player") == "AIMP");
    }

    // 6. Dispatch key mapping
    {
        assert(map_external_media_dispatch_key("next") == "next");
        assert(map_external_media_dispatch_key("PREV") == "previous");
        assert(map_external_media_dispatch_key("play_pause") == "play-pause");
        assert(map_external_media_dispatch_key("resume") == "play");
        assert(map_external_media_dispatch_key("pause") == "pause");
        assert(map_external_media_dispatch_key("stop") == "stop");
        assert(map_external_media_dispatch_key("like").empty());
    }

    std::cout << "external_media_session_test: OK\n";
    return 0;
}

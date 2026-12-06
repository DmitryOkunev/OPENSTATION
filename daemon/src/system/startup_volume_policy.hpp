#pragma once

#include <algorithm>

namespace openstation {

// Power-on volume policy. After power-on the daemon starts at audio.startup_volume and ramps to the
// last user volume on the first sound, but never above audio.startup_max_volume. A user who last
// listened at 79% (or whose phone/Spotify/AirPlay left Android's stream volume there) gets a
// moderate volume at power-on instead of a blast. A daemon restart mid-session (OTA, crash) is not
// a power-on, so the cap does not apply there.

constexpr double kColdBootWindowSec = 240.0;

inline bool is_cold_boot(double system_uptime_sec) {
    return system_uptime_sec >= 0.0 && system_uptime_sec < kColdBootWindowSec;
}

/** Loudest volume allowed while the station comes up: the configured cap on power-on, else no cap. */
inline int startup_cap_pct(bool cold_boot, int configured_max) {
    return cold_boot ? std::clamp(configured_max, 1, 100) : 100;
}

/** Volume the station ramps to (or sits at) after start: the last user volume, limited by the cap. */
inline int startup_boot_target(int last_user_pct, int cap_pct) {
    return std::clamp(std::min(last_user_pct, cap_pct), 0, 100);
}

/**
 * The launcher's first background volume sync after start reports Android's restored stream volume.
 * During power-on that value must not override the daemon's capped volume.
 */
inline bool reject_android_boot_volume(bool first_sync, bool show_osd, int android_pct, int cap_pct) {
    return first_sync && !show_osd && android_pct > cap_pct;
}

}  // namespace openstation

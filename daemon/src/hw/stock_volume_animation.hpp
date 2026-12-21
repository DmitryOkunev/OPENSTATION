#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace openstation {
struct StockVolumePhase { int lower; int elapsed_ms; };
inline StockVolumePhase stock_volume_phase(float percent) {
    if (!std::isfinite(percent)) percent = 0;
    percent = std::clamp(percent,0.0f,100.0f);
    const int lower = static_cast<int>(percent / 10.0f);
    return {lower, static_cast<int>(std::lround((percent - lower * 10) * 50.0f))};
}
struct StockVolumeClip {
    std::vector<uint8_t> rgba;
    std::vector<int> delays;
    const uint8_t* frame(int elapsed_ms) const;
};
// Used only by the framebuffer worker; decoded assets are cached, never decoded in audio callbacks.
class StockVolumeAnimations {
public:
    explicit StockVolumeAnimations(std::string root = "/system/vendor/quasar/frontal_animation/25x16/rcu_volume/")
        : root_(std::move(root)) {}
    const StockVolumeClip& get(const std::string& relative);
    // Scrub the original up-roll GIF by the fractional volume; decreasing reverses it.
    const uint8_t* at_percent(float percent);
private:
    std::string root_;
    std::map<std::string, StockVolumeClip> clips_;
};
}

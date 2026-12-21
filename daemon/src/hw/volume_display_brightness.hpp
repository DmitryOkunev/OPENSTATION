#pragma once
#include <cmath>

namespace openstation {
inline float stock_volume_brightness(float percent) {
    if (!std::isfinite(percent)) return 1.0f;
    // Float smoothing may approach a whole division without landing on it exactly.
    const float distance = std::abs(percent - std::round(percent / 10.0f) * 10.0f);
    return distance < 0.05f ? 1.0f : 0.40f;
}
}

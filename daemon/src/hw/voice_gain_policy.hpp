#pragma once
#include <algorithm>

namespace openstation {
// Target post-AGC RMS for VQE / AAudio voice capture (~ -19..-16 dBFS so cloud Gemini Live
// receives crisp, full-dynamic-range speech without soft-knee clipping).
inline float vqe_target_rms(float sensitivity) {
    return 2400.0f + 1600.0f * std::clamp(sensitivity, 0.1f, 1.0f);
}
// Stock Yandex VQE output sits well below full scale for far-field / quiet speech;
// allow meaningful software headroom while ambient idle gain stays conservative.
inline float vqe_max_speech_gain(float sensitivity) {
    return 2.50f + 5.50f * std::clamp(sensitivity, 0.1f, 1.0f);
}
inline float vqe_idle_gain_cap(float sensitivity) {
    return std::max(1.05f, 1.25f + 1.35f * std::clamp(sensitivity, 0.1f, 1.0f));
}
inline float vqe_speech_trigger(float floor, float sensitivity) {
    return floor * (1.26f - std::clamp(sensitivity, 0.1f, 1.0f) * 0.12f) + 6.0f;
}
inline float dialogue_activity_threshold(float processed_noise) {
    return std::max(85.0f, processed_noise * 1.45f + 8.0f);
}
} // namespace openstation

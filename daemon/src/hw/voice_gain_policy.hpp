#pragma once
#include <algorithm>

namespace openstation {
// Target post-AGC RMS for VQE / AAudio voice capture (~ -21..-18 dBFS for clean cloud ASR
// and wake detection without overdriving idle room hiss).
inline float vqe_target_rms(float sensitivity) {
    return 1600.0f + 1200.0f * std::clamp(sensitivity, 0.1f, 1.0f);
}
// Balanced software headroom for far-field speech while keeping idle noise low like v2.0.3.
inline float vqe_max_speech_gain(float sensitivity) {
    return 1.80f + 2.80f * std::clamp(sensitivity, 0.1f, 1.0f);
}
inline float vqe_idle_gain_cap(float sensitivity) {
    return std::max(1.02f, 1.02f + 0.43f * std::clamp(sensitivity, 0.1f, 1.0f));
}
inline float vqe_speech_trigger(float floor, float sensitivity) {
    return floor * (1.28f - std::clamp(sensitivity, 0.1f, 1.0f) * 0.12f) + 6.0f;
}
inline float dialogue_activity_threshold(float processed_noise) {
    return std::max(85.0f, processed_noise * 1.45f + 8.0f);
}
inline float vqe_raw_activity_threshold(float raw_noise) {
    return std::max(44.0f, raw_noise * 1.65f + 10.0f);
}
} // namespace openstation

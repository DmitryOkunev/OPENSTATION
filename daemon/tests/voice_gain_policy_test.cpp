#include "hw/voice_gain_policy.hpp"
#include <cassert>

int main() {
    using namespace openstation;
    // Representative levels measured on a Max: ambient ~55, soft voice ~150.
    const float trigger = vqe_speech_trigger(55.0f, 0.8f);
    assert(64.0f < trigger);
    assert(150.0f > trigger);
    assert(vqe_target_rms(0.85f) >= 2400.0f && vqe_target_rms(0.85f) <= 3000.0f);
    assert(vqe_max_speech_gain(0.8f) > 3.5f);
    assert(vqe_max_speech_gain(1.0f) <= 5.0f);
    assert(vqe_idle_gain_cap(0.8f) < 1.55f);
    assert(vqe_idle_gain_cap(0.8f) < vqe_max_speech_gain(0.8f));
    assert(vqe_idle_gain_cap(0.1f) >= 1.02f);
    // Pre-AGC VQE activity catches soft speech above quiet floor (~25 -> ~51) without 85-floor deafness.
    assert(vqe_raw_activity_threshold(25.0f) < 60.0f);
    assert(vqe_raw_activity_threshold(0.0f) >= 44.0f);
    // The follow-up timer ignores ordinary amplified room noise but sees speech.
    const float deadline_threshold = dialogue_activity_threshold(80.0f);
    assert(100.0f < deadline_threshold);
    assert(200.0f > deadline_threshold);
    assert(dialogue_activity_threshold(0.0f) >= 85.0f);
}

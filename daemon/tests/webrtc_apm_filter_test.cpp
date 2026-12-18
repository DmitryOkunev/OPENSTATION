#include "hw/webrtc_apm_filter.hpp"
#include <cassert>
#include <cmath>
#include <cstdint>
#include <vector>

using namespace openstation;

static float compute_rms(const float* buf, size_t n) {
    double sq = 0.0;
    for (size_t i = 0; i < n; ++i) {
        sq += static_cast<double>(buf[i]) * buf[i];
    }
    return n > 0 ? static_cast<float>(std::sqrt(sq / static_cast<double>(n))) : 0.0f;
}

int main() {
    // 1. Stationary noise suppression (NS2): suppresses constant deterministic white-ish noise.
    {
        WebRtcApmFilter ns;
        ns.configure(false, true, 1 /*kModerate*/, true);
        assert(!ns.aec3_enabled());
        assert(ns.ns_enabled());

        uint32_t rng = 0x12345678u;
        auto next_noise = [&]() -> float {
            rng = rng * 1664525u + 1013904223u;
            const int32_t s = static_cast<int32_t>(rng >> 16) - 32768;
            return static_cast<float>(s) * 0.04f; // ~750 RMS stationary broadband hiss
        };

        std::vector<float> frame(320);
        float initial_rms = 0.0f;
        float final_rms = 0.0f;
        for (int b = 0; b < 60; ++b) {
            for (size_t i = 0; i < frame.size(); ++i) frame[i] = next_noise();
            if (b == 0) initial_rms = compute_rms(frame.data(), frame.size());
            ns.process(frame.data(), nullptr, frame.size(), 0);
            if (b >= 50) final_rms += compute_rms(frame.data(), frame.size()) / 10.0f;
        }
        assert(initial_rms > 300.0f);
        assert(final_rms < initial_rms * 0.45f);
    }

    // 2. EchoCanceller3 (AEC3) with 4ms delayed far-end reference + NS2.
    {
        WebRtcApmFilter aec;
        aec.configure(true, true, 1, true);
        assert(aec.aec3_enabled());
        assert(aec.ns_enabled());

        constexpr size_t kTotal = 16000 * 2; // 2.0 seconds @ 16 kHz
        std::vector<float> ref(kTotal, 0.0f);
        std::vector<float> mic(kTotal, 0.0f);

        uint32_t rng = 0x9E3779B9u;
        for (size_t i = 0; i < kTotal; ++i) {
            rng = rng * 1664525u + 1013904223u;
            const float n = static_cast<float>(static_cast<int32_t>(rng >> 16) - 32768) * 0.25f;
            const float t = static_cast<float>(i) / 16000.0f;
            ref[i] = n + 4000.0f * std::sin(2.0f * 3.1415926f * 310.0f * t);
        }
        // Echo path: 64 samples delay (4ms) + reflection tap, attenuation ~0.35.
        for (size_t i = 80; i < kTotal; ++i) {
            mic[i] = 0.35f * ref[i - 64] + 0.10f * ref[i - 72];
        }

        float pre_rms_tail = compute_rms(mic.data() + 16000, 16000);
        for (size_t off = 0; off < kTotal; off += 320) {
            aec.process(mic.data() + off, ref.data() + off, 320, 4);
        }
        float post_rms_tail = compute_rms(mic.data() + 16000 + 3200, 16000 - 3200);
        assert(post_rms_tail < pre_rms_tail * 0.20f);
        assert(aec.last_erle_db() >= 10.0f);
    }

    // 3. Unaligned chunk lengths (e.g. 100 samples) preserve length safely without NaN.
    {
        WebRtcApmFilter f;
        f.configure(true, true, 1, true);
        std::vector<float> buf(100, 200.0f);
        std::vector<float> r(100, 100.0f);
        f.process(buf.data(), r.data(), buf.size(), 6);
        f.process(buf.data(), r.data(), buf.size(), 6);
        for (float v : buf) assert(std::isfinite(v));
    }

    return 0;
}

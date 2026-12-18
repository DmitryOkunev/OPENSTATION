#pragma once

#include <cstddef>
#include <deque>
#include <memory>
#include <vector>

namespace openstation {

/**
 * 16 kHz WebRTC Audio Processing Module (v1.3):
 * - Multi-band Kalman-filter EchoCanceller3 (AEC3) when speaker loopback reference is available.
 * - WebRTC NoiseSuppressor (NS2) spectral noise suppression.
 * - High-Pass Filter (HPF) + live ERLE (dB) calculation.
 *
 * Accepts arbitrary sample batch sizes on 16 kHz float audio ([-32768..32767] scale)
 * and processes exact 10 ms (160-sample) WebRTC frames with zero extra buffering
 * when `count` is a multiple of 160.
 */
class WebRtcApmFilter {
public:
    static constexpr size_t kSampleRateHz = 16000;
    static constexpr size_t kFrameSamples = 160; // 10 ms @ 16 kHz

    WebRtcApmFilter();
    ~WebRtcApmFilter();

    WebRtcApmFilter(const WebRtcApmFilter&) = delete;
    WebRtcApmFilter& operator=(const WebRtcApmFilter&) = delete;

    // ns_level: 0 = kLow, 1 = kModerate, 2 = kHigh, 3 = kVeryHigh.
    void configure(bool enable_aec3, bool enable_ns, int ns_level = 1, bool hpf = true);
    void reset();

    // Processes `count` 16 kHz samples in-place on `mic`.
    // When `enable_aec3` is true and `ref != nullptr`, `ref` is analyzed as render loopback.
    void process(float* mic, const float* ref, size_t count, int stream_delay_ms = 6);

    bool aec3_enabled() const { return aec3_enabled_; }
    bool ns_enabled() const { return ns_enabled_; }
    float last_erle_db() const { return last_erle_db_; }

private:
    void rebuild_locked();
    void process_one_10ms(float* mic_160, const float* ref_160, int stream_delay_ms);

    struct Impl;
    std::unique_ptr<Impl> impl_;

    bool aec3_enabled_ = false;
    bool ns_enabled_ = false;
    int ns_level_ = 1;
    bool hpf_enabled_ = true;
    bool dirty_ = true;
    float last_erle_db_ = 0.0f;

    std::vector<float> pending_mic_;
    std::vector<float> pending_ref_;
    std::deque<float> out_fifo_;
    std::vector<float> zero_ref_;
};

} // namespace openstation

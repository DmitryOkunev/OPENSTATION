#pragma once

#include "assistant/wake_word.hpp"
#include "pulsar_lan.hpp"
#include "wyoming/wyoming_server.hpp"

namespace openstation::pulsar {

// The capture callback owns the order of audio sent to HA. A detector can
// only submit a claim; only feed() can commit a winning session and its PCM.
class PulsarWake final {
public:
    explicit PulsarWake(WyomingServer& server) : server_(server) {}
    ~PulsarWake() { shutdown(); }
    void configure(const DaemonConfig& cfg);
    void shutdown();
    void retry_network(); // periodic maintenance, not called from capture
    void set_native_ready(bool ready);
    void set_muted(bool muted);
    void set_alert(bool active) { alert_.store(active); }
    void cancel();
    bool on_native();
    void feed(const int16_t* pcm, size_t count, const float* pre_gain, float noise_rms,
              bool playing_voice = false);
    json::Value status() const;

private:
    void reset_locked();
    void begin_locked(uint64_t end_sample);
    void finish_locked(const Claim& decision);

    WyomingServer& server_;
    WakeWordEngine fallback_;
    WakeWordSettings settings_;
    LanArbiter lan_;
    std::mutex lifecycle_;
    mutable std::mutex mu_;
    std::atomic<bool> alert_{false};
    bool requested_ = false, routed_ = false, active_ = false, muted_ = false, native_ = false;
    bool playing_voice_ = false;
    std::string name_;
    int offset_ = 0;
    int64_t started_ms_ = 0, last_audio_ms_ = 0, cooldown_ms_ = 0;
    LevelMeter meter_;
    std::vector<int16_t> ring_;
    uint64_t total_ = 0, valid_ = 0, token_ = 0, begin_sample_ = 0;
    int pending_level_ = -1000;
    int last_level_ = -1000, winner_level_ = -1000;
    uint64_t wins_ = 0, losses_ = 0;
    std::string winner_;
};

} // namespace openstation::pulsar

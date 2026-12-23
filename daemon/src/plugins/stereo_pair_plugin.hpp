#pragma once

#include "plugins/plugin_manager.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace openstation {

struct StereoPairHost {
    std::function<void(const int16_t* samples, size_t frame_count, int sample_rate, int channels)> play_pcm;
    std::function<void(int freq_hz, int duration_ms)> play_test_tone;
    std::function<int()> current_volume_pct;
};

struct StereoPairConfig {
    bool enabled = false;
    std::string role = "off";      // off | master | slave
    std::string peer_ip;
    int port = 10710;
    std::string channel = "left";  // left | right | stereo
    int delay_ms = 0;              // -50..+100 ms alignment (buffered on slave when > 0)
    bool sync_volume = true;
};

// Built-in native plugin: "Стереопара" (Stereo Pair) for pairing two OpenStation Max units over LAN.
// Master extracts its assigned channel locally (via host tap) and streams the peer's channel over UDP;
// slave listens on UDP port 10710 (only when enabled + role=="slave") and plays synced PCM chunks.
class StereoPairPlugin final : public INativePlugin {
public:
    static constexpr const char* kId = "stereo_pair";
    static constexpr uint32_t kDefaultPort = 10710;
    static constexpr uint32_t kMagic = 0x5453534Fu; // "OSST"

    explicit StereoPairPlugin(StereoPairHost host = {});
    ~StereoPairPlugin() override;

    void set_host(StereoPairHost host);

    std::string id() const override { return kId; }
    bool default_enabled() const override { return false; }
    json::Value manifest_json() const override;

    bool on_init(const std::map<std::string, json::Value>& settings, bool enabled) override;
    bool on_set_enabled(bool enabled, std::string& out_error) override;
    bool on_settings_changed(std::map<std::string, json::Value>& io_settings,
                             std::string& out_error) override;
    json::Value on_action(const std::string& action_id,
                          const json::Value& args,
                          std::map<std::string, json::Value>& io_settings) override;
    json::Value on_tool(const std::string& tool_name,
                        const json::Value& args,
                        std::map<std::string, json::Value>& io_settings) override;
    json::Value get_runtime_json() const override;

    // Fast non-blocking tap invoked by AudioEngine::play_pcm when master mode is active.
    void on_master_pcm_48k_stereo(const int16_t* stereo_48k, size_t frames);
    // Optional mirror of master volume changes to the peer station over HTTP.
    void notify_master_volume(int pct);

private:
    static StereoPairConfig parse_settings(const std::map<std::string, json::Value>& settings, bool enabled);
    static bool is_valid_lan_ip(const std::string& ip);
    void reconfigure_transport();
    void stop_slave_locked();
    void close_tx_locked();
    void slave_loop(int sock, int delay_ms);
    json::Value probe_peer(const std::string& peer_ip, int timeout_ms) const;

    mutable std::mutex mu_;
    StereoPairHost host_;
    StereoPairConfig cfg_;

    int tx_sock_ = -1;
    uint32_t tx_seq_ = 0;
    std::string tx_peer_ip_;
    int tx_port_ = static_cast<int>(kDefaultPort);

    std::atomic<bool> slave_stop_{false};
    int slave_sock_ = -1;
    std::thread slave_thread_;

    std::atomic<uint64_t> tx_packets_{0};
    std::atomic<uint64_t> rx_packets_{0};
    std::atomic<uint64_t> rx_dropped_{0};
    std::atomic<int> last_rtt_ms_{-1};
    mutable std::mutex status_mu_;
    std::string last_peer_version_;
    std::string last_error_;
};

}  // namespace openstation

#pragma once

#include "pulsar_protocol.hpp"

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <pthread.h>

namespace openstation::pulsar {

// Disabled until start(). The wire format has no authentication; enable this
// only on a trusted LAN. Call start/stop on a control thread, never in audio.
class LanArbiter final {
public:
    LanArbiter() = default;
    ~LanArbiter() { stop(); }
    LanArbiter(const LanArbiter&) = delete;
    LanArbiter& operator=(const LanArbiter&) = delete;

    bool start();
    void stop();
    bool ready() const { return up_.load(); }

    // Audio side. at_ms is steady_clock milliseconds. Only one outstanding
    // decision (including an unconsumed result) is allowed. Cancel before
    // replacing it. On transport failure ready() becomes false and no winner
    // is published. Leave manual button activation independent of this class.
    bool begin(const Claim& self);
    void cancel();
    bool poll(Claim& result);

private:
    void stop_locked();
    void notify_locked();
    void reset_locked();
    void run();

    // Lifecycle serializes start and join. Neither the worker nor the audio
    // thread ever takes this mutex. Lock order: lifecycle_ then state_.
    std::mutex lifecycle_;
    pthread_t thread_{};
    bool joinable_ = false;
    int socket_ = -1;
    int wake_fd_ = -1;  // nonblocking eventfd, only closed after join

    std::atomic<bool> up_{false};
    std::mutex state_;
    std::uint64_t generation_ = 0;
    std::optional<Claim> pending_;
    std::optional<Claim> result_;
};

}  // namespace openstation::pulsar

#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace openstation {

// Serialize Android AudioPolicy HDMI wired-device calls, retry failures promptly,
// and reapply HDMI routing automatically if audioserver restarts.
class HdmiRouteWorker {
public:
    using Apply = std::function<bool(bool)>;
    using ServerId = std::function<std::string()>;
    using Applied = std::function<void(bool)>;

    HdmiRouteWorker(Apply apply, ServerId server_id, Applied applied,
                    std::chrono::milliseconds interval = std::chrono::seconds(5),
                    std::chrono::milliseconds retry_interval = std::chrono::milliseconds(1500))
        : apply_(std::move(apply)),
          server_id_(std::move(server_id)),
          applied_(std::move(applied)),
          interval_(interval),
          retry_interval_(retry_interval),
          thread_(&HdmiRouteWorker::run, this) {}

    ~HdmiRouteWorker() { stop(); }
    HdmiRouteWorker(const HdmiRouteWorker&) = delete;
    HdmiRouteWorker& operator=(const HdmiRouteWorker&) = delete;

    void request(bool hdmi) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!requested_ || desired_ != hdmi) {
            requested_ = true;
            desired_ = hdmi;
            ++revision_;
            dirty_ = true;
            cv_.notify_one();
        }
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lock(mu_);
            stopping_ = true;
            cv_.notify_one();
        }
        if (thread_.joinable()) thread_.join();
    }

private:
    void run() {
        int last_applied = -1;
        std::string last_server;
        bool last_attempt_failed = false;
        int consecutive_failures = 0;
        unsigned long last_revision = 0;

        for (;;) {
            bool hdmi = false;
            unsigned long revision = 0;
            {
                std::unique_lock<std::mutex> lock(mu_);
                // Fast retries only for a transient hiccup: a build whose AudioPolicy
                // rejects the call (e.g. vendor HDMI disconnect) must not be poked
                // every 1.5 s forever, that re-routes audio while TTS is playing.
                const auto wait_for = (last_attempt_failed && consecutive_failures < 3)
                                          ? retry_interval_
                                          : interval_;
                cv_.wait_for(lock, wait_for, [&] { return stopping_ || dirty_; });
                if (stopping_) return;
                if (!requested_) continue;
                hdmi = desired_;
                revision = revision_;
                dirty_ = false;
            }
            if (revision != last_revision) {
                consecutive_failures = 0;
                last_revision = revision;
            }

            const std::string server = hdmi ? server_id_() : std::string();
            if (hdmi && server.empty()) {
                last_attempt_failed = true;
                continue;
            }
            if (last_applied == static_cast<int>(hdmi) && (!hdmi || server == last_server)) {
                last_attempt_failed = false;
                continue;
            }

            {
                std::lock_guard<std::mutex> lock(mu_);
                if (stopping_) return;
                if (revision != revision_) continue;
            }

            if (!apply_(hdmi)) {
                last_attempt_failed = true;
                ++consecutive_failures;
                continue;
            }

            last_applied = static_cast<int>(hdmi);
            last_server = server;
            last_attempt_failed = false;
            consecutive_failures = 0;

            bool still_current = false;
            {
                std::lock_guard<std::mutex> lock(mu_);
                still_current = !stopping_ && revision == revision_;
            }
            if (still_current && applied_) {
                applied_(hdmi);
            }
        }
    }

    Apply apply_;
    ServerId server_id_;
    Applied applied_;
    std::chrono::milliseconds interval_;
    std::chrono::milliseconds retry_interval_;
    std::mutex mu_;
    std::condition_variable cv_;
    bool stopping_ = false;
    bool requested_ = false;
    bool desired_ = false;
    bool dirty_ = false;
    unsigned long revision_ = 0;
    std::thread thread_;
};

// Serialize Android AudioPolicyService setStreamVolumeIndex(STREAM_MUSIC, idx, 0x400)
// Binder calls off the volume/UI threads, coalescing rapid bursts and optionally
// running a single delayed settle pass to win races with Android AudioService's async
// stream-volume updates.
class HdmiVolumeWorker {
public:
    using Apply = std::function<bool(int)>;

    explicit HdmiVolumeWorker(Apply apply,
                              std::chrono::milliseconds settle_delay = std::chrono::milliseconds(140))
        : apply_(std::move(apply)),
          settle_delay_(settle_delay),
          thread_(&HdmiVolumeWorker::run, this) {}

    ~HdmiVolumeWorker() { stop(); }
    HdmiVolumeWorker(const HdmiVolumeWorker&) = delete;
    HdmiVolumeWorker& operator=(const HdmiVolumeWorker&) = delete;

    void request(int index, bool force = false, bool settle = false) {
        std::lock_guard<std::mutex> lock(mu_);
        if (!force && !settle && has_desired_ && desired_ == index) return;
        has_desired_ = true;
        desired_ = index;
        ++revision_;
        dirty_ = true;
        if (force) force_pending_ = true;
        if (settle) settle_pending_ = true;
        cv_.notify_one();
    }

    void reset_cache() {
        std::lock_guard<std::mutex> lock(mu_);
        has_desired_ = false;
        reset_requested_ = true;
        cv_.notify_one();
    }

    void stop() {
        {
            std::lock_guard<std::mutex> lock(mu_);
            stopping_ = true;
            cv_.notify_one();
        }
        if (thread_.joinable()) thread_.join();
    }

private:
    void run() {
        int last_applied = -1;
        for (;;) {
            int idx = -1;
            bool force = false;
            bool settle = false;
            unsigned long revision = 0;
            {
                std::unique_lock<std::mutex> lock(mu_);
                cv_.wait(lock, [&] { return stopping_ || dirty_ || reset_requested_; });
                if (stopping_) return;
                if (reset_requested_) {
                    reset_requested_ = false;
                    last_applied = -1;
                    if (!dirty_) continue;
                }
                if (!has_desired_) {
                    dirty_ = false;
                    continue;
                }
                idx = desired_;
                force = force_pending_;
                settle = settle_pending_;
                revision = revision_;
                dirty_ = false;
                force_pending_ = false;
                settle_pending_ = false;
            }

            if (force || settle || last_applied != idx) {
                if (apply_(idx)) {
                    last_applied = idx;
                }
            }

            if (settle) {
                std::unique_lock<std::mutex> lock(mu_);
                const bool interrupted = cv_.wait_for(
                    lock, settle_delay_,
                    [&] { return stopping_ || dirty_ || reset_requested_ || revision != revision_; });
                if (stopping_) return;
                if (interrupted) continue;
                lock.unlock();
                if (apply_(idx)) {
                    last_applied = idx;
                }
            }
        }
    }

    Apply apply_;
    std::chrono::milliseconds settle_delay_;
    std::mutex mu_;
    std::condition_variable cv_;
    bool stopping_ = false;
    bool has_desired_ = false;
    int desired_ = -1;
    bool dirty_ = false;
    bool force_pending_ = false;
    bool settle_pending_ = false;
    bool reset_requested_ = false;
    unsigned long revision_ = 0;
    std::thread thread_;
};

} // namespace openstation

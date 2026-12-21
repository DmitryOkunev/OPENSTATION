#pragma once
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>

namespace openstation {

// Session startup can join a previous session or enqueue a chime. It must not
// run on the PCM reader. Coalesce wake hits without building a stale backlog.
class NativeWakeDispatcher {
public:
    explicit NativeWakeDispatcher(std::function<void()> handler)
        : handler_(std::move(handler)), worker_([this] { run(); }) {}
    ~NativeWakeDispatcher() { stop(); }
    NativeWakeDispatcher(const NativeWakeDispatcher&) = delete;
    NativeWakeDispatcher& operator=(const NativeWakeDispatcher&) = delete;

    void post() {
        std::lock_guard<std::mutex> lock(mu_);
        if (stopping_) return;
        pending_ = true;
        cv_.notify_one();
    }
    void stop() {
        {
            std::lock_guard<std::mutex> lock(mu_);
            stopping_ = true;
            pending_ = false;
            cv_.notify_one();
        }
        if (worker_.joinable()) worker_.join();
    }

private:
    void run() {
        std::unique_lock<std::mutex> lock(mu_);
        for (;;) {
            cv_.wait(lock, [this] { return stopping_ || pending_; });
            if (stopping_) return;
            pending_ = false;
            lock.unlock();
            handler_();
            lock.lock();
        }
    }
    std::function<void()> handler_;
    std::mutex mu_;
    std::condition_variable cv_;
    bool pending_ = false;
    bool stopping_ = false;
    std::thread worker_;
};
} // namespace openstation

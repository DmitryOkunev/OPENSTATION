#include "assistant/native_wake_dispatcher.hpp"
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <mutex>

int main() {
    using namespace std::chrono_literals;
    std::mutex mu;
    std::condition_variable cv;
    int calls = 0;
    bool release = false;
    openstation::NativeWakeDispatcher dispatcher([&] {
        std::unique_lock<std::mutex> lock(mu);
        ++calls;
        cv.notify_all();
        cv.wait(lock, [&] { return release; });
    });
    dispatcher.post();
    {
        std::unique_lock<std::mutex> lock(mu);
        assert(cv.wait_for(lock, 2s, [&] { return calls == 1; }));
    }
    // A blocked startup cannot block the capture callback or grow its queue.
    auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 1000; ++i) dispatcher.post();
    assert(std::chrono::steady_clock::now() - start < 1s);
    {
        std::lock_guard<std::mutex> lock(mu);
        assert(calls == 1);
        release = true;
        cv.notify_all();
    }
    {
        std::unique_lock<std::mutex> lock(mu);
        assert(cv.wait_for(lock, 2s, [&] { return calls == 2; }));
    }
    dispatcher.stop();
    dispatcher.post();
    assert(calls == 2);
}

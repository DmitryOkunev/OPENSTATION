#include "assistant/timer_manager.hpp"
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>

int main() {
    using namespace std::chrono_literals;
    openstation::TimerManager timers;
    std::mutex mu;
    std::condition_variable cv;
    std::string fired;
    timers.start([&](const openstation::TimerEntry& timer) {
        std::lock_guard<std::mutex> lock(mu);
        fired = timer.label;
        cv.notify_one();
    });
    timers.set_timer(8, "long");
    std::this_thread::sleep_for(200ms);
    timers.set_timer(1, "short");
    {
        std::unique_lock<std::mutex> lock(mu);
        assert(cv.wait_for(lock, 3s, [&] { return !fired.empty(); }));
        assert(fired == "short");
    }
    assert(timers.cancel_timer("long") == 1);
    timers.stop();
    assert(timers.active_count() == 0);
    timers.set_timer(65, "Чай");
    timers.set_timer(75, "Чайник");
    timers.set_timer(90, "Таймер 123");
    assert(timers.list_timers_json().arr_val.front().get("remainingSec")->as_int() == 65);
    assert(timers.cancel_timer(" ЧА ") == 0 && timers.active_count() == 3);
    assert(timers.cancel_timer("чай") == 1 && timers.active_count() == 2);
    assert(timers.list_timers_json().arr_val.front().get("label")->as_str() == "Чайник");
    assert(timers.cancel_timer("123") == 0); // nonexistent ID, never a partial label
    assert(timers.cancel_timer("999999999999999999999999999") == 0);
    assert(timers.cancel_timer("ЧАЙН") == 1);
    timers.set_timer(90, "Таймер 123");
    assert(timers.cancel_timer("таймер 123") == 0);
    assert(timers.cancel_timer("ВСЕ") == 2 && timers.active_count() == 0);
}

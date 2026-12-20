#include "hw/room_measurement.hpp"
#include <cassert>
#include <cstdio>

using namespace openstation;
static json::Value trial(double tail, int latency, const std::string& scenario) {
    RoomMeasurement m;
    assert(m.begin(100));
    assert(!m.begin(101));
    assert(m.start_capture(100) == 100);
    assert(m.start_capture(101) < 0);
    const auto signal = RoomMeasurement::signal();
    constexpr int w = RoomMeasurement::window;
    std::vector<float> mic(100*w, 0);
    const float gain = scenario == "weak" ? .001f :
                       (scenario == "quiet" || scenario == "quiet_noise") ? .008f : 1.f;
    for (size_t i = 0; i < signal.size(); ++i)
        mic[latency+i] = std::round(signal[i] * gain);
    for (int start : {25,55}) {
        if (scenario == "inconsistent" && start == 55) continue;
        for (int i = 0; i < w*6; ++i) {
            mic[latency + start*w+i] += gain*900.*tail*std::exp(-i/(w*4.))*
                std::sin(RoomMeasurement::tau*100*i/16000);
        }
    }
    if (scenario == "noise") {
        for (int i=0; i<7*w; ++i) mic[i] = 200*std::sin(RoomMeasurement::tau*225*i/16000);
    }
    if (scenario == "quiet_noise") {
        for (int i=0; i<7*w; ++i) mic[i] = 3*std::sin(RoomMeasurement::tau*225*i/16000);
    }
    if (scenario == "muted") std::fill(mic.begin(), mic.end(), 0.f);
    if (scenario == "one_burst") std::fill(mic.begin()+40*w, mic.end(), 0.f);
    if (scenario == "clipped") std::fill_n(mic.begin(), 30, 32767.f);
    for (size_t i=0; i<mic.size(); i+=317)
        assert(m.feed(mic.data()+i, std::min<size_t>(317, mic.size()-i), 100+i/16));
    assert(!m.feed(mic.data(), 16, 4200));
    return m.status(4200);
}
int main() {
    for (int delay : {0, 170, 7000, 16000}) {
        auto flat = trial(0, delay, "");
        assert(flat["state"].as_str() == "ready");
        assert(flat["roomLowDb"].as_double() == 0.);
        auto res = trial(.65, delay, "");
        assert(res["state"].as_str() == "ready");
        assert(res["roomLowDb"].as_double() == -3.);
        assert(res["roomMidDb"].as_double() == 0.);
        auto quiet = trial(.65, delay, "quiet");
        assert(quiet["state"].as_str() == "ready");
        assert(quiet["roomLowDb"].as_double() == -3.);
        assert(quiet["roomMidDb"].as_double() == 0.);
        assert(trial(0,delay,"quiet")["roomLowDb"].as_double(-1) == 0.);
    }
    const auto weak = trial(0,0,"weak");
    assert(weak.get("state")->as_str() == "weak" && weak.get("weakHz")->as_int() == 100);
    assert(!weak.get("roomLowDb") && !weak.get("roomMidDb"));
    assert(trial(0,0,"muted")["state"].as_str() == "weak");
    assert(trial(0,0,"one_burst")["state"].as_str() != "ready");
    assert(trial(0,0,"quiet_noise")["state"].as_str() == "noisy");
    assert(trial(0,0,"noise")["state"].as_str() == "noisy");
    assert(trial(.65,0,"inconsistent")["state"].as_str() == "noisy");
    assert(trial(0,0,"clipped")["state"].as_str() == "clipping");
    RoomMeasurement m;
    assert(m.begin(0));
    assert(m.preparing(1));
    std::array<float,640> transient{};
    transient.fill(32767);
    assert(m.feed(transient.data(),transient.size(),50));
    assert(m.status(100)["progress"].as_int(-1)==0);
    m.cancel();
    assert(m.status(100)["state"].as_str() == "cancelled");
    assert(m.start_capture(110) < 0);
    assert(!m.begin(4999));
    assert(m.begin(5000));
    assert(m.start_capture(5250)==5000);
    assert(m.may_play(5000,5350));
    assert(m.status(12000)["state"].as_str() == "timeout");
    assert(!m.may_play(5000,12000));
    assert(m.begin(12000));
    assert(m.status(14001)["state"].as_str() == "input_unavailable");
    assert(!m.active(14002));
    bool safe=false;
    auto allowed=[&safe]{return safe;};
    assert(!m.begin(17000,allowed));
    safe=true;
    assert(m.begin(17000,allowed));
    assert(m.start_capture(17200)==17000);
    assert(!m.may_play(5000,17500));
    assert(m.may_play(17000,17500));
    safe=false;
    assert(!m.may_play(17000,17501));
    assert(m.status(17501)["state"].as_str()=="cancelled");
    safe=true;
    assert(m.begin(22000,allowed));
    safe=false;
    assert(m.start_capture(22100)<0);
    assert(m.status(22100)["state"].as_str()=="cancelled");
    assert(m.begin(27000));
    m.input_failed();
    assert(m.status(27001)["state"].as_str()=="input_unavailable");
    assert(!m.active(27002));
    puts("ROOM_MEASUREMENT_OK");
}

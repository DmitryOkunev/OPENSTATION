#include "hw/pcm_duck_proxy.hpp"
#include "net/spotify_runtime_patch.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

int main() {
    using namespace openstation;

    // 1. Flag content parsing: plain, with live PID, with dead PID, false/empty.
    assert(!parse_duck_flag_content(""));
    assert(!parse_duck_flag_content("0\n"));
    assert(!parse_duck_flag_content("0 1234\n", [](int64_t) { return true; }));
    assert(parse_duck_flag_content("1\n"));
    assert(parse_duck_flag_content("1\n", [](int64_t) { return false; })); // legacy format without PID
    assert(parse_duck_flag_content("1 4321\n", [](int64_t pid) { return pid == 4321; }));
    assert(!parse_duck_flag_content("1 4321\n", [](int64_t) { return false; })); // dead daemon auto-unducks

    // 2. Idle passthrough must be bit-exact.
    PcmDuckFilter filter(44100, 2);
    std::vector<int16_t> idle_pcm = {10000, -10000, 25000, -25000, 0, 1234};
    std::vector<int16_t> orig = idle_pcm;
    filter.process_s16le(idle_pcm.data(), idle_pcm.size());
    assert(idle_pcm == orig);
    assert(std::fabs(filter.gain() - 1.0f) < 1e-5f);

    // 3. Ducking smoothly attenuates to ~0.16 (-16 dB) within ~150 ms without clipping or step jump.
    filter.set_ducked(true);
    std::vector<int16_t> chunk(4410 * 2, 20000); // 100 ms stereo @ 44.1 kHz
    filter.process_s16le(chunk.data(), chunk.size());
    assert(chunk[0] > 19000); // First sample ramps gently (no instant click!)
    assert(filter.gain() < 0.22f);
    std::fill(chunk.begin(), chunk.end(), static_cast<int16_t>(20000));
    filter.process_s16le(chunk.data(), chunk.size()); // +100 ms -> settled at 0.16
    assert(std::fabs(filter.gain() - PcmDuckFilter::kDuckGain) < 0.01f);
    assert(chunk.back() >= 3100 && chunk.back() <= 3300);

    // 4. Releasing duck smoothly returns to 1.0 within ~600 ms.
    filter.set_ducked(false);
    for (int i = 0; i < 8; ++i) {
        std::fill(chunk.begin(), chunk.end(), static_cast<int16_t>(20000));
        filter.process_s16le(chunk.data(), chunk.size());
    }
    assert(std::fabs(filter.gain() - 1.0f) < 0.01f);

    // 5. Spotify Connect runtime scripts wire audiosink_duck.sh -> openstationd --pcm-duck.
    const std::string duck_sh = spotify_receiver_audiosink_wrapper_script();
    const std::string ctl_sh = spotify_receiver_control_script();
    assert(duck_sh.find("--pcm-duck /data/local/openstation/assistant_duck") != std::string::npos);
    assert(duck_sh.find("/receivers/spotify/audiosink") != std::string::npos);
    assert(ctl_sh.find("audiosink_duck.sh") != std::string::npos);
    assert(ctl_sh.find("--device \"$sink_bin\"") != std::string::npos);

    std::puts("pcm_duck_proxy_test PASSED");
    return 0;
}

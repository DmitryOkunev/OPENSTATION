#include "config.hpp"
#include <cassert>

int main() {
    using namespace openstation;
    auto apply = [](DaemonConfig& c, const char* text) {
        json::Value v;
        assert(json::Parser::parse(text, v));
        c.from_json(v);
    };
    DaemonConfig c;
    // Stock installation migration and legacy broad audio save.
    apply(c, R"({"audio":{"captureMode":"stock_vqe"}})");
    assert(c.audio.native_vqe_enabled);
    apply(c, R"({"audio":{"captureMode":"aaudio","micSensitivity":85}})");
    assert(c.audio.capture_mode == "stock_vqe");
    assert(c.audio.mic_sensitivity == 85);
    DaemonConfig restored;
    restored.from_json(c.to_json());
    assert(restored.audio.native_vqe_enabled);
    assert(restored.audio.capture_mode == "stock_vqe");
    // Explicit modern UI changes still work in both directions.
    apply(c, R"({"audio":{"captureMode":"alsa_16ch","nativeVqeEnabled":false}})");
    assert(!c.audio.native_vqe_enabled && c.audio.capture_mode == "alsa_16ch");
    apply(c, R"({"audio":{"captureMode":"aaudio"}})");
    assert(c.audio.capture_mode == "aaudio");
    apply(c, R"({"audio":{"nativeVqeEnabled":true}})");
    assert(c.audio.capture_mode == "stock_vqe");
}

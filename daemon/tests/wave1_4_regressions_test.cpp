#include "utils/json_min.hpp"
#include "hw/render_alignment.hpp"
#include "zigbee/zigbee_protocol.hpp"
#include "net/external_media_session.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

static void test_json_double_precision_15g() {
    using openstation::json::Parser;
    using openstation::json::Value;

    // 13-digit epoch milliseconds MUST survive round-trip without 6-digit truncation!
    const double epoch_ms = 1766304123456.0;
    const std::string dumped = Value::make_num(epoch_ms).dump();
    Value parsed;
    assert(Parser::parse(dumped, parsed));
    assert(std::abs(parsed.as_double(0.0) - epoch_ms) < 1.0);

    // High-precision fractional double
    const double pi_like = 3.14159265358979;
    const std::string d2 = Value::make_num(pi_like).dump();
    Value p2;
    assert(Parser::parse(d2, p2));
    assert(std::abs(p2.as_double(0.0) - pi_like) < 1e-12);
}

static void test_spinel_raw_rx_standard_and_compact() {
    using namespace openstation::zigbee;

    // 1. Standard OpenThread Spinel format:
    //    hdr(1) + CMD_PROP_VALUE_IS(0x06) + PROP_STREAM_RAW(0x71) + le16(frame_len=5: 3B PSDU + 2B FCS)
    //    + int8 rssi + int8 noise + uint16 flags + struct{uint16 len=2, uint8 channel=15, uint8 lqi=231}
    const std::vector<uint8_t> std_frame = {
        0x80, 0x06, 0x71,
        0x05, 0x00,             // frame_len = 5 (3 bytes PSDU + 2 bytes FCS)
        0x61, 0x88, 0x01,       // PSDU
        0x00, 0x00,             // FCS
        static_cast<uint8_t>(-48), // rssi = -48 dBm
        static_cast<uint8_t>(-95), // noise = -95 dBm
        0x00, 0x00,             // flags
        0x02, 0x00,             // PHY struct len = 2
        15,                     // channel = 15 (11..26)
        231                     // lqi = 231
    };
    std::vector<uint8_t> psdu;
    int8_t rssi = 0;
    uint8_t lqi = 0;
    assert(parse_spinel_raw_rx(std_frame.data(), std_frame.size(), psdu, rssi, lqi));
    assert(psdu.size() == 3 && psdu[0] == 0x61 && psdu[1] == 0x88 && psdu[2] == 0x01);
    assert(rssi == -48);
    assert(lqi == 231);

    // 2. Legacy compact 4-byte metadata fallback: rssi, noise, flags(2), channel, lqi
    const std::vector<uint8_t> compact_frame = {
        0x80, 0x06, 0x71,
        0x05, 0x00,
        0x41, 0x88, 0x02,
        0x00, 0x00,
        static_cast<uint8_t>(-55),
        static_cast<uint8_t>(-92),
        0x00, 0x00,
        20,
        199
    };
    assert(parse_spinel_raw_rx(compact_frame.data(), compact_frame.size(), psdu, rssi, lqi));
    assert(psdu.size() == 3 && psdu[0] == 0x41);
    assert(rssi == -55);
    assert(lqi == 199);
}

static void test_render_alignment_arbitrary_chunk_sizes() {
    openstation::RenderAlignment ra;
    // Feed irregular non-multiple-of-3 / odd chunk sizes (1, 7, 13, 160, 321)
    const size_t chunks[] = {1, 7, 13, 29, 160, 321, 512, 17};
    std::vector<float> mic(600, 0.0f), ref(600, 0.0f);
    for (int iter = 0; iter < 40; ++iter) {
        const size_t n = chunks[iter % (sizeof(chunks) / sizeof(chunks[0]))];
        for (size_t i = 0; i < n; ++i) {
            const float s = 800.0f * std::sin(0.11f * static_cast<float>(iter * 100 + i));
            ref[i] = s;
            mic[i] = s * 0.5f;
        }
        ra.process(mic.data(), ref.data(), n);
    }
    assert(ra.delay_ms() >= 0 && ra.delay_ms() <= 350);
}

static void test_external_media_extrapolation_and_null_slots() {
    openstation::ExternalMediaSession s;
    s.active = true;
    s.playing = true;
    s.position_ms = 12000;
    s.speed = 1.0f;
    s.updated_uptime_ms = 50000;
    assert(openstation::extrapolate_external_media_position_ms(s, 55500) == 17500);

    // Paused freezes position
    s.playing = false;
    s.paused = true;
    assert(openstation::extrapolate_external_media_position_ms(s, 60000) == 12000);

    // MediaDescription with trailing "null" strips nulls cleanly
    std::string title, artist, album;
    openstation::detail::split_media_description("Bohemian Rhapsody, Queen, null", title, artist, album);
    assert(title == "Bohemian Rhapsody");
    assert(artist == "Queen");
    assert(album.empty());
}

int main() {
    test_json_double_precision_15g();
    test_spinel_raw_rx_standard_and_compact();
    test_render_alignment_arbitrary_chunk_sizes();
    test_external_media_extrapolation_and_null_slots();
    std::printf("PASS wave1_4_regressions_test\n");
    return 0;
}

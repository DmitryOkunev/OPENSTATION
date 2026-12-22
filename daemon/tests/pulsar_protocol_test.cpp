#include "pulsar_protocol.hpp"
#include <cstdlib>
#include <cstring>
#include <iostream>

namespace {
using namespace openstation::pulsar;

#define CHECK(condition) do { if (!(condition)) { \
    std::cerr << "Failed at line " << __LINE__ << ": " #condition << '\n'; \
    std::exit(1); } } while(false)

void wire_tests() {
    Claim parsed;
    Claim midi{"yandex-midi-aabbcc", "alisa", false, -234, 19};
    CHECK(encode(midi) == "pulsar-wake/1 yandex-midi-aabbcc alisa 0 -23.4");
    for (int v = -1000; v <= 0; ++v) {
        midi.level10 = v;
        midi.busy = (v % 2 != 0);
        CHECK(decode(encode(midi), 123, parsed));
        CHECK(parsed.name == midi.name && parsed.wake == midi.wake && parsed.at_ms == 123);
        CHECK(parsed.busy == midi.busy && parsed.level10 == v);
    }
    const std::string base = "pulsar-wake/1 midi alisa 0 ";
    for (const auto* suffix : {"", "1.1", "nan", "-inf", "-100.1", "-0x1", "0x1p0", "--8"})
        CHECK(!decode(base + suffix, 5, parsed));
    CHECK(!decode("pulsar-bt/1 midi alisa 0 -21.2", 0, parsed));
    CHECK(!decode("pulsar-wake/2 midi alisa 1 -21.2", 0, parsed));
    CHECK(!decode("pulsar-wake/1 midi alisa x -21.2", 0, parsed));
    CHECK(!decode("pulsar-wake/1 midi alisa 0 -20.0" + std::string(255, ' '), 0, parsed));
    CHECK(encode({"a b", "alisa", false, -201, 0}).empty());
    CHECK(encode({"max", "alice", false, 1, 0}).empty());
}

void election_tests() {
    const Claim me{"max", "alisa", false, -300, 1000};
    auto vote = [&](std::vector<Claim> peers) { return winner(me, peers).name; };
    CHECK(vote({}) == "max");
    CHECK(vote({{"max", "alisa", true, -1, 999}, {"midi", "yandex", true, -1, 960}}) == "max");
    CHECK(vote({{"midi", "alisa", false, -299, 980}}) == "midi");
    CHECK(vote({{"midi", "alisa", false, -301, 980}}) == "max");
    CHECK(vote({{"midi", "alisa", false, -300, 1000}}) == "midi");
    CHECK(vote({{"a", "alisa", false, -300, 1000}}) == "max");
    CHECK(vote({{"a", "alisa", true, -510, 1000}}) == "a");
    CHECK(vote({{"a", "alisa", true, -510, 499}}) == "max");
    CHECK(vote({{"a", "alisa", false, -510, 500}}) == "a");
    CHECK(vote({{"a", "alisa", false, -510, 750}}) == "max");
    CHECK(vote({{"a", "alisa", false, -510, 749}, {"b", "alisa", true, -5, 751},
                {"c", "alisa", false, -509, 501}}) == "c");
    CHECK(vote({{"a", "alisa", false, -290, 1250}}) == "a");
    CHECK(vote({{"a", "alisa", false, -290, 1251}}) == "max");
    CHECK(vote({{"a", "alisa", false, -510, 980}, {"a", "alisa", false, -510, 740}}) == "a");
    CHECK(vote({{"a", "alisa", false, -510, 740}, {"a", "alisa", false, -510, 981}}) == "max");
    CHECK(vote({{"a", "alisa", true, -10, 900}, {"a", "yandex", true, -10, 940}}) == "max");
    std::vector<Claim> peers{{"loud", "alisa", false, -150, 990}};
    for (int i = 0; i < 32; ++i) peers.push_back({std::to_string(i), "alisa", false, -320, 991});
    CHECK(vote(peers) == "max");
}

void meter_tests() {
    LevelMeter meter;
    std::array<std::int16_t, 512> frame{};
    CHECK(meter.level10() == -1000);
    frame.fill(-32768);
    meter.feed(frame.data(), 511);
    CHECK(meter.level10() == -1000);
    meter.feed(frame.data(), 1);
    CHECK(meter.level10() == -90);
    for (int i = 0; i < 7; ++i) meter.feed(frame.data(), 512);
    CHECK(meter.level10() == 0);
    frame.fill(0);
    for (int i = 0; i < 39; ++i) meter.feed(frame.data(), 512);
    CHECK(meter.level10() == 0);
    meter.feed(frame.data(), 512);
    CHECK(meter.level10() == -6);
    for (int i = 0; i < 7; ++i) meter.feed(frame.data(), 512);
    CHECK(meter.level10() == -1000);
    frame.fill(16384);
    for (int i = 0; i < 16; ++i) meter.feed(frame.data(), 256);
    CHECK(meter.level10() == -60);
    meter.feed(frame.data(), 17);
    meter.reset();
    CHECK(meter.level10() == -1000);
    meter.feed(frame.data(), 495);
    CHECK(meter.level10() == -1000);
}

// Optional stdin fixture: Morvex885/pulsar, satellite/crates/pulsar-lan/tests/golden/arbiter.txt.
// These vectors contain floats outside the wire's one-decimal resolution.
// Translate them to the integer API and canonicalise signed zero only.
std::string unhex(std::string hex) {
    std::string out;
    for (std::size_t n = 0; n + 1 < hex.size(); n += 2)
        out += static_cast<char>(std::strtoul(hex.substr(n, 2).c_str(), nullptr, 16));
    return out;
}

float from_bits(const std::string& hex) {
    const auto bits = static_cast<std::uint32_t>(std::strtoul(hex.c_str(), nullptr, 16));
    float result;
    static_assert(sizeof(result) == sizeof(bits));
    std::memcpy(&result, &bits, sizeof(result));
    return result;
}

void reference_tests() {
    std::size_t count = 0;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty() || line[0] == '#') continue;
        std::istringstream input(line);
        std::string type, hex, bits, name, wake, expected;
        bool busy = false;
        input >> type;
        if (type == "parse") {
            if (line.rfind("parse  ", 0) != 0) input >> hex;
            input >> name;
            Claim got;
            const bool valid = decode(unhex(hex), 1000, got) && got.name != "pulsar-self";
            if (valid != (name != "-")) std::cerr << "Fixture: " << line << '\n';
            CHECK(valid == (name != "-"));
            if (valid) {
                input >> wake >> busy >> bits;
                CHECK(got.name == name && got.wake == wake && got.busy == busy);
                CHECK(got.level10 == std::lround(10.0f * from_bits(bits)));
            }
        } else {
            if (type == "format") {
                input >> name >> wake >> busy >> bits >> hex;
                expected = unhex(hex);
            } else {
                CHECK(type == "level");
                input >> bits >> expected;
                name = "s"; wake = "w";
                expected = "pulsar-wake/1 s w 0 " + expected;
            }
            if (expected.size() >= 5 && expected.substr(expected.size()-5) == " -0.0")
                expected.erase(expected.size()-4, 1);
            // Reference formatter uses round-to-even on the f32 value.
            const int v = static_cast<int>(std::nearbyint(10.0 * from_bits(bits)));
            CHECK(encode({name, wake, busy, v, 0}) == expected);
        }
        ++count;
    }
    CHECK(count > 0);
    std::cout << "Pulsar fixture records passed: " << count << '\n';
}
}  // namespace

int main(int argc, char** argv) {
    wire_tests();
    election_tests();
    meter_tests();
    if (argc > 1 && std::string_view(argv[1]) == "--golden") reference_tests();
    std::cout << "Pulsar protocol tests passed\n";
}

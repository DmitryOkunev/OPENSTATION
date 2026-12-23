#pragma once

// Standalone C++17 implementation of the Pulsar Assist election protocol.
// Specification: https://github.com/Morvex885/pulsar/blob/main/docs/voice.md
// No networking, clock, device or platform dependencies.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace openstation::pulsar {

struct Claim {
    std::string name, wake;  // station ID and model ID (e.g. "alisa"), not a display label
    bool busy = false;
    int level10 = -1000;     // tenths of dBFS
    std::int64_t at_ms = 0;  // local monotonic time of receipt or detection, never transmitted
};

namespace detail {
inline bool token(std::string_view s) {
    return !s.empty() && s.find_first_of(" \t\r\n\v\f") == s.npos &&
           s.find('\0') == s.npos;
}

// Read only the leading decimal. Pulsar also accepts trailing text, including
// an incomplete exponent. The classic locale keeps the protocol independent
// of Android's UI language. Avoid floating-point from_chars on older NDKs.
inline bool read_level(std::string number, int& tenths) {
    const auto sign = number.find_first_not_of("+-");
    if (sign == number.npos || sign > 1 || number.compare(sign, 2, "0x") == 0 ||
        number.compare(sign, 2, "0X") == 0) return false;
    const auto exp = number.find_first_of("Ee");
    if (exp != number.npos) {
        auto n = exp + 1;
        if (n < number.size() && (number[n] == '-' || number[n] == '+')) ++n;
        if (n == number.size() || number[n] < '0' || number[n] > '9') number.resize(exp);
    }
    std::istringstream input(number);
    input.imbue(std::locale::classic());
    float value = 0;
    if (!(input >> value) || !(value >= -100.0f && value <= 0.0f)) return false;
    tenths = static_cast<int>(std::lround(value * 10.0f));
    return true;
}
}  // namespace detail

inline std::string encode(const Claim& c) {
    if (c.level10 < -1000 || c.level10 > 0 || c.name.size() > 127 ||
        c.wake.size() > 127 || !detail::token(c.name) || !detail::token(c.wake)) return {};
    const int magnitude = -c.level10;
    std::string result = "pulsar-wake/1 " + c.name + " " + c.wake + (c.busy ? " 1 " : " 0 ");
    if (magnitude) result += '-';
    result += std::to_string(magnitude / 10) + "." + std::to_string(magnitude % 10);
    if (result.size() > 127) return {};
    return result;
}

inline bool decode(std::string_view bytes, std::int64_t now_ms, Claim& out) {
    if (bytes.empty() || bytes.size() >= 255) return false;
    std::istringstream input{std::string(bytes.substr(0, bytes.find('\0')))};
    input.imbue(std::locale::classic());
    Claim c;
    std::string magic, level;
    if (!(input >> std::setw(15) >> magic >> std::setw(31) >> c.name >>
          std::setw(15) >> c.wake) || magic != "pulsar-wake/1") return false;

    // Signed integer means busy iff any digit is nonzero. No overflow even
    // when a malformed peer sends an arbitrarily long integer.
    input >> std::ws;
    if (input.peek() == '-' || input.peek() == '+') input.get();
    if (input.peek() < '0' || input.peek() > '9') return false;
    while (input.peek() >= '0' && input.peek() <= '9') {
        if (input.get() != '0') c.busy = true;
    }
    if (!(input >> level) || !detail::read_level(level, c.level10)) return false;
    c.at_ms = now_ms;
    out = std::move(c);
    return true;
}

// peers may contain the three transmitted copies of each claim. Preserve
// the first receipt time for retransmissions. A new claim replaces the last
// from that station even when its wake model has changed.
inline Claim winner(const Claim& self, const std::vector<Claim>& peers) {
    using U = std::uint64_t;
    const auto elapsed = [](const Claim& newer, const Claim& older) {
        return U(newer.at_ms) - U(older.at_ms);
    };
    std::vector<const Claim*> ordered;
    ordered.reserve(peers.size());
    for (const auto& p : peers) {
        if (p.name == self.name || p.level10 < -1000 || p.level10 > 0) continue;
        if (p.at_ms > self.at_ms && elapsed(p, self) > 250) continue;
        ordered.push_back(&p);
    }
    std::stable_sort(ordered.begin(), ordered.end(), [](const Claim* a, const Claim* b) {
        return a->at_ms < b->at_ms;
    });
    std::vector<const Claim*> recent;
    recent.reserve(32);
    for (const auto* p : ordered) {
        const auto it = std::find_if(recent.begin(), recent.end(),
                                     [p](const Claim* q) { return q->name == p->name; });
        if (it != recent.end()) {
            const Claim& prev = **it;
            if (elapsed(*p, prev) <= 240 && prev.wake == p->wake &&
                prev.busy == p->busy && prev.level10 == p->level10) continue;
            recent.erase(it);
        }
        if (recent.size() == 32) recent.erase(recent.begin());
        recent.push_back(p);
    }

    // Earlier peers may have already answered. Rank those peers separately
    // ahead of all concurrent ones, even if they heard a quieter wake word.
    const auto rank = [&](const Claim& p) {
        const bool early = p.at_ms < self.at_ms && elapsed(self, p) > 250;
        return std::make_tuple(early, p.busy, p.level10, std::string_view(p.name));
    };
    const Claim* best = &self;
    for (const auto* p : recent) {
        if (p->wake != self.wake || (p->at_ms < self.at_ms && elapsed(self, *p) > 500)) continue;
        if (rank(*p) > rank(*best)) best = p;
    }
    return *best;
}

// Feed continuous 16 kHz mono PCM after echo cancellation, before auto gain.
// Keep a partial 32 ms frame across calls. No allocation in the audio path.
class LevelMeter {
public:
    void feed(const std::int16_t* pcm, std::size_t count) {
        if (!pcm) return;
        for (std::size_t i = 0; i < count; ++i) {
            const std::int32_t s = pcm[i];
            energy_ += static_cast<std::uint64_t>(s * s);
            if (++samples_ == 512) {
                // Division by 512 * 32768^2 is exact in binary arithmetic.
                power_[next_] = static_cast<float>(energy_) * 0x1p-39f;
                next_ = (next_ + 1) % power_.size();
                energy_ = samples_ = 0;
            }
        }
    }

    int level10() const {
        auto top = power_;
        std::partial_sort(top.begin(), top.begin() + 8, top.end(), std::greater<float>{});
        float sum = 0;
        for (std::size_t i = 0; i < 8; ++i) sum += top[i];
        const float db = 10.0f * std::log10(sum * 0.125f + 1e-10f);
        return static_cast<int>(std::lround(10.0f * std::clamp(db, -100.0f, 0.0f)));
    }

    void reset() { *this = LevelMeter{}; }

private:
    std::array<float, 47> power_{};
    std::size_t next_ = 0, samples_ = 0;
    std::uint64_t energy_ = 0;
};

}  // namespace openstation::pulsar

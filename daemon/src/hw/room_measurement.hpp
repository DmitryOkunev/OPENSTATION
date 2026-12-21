#pragma once
#include "utils/json_min.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <mutex>
#include <utility>
#include <vector>

namespace openstation {
// 40 ms bins, integer cycles. Keep only the energy of the three known tones.
// Two repetitions distinguish a repeatable bass tail from speech or a door slam.
class RoomMeasurement {
public:
    static constexpr int rate = 16000, window = 640, windows = 100;
    using Bands = std::array<double, 3>;
    static constexpr Bands hz{100., 225., 1000.};
    static constexpr double tau = 6.283185307179586;
    static std::vector<int16_t> signal() {
        std::vector<int16_t> samples(70 * window, 0);
        for (int start : {10, 40}) {
            for (int n = 0; n < 15 * window; ++n) {
                const double ramp = std::min({1., n / 240., (15 * window - 1 - n) / 240.});
                double value = 0;
                for (auto f : hz) value += std::sin(tau * f * n / rate);
                samples[start * window + n] = static_cast<int16_t>(value * 900. * ramp);
            }
        }
        return samples;
    }

    // The usual AAudio input cancels our speaker in the vendor DSP. Reserve
    // the measurement before switching inputs, but do not count any samples
    // (or start the test tone) until a live, unprocessed input is ready.
    bool begin(int64_t now, std::function<bool()> output_allowed = {}, int capture_timeout_ms = 6500) {
        std::lock_guard<std::mutex> lk(mu_);
        if (active_locked(now) || (started_ >= 0 && now < started_ + 5000)) return false;
        if (output_allowed && !output_allowed()) return false;
        output_allowed_ = std::move(output_allowed);
        capture_timeout_ms_ = std::max(3000, capture_timeout_ms);
        running_ = true;
        started_ = now;
        capture_started_ = -1;
        count_ = 0;
        clipped_ = 0;
        weak_hz_ = 0;
        first_ = second_ = {};
        state_ = "measuring";
        for (int i = 0; i < 3; ++i) coeff_[i] = 2 * std::cos(tau * hz[i] / rate);
        return true;
    }

    bool active(int64_t now) {
        std::lock_guard<std::mutex> lk(mu_);
        return active_locked(now);
    }

    bool preparing(int64_t now) {
        std::lock_guard<std::mutex> lk(mu_);
        return active_locked(now) && capture_started_ < 0;
    }

    // Use the reservation timestamp to keep delayed playback from a previous
    // request out of the next one, even across a stream disconnect.
    int64_t start_capture(int64_t now) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!active_locked(now) || capture_started_ >= 0) return -1;
        capture_started_ = now;
        return started_;
    }

    bool may_play(int64_t session, int64_t now) {
        std::lock_guard<std::mutex> lk(mu_);
        return started_ == session && capture_started_ >= 0 && active_locked(now);
    }

    void input_failed() {
        std::lock_guard<std::mutex> lk(mu_);
        if (running_) finish("input_unavailable");
    }

    void cancel() {
        std::lock_guard<std::mutex> lk(mu_);
        if (running_) finish("cancelled");
    }

    void complete_external(const char* final_state = "analyzing") {
        std::lock_guard<std::mutex> lk(mu_);
        if (running_) finish(final_state ? final_state : "analyzing");
    }

    // True means keep these frames out of the voice and network paths.
    bool feed(const float* pcm, size_t frames, int64_t now) {
        std::lock_guard<std::mutex> lk(mu_);
        if (!running_) return false;
        if (!active_locked(now) || capture_started_ < 0) return true;
        for (size_t n = 0; n < frames; ++n) {
            if (!std::isfinite(pcm[n]) || std::abs(pcm[n]) >= 32000) ++clipped_;
            for (int b = 0; b < 3; ++b) {
                const double v = pcm[n] + coeff_[b] * first_[b] - second_[b];
                second_[b] = first_[b];
                first_[b] = v;
            }
            if (++count_ % window) continue;
            for (int b = 0; b < 3; ++b) {
                const double x = first_[b], y = second_[b];
                energy_[count_ / window - 1][b] = std::max(0., x*x + y*y - coeff_[b]*x*y) * 4 / (window*window);
            }
            first_ = second_ = {};
            if (count_ == windows * window) { analyze(); break; }
        }
        return true;
    }

    json::Value status(int64_t now) {
        std::lock_guard<std::mutex> lk(mu_);
        active_locked(now);
        auto out = json::Value::make_obj();
        out["state"] = json::Value::make_str(state_);
        if (running_) {
            out["progress"] = json::Value::make_int(count_ / window);
            out["preparing"] = json::Value::make_bool(capture_started_ < 0);
        }
        if (state_ == "weak" && weak_hz_) out["weakHz"] = json::Value::make_int(weak_hz_);
        if (state_ == "ready") {
            out["roomLowDb"] = json::Value::make_num(cut_[0]);
            out["roomMidDb"] = json::Value::make_num(cut_[1]);
        }
        return out;
    }

private:
    bool active_locked(int64_t now) {
        if (!running_) return false;
        if (output_allowed_ && !output_allowed_()) finish("cancelled");
        else if (capture_started_ < 0) {
            if (now - started_ >= 2000) finish("input_unavailable");
        } else if (now - capture_started_ >= capture_timeout_ms_) finish("timeout");
        return running_;
    }

    void finish(const char* state) {
        state_ = state;
        running_ = false;
        output_allowed_ = {};
        energy_ = {};
        first_ = second_ = {};
    }

    double mean(int b, int start, int len) const {
        double sum = 0;
        for (int i = start; i < start + len; ++i) sum += energy_[i][b];
        return sum / len;
    }
    void analyze() {
        if (clipped_ >= 4) return finish("clipping");
        // Align to the reference burst, allowing up to 1 s of device latency.
        int start = 10;
        double best = -1;
        for (int i = 8; i <= 35; ++i) {
            double score = mean(2,i,15) + mean(2,i+30,15);
            if (score > best) { best = score; start = i; }
        }
        double tails[2][3]{};
        for (int b = 0; b < 3; ++b) {
            const double noise = mean(b,0,7);
            const double a = mean(b,start+3,9), c = mean(b,start+33,9);
            // Goertzel energies are squared amplitudes. Clean, low-gain
            // microphones need not exceed 15 PCM units in every band, and
            // VOICE_RECOGNITION PDM capture + top-plate near-field coupling
            // attenuates 100 Hz relative to 225/1000 Hz at 10-35% volume.
            // Keep a 1.5-unit floor at 100 Hz (3-unit above), 15 dB SNR and
            // both independent repetitions.
            const double min_energy = (b == 0) ? 2.25 : 9.;
            if (std::min(a,c) < min_energy) {
                weak_hz_ = static_cast<int>(hz[b]);
                return finish("weak");
            }
            if (std::min(a,c) < 32*noise || std::max(a,c) > 2.5*std::min(a,c)) return finish("noisy");
            for (int k = 0; k < 2; ++k) {
                const int onset = start + 30*k;
                const double level = k ? c : a;
                if (mean(b,onset+24,4) > level * 0.08) return finish("noisy");
                const double residual = mean(b,onset+17,3);
                const double tail = residual > 3*noise ? residual - noise : 0.;
                tails[k][b] = 10*std::log10(std::max(0.0001, tail / level));
            }
            if (std::max(tails[0][b],tails[1][b]) > -24 &&
                std::abs(tails[0][b] - tails[1][b]) > 6) return finish("noisy");
        }
        for (int b = 0; b < 2; ++b) {
            const double tail = std::min(tails[0][b], tails[1][b]);
            const double reference = std::max({-24., tails[0][2]+4, tails[1][2]+4});
            // Only cut persistent peaks, never boost a room null.
            cut_[b] = -0.5 * std::round(std::clamp((tail-reference)*0.5, 0., 6.));
        }
        finish("ready");
    }

    std::mutex mu_;
    std::function<bool()> output_allowed_;
    bool running_ = false;
    int64_t started_ = -1, capture_started_ = -1;
    int capture_timeout_ms_ = 6500;
    int count_ = 0, clipped_ = 0, weak_hz_ = 0;
    std::string state_ = "idle";
    Bands first_{}, second_{}, coeff_{}, cut_{};
    std::array<Bands,windows> energy_{};
};
} // namespace openstation

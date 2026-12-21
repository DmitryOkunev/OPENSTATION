#include "hw/clarity_vx_f64.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <limits>
#include <vector>

using namespace openstation::dsp_f64;

static void test_expint_e1_accuracy() {
    // Abramowitz & Stegun Table 5.1 exact reference values
    struct Ref { double x; double e1; };
    const Ref refs[] = {
        {0.01, 4.037929576538113},
        {0.10, 1.822923958419391},
        {0.50, 0.559773594776161},
        {1.00, 0.219383934395520},
        {2.00, 0.048900510708061},
        {5.00, 0.001148295591275},
        {10.0, 4.156968929685324e-6},
    };
    for (const auto& r : refs) {
        const double got = expint_e1_f64(r.x);
        const double rel = std::abs(got - r.e1) / std::max(1e-12, std::abs(r.e1));
        assert(rel < 1e-11);
    }
    assert(std::isfinite(expint_e1_f64(1e-20)));
    assert(expint_e1_f64(800.0) == 0.0);
}

static void test_radix2_fft_f64_roundtrip_and_parseval() {
    constexpr size_t N = 512;
    Radix2FftF64 fft(N);
    std::vector<double> re(N), im(N, 0.0), orig(N);
    double time_energy = 0.0;
    for (size_t i = 0; i < N; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(N);
        re[i] = 0.7 * std::sin(2.0 * 3.14159265358979323846 * 7.0 * t) +
                0.3 * std::cos(2.0 * 3.14159265358979323846 * 31.0 * t);
        orig[i] = re[i];
        time_energy += re[i] * re[i];
    }
    fft.forward(re.data(), im.data());
    double freq_energy = 0.0;
    for (size_t k = 0; k < N; ++k) {
        freq_energy += (re[k] * re[k] + im[k] * im[k]) / static_cast<double>(N);
    }
    assert(std::abs(time_energy - freq_energy) < 1e-11);

    fft.inverse(re.data(), im.data());
    double max_err = 0.0;
    for (size_t i = 0; i < N; ++i) {
        max_err = std::max(max_err, std::abs(re[i] - orig[i]));
        max_err = std::max(max_err, std::abs(im[i]));
    }
    assert(max_err < 1e-13);
}

static double lcg_noise(uint64_t& s) {
    s = s * 6364136223846793005ULL + 1442695040888963407ULL;
    const double u1 = static_cast<double>((s >> 11) & 0x1FFFFFFFFFFFFFULL) / 9007199254740992.0;
    s = s * 6364136223846793005ULL + 1442695040888963407ULL;
    const double u2 = static_cast<double>((s >> 11) & 0x1FFFFFFFFFFFFFULL) / 9007199254740992.0;
    return (u1 + u2 - 1.0); // zero-mean triangular in [-1, 1]
}

static double rms(const std::vector<double>& v, size_t lo, size_t hi) {
    double e = 0.0;
    for (size_t i = lo; i < hi; ++i) e += v[i] * v[i];
    return std::sqrt(e / static_cast<double>(hi - lo));
}

static void test_clarity_noise_suppression_and_speech_preservation() {
    ClarityVxProF64 vx;
    ClarityVxConfig cfg;
    cfg.enabled = true;
    cfg.strength = 0.85;
    cfg.dereverb = 0.35;
    cfg.min_gain_db = -20.0;
    cfg.pitch_protect = 0.75;
    vx.configure(cfg);

    // 1.5s stationary noise -> 1.0s voiced harmonic speech + same noise -> 0.8s noise
    constexpr size_t fs = 16000;
    constexpr size_t n_noise1 = fs * 3 / 2;
    constexpr size_t n_speech = fs;
    constexpr size_t n_noise2 = fs * 4 / 5;
    const size_t total = n_noise1 + n_speech + n_noise2;

    std::vector<double> noisy(total, 0.0);
    std::vector<double> clean(total, 0.0);
    uint64_t rng = 0x123456789ABCDEF0ULL;
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    const double f0 = 165.0; // human vocal fundamental

    for (size_t i = 0; i < total; ++i) {
        const double n = 0.035 * lcg_noise(rng);
        double s = 0.0;
        if (i >= n_noise1 && i < n_noise1 + n_speech) {
            const double t = static_cast<double>(i - n_noise1) / static_cast<double>(fs);
            // Rich vowel harmonic stack (f0..8*f0)
            for (int h = 1; h <= 8; ++h) {
                s += (0.12 / std::sqrt(static_cast<double>(h))) * std::sin(kTwoPi * f0 * h * t);
            }
        }
        clean[i] = s;
        noisy[i] = s + n;
    }

    std::vector<double> out = noisy;
    vx.process_f64(out.data(), out.size());

    // Measure noise suppression in settled noise region (0.8s..1.4s)
    const double noise_in = rms(noisy, fs * 8 / 10, fs * 14 / 10);
    const double noise_out = rms(out, fs * 8 / 10, fs * 14 / 10);
    const double atten_db = 20.0 * std::log10(noise_in / std::max(noise_out, 1e-12));
    assert(atten_db > 10.0);

    // Measure speech preservation in active speech window (offset by OLA delay ~320 samples)
    const double speech_in = rms(clean, n_noise1 + 1600, n_noise1 + n_speech - 1600);
    const double speech_out = rms(out, n_noise1 + 1600, n_noise1 + n_speech - 1600);
    const double speech_ratio = speech_out / std::max(speech_in, 1e-12);
    assert(speech_ratio > 0.65 && speech_ratio < 1.25);

    // Measure post-speech noise floor recovery
    const double post_in = rms(noisy, n_noise1 + n_speech + 3200, total - 400);
    const double post_out = rms(out, n_noise1 + n_speech + 3200, total - 400);
    const double post_atten_db = 20.0 * std::log10(post_in / std::max(post_out, 1e-12));
    assert(post_atten_db > 8.0);

    // Telemetry populated
    const auto tele = vx.telemetry();
    assert(tele.frames_processed >= total / ClarityVxProF64::kHop);
    assert(std::isfinite(tele.last_spp_mean) && std::isfinite(tele.last_gain_db));
}

static void test_clarity_lrsv_dereverb_and_nan_safety() {
    // Compare dereverb=0.0 vs dereverb=0.9 on a direct burst + 150ms reverberant tail
    constexpr size_t fs = 16000;
    constexpr size_t total = fs * 2;
    std::vector<double> dry_reverb(total, 0.0);
    uint64_t rng = 0xCAFEBABE12345678ULL;
    constexpr double kTwoPi = 6.283185307179586476925286766559;

    // 0.5s quiet floor, 0.25s voiced burst, 0.4s exponential reverb tail
    for (size_t i = 0; i < total; ++i) {
        double v = 0.004 * lcg_noise(rng);
        if (i >= fs / 2 && i < fs * 3 / 4) {
            const double t = static_cast<double>(i) / static_cast<double>(fs);
            v += 0.22 * std::sin(kTwoPi * 320.0 * t) + 0.14 * std::sin(kTwoPi * 640.0 * t);
        } else if (i >= fs * 3 / 4 && i < fs * 5 / 4) {
            const double dt = static_cast<double>(i - fs * 3 / 4) / static_cast<double>(fs);
            const double env = std::exp(-dt / 0.14);
            v += 0.16 * env * lcg_noise(rng);
        }
        dry_reverb[i] = v;
    }

    ClarityVxProF64 vx_no_dr, vx_dr;
    ClarityVxConfig c0; c0.enabled = true; c0.strength = 0.75; c0.dereverb = 0.0;
    ClarityVxConfig c1 = c0; c1.dereverb = 0.90;
    vx_no_dr.configure(c0);
    vx_dr.configure(c1);

    auto out0 = dry_reverb;
    auto out1 = dry_reverb;
    vx_no_dr.process_f64(out0.data(), out0.size());
    vx_dr.process_f64(out1.data(), out1.size());

    const double tail0 = rms(out0, fs * 3 / 4 + 1280, fs * 3 / 4 + 4800);
    const double tail1 = rms(out1, fs * 3 / 4 + 1280, fs * 3 / 4 + 4800);
    assert(tail1 <= tail0 * 1.01); // dereverb must not inflate reverb tail, and typically attenuates it

    // NaN / Inf / bypass checks
    std::vector<float> bad(640, 0.0f);
    bad[17] = std::numeric_limits<float>::quiet_NaN();
    bad[99] = std::numeric_limits<float>::infinity();
    bad[211] = -std::numeric_limits<float>::infinity();
    bad[350] = 1e-35f; // denormal
    vx_dr.process_inplace(bad.data(), bad.size());
    for (float x : bad) {
        assert(std::isfinite(x));
        assert(x >= -32768.0f && x <= 32767.0f);
    }

    ClarityVxConfig off; off.enabled = false;
    vx_dr.configure(off);
    std::vector<double> passthrough = {0.125, -0.5, 0.75, -0.25};
    auto copy = passthrough;
    vx_dr.process_f64(copy.data(), copy.size());
    for (size_t i = 0; i < copy.size(); ++i) assert(copy[i] == passthrough[i]);
}

int main() {
    test_expint_e1_accuracy();
    test_radix2_fft_f64_roundtrip_and_parseval();
    test_clarity_noise_suppression_and_speech_preservation();
    test_clarity_lrsv_dereverb_and_nan_safety();
    std::printf("PASS clarity_vx_f64_test\n");
    return 0;
}

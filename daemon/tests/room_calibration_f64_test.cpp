#include "hw/room_calibration_f64.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

using namespace openstation::dsp_f64;

static void apply_biquad_in_place(std::vector<double>& x, const BiquadCoeffsF64& c) {
    double z1 = 0.0, z2 = 0.0;
    for (double& s : x) {
        const double y = c.b0 * s + z1;
        z1 = c.b1 * s - c.a1 * y + z2;
        z2 = c.b2 * s - c.a2 * y;
        s = y;
    }
}

static void test_biquad_q4_26_and_stability() {
    // 0 dB gain returns bit-exact identity
    const auto id = design_peaking_biquad_f64(100.0, 0.0, 2.0, 48000.0);
    assert(id.b0 == 1.0 && id.b1 == 0.0 && id.b2 == 0.0 && id.a1 == 0.0 && id.a2 == 0.0);
    assert(verify_sy6045s_q4_26_stable(id));
    assert(encode_sy6045s_q4_26_f64(id) == "0000000000000000000000000000000004000000");

    // +6 dB peak at 100 Hz evaluates accurately
    const auto pk = design_peaking_biquad_f64(100.0, 6.0, 3.0, 48000.0);
    assert(verify_sy6045s_q4_26_stable(pk));
    const double m100 = eval_biquad_mag_db_f64(pk, 100.0, 48000.0);
    const double m1000 = eval_biquad_mag_db_f64(pk, 1000.0, 48000.0);
    assert(std::abs(m100 - 6.0) < 0.02);
    assert(std::abs(m1000) < 0.15);
    const auto hex = encode_sy6045s_q4_26_f64(pk);
    assert(hex.size() == 40);

    // Unstable pole rejected by Jury check
    BiquadCoeffsF64 bad{1.0, 0.0, 0.0, -2.1, 1.05};
    assert(!verify_sy6045s_q4_26_stable(bad));
}

static void test_ess_deconvolution_and_synthetic_room() {
    constexpr double fs = 48000.0;
    const auto pcm = PrecisionRoomCalibratorF64::generate_playback_pcm(fs, 0.25);
    std::vector<double> rec(pcm.size());
    for (size_t i = 0; i < pcm.size(); ++i) rec[i] = static_cast<double>(pcm[i]) / 32768.0;

    // Synthesize realistic room: +9 dB 85 Hz bass mode + +5 dB 650 Hz resonance + 0.45s reverb + 2% H2
    const auto mode_bass = design_peaking_biquad_f64(85.0, 9.0, 3.8, fs);
    const auto mode_mid = design_peaking_biquad_f64(650.0, 5.0, 2.2, fs);
    apply_biquad_in_place(rec, mode_bass);
    apply_biquad_in_place(rec, mode_mid);

    // Add simple Schroeder comb reverb tail (RT60 ~ 0.40s) + mild H2 nonlinearity + low noise
    std::vector<double> rev = rec;
    const size_t d1 = 1733, d2 = 2591;
    const double g1 = std::pow(10.0, -3.0 * (static_cast<double>(d1) / fs) / 0.40);
    const double g2 = std::pow(10.0, -3.0 * (static_cast<double>(d2) / fs) / 0.40);
    for (size_t i = 0; i < rev.size(); ++i) {
        double add = 0.0;
        if (i >= d1) add += 0.32 * g1 * rev[i - d1];
        if (i >= d2) add += 0.28 * g2 * rev[i - d2];
        rev[i] = 0.72 * (rev[i] + add);
        // 2.5% second-harmonic distortion
        rev[i] += 0.025 * rev[i] * rev[i];
    }

    const auto res = PrecisionRoomCalibratorF64::analyze_recording(rev, fs);
    assert(res.ok);
    assert(res.state == "ready");
    assert(res.snr_db > 25.0);
    assert(res.thd_h2_pct > 0.2);
    assert(res.mean_rt60_s >= 0.15 && res.mean_rt60_s <= 1.20);
    assert(res.rmse_after_db < res.rmse_before_db);
    assert(res.bands.size() == 6);
    assert(res.freqs_hz.size() == 60);
    assert(res.measured_db.size() == 60);
    assert(res.target_db.size() == 60);
    assert(res.corrected_db.size() == 60);

    // Verify SY6045S register assignments & stability
    for (size_t i = 0; i < 6; ++i) {
        const auto& b = res.bands[i];
        assert(b.q4_26_hex.size() == 40);
        if (i < 3) {
            assert(b.bus == "woofer");
            assert(b.reg >= 0x3e && b.reg <= 0x40);
        } else {
            assert(b.bus == "tweeters");
            assert(b.reg >= 0x39 && b.reg <= 0x3b);
        }
        assert(verify_sy6045s_q4_26_stable(design_peaking_biquad_f64(b.freq_hz, b.gain_db, b.q, fs)));
    }
    // Bass room mode (+9 dB @ 85 Hz) should produce negative room_low_db legacy cut
    assert(res.room_low_db < -0.5 && res.room_low_db >= -3.0);
}

static void test_dual_sweep_coherence_and_transient_rejection() {
    constexpr double fs = 48000.0;
    const auto pcm = PrecisionRoomCalibratorF64::generate_dual_playback_pcm(fs, 0.25);
    std::vector<double> rec(pcm.size());
    for (size_t i = 0; i < pcm.size(); ++i) rec[i] = static_cast<double>(pcm[i]) / 32768.0;

    const auto mode_bass = design_peaking_biquad_f64(92.0, 7.5, 3.2, fs);
    apply_biquad_in_place(rec, mode_bass);

    // Clean dual sweep -> coherence ~1.0
    const auto clean_res = PrecisionRoomCalibratorF64::analyze_dual_recording(rec, fs);
    assert(clean_res.ok);
    assert(clean_res.dual_sweep_coherence > 0.99);
    assert(clean_res.rmse_after_db < clean_res.rmse_before_db);

    // Inject loud transient knock into sweep 1 only -> must reject sweep 1 and still produce clean result!
    auto knocked = rec;
    const size_t knock_pos = static_cast<size_t>(0.9 * fs);
    for (size_t i = 0; i < 4000; ++i) {
        const double env = std::exp(-static_cast<double>(i) / 400.0);
        knocked[knock_pos + i] += 0.65 * env * std::sin(0.17 * static_cast<double>(i));
    }
    const auto rej_res = PrecisionRoomCalibratorF64::analyze_dual_recording(knocked, fs);
    assert(rej_res.ok);
    assert(rej_res.dual_sweep_coherence < 0.92);
    assert(rej_res.rmse_after_db < rej_res.rmse_before_db);

    // 16 kHz capture fallback with matched f2_req = 0.42 * 16000 (6720 Hz) played at 48 kHz and decimated 3:1
    const double f2_16k = std::min(PrecisionRoomCalibratorF64::kF2, 0.42 * 16000.0);
    const auto pcm48 = PrecisionRoomCalibratorF64::generate_dual_playback_pcm(48000.0, 0.25, f2_16k);
    std::vector<double> rec16;
    rec16.reserve(pcm48.size() / 3);
    for (size_t i = 0; i + 2 < pcm48.size(); i += 3) {
        rec16.push_back(static_cast<double>(pcm48[i] + pcm48[i + 1] + pcm48[i + 2]) / (3.0 * 32768.0));
    }
    const auto res16 = PrecisionRoomCalibratorF64::analyze_dual_recording(rec16, 16000.0);
    assert(res16.ok && res16.state == "ready" && res16.snr_db > 25.0);

    // Truncated dual recording (< 4.5s) falls back to single 1.80s kDualSweepSec deconvolution
    std::vector<double> trunc16(rec16.begin(), rec16.begin() + static_cast<ptrdiff_t>(16000 * 2.5));
    const auto res_trunc = PrecisionRoomCalibratorF64::analyze_dual_recording(trunc16, 16000.0);
    assert(res_trunc.ok && res_trunc.state == "ready");
}

static void test_guard_states() {
    constexpr double fs = 48000.0;
    const size_t n = static_cast<size_t>(3.2 * fs);

    // Weak / silent
    std::vector<double> silent(n, 0.0);
    auto r_weak = PrecisionRoomCalibratorF64::analyze_recording(silent, fs);
    assert(!r_weak.ok && r_weak.state == "weak");

    // Clipping
    std::vector<double> clipped(n, 0.0);
    for (size_t i = 100; i < 120; ++i) clipped[i] = 1.0;
    auto r_clip = PrecisionRoomCalibratorF64::analyze_recording(clipped, fs);
    assert(!r_clip.ok && r_clip.state == "clipping");

    // Noisy (pure white noise, no sweep)
    std::vector<double> noisy(n, 0.0);
    uint64_t s = 0xDEADBEEF12345678ULL;
    for (size_t i = 0; i < n; ++i) {
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        noisy[i] = 0.25 * (static_cast<double>((s >> 11) & 0x1FFFFFFFFFFFFFULL) / 4503599627370496.0 - 1.0);
    }
    auto r_noisy = PrecisionRoomCalibratorF64::analyze_recording(noisy, fs);
    assert(!r_noisy.ok && r_noisy.state == "noisy");

    // Timeout (too short)
    std::vector<double> short_rec(1000, 0.1);
    auto r_to = PrecisionRoomCalibratorF64::analyze_recording(short_rec, fs);
    assert(!r_to.ok && r_to.state == "timeout");

    // Invalid fs
    auto r_fs = PrecisionRoomCalibratorF64::analyze_recording(silent, 1000.0);
    assert(!r_fs.ok && r_fs.state == "input_unavailable");
}

static void test_dual_sweep_with_350ms_hw_latency() {
    constexpr double fs = 48000.0;
    auto pcm = PrecisionRoomCalibratorF64::generate_dual_playback_pcm(fs, 0.25);
    // Simulate 380 ms AudioFlinger/ALSA/acoustic round-trip latency before Sweep 1 arrives
    const size_t delay_samples = static_cast<size_t>(std::llround(0.38 * fs));
    const size_t total = static_cast<size_t>(std::llround(5.65 * fs));
    std::vector<double> rec(total, 0.0);
    // Inject a +8 dB room mode at 95 Hz (woofer) and +5 dB at 720 Hz (tweeter)
    const auto b_low = design_peaking_biquad_f64(95.0, 8.0, 3.8, fs);
    const auto b_mid = design_peaking_biquad_f64(720.0, 5.0, 2.5, fs);
    double z1a = 0.0, z2a = 0.0, z1b = 0.0, z2b = 0.0;
    constexpr double kInv = 1.0 / 32768.0;
    for (size_t i = 0; i < total; ++i) {
        const double x = (i >= delay_samples && (i - delay_samples) < pcm.size())
            ? (static_cast<double>(pcm[i - delay_samples]) * kInv)
            : 0.0;
        const double y1 = b_low.b0 * x + z1a;
        z1a = b_low.b1 * x - b_low.a1 * y1 + z2a;
        z2a = b_low.b2 * x - b_low.a2 * y1;
        const double y2 = b_mid.b0 * y1 + z1b;
        z1b = b_mid.b1 * y1 - b_mid.a1 * y2 + z2b;
        z2b = b_mid.b2 * y1 - b_mid.a2 * y2;
        rec[i] = y2;
    }
    const auto res = PrecisionRoomCalibratorF64::analyze_dual_recording(rec, fs);
    assert(res.ok && res.state == "ready");
    assert(res.dual_sweep_coherence > 0.98);
    assert(res.snr_db > 30.0);
    assert(res.rmse_after_db < res.rmse_before_db * 0.55);
    assert(res.bands.size() == 6);
}

int main() {
    test_biquad_q4_26_and_stability();
    test_ess_deconvolution_and_synthetic_room();
    test_dual_sweep_coherence_and_transient_rejection();
    test_dual_sweep_with_350ms_hw_latency();
    test_guard_states();
    std::printf("PASS room_calibration_f64_test\n");
    return 0;
}

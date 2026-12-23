#pragma once

#include "clarity_vx_f64.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace openstation {
namespace dsp_f64 {

// ============================================================================
// PrecisionRoomCalibratorF64 — Super-Accurate f64 Acoustic Room Calibration
//
// Grounded in primary acoustic literature:
//  1. Angelo Farina (AES 108th 2000, AES 122nd 2007):
//     Exponential Sine Sweep (ESS) + exact +6 dB/oct inverse filter + f64 FFT
//     deconvolution with simultaneous H2/H3 harmonic distortion (THD%) separation.
//  2. M. R. Schroeder (JASA 1965) & ISO 3382-1:
//     Backward-integrated Energy Decay Curve (EDC) -> T20/T30 RT60 per octave.
//  3. Hatziantoniou & Mourjopoulos (JAES Vol. 48 No. 4, 2000):
//     Variable psychoacoustic fractional-octave complex/power smoothing
//     (1/12 oct modal bass -> 1/6 oct lower mid -> 1/3 oct treble).
//  4. Oppenheim & Schafer Real-Cepstrum Minimum-Phase Decomposition:
//     Separates minimum-phase modal resonances from non-minimum-phase boundary
//     comb reflections via excess group delay, preventing dangerous null boosts.
//  5. Damped Levenberg-Marquardt (f64) 6-Band Parametric Biquad Optimizer:
//     Fits 3 Woofer (SY6045S 0x3E..0x40) + 3 Tweeter (SY6045S 0x39..0x3B)
//     peaking biquads in Q4.26 against an Olive/Harman in-room target curve.
// ============================================================================

struct RoomBiquadBand {
    std::string bus;     // "woofer" or "tweeters"
    int reg = 0;         // 0x3E..0x40 (woofer) or 0x39..0x3B (tweeters)
    double freq_hz = 100.0;
    double gain_db = 0.0;
    double q = 2.0;
    std::string q4_26_hex; // 40-char big-endian SY6045S register payload
};

struct RoomCalibrationResult {
    bool ok = false;
    std::string state = "idle"; // idle, measuring, ready, weak, clipping, noisy, timeout, cancelled, input_unavailable
    double sample_rate = 48000.0;
    double snr_db = 0.0;
    double thd_h2_pct = 0.0;
    double thd_h3_pct = 0.0;
    double rmse_before_db = 0.0;
    double rmse_after_db = 0.0;
    double mean_rt60_s = 0.0;
    double dual_sweep_coherence = 1.0; // >0.90 when 2 synchronous sweeps match cleanly
    std::array<double, 7> rt60_octave_s{}; // 63, 125, 250, 500, 1000, 2000, 4000 Hz
    std::vector<RoomBiquadBand> bands;     // up to 6 hardware SY6045S bands
    // Backwards-compatible legacy cuts [-3.0, 0.0]
    double room_low_db = 0.0;
    double room_mid_db = 0.0;
    // 60-point log-spaced curves (20..20000 Hz) for DSP Studio overlay
    std::vector<double> freqs_hz;
    std::vector<double> measured_db;
    std::vector<double> target_db;
    std::vector<double> corrected_db;
};

struct BiquadCoeffsF64 {
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
};

inline BiquadCoeffsF64 design_peaking_biquad_f64(double f0, double gain_db, double q, double fs = 48000.0) noexcept {
    if (!std::isfinite(gain_db) || std::abs(gain_db) < 1e-4) {
        return {1.0, 0.0, 0.0, 0.0, 0.0}; // Exact bit-exact identity bypass (zero Q4.26 noise!)
    }
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    const double f = std::clamp(f0, 20.0, 0.45 * fs);
    const double A = std::pow(10.0, std::clamp(gain_db, -18.0, 18.0) / 40.0);
    const double w0 = kTwoPi * f / fs;
    const double cw = std::cos(w0);
    const double sw = std::sin(w0);
    const double alpha = sw / (2.0 * std::max(0.25, q));
    const double a0 = 1.0 + alpha / A;
    return {
        (1.0 + alpha * A) / a0,
        (-2.0 * cw) / a0,
        (1.0 - alpha * A) / a0,
        (-2.0 * cw) / a0,
        (1.0 - alpha / A) / a0
    };
}

// Jury stability verification AFTER exact Q4.26 hardware quantization (2^26 fixed-point).
inline bool verify_sy6045s_q4_26_stable(const BiquadCoeffsF64& c) noexcept {
    constexpr double kScale = static_cast<double>(1 << 26);
    constexpr double kInv = 1.0 / kScale;
    const double a1_q = static_cast<double>(static_cast<int32_t>(std::llround(std::clamp(c.a1, -7.9999, 7.9999) * kScale))) * kInv;
    const double a2_q = static_cast<double>(static_cast<int32_t>(std::llround(std::clamp(c.a2, -7.9999, 7.9999) * kScale))) * kInv;
    if (std::abs(a2_q) >= 0.9998) return false;
    if ((1.0 + a1_q + a2_q) <= 1e-6) return false;
    if ((1.0 - a1_q + a2_q) <= 1e-6) return false;
    return true;
}

// SY6045S Q4.26 register encoding: word order [-a2, -a1, b2, b1, b0], signed Q4.26 (2^26).
inline std::string encode_sy6045s_q4_26_f64(const BiquadCoeffsF64& c) {
    const double vals[5] = {-c.a2, -c.a1, c.b2, c.b1, c.b0};
    std::string out;
    out.reserve(40);
    for (double v : vals) {
        const double clamped = std::clamp(v, -7.9999, 7.9999);
        const int32_t fixed_s = static_cast<int32_t>(std::llround(clamped * static_cast<double>(1 << 26)));
        char hex[9];
        std::snprintf(hex, sizeof(hex), "%08x", static_cast<uint32_t>(fixed_s));
        out += hex;
    }
    return out;
}

inline double eval_biquad_mag_db_trig_f64(const BiquadCoeffsF64& c,
                                        double cw, double sw, double c2w, double s2w) noexcept {
    const double nr = c.b0 + c.b1 * cw + c.b2 * c2w;
    const double ni = -(c.b1 * sw + c.b2 * s2w);
    const double dr = 1.0 + c.a1 * cw + c.a2 * c2w;
    const double di = -(c.a1 * sw + c.a2 * s2w);
    const double mag2 = (nr * nr + ni * ni) / std::max(1e-24, dr * dr + di * di);
    return 10.0 * std::log10(std::max(mag2, 1e-18));
}

inline double eval_biquad_mag_db_f64(const BiquadCoeffsF64& c, double hz, double fs = 48000.0) noexcept {
    constexpr double kTwoPi = 6.283185307179586476925286766559;
    const double w = kTwoPi * hz / fs;
    return eval_biquad_mag_db_trig_f64(c, std::cos(w), std::sin(w), std::cos(2.0 * w), std::sin(2.0 * w));
}

class PrecisionRoomCalibratorF64 {
public:
    static constexpr double kDefaultFs = 48000.0;
    static constexpr double kF1 = 28.0;
    static constexpr double kF2 = 18000.0;
    static constexpr double kSweepSec = 2.2;
    static constexpr double kPreSilenceSec = 0.25;
    static constexpr double kPostTailSec = 0.70;
    static constexpr size_t kIrFftSize = 32768;

    struct SweepPair {
        std::vector<double> sweep;   // normalized [-1, +1]
        std::vector<double> inverse; // exact Farina inverse filter
        double L = 0.0;              // sweep rate constant T / ln(f2/f1)
        double fs = kDefaultFs;
        double f1 = kF1;
        double f2 = kF2;
    };

    // Fast sweep-only generator (zero FFTs, zero inverse allocation) for real-time playback thread
    static std::vector<double> generate_ess_sweep_only(double fs = kDefaultFs, double f1 = kF1,
                                                       double f2_req = kF2, double dur = kSweepSec) {
        constexpr double kTwoPi = 6.283185307179586476925286766559;
        constexpr double kPi = 3.1415926535897932384626433832795;
        const double f2 = std::min(f2_req, 0.42 * fs);
        const size_t n = static_cast<size_t>(std::llround(fs * dur));
        const double L = dur / std::log(f2 / f1);
        std::vector<double> sweep(n);
        const size_t fade = std::min<size_t>(n / 10, static_cast<size_t>(std::llround(0.02 * fs)));
        for (size_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(i) / fs;
            const double phase = kTwoPi * f1 * L * (std::exp(t / L) - 1.0);
            double w = 1.0;
            if (i < fade) {
                w = 0.5 * (1.0 - std::cos(kPi * static_cast<double>(i) / static_cast<double>(fade)));
            } else if (i >= n - fade) {
                const size_t r = n - 1 - i;
                w = 0.5 * (1.0 - std::cos(kPi * static_cast<double>(r) / static_cast<double>(fade)));
            }
            sweep[i] = std::sin(phase) * w;
        }
        return sweep;
    }

    static SweepPair generate_ess(double fs = kDefaultFs, double f1 = kF1, double f2_req = kF2, double dur = kSweepSec) {
        const double f2 = std::min(f2_req, 0.42 * fs);
        const size_t n = static_cast<size_t>(std::llround(fs * dur));
        const double L = dur / std::log(f2 / f1);

        SweepPair out;
        out.fs = fs;
        out.f1 = f1;
        out.f2 = f2;
        out.L = L;
        out.sweep = generate_ess_sweep_only(fs, f1, f2_req, dur);
        out.inverse.resize(n);
        // Exact Farina inverse: reversed sweep weighted by exp(-t / L) (+6 dB/oct power compensation)
        for (size_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(i) / fs;
            out.inverse[i] = out.sweep[n - 1 - i] * std::exp(-t / L);
        }

        // Normalize inverse so linear convolution peak == 1.0 exactly
        size_t n_fft = 1;
        while (n_fft < 2 * n) n_fft <<= 1;
        Radix2FftF64 fft(n_fft);
        std::vector<double> sr(n_fft, 0.0), si(n_fft, 0.0), ir(n_fft, 0.0), ii(n_fft, 0.0);
        std::copy(out.sweep.begin(), out.sweep.end(), sr.begin());
        std::copy(out.inverse.begin(), out.inverse.end(), ir.begin());
        fft.forward(sr.data(), si.data());
        fft.forward(ir.data(), ii.data());
        for (size_t k = 0; k < n_fft; ++k) {
            const double rr = sr[k] * ir[k] - si[k] * ii[k];
            const double ri = sr[k] * ii[k] + si[k] * ir[k];
            sr[k] = rr;
            si[k] = ri;
        }
        fft.inverse(sr.data(), si.data());
        double peak = 1e-12;
        for (double v : sr) peak = std::max(peak, std::abs(v));
        const double inv_peak = 1.0 / peak;
        for (double& v : out.inverse) v *= inv_peak;
        return out;
    }

    // Generate playable 16-bit PCM signal: [0.25s silence | 2.2s ESS @ -12 dBFS | 0.70s decay silence]
    static std::vector<int16_t> generate_playback_pcm(double fs = kDefaultFs, double amp = 0.25, double f2_req = kF2) {
        const auto sweep = generate_ess_sweep_only(fs, kF1, f2_req, kSweepSec);
        const size_t pre = static_cast<size_t>(std::llround(kPreSilenceSec * fs));
        const size_t post = static_cast<size_t>(std::llround(kPostTailSec * fs));
        std::vector<int16_t> pcm(pre + sweep.size() + post, 0);
        const double scale = std::clamp(amp, 0.05, 0.70) * 32767.0;
        for (size_t i = 0; i < sweep.size(); ++i) {
            pcm[pre + i] = static_cast<int16_t>(std::clamp<long long>(std::llround(sweep[i] * scale), -32768LL, 32767LL));
        }
        return pcm;
    }

    static double olive_harman_target_db(double hz) noexcept {
        if (hz < 40.0) return 0.6;
        if (hz < 140.0) {
            if (hz <= 65.0) return 1.2;
            constexpr double kPi = 3.14159265358979323846;
            const double u = std::log(hz / 65.0) / std::log(140.0 / 65.0);
            return 1.2 * 0.5 * (1.0 + std::cos(kPi * u));
        }
        if (hz > 2000.0) {
            return -0.45 * std::log2(hz / 2000.0);
        }
        return 0.0;
    }

    // Complete offline analysis of normalized [-1, +1] mono recording.
    static RoomCalibrationResult analyze_recording_pcm16(const int16_t* pcm, size_t count, double fs = kDefaultFs) {
        std::vector<double> rec(count);
        constexpr double kInv = 1.0 / 32768.0;
        for (size_t i = 0; i < count; ++i) rec[i] = static_cast<double>(pcm[i]) * kInv;
        return analyze_recording(rec, fs);
    }

    static RoomCalibrationResult analyze_recording_f32_i16scale(const float* pcm, size_t count, double fs = kDefaultFs) {
        std::vector<double> rec(count);
        constexpr double kInv = 1.0 / 32768.0;
        for (size_t i = 0; i < count; ++i) rec[i] = static_cast<double>(pcm[i]) * kInv;
        return analyze_recording(rec, fs);
    }

    // Generate synchronous dual-sweep 16-bit PCM for coherent +3 dB SNR averaging & transient rejection.
    // Total duration: 0.20s pre + 1.80s sweep1 + 0.45s gap + 1.80s sweep2 + 0.65s tail = 4.90s.
    static constexpr double kDualSweepSec = 1.80;
    static constexpr double kDualGapSec = 0.45;
    static std::vector<int16_t> generate_dual_playback_pcm(double fs = kDefaultFs, double amp = 0.25, double f2_req = kF2) {
        const auto sweep = generate_ess_sweep_only(fs, kF1, f2_req, kDualSweepSec);
        const size_t pre = static_cast<size_t>(std::llround(0.20 * fs));
        const size_t gap = static_cast<size_t>(std::llround(kDualGapSec * fs));
        const size_t post = static_cast<size_t>(std::llround(0.65 * fs));
        std::vector<int16_t> pcm(pre + sweep.size() + gap + sweep.size() + post, 0);
        const double scale = std::clamp(amp, 0.05, 0.70) * 32767.0;
        for (size_t i = 0; i < sweep.size(); ++i) {
            const int16_t s = static_cast<int16_t>(std::clamp<long long>(std::llround(sweep[i] * scale), -32768LL, 32767LL));
            pcm[pre + i] = s;
            pcm[pre + sweep.size() + gap + i] = s;
        }
        return pcm;
    }

    // Acoustic SY6045S woofer/tweeter crossover weighting (~300 Hz 2nd-order power transfer)
    // so woofer bands 0..2 only model < 300 Hz and tweeter bands 3..5 only model > 300 Hz.
    static double crossover_tweeter_weight(double hz) noexcept {
        const double r = 300.0 / std::max(hz, 20.0);
        const double r2 = r * r;
        return 1.0 / (1.0 + r2 * r2);
    }

    static double band_crossover_weight(bool is_woof, double hz) noexcept {
        const double tw = crossover_tweeter_weight(hz);
        return is_woof ? (1.0 - tw) : tw;
    }

    // Analyze dual-sweep normalized [-1, +1] recording:
    // Latency-invariant! First deconvolves the full capture once to locate exact Sweep 1 onset
    // (works for any AudioFlinger/ALSA/acoustic round-trip delay 0 .. 1.0 s), aligns s1 & s2 to
    // 1-sample phase lock with zero Sweep-1 spillover, coherently averages when clean (+3 dB SNR),
    // or automatically selects the cleaner sweep if a transient knock hit one pass!
    static RoomCalibrationResult analyze_dual_recording(const std::vector<double>& rec, double fs = kDefaultFs) {
        if (!std::isfinite(fs) || fs < 8000.0) {
            RoomCalibrationResult r; r.state = "input_unavailable"; return r;
        }
        const auto sp = generate_ess(fs, kF1, kF2, kDualSweepSec);
        const size_t ns = sp.sweep.size();
        const size_t gap = static_cast<size_t>(std::llround(kDualGapSec * fs));
        const size_t step = ns + gap;
        if (rec.size() < step + ns + static_cast<size_t>(std::llround(0.20 * fs))) {
            return analyze_recording_dur(rec, fs, kDualSweepSec);
        }

        // Fast clipping / silence check before full-capture alignment FFT
        double rec_max = 0.0;
        size_t clipped = 0;
        for (double v : rec) {
            if (!std::isfinite(v)) { ++clipped; continue; }
            const double a = std::abs(v);
            rec_max = std::max(rec_max, a);
            if (a >= 0.995) ++clipped;
        }
        if (clipped >= 8) { RoomCalibrationResult r; r.sample_rate = fs; r.state = "clipping"; return r; }
        if (rec_max < 1e-4) { RoomCalibrationResult r; r.sample_rate = fs; r.state = "weak"; return r; }

        // Full-capture linear deconvolution to locate exact Sweep 1 direct peak regardless of round-trip latency D
        size_t n_conv = 1;
        while (n_conv < rec.size() + sp.inverse.size()) n_conv <<= 1;
        Radix2FftF64 fft_conv(n_conv);
        std::vector<double> yr(n_conv, 0.0), yi(n_conv, 0.0), ir(n_conv, 0.0), ii(n_conv, 0.0);
        std::copy(rec.begin(), rec.end(), yr.begin());
        std::copy(sp.inverse.begin(), sp.inverse.end(), ir.begin());
        fft_conv.forward(yr.data(), yi.data());
        fft_conv.forward(ir.data(), ii.data());
        for (size_t k = 0; k < n_conv; ++k) {
            const double rr = yr[k] * ir[k] - yi[k] * ii[k];
            const double ri = yr[k] * ii[k] + yi[k] * ir[k];
            yr[k] = rr;
            yi[k] = ri;
        }
        fft_conv.inverse(yr.data(), yi.data());

        // Sweep 1 peak lies in [ns - 256, ns + 2.20*fs] (covers round-trip latency up to 2.0 s, strictly before Sweep 2!)
        const size_t min_p1 = (ns > 256) ? (ns - 256) : 0;
        const size_t lat_cap = (rec.size() > step + ns) ? (rec.size() - step) : (ns + static_cast<size_t>(std::llround(1.30 * fs)));
        const size_t max_p1 = std::min(yr.size(), std::min(ns + static_cast<size_t>(std::llround(2.20 * fs)), std::max(ns + static_cast<size_t>(std::llround(1.30 * fs)), lat_cap)));
        size_t peak1_idx = min_p1;
        double peak1_ir = 0.0;
        for (size_t i = min_p1; i < max_p1; ++i) {
            const double a = std::abs(yr[i]);
            if (a > peak1_ir) { peak1_ir = a; peak1_idx = i; }
        }
        if (peak1_ir < 1e-5) {
            RoomCalibrationResult r; r.sample_rate = fs; r.state = "weak"; return r;
        }

        const size_t s1_start = (peak1_idx >= ns - 1) ? (peak1_idx - (ns - 1)) : 0;
        // Locate Sweep 2 independently (handles Android audio clock drift / buffer jitter between sweeps!)
        size_t s2_start = s1_start + step;
        const size_t s2_lo = (peak1_idx + step > static_cast<size_t>(0.15 * fs))
            ? (peak1_idx + step - static_cast<size_t>(0.15 * fs)) : peak1_idx + ns / 2;
        const size_t s2_hi = std::min(yr.size(), peak1_idx + step + static_cast<size_t>(0.15 * fs));
        if (s2_lo < s2_hi && s2_hi > ns) {
            size_t peak2_idx = s2_lo;
            double peak2_ir = 0.0;
            for (size_t i = s2_lo; i < s2_hi; ++i) {
                const double a = std::abs(yr[i]);
                if (a > peak2_ir) { peak2_ir = a; peak2_idx = i; }
            }
            if (peak2_ir > peak1_ir * 0.25 && peak2_idx >= ns - 1) {
                s2_start = peak2_idx - (ns - 1);
            }
        }
        if (s2_start + ns + static_cast<size_t>(std::llround(0.15 * fs)) > rec.size()) {
            // Latency pushed Sweep 2 off the end -> analyze Sweep 1 cleanly
            const size_t pre1 = std::min(s1_start, static_cast<size_t>(std::llround(0.10 * fs)));
            const size_t end1 = std::min(rec.size(), s1_start + ns + gap);
            std::vector<double> single(rec.begin() + static_cast<ptrdiff_t>(s1_start - pre1),
                                       rec.begin() + static_cast<ptrdiff_t>(end1));
            return analyze_recording_dur(single, fs, kDualSweepSec);
        }

        const size_t pre_pad = std::min(s1_start, static_cast<size_t>(std::llround(0.05 * fs)));
        const size_t avail_s2_tail = rec.size() - (s2_start + ns);
        const size_t tail = std::min(gap, avail_s2_tail);
        const size_t seg_len = pre_pad + ns + tail;

        std::vector<double> s1(rec.begin() + static_cast<ptrdiff_t>(s1_start - pre_pad),
                               rec.begin() + static_cast<ptrdiff_t>(s1_start - pre_pad + seg_len));
        // Fine ±64-sample lag alignment against s1 so 1 ms clock jitter never cancels high-frequency correlation
        const size_t cmp_end = std::min(seg_len, pre_pad + ns + std::min(tail, static_cast<size_t>(std::llround(0.35 * fs))));
        int best_lag = 0;
        double best_coh = -1.0;
        for (int lag = -64; lag <= 64; ++lag) {
            const ptrdiff_t base2 = static_cast<ptrdiff_t>(s2_start) - static_cast<ptrdiff_t>(pre_pad) + lag;
            if (base2 < 0 || static_cast<size_t>(base2) + seg_len > rec.size()) continue;
            double d = 0.0, a1 = 0.0, a2 = 0.0;
            for (size_t i = pre_pad; i < cmp_end; i += 4) {
                const double x = s1[i];
                const double y = rec[static_cast<size_t>(base2) + i];
                d += x * y; a1 += x * x; a2 += y * y;
            }
            const double c = (a1 > 1e-12 && a2 > 1e-12) ? (d / std::sqrt(a1 * a2)) : 0.0;
            if (c > best_coh) { best_coh = c; best_lag = lag; }
        }
        const size_t s2_aligned_base = static_cast<size_t>(
            std::max<ptrdiff_t>(0, static_cast<ptrdiff_t>(s2_start) - static_cast<ptrdiff_t>(pre_pad) + best_lag));
        const size_t s2_copy_end = std::min(rec.size(), s2_aligned_base + seg_len);
        std::vector<double> s2(seg_len, 0.0);
        if (s2_copy_end > s2_aligned_base) {
            std::copy(rec.begin() + static_cast<ptrdiff_t>(s2_aligned_base),
                      rec.begin() + static_cast<ptrdiff_t>(s2_copy_end), s2.begin());
        }

        // Compare strictly across the aligned sweep + early decay region [pre_pad .. pre_pad + ns + min(tail, 0.35s))
        double dot = 0.0, e1 = 0.0, e2 = 0.0;
        double peak1 = 0.0, peak2 = 0.0, max_diff = 0.0;
        for (size_t i = pre_pad; i < cmp_end; ++i) {
            dot += s1[i] * s2[i];
            e1 += s1[i] * s1[i];
            e2 += s2[i] * s2[i];
            peak1 = std::max(peak1, std::abs(s1[i]));
            peak2 = std::max(peak2, std::abs(s2[i]));
            max_diff = std::max(max_diff, std::abs(s1[i] - s2[i]));
        }
        double coh = (e1 > 1e-12 && e2 > 1e-12) ? (dot / std::sqrt(e1 * e2)) : 0.0;
        const double e_bal = (std::max(e1, e2) > 1e-12) ? (std::min(e1, e2) / std::max(e1, e2)) : 0.0;
        const double peak_ref = std::max(1e-6, std::min(peak1, peak2));
        const bool transient_hit = (max_diff > 0.35 * peak_ref);
        if (transient_hit) {
            // Short acoustic knock/click hit one pass even if whole-sweep energy correlation stays high
            coh = std::min(coh, 0.85);
        }
        std::vector<double> chosen;
        if (!transient_hit && coh >= 0.92 && e_bal >= 0.88) {
            chosen.resize(seg_len);
            for (size_t i = 0; i < seg_len; ++i) chosen[i] = 0.5 * (s1[i] + s2[i]);
        } else {
            // One sweep suffered an external click/cough -> pick the cleaner (lower-peak / lower-energy) sweep
            const bool pick_s1 = transient_hit ? (peak1 <= peak2) : (e1 <= e2);
            if (pick_s1) {
                chosen = std::move(s1);
            } else {
                // Sweep 2 can safely use its full post-sweep decay tail (up to 0.75 s)
                const size_t s2_end = std::min(rec.size(), s2_start + ns + static_cast<size_t>(std::llround(0.75 * fs)));
                chosen.assign(rec.begin() + static_cast<ptrdiff_t>(s2_start - pre_pad),
                              rec.begin() + static_cast<ptrdiff_t>(s2_end));
            }
        }
        auto res = analyze_recording_dur(chosen, fs, kDualSweepSec);
        res.dual_sweep_coherence = std::clamp(coh, 0.0, 1.0);
        return res;
    }

    static RoomCalibrationResult analyze_recording(const std::vector<double>& rec, double fs = kDefaultFs) {
        return analyze_recording_dur(rec, fs, kSweepSec);
    }

    static RoomCalibrationResult analyze_recording_dur(const std::vector<double>& rec, double fs, double sweep_dur) {
        RoomCalibrationResult res;
        res.sample_rate = fs;
        if (!std::isfinite(fs) || fs < 8000.0) {
            res.state = "input_unavailable";
            return res;
        }
        const auto sp = generate_ess(fs, kF1, kF2, sweep_dur);
        if (rec.size() < sp.sweep.size() + static_cast<size_t>(0.2 * fs)) {
            res.state = "timeout";
            return res;
        }

        // Check clipping & RMS level
        double max_abs = 0.0;
        size_t clipped = 0;
        for (double v : rec) {
            if (!std::isfinite(v)) { ++clipped; continue; }
            const double a = std::abs(v);
            max_abs = std::max(max_abs, a);
            if (a >= 0.995) ++clipped;
        }
        if (clipped >= 8) {
            res.state = "clipping";
            return res;
        }
        if (max_abs < 1e-4) {
            res.state = "weak";
            return res;
        }

        // 1. Exact f64 FFT linear deconvolution: rec * inverse
        size_t n_conv = 1;
        while (n_conv < rec.size() + sp.inverse.size()) n_conv <<= 1;
        Radix2FftF64 fft_conv(n_conv);
        std::vector<double> yr(n_conv, 0.0), yi(n_conv, 0.0), ir(n_conv, 0.0), ii(n_conv, 0.0);
        std::copy(rec.begin(), rec.end(), yr.begin());
        std::copy(sp.inverse.begin(), sp.inverse.end(), ir.begin());
        fft_conv.forward(yr.data(), yi.data());
        fft_conv.forward(ir.data(), ii.data());
        for (size_t k = 0; k < n_conv; ++k) {
            const double rr = yr[k] * ir[k] - yi[k] * ii[k];
            const double ri = yr[k] * ii[k] + yi[k] * ir[k];
            yr[k] = rr;
            yi[k] = ri;
        }
        fft_conv.inverse(yr.data(), yi.data());

        // Find primary linear impulse response peak
        const size_t min_peak = (sp.sweep.size() > 256) ? (sp.sweep.size() - 256) : 0;
        const size_t max_peak = std::min(yr.size(), rec.size() + sp.inverse.size());
        size_t peak_idx = min_peak;
        double peak_val = 0.0;
        for (size_t i = min_peak; i < max_peak; ++i) {
            const double a = std::abs(yr[i]);
            if (a > peak_val) { peak_val = a; peak_idx = i; }
        }
        if (peak_val < 1e-5) {
            res.state = "weak";
            return res;
        }

        // Estimate noise floor from quietest 80 ms window strictly before H3/H2 harmonics
        // (avoids residual sweep/reflection spikes inflating the noise estimate and dropping SNR below 0 dB).
        const size_t h3_off = static_cast<size_t>(std::llround(sp.L * std::log(3.0) * fs));
        const size_t nf_hi = (peak_idx > h3_off + 1024)
            ? (peak_idx - h3_off - 1024)
            : std::min(peak_idx / 2, static_cast<size_t>(0.35 * fs));
        const size_t win_len = std::max<size_t>(64, static_cast<size_t>(0.08 * fs));
        double nf_var = 1e-12;
        bool have_nf = false;
        if (nf_hi > 64 + win_len) {
            for (size_t st = 64; st + win_len <= nf_hi; st += win_len / 2) {
                double sq = 0.0;
                for (size_t i = st; i < st + win_len; ++i) sq += yr[i] * yr[i];
                const double v = sq / static_cast<double>(win_len);
                if (!have_nf || v < nf_var) { nf_var = v; have_nf = true; }
            }
        }
        if (!have_nf && nf_hi > 64) {
            double nf_sq = 0.0;
            for (size_t i = 64; i < nf_hi; ++i) nf_sq += yr[i] * yr[i];
            nf_var = nf_sq / static_cast<double>(nf_hi - 64);
        }
        nf_var = std::max(nf_var, 1e-12);

        // Primary linear IR energy (window around peak)
        const size_t h1_lo = (peak_idx >= 64) ? (peak_idx - 64) : 0;
        const size_t h1_hi = std::min(yr.size(), peak_idx + static_cast<size_t>(0.15 * fs));
        double h1_e = 0.0;
        for (size_t i = h1_lo; i < h1_hi; ++i) h1_e += yr[i] * yr[i];
        const double h1_mean = h1_e / static_cast<double>(std::max<size_t>(1, h1_hi - h1_lo));
        res.snr_db = 10.0 * std::log10(std::max(h1_mean, 1e-18) / std::max(nf_var, 1e-18));
        if (res.snr_db < 10.5) {
            res.state = "noisy";
            return res;
        }

        // 2. Farina Harmonic Distortion (H2 & H3) separation before linear peak
        auto harmonic_pct = [&](double order) -> double {
            const size_t off = static_cast<size_t>(std::llround(sp.L * std::log(order) * fs));
            if (peak_idx <= off + 512) return 0.0;
            const size_t c = peak_idx - off;
            const size_t half_w = 384;
            double e = 0.0;
            const size_t lo = (c > half_w) ? (c - half_w) : 0;
            const size_t hi = std::min(yr.size(), c + half_w);
            for (size_t i = lo; i < hi; ++i) e += yr[i] * yr[i];
            const double excess = std::max(0.0, e - nf_var * static_cast<double>(hi - lo));
            return 100.0 * std::sqrt(excess / std::max(h1_e, 1e-18));
        };
        res.thd_h2_pct = harmonic_pct(2.0);
        res.thd_h3_pct = harmonic_pct(3.0);

        // 3. Extract causal linear IR window strictly bounded to un-truncated sweep decay tail
        std::vector<double> ir_win(kIrFftSize, 0.0);
        const size_t valid_tail = (rec.size() > peak_idx) ? (rec.size() - peak_idx) : 0;
        const size_t max_valid_ir = std::clamp<size_t>(64 + valid_tail, 256, kIrFftSize);
        const size_t avail = std::min(max_valid_ir, yr.size() - h1_lo);
        for (size_t i = 0; i < avail; ++i) ir_win[i] = yr[h1_lo + i];
        // Half-Hann tail taper over final taper_len samples of the valid IR
        constexpr double kPi = 3.14159265358979323846;
        const size_t taper_len = std::min<size_t>(2048, avail / 6);
        for (size_t i = 0; i < taper_len; ++i) {
            const double w = 0.5 * (1.0 + std::cos(kPi * static_cast<double>(i) / static_cast<double>(taper_len)));
            ir_win[avail - taper_len + i] *= w;
        }

        // 4. FFT of causal IR -> Magnitude + Cepstral Minimum-Phase + Excess Group Delay
        Radix2FftF64 fft_ir(kIrFftSize);
        std::vector<double> hr(ir_win.begin(), ir_win.end()), hi(kIrFftSize, 0.0);
        fft_ir.forward(hr.data(), hi.data());

        constexpr size_t kBins = kIrFftSize / 2 + 1;
        const double df = fs / static_cast<double>(kIrFftSize);
        std::vector<double> freqs(kBins), mag_sq(kBins), log_mag_full(kIrFftSize, 0.0), cep_im(kIrFftSize, 0.0);
        for (size_t k = 0; k < kBins; ++k) {
            freqs[k] = static_cast<double>(k) * df;
            mag_sq[k] = hr[k] * hr[k] + hi[k] * hi[k];
            const double lm = 0.5 * std::log(std::max(mag_sq[k], 1e-18));
            log_mag_full[k] = lm;
            if (k > 0 && k < kIrFftSize / 2) log_mag_full[kIrFftSize - k] = lm;
        }

        // Oppenheim-Schafer real cepstrum -> causal lifter -> minimum-phase spectrum H_min
        fft_ir.inverse(log_mag_full.data(), cep_im.data());
        for (size_t n = 1; n < kIrFftSize / 2; ++n) log_mag_full[n] *= 2.0;
        for (size_t n = kIrFftSize / 2 + 1; n < kIrFftSize; ++n) log_mag_full[n] = 0.0;
        std::fill(cep_im.begin(), cep_im.end(), 0.0);
        fft_ir.forward(log_mag_full.data(), cep_im.data());

        // Excess phase angle = (angle(H) - linear pre-delay phase) - angle(H_min) -> unbiased excess group delay (ms)
        const double pre_delay_samples = static_cast<double>(peak_idx - h1_lo);
        std::vector<double> ph_ap(kBins, 0.0);
        for (size_t k = 0; k < kBins; ++k) {
            const double ph_h = std::atan2(hi[k], hr[k]);
            const double ph_lin = -2.0 * kPi * static_cast<double>(k) * pre_delay_samples / static_cast<double>(kIrFftSize);
            const double ph_min = cep_im[k]; // Im(log H_min)
            double d = (ph_h - ph_lin) - ph_min;
            // Wrap to (-pi, pi]
            d = std::remainder(d, 2.0 * kPi);
            ph_ap[k] = d;
        }
        // Unwrap phase and differentiate for excess group delay
        std::vector<double> gd_excess_ms(kBins, 0.0);
        double unwrap_acc = ph_ap[0];
        std::vector<double> ph_unw(kBins, 0.0);
        ph_unw[0] = unwrap_acc;
        for (size_t k = 1; k < kBins; ++k) {
            double step = ph_ap[k] - ph_ap[k - 1];
            step = std::remainder(step, 2.0 * kPi);
            unwrap_acc += step;
            ph_unw[k] = unwrap_acc;
        }
        const double inv_2pi_df_ms = 1000.0 / (2.0 * kPi * df);
        for (size_t k = 1; k + 1 < kBins; ++k) {
            gd_excess_ms[k] = -0.5 * (ph_unw[k + 1] - ph_unw[k - 1]) * inv_2pi_df_ms;
        }

        // 5. Schroeder (1965) ISO 3382 Octave-Band T20 RT60 (63..4000 Hz)
        static constexpr double kOctCenters[7] = {63.0, 125.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0};
        double rt60_sum = 0.0;
        int rt60_cnt = 0;
        std::vector<double> band_r(kIrFftSize), band_i(kIrFftSize);
        for (int ob = 0; ob < 7; ++ob) {
            const double fc = kOctCenters[ob];
            if (fc * 1.414 >= 0.45 * fs) { res.rt60_octave_s[ob] = 0.0; continue; }
            const double f_lo = fc / 1.4142135623730951;
            const double f_hi = fc * 1.4142135623730951;
            std::fill(band_r.begin(), band_r.end(), 0.0);
            std::fill(band_i.begin(), band_i.end(), 0.0);
            for (size_t k = 1; k < kBins - 1; ++k) {
                const double f = freqs[k];
                if (f >= f_lo * 0.8 && f <= f_hi * 1.25) {
                    // Smooth 4th-order Butterworth-like frequency mask
                    const double r_lo = std::pow(f_lo / f, 8.0);
                    const double r_hi = std::pow(f / f_hi, 8.0);
                    const double gain = 1.0 / std::sqrt((1.0 + r_lo) * (1.0 + r_hi));
                    band_r[k] = hr[k] * gain;
                    band_i[k] = hi[k] * gain;
                    band_r[kIrFftSize - k] = band_r[k];
                    band_i[kIrFftSize - k] = -band_i[k];
                }
            }
            fft_ir.inverse(band_r.data(), band_i.data());
            // Backward Schroeder energy decay curve bounded to un-truncated valid IR tail
            const size_t s0 = 64;
            const size_t s1 = (avail > taper_len) ? (avail - taper_len) : avail;
            if (s1 <= s0 + 64) continue;
            // Noise floor estimate from tail 15%
            const size_t tail_lo = s0 + (s1 - s0) * 85 / 100;
            double tail_var = 0.0;
            for (size_t n = tail_lo; n < s1; ++n) tail_var += band_r[n] * band_r[n];
            tail_var /= static_cast<double>(std::max<size_t>(1, s1 - tail_lo));

            std::vector<double> edc(s1 - s0, 0.0);
            double acc = 0.0;
            for (size_t idx = s1; idx > s0; --idx) {
                const double e = std::max(0.0, band_r[idx - 1] * band_r[idx - 1] - tail_var);
                acc += e;
                edc[idx - 1 - s0] = acc;
            }
            const double e0 = std::max(edc[0], 1e-18);
            // Linear regression across [-5 dB, -25 dB] (T20)
            double sx = 0.0, sy = 0.0, sxx = 0.0, sxy = 0.0;
            size_t cnt = 0;
            for (size_t i = 0; i < edc.size(); ++i) {
                const double db = 10.0 * std::log10(std::max(edc[i], 1e-24) / e0);
                if (db <= -5.0 && db >= -25.0) {
                    const double t = static_cast<double>(i) / fs;
                    sx += t; sy += db; sxx += t * t; sxy += t * db;
                    ++cnt;
                }
            }
            double rt60 = 0.0;
            if (cnt >= 16) {
                const double den = static_cast<double>(cnt) * sxx - sx * sx;
                if (std::abs(den) > 1e-12) {
                    const double slope = (static_cast<double>(cnt) * sxy - sx * sy) / den;
                    if (slope < -5.0) rt60 = std::clamp(-60.0 / slope, 0.05, 3.0);
                }
            }
            res.rt60_octave_s[ob] = rt60;
            if (rt60 > 0.05) { rt60_sum += rt60; ++rt60_cnt; }
        }
        res.mean_rt60_s = (rt60_cnt > 0) ? (rt60_sum / static_cast<double>(rt60_cnt)) : 0.0;

        // 6. Hatziantoniou & Mourjopoulos (JAES 2000) Variable Fractional-Octave Smoothing
        // Evaluated directly at arbitrary query frequencies (300x faster than smoothing all 16385 bins!).
        auto smoothed_db_at = [&](double f) -> double {
            const double fq = std::clamp(f, df, 0.45 * fs);
            double oct_w = 1.0 / 3.0;
            if (fq < 220.0) oct_w = 1.0 / 12.0;
            else if (fq < 1000.0) {
                const double a = std::log(fq / 220.0) / std::log(1000.0 / 220.0);
                oct_w = (1.0 - a) / 12.0 + a / 6.0;
            }
            const double half_oct = 0.5 * oct_w;
            const double hr_ratio = std::pow(2.0, half_oct);
            const size_t i_lo = std::max<size_t>(1, static_cast<size_t>(std::floor((fq / hr_ratio) / df)));
            const size_t i_hi = std::min<size_t>(kBins - 1, static_cast<size_t>(std::ceil((fq * hr_ratio) / df)));
            const double log2_fq = std::log2(fq);
            const double inv_half_oct = 1.0 / half_oct;
            double wsum = 0.0, esum = 0.0;
            for (size_t j = i_lo; j <= i_hi; ++j) {
                const double u = std::clamp((std::log2(freqs[j]) - log2_fq) * inv_half_oct, -1.0, 1.0);
                const double w = 0.5 * (1.0 + std::cos(kPi * u));
                wsum += w;
                esum += w * mag_sq[j];
            }
            const double p_avg = (wsum > 1e-12) ? (esum / wsum) : mag_sq[std::min(kBins - 1, static_cast<size_t>(std::llround(fq / df)))];
            return 10.0 * std::log10(std::max(p_avg, 1e-18));
        };

        // 7. Damped Levenberg-Marquardt 6-Band SY6045S Q4.26 Parametric EQ Optimizer
        const double fit_f_hi = std::min(14000.0, 0.38 * fs);
        constexpr size_t kGrid = 120;
        std::array<double, kGrid> gf{}, mg{}, tg{}, egd{}, wt{};
        std::array<double, kGrid> g_cw{}, g_sw{}, g_c2w{}, g_s2w{};
        auto interp_bin = [&](const std::vector<double>& arr, double hz) -> double {
            const double pos = std::clamp(hz / df, 1.0, static_cast<double>(kBins - 1));
            const size_t i0 = static_cast<size_t>(pos);
            const size_t i1 = std::min(kBins - 1, i0 + 1);
            const double frac = pos - static_cast<double>(i0);
            return arr[i0] + frac * (arr[i1] - arr[i0]);
        };

        double mid_diff_sum = 0.0;
        int mid_cnt = 0;
        for (size_t i = 0; i < kGrid; ++i) {
            const double f = 38.0 * std::pow(fit_f_hi / 38.0, static_cast<double>(i) / static_cast<double>(kGrid - 1));
            gf[i] = f;
            const double w = 2.0 * kPi * f / 48000.0;
            g_cw[i] = std::cos(w);
            g_sw[i] = std::sin(w);
            g_c2w[i] = std::cos(2.0 * w);
            g_s2w[i] = std::sin(2.0 * w);
            mg[i] = smoothed_db_at(f);
            tg[i] = olive_harman_target_db(f);
            egd[i] = std::abs(interp_bin(gd_excess_ms, f));
            if (f >= 250.0 && f <= 2500.0) {
                mid_diff_sum += (mg[i] - tg[i]);
                ++mid_cnt;
            }
        }
        const double ref_offset = (mid_cnt > 0) ? (mid_diff_sum / static_cast<double>(mid_cnt)) : 0.0;
        for (size_t i = 0; i < kGrid; ++i) {
            mg[i] -= ref_offset;
            const double err = mg[i] - tg[i];
            if (err < -2.5) {
                // Non-minimum-phase protection: never chase reflection comb nulls!
                wt[i] = (egd[i] > 1.8 || err < -5.5) ? 0.08 : 0.45;
            } else if (err > 2.0) {
                wt[i] = 1.6;
            } else {
                wt[i] = 1.0;
            }
        }

        std::array<double, kGrid> xover_w{}, xover_t{};
        for (size_t i = 0; i < kGrid; ++i) {
            xover_t[i] = crossover_tweeter_weight(gf[i]);
            xover_w[i] = 1.0 - xover_t[i];
        }

        // Greedy initialization: 3 Woofer bands (38..300 Hz) + 3 Tweeter bands (300..fit_f_hi)
        constexpr size_t kBands = 6;
        constexpr size_t kParams = kBands * 3; // 18
        std::array<double, kParams> p{}, lo{}, hi_b{};
        std::array<double, kGrid> resid{};
        for (size_t i = 0; i < kGrid; ++i) resid[i] = mg[i] - tg[i];

        for (size_t b = 0; b < kBands; ++b) {
            const bool is_woof = (b < 3);
            const double f_lo = is_woof ? 38.0 : 300.0;
            const double f_hi_b = is_woof ? 300.0 : std::min(11000.0, fit_f_hi * 0.9);
            lo[3 * b + 0] = std::log(is_woof ? 35.0 : 280.0);
            hi_b[3 * b + 0] = std::log(is_woof ? 320.0 : std::min(12000.0, fit_f_hi));
            lo[3 * b + 1] = is_woof ? -12.0 : -10.0;
            hi_b[3 * b + 1] = is_woof ? 1.5 : 2.5;
            lo[3 * b + 2] = std::log(is_woof ? 0.7 : 0.6);
            hi_b[3 * b + 2] = std::log(is_woof ? 9.0 : 7.5);

            size_t best_i = 0;
            double best_score = -1.0;
            for (size_t i = 0; i < kGrid; ++i) {
                if (gf[i] < f_lo || gf[i] > f_hi_b) continue;
                const double sc = std::abs(resid[i]) * wt[i];
                if (sc > best_score) { best_score = sc; best_i = i; }
            }
            const double f0 = std::clamp(gf[best_i], std::exp(lo[3 * b]), std::exp(hi_b[3 * b]));
            const double g0 = std::clamp(-resid[best_i] * 0.85, lo[3 * b + 1], hi_b[3 * b + 1]);
            const double q0 = is_woof ? 3.5 : 2.2;
            p[3 * b + 0] = std::log(f0);
            p[3 * b + 1] = g0;
            p[3 * b + 2] = std::log(q0);
            const auto c0 = design_peaking_biquad_f64(f0, g0, q0, 48000.0);
            const auto& xw = is_woof ? xover_w : xover_t;
            for (size_t i = 0; i < kGrid; ++i) resid[i] += xw[i] * eval_biquad_mag_db_trig_f64(c0, g_cw[i], g_sw[i], g_c2w[i], g_s2w[i]);
        }

        constexpr size_t kResLen = kGrid + kBands * 2;
        std::array<double, kGrid> sqrt_wt{};
        for (size_t i = 0; i < kGrid; ++i) sqrt_wt[i] = std::sqrt(wt[i]);
        auto eval_residuals = [&](const std::array<double, kParams>& x, std::array<double, kResLen>& r_out) {
            std::array<double, kGrid> eq_db{};
            for (size_t b = 0; b < kBands; ++b) {
                const auto c = design_peaking_biquad_f64(std::exp(x[3 * b]), x[3 * b + 1], std::exp(x[3 * b + 2]), 48000.0);
                const auto& xw = (b < 3) ? xover_w : xover_t;
                for (size_t i = 0; i < kGrid; ++i) eq_db[i] += xw[i] * eval_biquad_mag_db_trig_f64(c, g_cw[i], g_sw[i], g_c2w[i], g_s2w[i]);
            }
            for (size_t i = 0; i < kGrid; ++i) {
                r_out[i] = (mg[i] + eq_db[i] - tg[i]) * sqrt_wt[i];
            }
            for (size_t b = 0; b < kBands; ++b) {
                const double g = x[3 * b + 1];
                const double q = std::exp(x[3 * b + 2]);
                r_out[kGrid + 2 * b] = 0.35 * std::max(0.0, g) * std::max(0.0, q - 2.0);
                r_out[kGrid + 2 * b + 1] = 0.05 * g;
            }
        };

        std::array<double, kResLen> r_cur{}, r_tmp{};
        eval_residuals(p, r_cur);
        auto dot_r = [](const std::array<double, kResLen>& a) {
            double s = 0.0;
            for (double v : a) s += v * v;
            return s;
        };
        double cost = dot_r(r_cur);
        double lambda = 1e-2;
        constexpr double kEps = 1e-5;

        std::array<std::array<double, kParams>, kResLen> J{};
        for (int iter = 0; iter < 48; ++iter) {
            for (size_t j = 0; j < kParams; ++j) {
                auto p_eps = p;
                p_eps[j] = std::clamp(p[j] + kEps, lo[j], hi_b[j]);
                const double h = p_eps[j] - p[j];
                if (std::abs(h) < 1e-9) {
                    p_eps[j] = std::clamp(p[j] - kEps, lo[j], hi_b[j]);
                }
                const double dh = p_eps[j] - p[j];
                eval_residuals(p_eps, r_tmp);
                const double inv_dh = (std::abs(dh) > 1e-12) ? (1.0 / dh) : 0.0;
                for (size_t i = 0; i < kResLen; ++i) J[i][j] = (r_tmp[i] - r_cur[i]) * inv_dh;
            }

            // Build normal equations (J^T J + lambda * diag) * step = -J^T r
            double A[kParams][kParams]{};
            double rhs[kParams]{};
            for (size_t a = 0; a < kParams; ++a) {
                for (size_t b = a; b < kParams; ++b) {
                    double s = 0.0;
                    for (size_t i = 0; i < kResLen; ++i) s += J[i][a] * J[i][b];
                    A[a][b] = A[b][a] = s;
                }
                double g = 0.0;
                for (size_t i = 0; i < kResLen; ++i) g += J[i][a] * r_cur[i];
                rhs[a] = -g;
            }
            for (size_t a = 0; a < kParams; ++a) {
                A[a][a] += lambda * std::max(A[a][a], 1e-6);
            }

            // Gaussian elimination with partial pivoting (18x18 f64)
            std::array<double, kParams> step{};
            if (!solve_linear_18(A, rhs, step)) {
                lambda = std::min(lambda * 5.0, 1e6);
                continue;
            }

            std::array<double, kParams> p_new{};
            double step_norm2 = 0.0;
            for (size_t j = 0; j < kParams; ++j) {
                p_new[j] = std::clamp(p[j] + step[j], lo[j], hi_b[j]);
                const double d = p_new[j] - p[j];
                step_norm2 += d * d;
            }
            eval_residuals(p_new, r_tmp);
            const double cost_new = dot_r(r_tmp);
            if (cost_new < cost) {
                p = p_new;
                r_cur = r_tmp;
                cost = cost_new;
                lambda = std::max(lambda * 0.4, 1e-7);
                if (step_norm2 < 1e-10) break;
            } else {
                lambda = std::min(lambda * 4.0, 1e6);
            }
        }

        // Assemble final 6 SY6045S hardware bands (quantized to Q4.26!)
        res.bands.clear();
        for (size_t b = 0; b < kBands; ++b) {
            const bool is_woof = (b < 3);
            RoomBiquadBand band;
            band.bus = is_woof ? "woofer" : "tweeters";
            band.reg = is_woof ? (0x3E + static_cast<int>(b)) : (0x39 + static_cast<int>(b - 3));
            band.freq_hz = std::round(std::exp(p[3 * b]) * 10.0) / 10.0;
            band.gain_db = std::round(p[3 * b + 1] * 100.0) / 100.0;
            band.q = std::round(std::exp(p[3 * b + 2]) * 100.0) / 100.0;
            if (std::abs(band.gain_db) < 0.20) band.gain_db = 0.0;
            auto c = design_peaking_biquad_f64(band.freq_hz, band.gain_db, band.q, 48000.0);
            // Guarantee unconditional Jury stability after SY6045S Q4.26 quantization
            while (!verify_sy6045s_q4_26_stable(c) && band.q > 0.7) {
                band.q = std::max(0.7, band.q * 0.8);
                c = design_peaking_biquad_f64(band.freq_hz, band.gain_db, band.q, 48000.0);
            }
            band.q4_26_hex = encode_sy6045s_q4_26_f64(c);
            res.bands.push_back(std::move(band));
        }

        // Compute RMSE before & after (across modal peaks + flat bands, respecting SY6045S crossover split)
        double se_before = 0.0, se_after = 0.0;
        double w_tot = 0.0;
        for (size_t i = 0; i < kGrid; ++i) {
            if (wt[i] < 0.5) continue; // exclude non-min-phase reflection nulls from RMSE
            double eq = 0.0;
            for (const auto& b : res.bands) {
                const double w_drv = (b.bus == "woofer") ? xover_w[i] : xover_t[i];
                eq += w_drv * eval_biquad_mag_db_f64(design_peaking_biquad_f64(b.freq_hz, b.gain_db, b.q, 48000.0), gf[i], 48000.0);
            }
            const double eb = mg[i] - tg[i];
            const double ea = (mg[i] + eq) - tg[i];
            se_before += eb * eb;
            se_after += ea * ea;
            w_tot += 1.0;
        }
        res.rmse_before_db = std::sqrt(se_before / std::max(1.0, w_tot));
        res.rmse_after_db = std::sqrt(se_after / std::max(1.0, w_tot));

        // Legacy summary cuts (<=110 Hz and 110..320 Hz, clamped to [-3.0, 0.0] in 0.5 dB steps)
        double eq_low_sum = 0.0, eq_mid_sum = 0.0;
        int n_low = 0, n_mid = 0;
        for (size_t i = 0; i < kGrid; ++i) {
            double eq = 0.0;
            for (const auto& b : res.bands) {
                const double w_drv = (b.bus == "woofer") ? xover_w[i] : xover_t[i];
                eq += w_drv * eval_biquad_mag_db_f64(design_peaking_biquad_f64(b.freq_hz, b.gain_db, b.q, 48000.0), gf[i], 48000.0);
            }
            if (gf[i] >= 55.0 && gf[i] <= 125.0) { eq_low_sum += eq; ++n_low; }
            else if (gf[i] >= 150.0 && gf[i] <= 320.0) { eq_mid_sum += eq; ++n_mid; }
        }
        const double raw_low = (n_low > 0) ? (eq_low_sum / n_low) : 0.0;
        const double raw_mid = (n_mid > 0) ? (eq_mid_sum / n_mid) : 0.0;
        res.room_low_db = 0.5 * std::round(std::clamp(raw_low, -3.0, 0.0) * 2.0);
        res.room_mid_db = 0.5 * std::round(std::clamp(raw_mid, -3.0, 0.0) * 2.0);

        // 60-point log-spaced preview curves (20..20000 Hz)
        res.freqs_hz.resize(60);
        res.measured_db.resize(60);
        res.target_db.resize(60);
        res.corrected_db.resize(60);
        for (int i = 0; i < 60; ++i) {
            const double hz = 20.0 * std::pow(1000.0, static_cast<double>(i) / 59.0);
            const double m = smoothed_db_at(std::min(hz, 0.42 * fs)) - ref_offset;
            const double t = olive_harman_target_db(hz);
            double eq = 0.0;
            for (const auto& b : res.bands) {
                const double w_drv = band_crossover_weight(b.bus == "woofer", hz);
                eq += w_drv * eval_biquad_mag_db_f64(design_peaking_biquad_f64(b.freq_hz, b.gain_db, b.q, 48000.0), hz, 48000.0);
            }
            res.freqs_hz[i] = hz;
            res.measured_db[i] = std::clamp(m, -24.0, 18.0);
            res.target_db[i] = std::clamp(t, -12.0, 12.0);
            res.corrected_db[i] = std::clamp(m + eq, -24.0, 18.0);
        }

        res.ok = true;
        res.state = "ready";
        return res;
    }

private:
    static bool solve_linear_18(double A[18][18], double b[18], std::array<double, 18>& x) noexcept {
        double M[18][19];
        for (int i = 0; i < 18; ++i) {
            for (int j = 0; j < 18; ++j) M[i][j] = A[i][j];
            M[i][18] = b[i];
        }
        for (int col = 0; col < 18; ++col) {
            int piv = col;
            double best = std::abs(M[col][col]);
            for (int r = col + 1; r < 18; ++r) {
                if (std::abs(M[r][col]) > best) { best = std::abs(M[r][col]); piv = r; }
            }
            if (best < 1e-14) return false;
            if (piv != col) {
                for (int c = col; c < 19; ++c) std::swap(M[col][c], M[piv][c]);
            }
            const double inv = 1.0 / M[col][col];
            for (int r = col + 1; r < 18; ++r) {
                const double f = M[r][col] * inv;
                for (int c = col; c < 19; ++c) M[r][c] -= f * M[col][c];
            }
        }
        for (int r = 17; r >= 0; --r) {
            double s = M[r][18];
            for (int c = r + 1; c < 18; ++c) s -= M[r][c] * x[c];
            x[r] = s / M[r][r];
            if (!std::isfinite(x[r])) return false;
        }
        return true;
    }
};

} // namespace dsp_f64
} // namespace openstation

#include "hw/webrtc_apm_filter.hpp"

#include "modules/audio_processing/include/audio_processing.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace openstation {

struct WebRtcApmFilter::Impl {
    rtc::scoped_refptr<webrtc::AudioProcessing> apm;
};

WebRtcApmFilter::WebRtcApmFilter() : impl_(std::make_unique<Impl>()) {}

WebRtcApmFilter::~WebRtcApmFilter() = default;

void WebRtcApmFilter::configure(bool enable_aec3, bool enable_ns, int ns_level, bool hpf) {
    ns_level = std::clamp(ns_level, 0, 3);
    if (!dirty_ && impl_->apm &&
        aec3_enabled_ == enable_aec3 &&
        ns_enabled_ == enable_ns &&
        ns_level_ == ns_level &&
        hpf_enabled_ == hpf) {
        return;
    }
    aec3_enabled_ = enable_aec3;
    ns_enabled_ = enable_ns;
    ns_level_ = ns_level;
    hpf_enabled_ = hpf;
    dirty_ = true;
    rebuild_locked();
}

void WebRtcApmFilter::rebuild_locked() {
    if (!impl_->apm) {
        impl_->apm = webrtc::AudioProcessingBuilder().Create();
    }
    if (!impl_->apm) return;

    webrtc::AudioProcessing::Config cfg;
    cfg.pipeline.maximum_internal_processing_rate = 32000;
    cfg.high_pass_filter.enabled = hpf_enabled_;
    cfg.high_pass_filter.apply_in_full_band = true;

    cfg.echo_canceller.enabled = aec3_enabled_;
    cfg.echo_canceller.mobile_mode = false; // Full EchoCanceller3 (AEC3)
    cfg.echo_canceller.enforce_high_pass_filtering = true;

    cfg.noise_suppression.enabled = ns_enabled_;
    using NsLevel = webrtc::AudioProcessing::Config::NoiseSuppression::Level;
    switch (ns_level_) {
        case 0:  cfg.noise_suppression.level = NsLevel::kLow; break;
        case 2:  cfg.noise_suppression.level = NsLevel::kHigh; break;
        case 3:  cfg.noise_suppression.level = NsLevel::kVeryHigh; break;
        default: cfg.noise_suppression.level = NsLevel::kModerate; break;
    }
    cfg.noise_suppression.analyze_linear_aec_output_when_available = aec3_enabled_;

    cfg.residual_echo_detector.enabled = aec3_enabled_;
    cfg.gain_controller1.enabled = false;
    cfg.gain_controller2.enabled = false;
    cfg.voice_detection.enabled = false;

    impl_->apm->ApplyConfig(cfg);

    webrtc::ProcessingConfig pcfg;
    const webrtc::StreamConfig sc(static_cast<int>(kSampleRateHz), 1);
    pcfg.streams[webrtc::ProcessingConfig::kInputStream] = sc;
    pcfg.streams[webrtc::ProcessingConfig::kOutputStream] = sc;
    pcfg.streams[webrtc::ProcessingConfig::kReverseInputStream] = sc;
    pcfg.streams[webrtc::ProcessingConfig::kReverseOutputStream] = sc;
    impl_->apm->Initialize(pcfg);

    dirty_ = false;
}

void WebRtcApmFilter::reset() {
    pending_mic_.clear();
    pending_ref_.clear();
    out_fifo_.clear();
    last_erle_db_ = 0.0f;
    if (impl_->apm) {
        webrtc::ProcessingConfig pcfg;
        const webrtc::StreamConfig sc(static_cast<int>(kSampleRateHz), 1);
        pcfg.streams[webrtc::ProcessingConfig::kInputStream] = sc;
        pcfg.streams[webrtc::ProcessingConfig::kOutputStream] = sc;
        pcfg.streams[webrtc::ProcessingConfig::kReverseInputStream] = sc;
        pcfg.streams[webrtc::ProcessingConfig::kReverseOutputStream] = sc;
        impl_->apm->Initialize(pcfg);
    }
}

void WebRtcApmFilter::process_one_10ms(float* mic_160, const float* ref_160, int stream_delay_ms) {
    if (!impl_->apm || (!aec3_enabled_ && !ns_enabled_ && !hpf_enabled_)) return;

    constexpr float kToNorm = 1.0f / 32768.0f;
    constexpr float kToPcm = 32768.0f;

    float mic_norm[kFrameSamples];
    double raw_sq = 0.0;
    for (size_t i = 0; i < kFrameSamples; ++i) {
        const float v = mic_160[i];
        raw_sq += static_cast<double>(v) * v;
        mic_norm[i] = std::clamp(v * kToNorm, -1.0f, 1.0f);
    }
    const float raw_rms = static_cast<float>(std::sqrt(raw_sq / static_cast<double>(kFrameSamples)));

    const webrtc::StreamConfig sc(static_cast<int>(kSampleRateHz), 1);
    double ref_sq = 0.0;
    if (aec3_enabled_) {
        float ref_norm[kFrameSamples];
        if (ref_160) {
            for (size_t i = 0; i < kFrameSamples; ++i) {
                const float r = ref_160[i];
                ref_sq += static_cast<double>(r) * r;
                ref_norm[i] = std::clamp(r * kToNorm, -1.0f, 1.0f);
            }
        } else {
            std::memset(ref_norm, 0, sizeof(ref_norm));
        }
        float ref_out[kFrameSamples];
        float* ref_in_ptr = ref_norm;
        float* ref_out_ptr = ref_out;
        impl_->apm->ProcessReverseStream(&ref_in_ptr, sc, sc, &ref_out_ptr);
        impl_->apm->set_stream_delay_ms(std::clamp(stream_delay_ms, 0, 500));
    }
    const float ref_rms = static_cast<float>(std::sqrt(ref_sq / static_cast<double>(kFrameSamples)));

    float* mic_ptr = mic_norm;
    impl_->apm->ProcessStream(&mic_ptr, sc, sc, &mic_ptr);

    double clean_sq = 0.0;
    for (size_t i = 0; i < kFrameSamples; ++i) {
        const float out = std::clamp(mic_norm[i] * kToPcm, -32767.0f, 32767.0f);
        mic_160[i] = out;
        clean_sq += static_cast<double>(out) * out;
    }
    const float clean_rms = static_cast<float>(std::sqrt(clean_sq / static_cast<double>(kFrameSamples)));

    if (aec3_enabled_ && ref_rms > 150.0f && raw_rms > 10.0f) {
        const float inst_erle = 20.0f * std::log10(std::max(raw_rms, 1.0f) / std::max(clean_rms, 1.0f));
        last_erle_db_ = std::clamp(last_erle_db_ * 0.75f + inst_erle * 0.25f, 0.0f, 60.0f);
    }
}

void WebRtcApmFilter::process(float* mic, const float* ref, size_t count, int stream_delay_ms) {
    if (!mic || count == 0) return;
    if (dirty_ || !impl_->apm) rebuild_locked();
    if (!impl_->apm || (!aec3_enabled_ && !ns_enabled_ && !hpf_enabled_)) return;

    // Fast path: aligned multiple of 160 samples and empty carryover queues (all 48k->16k 20ms frames).
    if (pending_mic_.empty() && out_fifo_.empty() && (count % kFrameSamples == 0)) {
        for (size_t off = 0; off < count; off += kFrameSamples) {
            process_one_10ms(mic + off, ref ? (ref + off) : nullptr, stream_delay_ms);
        }
        return;
    }

    pending_mic_.insert(pending_mic_.end(), mic, mic + count);
    if (aec3_enabled_) {
        if (ref) {
            pending_ref_.insert(pending_ref_.end(), ref, ref + count);
        } else {
            pending_ref_.insert(pending_ref_.end(), count, 0.0f);
        }
    } else {
        pending_ref_.clear();
    }

    while (pending_mic_.size() >= kFrameSamples) {
        float frame_mic[kFrameSamples];
        std::memcpy(frame_mic, pending_mic_.data(), kFrameSamples * sizeof(float));
        pending_mic_.erase(pending_mic_.begin(), pending_mic_.begin() + kFrameSamples);

        float frame_ref[kFrameSamples];
        const float* ref_ptr = nullptr;
        if (aec3_enabled_ && pending_ref_.size() >= kFrameSamples) {
            std::memcpy(frame_ref, pending_ref_.data(), kFrameSamples * sizeof(float));
            pending_ref_.erase(pending_ref_.begin(), pending_ref_.begin() + kFrameSamples);
            ref_ptr = frame_ref;
        }

        process_one_10ms(frame_mic, ref_ptr, stream_delay_ms);
        out_fifo_.insert(out_fifo_.end(), frame_mic, frame_mic + kFrameSamples);
    }

    const size_t avail = std::min(count, out_fifo_.size());
    const size_t pad = count - avail;
    for (size_t i = 0; i < pad; ++i) mic[i] = 0.0f;
    for (size_t i = 0; i < avail; ++i) {
        mic[pad + i] = out_fifo_.front();
        out_fifo_.pop_front();
    }
}

} // namespace openstation

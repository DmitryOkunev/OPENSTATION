#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>
#include <poll.h>
#include "hw/stock_spotter.hpp"

namespace openstation {

// Opt-in adapter for the installed 20230713 Max library. No vendor library or
// preset is redistributed. The C ABI was checked against that exact library.
// This is NOT Android's AAudio input preset or an AudioEffect implementation.
class StockVqeCapture {
public:
    StockVqeCapture() = default;
    StockVqeCapture(const StockVqeCapture&) = delete;
    StockVqeCapture& operator=(const StockVqeCapture&) = delete;
    ~StockVqeCapture() {
        if (mic_ && close_) close_(mic_);
        if (ref_ && close_) close_(ref_);
        if (vqe_ && free_vqe_) free_vqe_(vqe_);
        if (cfg_ && free_cfg_) free_cfg_(cfg_);
        if (tiny_) dlclose(tiny_);
        if (lib_) dlclose(lib_);
    }

    bool spotter_ready() const { return spotter_.ready(); }
    void run(const std::function<bool()>& keep,
             const std::function<void(const int16_t*, size_t, float)>& emit,
             const std::function<void()>& wake = {}) {
        load();
        // The native preset performs its own matched 48 -> 16 kHz filtering.
        check(make_cfg_("yandexstation_2_rev1", "{\"inputSamplingRate\":48000}", &cfg_));
        if (get("MicsCount") != 7 || get("SpeakersCount") != 6 ||
            get("InputSamplingRate") != 48000 || get("OutputSamplingRate") != 16000 ||
            get("InputChunkSize") != kInputFrames || get("ProcessingFrame") != kOutputFrames)
            throw std::runtime_error("Unsupported stock VQE preset layout");
        check(create_(cfg_, &vqe_));
        spotter_.start();
        // Rev5 factory audiod config: PDM C0D1c (8 channels), feedback C0D0c
        // (2 channels). The last PDM channel is not a microphone in this preset.
        PcmConfig p{};
        p.channels = 8; p.rate = 48000; p.period_size = kInputFrames;
        p.period_count = 4; p.format = 0; // Android 9 tinyalsa PCM_FORMAT_S16_LE
        mic_ = open_(0, 1, 0x10000000, &p);
        p.channels = 2;
        ref_ = open_(0, 0, 0x10000000, &p);
        if (!mic_ || !ref_ || !ready_(mic_) || !ready_(ref_))
            throw std::runtime_error("Stock VQE needs free PDM and speaker ADC capture devices");
        if (prepare_(mic_) || prepare_(ref_) || start_(mic_) || start_(ref_))
            throw std::runtime_error("Cannot start stock VQE capture devices");

        std::vector<int16_t> mic_pcm(kInputFrames * 8), ref_pcm(kInputFrames * 2);
        std::vector<float> mic(kInputFrames * 7), feedback(kInputFrames * 6, 0.0f);
        std::vector<int16_t> output(kOutputFrames);
        std::vector<int16_t> spotter_pair(kOutputFrames * 2);
        while (keep()) {
            read_period(mic_, mic_pcm);
            if (!keep()) break;
            read_period(ref_, ref_pcm);
            if (!keep()) break;
            double ref_sq = 0;
            for (int f = 0; f < kInputFrames; ++f) {
                for (int c = 0; c < 7; ++c) mic[f*7+c] = mic_pcm[f*8+c] / 32768.0f;
                // Native speakerDescr: HW L/R, SW L/R, HDMI L/R. This trial
                // supplies hardware feedback for the station speakers only.
                for (int c = 0; c < 2; ++c) {
                    float x = ref_pcm[f*2+c] / 32768.0f;
                    feedback[f*6+c] = x;
                    ref_sq += double(ref_pcm[f*2+c]) * ref_pcm[f*2+c];
                }
            }
            check(process_(vqe_, mic.data(), mic.size(), feedback.data(), feedback.size()));
            const float* samples = nullptr; size_t length = 0;
            check(output_(vqe_, 6, 0, &samples, &length));
            if (!samples || length != kOutputFrames) throw std::runtime_error("Invalid stock VQE output size");
            for (size_t i = 0; i < length; ++i) {
                if (!std::isfinite(samples[i])) throw std::runtime_error("Nonfinite stock VQE output");
                output[i] = static_cast<int16_t>(std::clamp(samples[i] * 32768.0f, -32768.0f, 32767.0f));
            }
            bool hit = false;
            if (spotter_.ready()) {
                const float* raw = nullptr; size_t raw_count = 0;
                check(output_(vqe_, 2, 0, &raw, &raw_count));
                if (!raw || raw_count != output.size()) throw std::runtime_error("Invalid aligned raw microphone size");
                for (size_t i = 0; i < output.size(); ++i) {
                    if (!std::isfinite(raw[i])) throw std::runtime_error("Nonfinite raw microphone output");
                    spotter_pair[i*2] = output[i];
                    spotter_pair[i*2+1] = static_cast<int16_t>(std::clamp(raw[i]*32768.0f, -32768.0f, 32767.0f));
                }
                hit = spotter_.feed(spotter_pair.data(), output.size());
            }
            if (keep()) emit(output.data(), output.size(), static_cast<float>(std::sqrt(ref_sq / (kInputFrames*2))));
            if (hit && keep() && wake) wake();
        }
    }

private:
    static constexpr int kInputFrames = 3072, kOutputFrames = 1024;
    StockAlisaSpotter spotter_;
    // Binary layout from Android 9's tinyalsa pcm_config. Current tinyalsa
    // headers changed threshold fields to unsigned long: do not use that ABI.
    struct PcmConfig {
        unsigned channels{}, rate{}, period_size{}, period_count{};
        int format{};
        unsigned start_threshold{}, stop_threshold{}, silence_threshold{}, silence_size{}, avail_min{};
    };
    static_assert(sizeof(PcmConfig) == 40, "Android 9 tinyalsa ABI mismatch");
    template<class T> T symbol(void* h, const char* name) {
        auto p = reinterpret_cast<T>(dlsym(h, name));
        if (!p) throw std::runtime_error(std::string("Missing stock audio symbol: ") + name);
        return p;
    }
    int get(const char* field) {
        return symbol<int(*)(void*)>(lib_, (std::string("YandexVqeC_Config_Get")+field).c_str())(cfg_);
    }
    void check(void* err) {
        if (!err) return;
        const char* msg = error_text_(err);
        std::string text = msg ? msg : "Stock VQE error";
        error_free_(err);
        throw std::runtime_error(text);
    }
    void read_period(void* stream, std::vector<int16_t>& data) {
        // Android 9 tinyalsa pcm_wait polls POLLOUT even for capture. Poll the
        // actual capture descriptor for POLLIN instead of that playback helper.
        pollfd p{fd_(stream), POLLIN, 0};
        if (poll(&p, 1, 1000) <= 0 || !(p.revents & POLLIN) ||
            (p.revents & (POLLERR | POLLHUP | POLLNVAL)) ||
            read_(stream, data.data(), data.size()*sizeof(int16_t)))
            throw std::runtime_error("Stock VQE capture stalled or overran");
    }
    void load() {
        lib_ = dlopen("/system/vendor/quasar/libs/libyandex_vqe.so", RTLD_NOW | RTLD_LOCAL);
        tiny_ = dlopen("/system/lib64/libtinyalsa.so", RTLD_NOW | RTLD_LOCAL);
        if (!lib_ || !tiny_) throw std::runtime_error("Installed stock VQE/tinyalsa library unavailable");
        error_text_ = symbol<decltype(error_text_)>(lib_, "YandexVqeC_Error_GetMessage");
        error_free_ = symbol<decltype(error_free_)>(lib_, "YandexVqeC_Error_Free");
        free_cfg_ = symbol<decltype(free_cfg_)>(lib_, "YandexVqeC_Config_Free");
        free_vqe_ = symbol<decltype(free_vqe_)>(lib_, "YandexVqeC_Free");
        make_cfg_ = symbol<decltype(make_cfg_)>(lib_, "YandexVqeC_Config_CreateFromJsonPreset");
        create_ = symbol<decltype(create_)>(lib_, "YandexVqeC_Create");
        process_ = symbol<decltype(process_)>(lib_, "YandexVqeC_Process");
        output_ = symbol<decltype(output_)>(lib_, "YandexVqeC_GetOutputChannelData");
        open_ = symbol<decltype(open_)>(tiny_, "pcm_open");
        close_ = symbol<decltype(close_)>(tiny_, "pcm_close");
        ready_ = symbol<decltype(ready_)>(tiny_, "pcm_is_ready");
        prepare_ = symbol<decltype(prepare_)>(tiny_, "pcm_prepare");
        start_ = symbol<decltype(start_)>(tiny_, "pcm_start");
        read_ = symbol<decltype(read_)>(tiny_, "pcm_read");
        fd_ = symbol<decltype(fd_)>(tiny_, "pcm_get_poll_fd");
    }
    void *lib_{}, *tiny_{}, *cfg_{}, *vqe_{}, *mic_{}, *ref_{};
    const char* (*error_text_)(void*){};
    void (*error_free_)(void*){}, (*free_cfg_)(void*){}, (*free_vqe_)(void*){};
    void* (*make_cfg_)(const char*, const char*, void**){};
    void* (*create_)(void*, void**){};
    void* (*process_)(void*, const float*, size_t, const float*, size_t){};
    void* (*output_)(void*, int, int, const float**, size_t*){};
    void* (*open_)(unsigned, unsigned, unsigned, PcmConfig*){};
    int (*close_)(void*){}, (*ready_)(void*){}, (*prepare_)(void*){}, (*start_)(void*){};
    int (*read_)(void*, void*, unsigned){};
    int (*fd_)(void*){};
};
} // namespace openstation

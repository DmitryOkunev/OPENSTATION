#pragma once

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <string>
#include <unistd.h>

namespace openstation {

// Installed Max 20230713 C API, verified in a separate process before use.
// Factory model and library stay on the device; neither is redistributed.
class StockAlisaSpotter {
public:
    StockAlisaSpotter() = default;
    StockAlisaSpotter(const StockAlisaSpotter&) = delete;
    ~StockAlisaSpotter() {
        if (handle_ && valid_ && destroy_) destroy_(handle_);
        if (cfg_ && free_cfg_) free_cfg_(cfg_);
        if (lib_) dlclose(lib_);
    }
    bool start() {
        const char* dir = "/system/vendor/quasar/spotter_models/activation/alisa";
        if (access("/system/vendor/quasar/spotter_models/activation/alisa/flags.txt", R_OK)) return false;
        lib_ = dlopen("/system/vendor/quasar/libs/libyandex_spotter.so", RTLD_NOW | RTLD_LOCAL);
        if (!lib_) return false;
        auto read = symbol<void*(*)(const char*, char**)>("spotter_conf_read");
        auto create = symbol<void*(*)(void*, int, int, const int*, char**, void*, int)>("spotter_create_multichannel");
        auto rate = symbol<int(*)(void*)>("spotter_conf_native_sample_rate");
        auto count = symbol<int(*)(void*, int)>("spotter_conf_get_required_channel_count");
        free_cfg_ = symbol<decltype(free_cfg_)>("spotter_conf_free");
        destroy_ = symbol<decltype(destroy_)>("spotter_destroy");
        feed_ = symbol<decltype(feed_)>("spotter_feed_data");
        if (!read || !create || !rate || !count || !free_cfg_ || !destroy_ || !feed_) return false;
        char* message = nullptr;
        cfg_ = read(dir, &message);
        bool bad = message && std::strstr(message, "ERROR:");
        std::free(message);
        if (bad || !cfg_ || rate(cfg_) != 16000 || count(cfg_, 0) != 1) return false;
        // Channel 0 is the cleaned omni signal; channel 4 is the aligned raw
        // microphone required by the factory frequency/counteractivation filter.
        const int channels[] = {0, 4};
        message = nullptr;
        handle_ = create(cfg_, 16000, 2, channels, &message, nullptr, 0);
        bad = message && std::strstr(message, "ERROR:");
        std::free(message);
        // The vendor API can return an empty handle on initialization failure;
        // its destroy function is unsafe for that case. Never feed/destroy it.
        valid_ = !bad && handle_;
        return valid_;
    }
    bool ready() const { return valid_; }
    bool feed(const int16_t* stereo, size_t frames) {
        if (!valid_ || !stereo || !frames || frames > 4096) return false;
        const int phrase = feed_(handle_, stereo, static_cast<int>(frames * 2 * sizeof(int16_t)), nullptr);
        // Subthreshold activations set bit 31. Only positive full activations
        // may trigger a session; keep the installed model's threshold intact.
        return phrase > 0;
    }
private:
    template<class T> T symbol(const char* name) { return reinterpret_cast<T>(dlsym(lib_, name)); }
    void *lib_{}, *cfg_{}, *handle_{};
    bool valid_ = false;
    void (*free_cfg_)(void*){};
    void (*destroy_)(void*){};
    int (*feed_)(void*, const int16_t*, int, int*){};
};
} // namespace openstation

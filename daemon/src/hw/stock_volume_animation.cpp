#include "hw/stock_volume_animation.hpp"
#include <cstdlib>
#include <cmath>
#include <fstream>
#include <iterator>

// Only small local 25x16 assets are supported. Bound every decoder allocation as well as input size.
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
static void* volume_alloc(size_t n) { return n <= 4 * 1024 * 1024 ? std::malloc(n) : nullptr; }
static void* volume_realloc(void* p, size_t n) { return n <= 4 * 1024 * 1024 ? std::realloc(p,n) : nullptr; }
#define STBI_MALLOC(n) volume_alloc(n)
#define STBI_REALLOC(p,n) volume_realloc(p,n)
#define STBI_FREE(p) std::free(p)
#define STBI_ONLY_GIF
#define STBI_NO_STDIO
#define STBI_MAX_DIMENSIONS 25
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#include "stb/stb_image.h"
#if defined(__clang__) || defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace openstation {
const uint8_t* StockVolumeAnimations::at_percent(float percent) {
    const auto phase = stock_volume_phase(percent);
    if (phase.lower >= 10) return get("volume_pulse/up/10.gif").frame(0);
    return get("volume_rotation/up/" + std::to_string(phase.lower) + ".gif").frame(phase.elapsed_ms);
}
const uint8_t* StockVolumeClip::frame(int elapsed_ms) const {
    if (delays.empty()) return nullptr;
    size_t i = 0;
    elapsed_ms = std::max(0, elapsed_ms);
    while (i + 1 < delays.size() && elapsed_ms >= delays[i]) elapsed_ms -= delays[i++];
    return rgba.data() + i * 25 * 16 * 4;
}
const StockVolumeClip& StockVolumeAnimations::get(const std::string& relative) {
    auto found = clips_.find(relative);
    if (found != clips_.end()) return found->second;
    auto& clip = clips_[relative];
    if (clips_.size() > 44 || relative.find("..") != std::string::npos) return clip;
    std::ifstream in(root_ + relative, std::ios::binary | std::ios::ate);
    if (!in || in.tellg() < 13 || in.tellg() > 65536) return clip;
    const size_t size = static_cast<size_t>(in.tellg());
    in.seekg(0);
    std::vector<unsigned char> data(size);
    if (!in.read(reinterpret_cast<char*>(data.data()), size)) return clip;
    if (data[6] != 25 || data[7] != 0 || data[8] != 16 || data[9] != 0) return clip;
    int *delays = nullptr, w = 0, h = 0, frames = 0, channels = 0;
    auto* pixels = stbi_load_gif_from_memory(data.data(), static_cast<int>(size), &delays, &w, &h, &frames, &channels, 4);
    if (pixels && delays && w == 25 && h == 16 && frames > 0 && frames <= 128) {
        clip.rgba.assign(pixels, pixels + frames * 25 * 16 * 4);
        for (int i = 0; i < frames; ++i) clip.delays.push_back(std::clamp(delays[i], 10, 1000));
    }
    stbi_image_free(pixels);
    stbi_image_free(delays);
    return clip;
}
}

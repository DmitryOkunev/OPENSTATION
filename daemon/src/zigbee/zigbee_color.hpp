#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <utility>

namespace openstation::zigbee {

// Color Control (0x0300), ColorCapabilities bitmap (0x400A).
inline constexpr int kColorHS = 0x01;
inline constexpr int kColorXY = 0x08;
inline constexpr int kColorCT = 0x10;

inline bool parse_rgb(const std::string& text, int& out) {
    if (text.size() != 7 || text[0] != '#') return false;
    int rgb = 0;
    for (size_t i = 1; i < text.size(); ++i) {
        const char c = text[i];
        int n;
        if (c >= '0' && c <= '9') n = c - '0';
        else if (c >= 'a' && c <= 'f') n = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') n = c - 'A' + 10;
        else return false;
        rgb = (rgb << 4) | n;
    }
    out = rgb;
    return true;
}

inline std::string rgb_hex(int rgb) {
    if (rgb < 0 || rgb > 0xFFFFFF) return {};
    std::string text = "#000000";
    for (int i = 6; i > 0; --i, rgb >>= 4) text[i] = "0123456789ABCDEF"[rgb & 15];
    return text;
}

// ZCL addresses chromaticity and level separately. Full value on conversion
// back to RGB keeps the picker independent of the light's brightness slider.
inline std::pair<uint8_t, uint8_t> rgb_to_hs(int rgb) {
    const int r = (rgb >> 16) & 255, g = (rgb >> 8) & 255, b = rgb & 255;
    const int top = std::max({r, g, b});
    const double delta = top - std::min({r, g, b});
    if (delta == 0) return {0, 0};
    double hue = top == r ? (g - b) / delta :
                 top == g ? 2 + (b - r) / delta : 4 + (r - g) / delta;
    if (hue < 0) hue += 6;
    return {static_cast<uint8_t>(std::lround(hue * 254 / 6)),
            static_cast<uint8_t>(std::lround(delta * 254 / top))};
}

inline int hs_to_rgb(int hue, int saturation) {
    if (hue < 0 || hue > 254 || saturation < 0 || saturation > 254) return -1;
    auto channel = [&](int offset) {
        const double k = std::fmod(offset + hue * 6.0 / 254, 6.0);
        const double c = std::clamp(std::min(k, 4 - k), 0.0, 1.0);
        return static_cast<int>(std::lround(255 * (1 - c * saturation / 254)));
    };
    return (channel(5) << 16) | (channel(3) << 8) | channel(1);
}

// sRGB D65 <-> CIE xy. ZCL CurrentX / CurrentY are scaled by 2^16.
inline std::pair<uint16_t, uint16_t> rgb_to_xy(int rgb) {
    auto linear = [](int v) {
        const double c = (v & 255) / 255.0;
        return c <= .04045 ? c / 12.92 : std::pow((c + .055) / 1.055, 2.4);
    };
    const double r = linear(rgb >> 16), g = linear(rgb >> 8), b = linear(rgb);
    const double x = .4124564*r + .3575761*g + .1804375*b;
    const double y = .2126729*r + .7151522*g + .0721750*b;
    const double z = .0193339*r + .1191920*g + .9503041*b;
    const double sum = x + y + z;
    if (sum == 0) return {0, 0};
    return {static_cast<uint16_t>(std::lround(65536 * x / sum)),
            static_cast<uint16_t>(std::lround(65536 * y / sum))};
}

inline int xy_to_rgb(int x, int y) {
    if (x < 0 || y <= 0 || x > 0xFEFF || y > 0xFEFF || x + y > 65536) return -1;
    const int z = 65536 - x - y;
    const double r = 3.2404542*x - 1.5371385*y - .4985314*z;
    const double g = -.9692660*x + 1.8760108*y + .0415560*z;
    const double b = .0556434*x - .2040259*y + 1.0572252*z;
    const double top = std::max({r, g, b});
    if (top <= 0) return -1;
    auto channel = [top](double v) {
        const double c = std::max(0.0, v / top);
        return static_cast<int>(std::lround(255 * (c <= .0031308
            ? 12.92 * c : 1.055 * std::pow(c, 1 / 2.4) - .055)));
    };
    return (channel(r) << 16) | (channel(g) << 8) | channel(b);
}

} // namespace openstation::zigbee

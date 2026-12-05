#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>

namespace openstation {

// SY6045S Ch1/Ch2 default is 159 (0.0 dB, 0.5 dB/step). The stock YAOSX
// device_volume_tables.xml ends SPEAKER_VOLUME_CURVE_DEFAULT at 100,-425, i.e. AudioFlinger
// attenuates Speaker streams by -4.25 dB even at max index; +4.0 dB (167) recovers that.
// Once OpenStation's flat 0 dB curve is installed that attenuation is gone, so the channels
// must stay at unity or the +4 dB would push full-scale content into digital clipping.
constexpr int kSy6045sChannelUnityReg = 159;
constexpr int kSy6045sAfCompChannelReg = 167;
constexpr int kTas5825mAnalogUnityReg = 31;
constexpr int kTas5825mDigitalUnityReg = 207;

inline int sy6045s_channel_reg_for_volume_tables(bool flat_curve_active) {
    return flat_curve_active ? kSy6045sChannelUnityReg : kSy6045sAfCompChannelReg;
}

inline int interpolate_piecewise(int pct, const int pts[][2], size_t n) {
    if (pct <= pts[0][0]) return pts[0][1];
    if (pct >= pts[n - 1][0]) return pts[n - 1][1];
    for (size_t i = 0; i + 1 < n; ++i) {
        int x0 = pts[i][0], y0 = pts[i][1];
        int x1 = pts[i + 1][0], y1 = pts[i + 1][1];
        if (pct >= x0 && pct <= x1) {
            int dx = x1 - x0;
            if (dx <= 0) return y1;
            double t = static_cast<double>(pct - x0) / static_cast<double>(dx);
            return static_cast<int>(std::lround(y0 + t * (y1 - y0)));
        }
    }
    return pts[n - 1][1];
}

// Perceptual 0.5 dB-step master register curve calibrated so everyday 15..60%
// sliders deliver full-bodied loudness while preserving headroom up to 100%.
inline int curve_base_speaker_reg(int pct) {
    static constexpr int kCurve[][2] = {
        {0, 3}, {1, 148}, {2, 154}, {5, 165}, {10, 179},
        {20, 195}, {35, 210}, {50, 223}, {70, 237}, {85, 246}, {100, 255}
    };
    return interpolate_piecewise(std::clamp(pct, 0, 100), kCurve, sizeof(kCurve) / sizeof(kCurve[0]));
}

inline int curve_base_headphone_reg(int pct) {
    static constexpr int kCurve[][2] = {
        {0, 0}, {1, 86}, {5, 104}, {10, 118}, {20, 134},
        {35, 150}, {50, 166}, {70, 181}, {85, 189}, {100, 196}
    };
    return interpolate_piecewise(std::clamp(pct, 0, 100), kCurve, sizeof(kCurve) / sizeof(kCurve[0]));
}

inline void compute_amp_curve_regs(int pct, int woofer_trim, int tweeters_trim, int headphone_trim,
                                   int& out_woo, int& out_twe, int& out_hp) {
    int p = std::clamp(pct, 0, 100);
    if (p <= 0) {
        out_woo = 3;
        out_twe = 3;
        out_hp = 0;
        return;
    }
    int base_spk = curve_base_speaker_reg(p);
    int base_hp = curve_base_headphone_reg(p);
    out_woo = std::clamp(base_spk + std::clamp(woofer_trim, -40, 40), 3, 255);
    out_twe = std::clamp(base_spk + std::clamp(tweeters_trim, -40, 40), 3, 255);
    out_hp = std::clamp(base_hp + std::clamp(headphone_trim, -40, 40), 1, 255);
}

inline bool is_openstation_flat_volume_tables(const std::string& xml) {
    return xml.find("OPENSTATION_FLAT_VOLUME_CURVE") != std::string::npos;
}

inline const char* openstation_flat_volume_tables_xml() {
    return R"(<?xml version="1.0" encoding="UTF-8"?>
<!-- OPENSTATION_FLAT_VOLUME_CURVE: prevent Android AudioFlinger double-attenuation on top of hardware amp curve -->
<volumes>
    <reference name="SPEAKER_VOLUME_CURVE_WITH_EQ_HEADROOM">
        <point>1,0</point>
        <point>100,0</point>
    </reference>
    <reference name="SPEAKER_VOLUME_CURVE_DEFAULT">
        <point>1,0</point>
        <point>100,0</point>
    </reference>
    <reference name="HEADSET_VOLUME_CURVE_WITH_EQ_HEADROOM">
        <point>1,0</point>
        <point>100,0</point>
    </reference>
    <reference name="HEADSET_VOLUME_CURVE_DEFAULT">
        <point>1,0</point>
        <point>100,0</point>
    </reference>
</volumes>
)";
}

} // namespace openstation

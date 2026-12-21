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
constexpr int kTas5825mDspUnityReg = 207;
constexpr int kTas5825mUnityOffsetFromSy = 255 - kTas5825mDspUnityReg; // 48 steps = 24.0 dB
constexpr int kTas5825mHeadphoneMaxReg = 55; // PCM1774 +2.0 dB factory ceiling (mixer_paths_tv.xml)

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

// Perceptual 0.5 dB-step master register curve calibrated for smooth indoor control past 10%
// while keeping night-friendly 1% (-65.5 dB) and full 100% (0.0 dB) headroom.
inline int curve_base_speaker_reg(int pct) {
    static constexpr int kCurve[][2] = {
        {0, 3}, {1, 124}, {2, 134}, {5, 152}, {10, 173},
        {20, 185}, {35, 200}, {50, 215}, {70, 232}, {85, 244}, {100, 255}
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

// Android 9's DEFAULT_MEDIA_VOLUME_CURVE for AUDIO_DEVICE_OUT_AUX_DIGITAL (0x400)
// drops steeply: (1, -58 dB), (20, -40 dB), (60, -17 dB), (100, 0 dB).
// When routing exclusively over HDMI, lift the low/mid range smoothly so TV volume
// matches standard HDMI sources without cranking the TV above 50%, while keeping
// 0% muted, 100% at unity (0 dB), and strictly monotonic steps throughout.
inline int hdmi_volume_index_for_pct(int pct, bool compensate) {
    const int p = std::clamp(pct, 0, 100);
    if (p <= 0) return 0;
    if (!compensate) return p;
    static constexpr int kHdmiCurve[][2] = {
        {0, 0}, {1, 24}, {5, 36}, {10, 46}, {20, 58},
        {35, 70}, {50, 80}, {70, 90}, {85, 96}, {100, 100}
    };
    return interpolate_piecewise(p, kHdmiCurve, sizeof(kHdmiCurve) / sizeof(kHdmiCurve[0]));
}

inline void compute_amp_curve_regs(int pct, int woofer_trim, int tweeters_trim, int headphone_trim,
                                   int& out_woo, int& out_twe, int& out_hp,
                                   int extra_spk_steps = 0, int extra_hp_steps = 0) {
    int p = std::clamp(pct, 0, 100);
    if (p <= 0) {
        out_woo = 3;
        out_twe = 3;
        out_hp = 0;
        return;
    }
    int base_spk = curve_base_speaker_reg(p) + std::min(0, extra_spk_steps);
    int base_hp = curve_base_headphone_reg(p) + std::min(0, extra_hp_steps);
    out_woo = std::clamp(base_spk + std::clamp(woofer_trim, -40, 40), 3, 255);
    out_twe = std::clamp(base_spk + std::clamp(tweeters_trim, -40, 40), 3, 255);
    out_hp = std::clamp(base_hp + std::clamp(headphone_trim, -40, 40), 1, 255);
}

// Factory PCM1774 HPA register curve (0..63) matching YAOSX stock hardvol_ti.xml + mixer_paths_tv.xml:
//   per2db: 1% -> -42.5 dB, 10% -> -42.05 dB, 30% -> -32.1 dB, 50% -> -22.2 dB, 70% -> -12.35 dB, 100% -> +2.0 dB
//   db2val: -70 dB -> 0, -42 dB -> 7, -24 dB -> 16, -11 dB -> 29, +6 dB -> 63
inline int curve_tas5825m_headphone_hpa_reg(int pct) {
    static constexpr int kPcm1774Curve[][2] = {
        {0, 0}, {1, 7}, {10, 7}, {20, 9}, {30, 12},
        {40, 15}, {50, 18}, {60, 23}, {70, 28}, {80, 33}, {90, 40}, {100, kTas5825mHeadphoneMaxReg}
    };
    return interpolate_piecewise(std::clamp(pct, 0, 100), kPcm1774Curve,
                                 sizeof(kPcm1774Curve) / sizeof(kPcm1774Curve[0]));
}

// Revision 0008 (g12a_s905x2_pvt, dual TI TAS5825M + PCM1774):
//   - 2-004c ("Tweeters", tas5825m-mihi-pvt.bin, 15,370 B) runs the full 2.1 PurePath DSP
//     (SmartBass dynamic equal-loudness contour + active crossover + DRC) and feeds 2-004d
//     ("Woofer", tas5825m-lo-pvt.bin, 22 B PBTL power stage) via SDOUT.
//   - Tweeters DSP Playback Volume Q9.23 RAM table has 0.0 dB unity at 207 (255 = +24.0 dB!).
//     Shifting the 0.5 dB/step speaker curve by -48 steps maps 100% -> 207 (0.0 dB), 50% -> 167 (-20.0 dB),
//     10% -> 125 (-41.0 dB), 1% -> 76 (-65.5 dB), feeding SmartBass at its exact calibrated input range.
//   - Woofer DSP Playback Volume MUST NOT be written (2-004d runs TI default ROM without custom PurePath RAM).
//     Relative woofer-vs-tweeter balance uses 2-004d's hardware Woofer Digital Playback Volume (reg 0x4C, unity=207).
inline void compute_tas5825m_amp_regs(int pct, int woofer_trim, int tweeters_trim, int headphone_trim,
                                      int& out_twe_dsp, int& out_woo_dig, int& out_hp_hpa,
                                      int extra_spk_steps = 0, int extra_hp_steps = 0) {
    const int p = std::clamp(pct, 0, 100);
    if (p <= 0) {
        out_twe_dsp = 0;
        out_woo_dig = 0;
        out_hp_hpa = 0;
        return;
    }
    const int base_ti_dsp =
        std::clamp(curve_base_speaker_reg(p) - kTas5825mUnityOffsetFromSy + std::min(0, extra_spk_steps),
                   1, kTas5825mDspUnityReg);
    const int w_trim = std::clamp(woofer_trim, -40, 40);
    const int t_trim = std::clamp(tweeters_trim, -40, 40);
    const int h_trim = std::clamp(headphone_trim, -40, 40);
    // Cap PurePath input at +6.0 dB (219) even with maximum positive trim to prevent +24 dB DSP clipping.
    out_twe_dsp = std::clamp(base_ti_dsp + t_trim, 1, kTas5825mDspUnityReg + 12);
    const int applied_twe_delta = out_twe_dsp - base_ti_dsp;
    out_woo_dig = std::clamp(kTas5825mDigitalUnityReg + w_trim - applied_twe_delta, 1, kTas5825mDigitalUnityReg + 16);
    // PCM1774 HPA uses ~1 dB/step near the top end; convert 0.5 dB trim steps to HPA steps.
    const int hp_delta = (h_trim + std::min(0, extra_hp_steps)) / 2;
    out_hp_hpa = std::clamp(curve_tas5825m_headphone_hpa_reg(p) + hp_delta, 1, 63);
}

// ---- "Плавная громкость" plugin (`volume_curve`): quiet low end ----
// The stock curve jumps from mute straight to -65.5 dB at 1% (SY6045S master: -127.5 dB + 0.5 dB/step),
// which users find loud at the bottom of the slider. The plugin adds extra attenuation that is
// strongest at 1% and fades out smoothly (quadratic ease) until `blend_pct`, where the stock curve
// takes over again, so the whole slider stays monotonic with no steps or jumps.
constexpr int kQuietFloorDbMin = -48;
constexpr int kQuietFloorDbMax = -6;
constexpr int kQuietBlendPctMin = 15;
constexpr int kQuietBlendPctMax = 100;

struct QuietLowEnd {
    bool enabled = false;
    int floor_db = -24;   // extra dB at 1% (kQuietFloorDbMin..kQuietFloorDbMax)
    int blend_pct = 50;   // stock curve again from this percent on
};

inline QuietLowEnd clamp_quiet_low_end(QuietLowEnd q) {
    q.floor_db = std::clamp(q.floor_db, kQuietFloorDbMin, kQuietFloorDbMax);
    q.blend_pct = std::clamp(q.blend_pct, kQuietBlendPctMin, kQuietBlendPctMax);
    return q;
}

/** Extra attenuation in 0.5 dB register steps (<= 0) for `pct`; 0 when disabled, muted or past the blend. */
inline int quiet_low_end_extra_steps(int pct, const QuietLowEnd& raw) {
    if (!raw.enabled || pct <= 0) return 0;
    const QuietLowEnd q = clamp_quiet_low_end(raw);
    if (pct >= q.blend_pct) return 0;
    const double t = static_cast<double>(q.blend_pct - pct) / static_cast<double>(q.blend_pct - 1);
    return static_cast<int>(std::lround(static_cast<double>(q.floor_db) * 2.0 * t * t));
}

// On SY6045S the extra attenuation is split between the master and the Ch1/Ch2 channel volume, two
// independent attenuators in the amp, so the quiet end does not depend on the master stage alone.
// TI TAS5825M boards and headphones take all of it on their single volume control.
inline int quiet_master_share_steps(int extra_steps, bool split_to_channels) {
    return split_to_channels ? extra_steps / 2 : extra_steps;
}
inline int quiet_channel_share_steps(int extra_steps, bool split_to_channels) {
    return split_to_channels ? extra_steps - extra_steps / 2 : 0;
}

/** Speaker level at `pct` relative to full scale in dB (stock curve + quiet low end, no trims). */
inline double speaker_level_db(int pct, const QuietLowEnd& q) {
    if (pct <= 0) return -127.5;
    return (curve_base_speaker_reg(pct) - 255) * 0.5 + quiet_low_end_extra_steps(pct, q) * 0.5;
}

// Structural check preventing cross-file corruption (e.g. audio_policy_volumes.xml written
// or bind-mounted onto device_volume_tables.xml, which wipes all SPEAKER_VOLUME_CURVE_* points).
inline bool is_valid_device_volume_tables_xml(const std::string& xml) {
    if (xml.find("<volumes>") == std::string::npos || xml.find("</volumes>") == std::string::npos) {
        return false;
    }
    if (xml.find("<volume ") != std::string::npos || xml.find("<volume\t") != std::string::npos) {
        return false;
    }
    return xml.find("name=\"SPEAKER_VOLUME_CURVE_DEFAULT\"") != std::string::npos &&
           xml.find("name=\"SPEAKER_VOLUME_CURVE_WITH_EQ_HEADROOM\"") != std::string::npos &&
           xml.find("name=\"HEADSET_VOLUME_CURVE_DEFAULT\"") != std::string::npos &&
           xml.find("name=\"HEADSET_VOLUME_CURVE_WITH_EQ_HEADROOM\"") != std::string::npos;
}

inline bool is_openstation_flat_volume_tables(const std::string& xml) {
    return is_valid_device_volume_tables_xml(xml) &&
           xml.find("OPENSTATION_FLAT_VOLUME_CURVE") != std::string::npos;
}

inline bool is_openstation_hdmi_volume_table_defined(const std::string& xml) {
    if (!is_valid_device_volume_tables_xml(xml)) return false;
    size_t pos = 0;
    while ((pos = xml.find("<reference", pos)) != std::string::npos) {
        const auto end = xml.find('>', pos);
        if (end == std::string::npos) return false;
        const auto tag = xml.substr(pos, end - pos + 1);
        if ((tag.find("name=\"OPENSTATION_HDMI_MEDIA_VOLUME_CURVE\"") != std::string::npos ||
             tag.find("name='OPENSTATION_HDMI_MEDIA_VOLUME_CURVE'") != std::string::npos) &&
            xml.find("</reference>", end) != std::string::npos) {
            return true;
        }
        pos = end + 1;
    }
    return false;
}

inline bool find_hdmi_music_volume_tag(const std::string& xml, size_t& out_start, size_t& out_end) {
    size_t pos = 0;
    while ((pos = xml.find("<volume", pos)) != std::string::npos) {
        const size_t end = xml.find('>', pos);
        if (end == std::string::npos) break;
        const std::string tag = xml.substr(pos, end - pos + 1);
        if (tag.find("stream=\"AUDIO_STREAM_MUSIC\"") != std::string::npos &&
            tag.find("deviceCategory=\"DEVICE_CATEGORY_EXT_MEDIA\"") != std::string::npos) {
            out_start = pos;
            out_end = end + 1;
            return true;
        }
        pos = end + 1;
    }
    return false;
}

inline bool is_valid_audio_policy_volumes_xml(const std::string& xml) {
    if (xml.find("<volumes>") == std::string::npos || xml.find("</volumes>") == std::string::npos) {
        return false;
    }
    if (xml.find("name=\"SPEAKER_VOLUME_CURVE_DEFAULT\"") != std::string::npos) {
        return false;
    }
    size_t s = 0, e = 0;
    return find_hdmi_music_volume_tag(xml, s, e);
}

inline bool is_openstation_hdmi_policy_patched(const std::string& audio_policy_volumes_xml) {
    if (!is_valid_audio_policy_volumes_xml(audio_policy_volumes_xml)) return false;
    size_t start = 0, end = 0;
    if (!find_hdmi_music_volume_tag(audio_policy_volumes_xml, start, end)) return false;
    const std::string tag = audio_policy_volumes_xml.substr(start, end - start);
    return tag.find("ref=\"OPENSTATION_HDMI_MEDIA_VOLUME_CURVE\"") != std::string::npos;
}

// Rewrites only stock AUDIO_STREAM_MUSIC / DEVICE_CATEGORY_EXT_MEDIA -> DEFAULT_MEDIA_VOLUME_CURVE
// to OPENSTATION_HDMI_MEDIA_VOLUME_CURVE so Android's AudioPolicyManager applies the TV-aligned
// curve natively without index fighting or volume-step stutters. Leaves FULL_SCALE_VOLUME_CURVE
// (e.g. extras/hdmi-max) and custom curves untouched.
inline bool patch_audio_policy_volumes_for_hdmi(const std::string& xml, std::string& out_xml) {
    out_xml.clear();
    if (!is_valid_audio_policy_volumes_xml(xml)) return false;
    size_t start = 0, end = 0;
    if (!find_hdmi_music_volume_tag(xml, start, end)) return false;
    const std::string tag = xml.substr(start, end - start);
    static constexpr const char* kStockRef = "ref=\"DEFAULT_MEDIA_VOLUME_CURVE\"";
    static constexpr const char* kNewRef = "ref=\"OPENSTATION_HDMI_MEDIA_VOLUME_CURVE\"";
    const size_t ref_pos = tag.find(kStockRef);
    if (ref_pos == std::string::npos) return false;
    std::string patched_tag = tag;
    patched_tag.replace(ref_pos, std::char_traits<char>::length(kStockRef), kNewRef);
    out_xml.reserve(xml.size() + 32);
    out_xml.append(xml, 0, start);
    out_xml.append(patched_tag);
    out_xml.append(xml, end, std::string::npos);
    return true;
}

inline const char* openstation_flat_volume_tables_xml() {
    return R"(<?xml version="1.0" encoding="UTF-8"?>
<!-- OPENSTATION_FLAT_VOLUME_CURVE: prevent Android AudioFlinger double-attenuation on top of hardware amp curve; align HDMI media curve for TV -->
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
    <reference name="OPENSTATION_HDMI_MEDIA_VOLUME_CURVE">
        <point>1,-3800</point>
        <point>10,-2500</point>
        <point>20,-1800</point>
        <point>50,-850</point>
        <point>70,-425</point>
        <point>100,0</point>
    </reference>
</volumes>
)";
}

inline const char* stock_yaosx_device_volume_tables_xml() {
    return R"(<?xml version="1.0" encoding="UTF-8"?>
<volumes>
    <reference name="SPEAKER_VOLUME_CURVE_WITH_EQ_HEADROOM">
        <point>1,-6250</point>
        <point>20,-4575</point>
        <point>60,-2450</point>
        <point>100,-875</point>
    </reference>
    <reference name="SPEAKER_VOLUME_CURVE_DEFAULT">
        <point>1,-5800</point>
        <point>20,-4125</point>
        <point>60,-2000</point>
        <point>100,-425</point>
    </reference>
    <reference name="HEADSET_VOLUME_CURVE_WITH_EQ_HEADROOM">
        <point>1,-5400</point>
        <point>33,-3950</point>
        <point>66,-2475</point>
        <point>100,-950</point>
    </reference>
    <reference name="HEADSET_VOLUME_CURVE_DEFAULT">
        <point>1,-4950</point>
        <point>33,-3500</point>
        <point>66,-2025</point>
        <point>100,-500</point>
    </reference>
</volumes>
)";
}

} // namespace openstation

#include "hw/hardvol_curves.hpp"

#include <cassert>
#include <string>

int main() {
    using namespace openstation;

    // Ergonomic speaker curve endpoints and midpoints
    assert(curve_base_speaker_reg(0) == 3);
    assert(curve_base_speaker_reg(1) == 124);
    assert(curve_base_speaker_reg(10) == 173);
    assert(curve_base_speaker_reg(20) == 185);
    assert(curve_base_speaker_reg(50) == 215);
    assert(curve_base_speaker_reg(100) == 255);

    // Out-of-bounds clamping & monotonic non-decreasing behavior across 0..100%
    assert(curve_base_speaker_reg(-10) == 3);
    assert(curve_base_speaker_reg(150) == 255);
    assert(curve_base_headphone_reg(0) == 0);
    assert(curve_base_headphone_reg(100) == 196);
    for (int p = 1; p <= 100; ++p) {
        assert(curve_base_speaker_reg(p) >= curve_base_speaker_reg(p - 1));
        assert(curve_base_headphone_reg(p) >= curve_base_headphone_reg(p - 1));
    }
    // Smooth progression after 10%: each 1% step stays within <= 2 register steps (1.0 dB).
    for (int p = 11; p <= 100; ++p) {
        assert(curve_base_speaker_reg(p) - curve_base_speaker_reg(p - 1) <= 2);
    }

    // Channel unity / AudioFlinger -4.25 dB compensation constants
    assert(kSy6045sChannelUnityReg == 159);
    assert(kSy6045sAfCompChannelReg == 167);
    assert(kTas5825mAnalogUnityReg == 31);
    assert(kTas5825mDigitalUnityReg == 207);

    // Trim computation and saturation clamping
    int woo = -1, twe = -1, hp = -1;
    compute_amp_curve_regs(0, 12, -8, 15, woo, twe, hp);
    assert(woo == 3 && twe == 3 && hp == 0);

    compute_amp_curve_regs(50, 0, 0, 0, woo, twe, hp);
    assert(woo == 215 && twe == 215 && hp == 166);

    compute_amp_curve_regs(100, 40, -40, 40, woo, twe, hp);
    assert(woo == 255 && twe == 215 && hp == 236);

    compute_amp_curve_regs(1, -100, 100, -100, woo, twe, hp);
    assert(woo == 84 && twe == 164 && hp == 46);

    // Flat Android device_volume_tables.xml marker and curves (including native HDMI TV curve)
    const std::string flat_xml = openstation_flat_volume_tables_xml();
    assert(is_openstation_flat_volume_tables(flat_xml));
    assert(is_openstation_hdmi_volume_table_defined(flat_xml));
    assert(flat_xml.find("SPEAKER_VOLUME_CURVE_DEFAULT") != std::string::npos);
    assert(flat_xml.find("SPEAKER_VOLUME_CURVE_WITH_EQ_HEADROOM") != std::string::npos);
    assert(flat_xml.find("HEADSET_VOLUME_CURVE_DEFAULT") != std::string::npos);
    assert(flat_xml.find("HEADSET_VOLUME_CURVE_WITH_EQ_HEADROOM") != std::string::npos);
    assert(flat_xml.find("OPENSTATION_HDMI_MEDIA_VOLUME_CURVE") != std::string::npos);
    assert(flat_xml.find("<point>20,-1800</point>") != std::string::npos);
    assert(flat_xml.find("<point>1,0</point>") != std::string::npos);
    assert(flat_xml.find("<point>100,0</point>") != std::string::npos);

    const std::string stock_xml =
        "<volumes><reference name=\"SPEAKER_VOLUME_CURVE_DEFAULT\">"
        "<point>20,-4125</point><point>100,-425</point></reference></volumes>";
    assert(!is_openstation_flat_volume_tables(stock_xml));
    assert(!is_openstation_hdmi_volume_table_defined(stock_xml));

    // Patching stock multi-line /vendor/etc/audio_policy_volumes.xml rewrites only
    // AUDIO_STREAM_MUSIC / DEVICE_CATEGORY_EXT_MEDIA -> OPENSTATION_HDMI_MEDIA_VOLUME_CURVE.
    const std::string stock_policy =
        "<volumes>\n"
        "    <volume stream=\"AUDIO_STREAM_MUSIC\" deviceCategory=\"DEVICE_CATEGORY_EARPIECE\"\n"
        "                                        ref=\"DEFAULT_MEDIA_VOLUME_CURVE\"/>\n"
        "    <volume stream=\"AUDIO_STREAM_MUSIC\" deviceCategory=\"DEVICE_CATEGORY_EXT_MEDIA\"\n"
        "                                        ref=\"DEFAULT_MEDIA_VOLUME_CURVE\"/>\n"
        "</volumes>\n";
    assert(!is_openstation_hdmi_policy_patched(stock_policy));
    std::string patched_policy;
    assert(patch_audio_policy_volumes_for_hdmi(stock_policy, patched_policy));
    assert(is_openstation_hdmi_policy_patched(patched_policy));
    // Earpiece entry stays untouched; only EXT_MEDIA switches to OPENSTATION_HDMI_MEDIA_VOLUME_CURVE.
    assert(patched_policy.find("DEVICE_CATEGORY_EARPIECE\"\n                                        ref=\"DEFAULT_MEDIA_VOLUME_CURVE\"") != std::string::npos);
    // Patching is idempotent.
    std::string patched_again;
    assert(!patch_audio_policy_volumes_for_hdmi(patched_policy, patched_again));
    // extras/hdmi-max FULL_SCALE_VOLUME_CURVE must never be overwritten.
    const std::string hdmi_max_policy =
        "<volumes>\n"
        "    <volume stream=\"AUDIO_STREAM_MUSIC\" deviceCategory=\"DEVICE_CATEGORY_EXT_MEDIA\"\n"
        "                                        ref=\"FULL_SCALE_VOLUME_CURVE\"/>\n"
        "</volumes>\n";
    assert(!is_openstation_hdmi_policy_patched(hdmi_max_policy));
    assert(!patch_audio_policy_volumes_for_hdmi(hdmi_max_policy, patched_again));

    // HDMI AudioPolicy volume curve: aligned for TV level when compensating, pass-through otherwise.
    assert(hdmi_volume_index_for_pct(0, true) == 0);
    assert(hdmi_volume_index_for_pct(0, false) == 0);
    assert(hdmi_volume_index_for_pct(1, true) == 24);
    assert(hdmi_volume_index_for_pct(20, true) == 58);
    assert(hdmi_volume_index_for_pct(50, true) == 80);
    assert(hdmi_volume_index_for_pct(100, true) == 100);
    for (int p = 1; p <= 100; ++p) {
        const int comp = hdmi_volume_index_for_pct(p, true);
        assert(comp >= p && comp <= 100);
        assert(comp >= hdmi_volume_index_for_pct(p - 1, true));
        assert(hdmi_volume_index_for_pct(p, false) == p);
    }

    return 0;
}

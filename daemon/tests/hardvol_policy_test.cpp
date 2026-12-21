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
    assert(is_valid_device_volume_tables_xml(flat_xml));
    assert(is_openstation_flat_volume_tables(flat_xml));
    assert(is_openstation_hdmi_volume_table_defined(flat_xml));
    assert(is_valid_device_volume_tables_xml(stock_yaosx_device_volume_tables_xml()));
    assert(!is_openstation_flat_volume_tables(stock_yaosx_device_volume_tables_xml()));

    // TI TAS5825M (revision 0008) 2.1 PurePath DSP curve (unity = 207, NEVER 255 = +24 dB)
    int ti_twe = -1, ti_woo = -1, ti_hp = -1;
    compute_tas5825m_amp_regs(0, 0, 0, 0, ti_twe, ti_woo, ti_hp);
    assert(ti_twe == 0 && ti_woo == 0 && ti_hp == 0);
    compute_tas5825m_amp_regs(1, 0, 0, 0, ti_twe, ti_woo, ti_hp);
    assert(ti_twe == 76 && ti_woo == 207 && ti_hp == 7); // -65.5 dB on 2.1 PurePath, -42.5 dB HPA
    compute_tas5825m_amp_regs(5, 0, 0, 0, ti_twe, ti_woo, ti_hp);
    assert(ti_twe == 104 && ti_woo == 207); // -51.5 dB (smooth quiet listening at 3-7%)
    compute_tas5825m_amp_regs(50, 0, 0, 0, ti_twe, ti_woo, ti_hp);
    assert(ti_twe == 167 && ti_woo == 207 && ti_hp == 18); // -20.0 dB
    compute_tas5825m_amp_regs(100, 0, 0, 0, ti_twe, ti_woo, ti_hp);
    assert(ti_twe == 207 && ti_woo == 207 && ti_hp == 55); // exact 0.0 dB unity (no +24 dB overdrive)
    // Independent woofer vs tweeter trim on 0008 without corrupting 2-004d ROM DSP RAM:
    compute_tas5825m_amp_regs(50, 6, -4, 0, ti_twe, ti_woo, ti_hp);
    assert(ti_twe == 163 && ti_woo == 217); // Tweeters -2 dB (163), net Woofer = -2 + 5 = +3 dB
    for (int p = 1; p <= 100; ++p) {
        int prev_t = 0, prev_w = 0, prev_h = 0;
        int cur_t = 0, cur_w = 0, cur_h = 0;
        compute_tas5825m_amp_regs(p - 1, 0, 0, 0, prev_t, prev_w, prev_h);
        compute_tas5825m_amp_regs(p, 0, 0, 0, cur_t, cur_w, cur_h);
        assert(cur_t >= prev_t && cur_t <= kTas5825mDspUnityReg);
        assert(cur_h >= prev_h && cur_h <= kTas5825mHeadphoneMaxReg);
    }
    assert(flat_xml.find("SPEAKER_VOLUME_CURVE_DEFAULT") != std::string::npos);
    assert(flat_xml.find("SPEAKER_VOLUME_CURVE_WITH_EQ_HEADROOM") != std::string::npos);
    assert(flat_xml.find("HEADSET_VOLUME_CURVE_DEFAULT") != std::string::npos);
    assert(flat_xml.find("HEADSET_VOLUME_CURVE_WITH_EQ_HEADROOM") != std::string::npos);
    assert(flat_xml.find("OPENSTATION_HDMI_MEDIA_VOLUME_CURVE") != std::string::npos);
    assert(flat_xml.find("<point>20,-1800</point>") != std::string::npos);
    assert(flat_xml.find("<point>1,0</point>") != std::string::npos);
    assert(flat_xml.find("<point>100,0</point>") != std::string::npos);

    const std::string stock_xml = stock_yaosx_device_volume_tables_xml();
    assert(is_valid_device_volume_tables_xml(stock_xml));
    assert(!is_openstation_flat_volume_tables(stock_xml));
    assert(!is_openstation_hdmi_volume_table_defined(stock_xml));
    // A reference-only policy can contain the marker after a failed migration.
    // It must not be accepted as the installed volume-table definitions.
    const std::string reference_only =
        "<volumes><volume stream=\"AUDIO_STREAM_MUSIC\" "
        "ref=\"OPENSTATION_HDMI_MEDIA_VOLUME_CURVE\"/></volumes>";
    assert(!is_openstation_flat_volume_tables(reference_only));
    assert(!is_openstation_hdmi_volume_table_defined(reference_only));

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
    // Cross-file corruption guard: audio_policy_volumes.xml content inside device_volume_tables.xml
    // MUST be rejected as invalid even though it mentions OPENSTATION_HDMI_MEDIA_VOLUME_CURVE!
    assert(!is_valid_device_volume_tables_xml(patched_policy));
    assert(!is_openstation_flat_volume_tables(patched_policy));
    assert(!is_openstation_hdmi_volume_table_defined(patched_policy));
    assert(!is_valid_audio_policy_volumes_xml(flat_xml));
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

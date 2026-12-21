#pragma once

#include "config.hpp"
#include "hw/alsa_mixer.hpp"
#include "hw/hardvol_curves.hpp"
#include "hw/hw_bus_probe.hpp"
#include "utils/json_min.hpp"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>

namespace openstation {

void repair_wireless_hardware_if_needed();
bool repair_jtag_audio_conflict_if_needed();
void startup_wireless_hardware();

bool ensure_hardvol_passthrough_active(AlsaMixer& mixer);
bool ensure_hwcomposer_video_scaling_fix_active();
// True when /vendor/etc/device_volume_tables.xml carries OpenStation's flat 0 dB curve.
bool android_flat_volume_curve_active();
// True when /vendor/etc/device_volume_tables.xml + /vendor/etc/audio_policy_volumes.xml carry
// OpenStation's native TV-aligned HDMI curve (OPENSTATION_HDMI_MEDIA_VOLUME_CURVE).
bool android_hdmi_volume_curve_active();
// Quiet low end of the volume curve ("Плавная громкость" plugin); thread-safe.
void set_quiet_low_end(const QuietLowEnd& q);
QuietLowEnd get_quiet_low_end();
// SY6045S Ch1/Ch2 register for `pct`: `base_reg` plus the channel share of the quiet low end.
int sy6045s_channel_reg_for_pct(int base_reg, int pct);
// Master/DSP and headphone registers for `pct` (trims + quiet low end). `split_to_channels`: SY6045S
// boards put half of the quiet low end on the Ch1/Ch2 volume (see sy6045s_channel_reg_for_pct).
void compute_amp_curve(int pct, const AudioConfig& acfg, int& out_woo, int& out_twe, int& out_hp,
                       bool split_to_channels);
void compute_tas5825m_curve(int pct, const AudioConfig& acfg, int& out_twe_dsp, int& out_woo_dig, int& out_hp_hpa);
bool read_android_setting_from_xml(const std::string& xml, const std::string& key, int& out_val);
void probe_android_stream_music(const std::string& route, bool hp_plugged, int& out_pct, int& out_max);

} // namespace openstation

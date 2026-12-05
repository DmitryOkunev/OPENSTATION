#pragma once

#include "config.hpp"
#include "hw/alsa_mixer.hpp"
#include "hw/hardvol_curves.hpp"
#include "hw/misc_repair.hpp"
#include "utils/json_min.hpp"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>

namespace openstation {

struct MiscRepairUiState {
    std::mutex mu;
    hw::MiscRepairReport report;
    bool initialized = false;
    bool dismissed = false;
    bool flashing = false;
    std::string flash_status;
    std::string flash_error;
};

extern MiscRepairUiState g_misc_repair_state;

void repair_wireless_hardware_if_needed();
bool repair_jtag_audio_conflict_if_needed();
hw::MiscRepairReport refresh_misc_repair_status(bool allow_power_up);
json::Value build_misc_repair_json(int64_t uptime_sec);
void startup_misc_and_wireless_hardware();

bool ensure_hardvol_passthrough_active(AlsaMixer& mixer);
// True when /vendor/etc/device_volume_tables.xml carries OpenStation's flat 0 dB curve.
bool android_flat_volume_curve_active();
void compute_amp_curve(int pct, const AudioConfig& acfg, int& out_woo, int& out_twe, int& out_hp);
bool read_android_setting_from_xml(const std::string& xml, const std::string& key, int& out_val);
void probe_android_stream_music(const std::string& route, bool hp_plugged, int& out_pct, int& out_max);

} // namespace openstation

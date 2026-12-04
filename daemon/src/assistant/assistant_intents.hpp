#pragma once

#include "utils/text.hpp"

#include <string>

namespace openstation {

// Input is already lower-cased by the transcript handler. Match only short,
// unambiguous requests; named devices must continue through the normal path.
inline bool is_assistant_stop_request(const std::string& text) {
    std::string normalized;
    for (unsigned char ch : text) {
        if (ch == ',' || ch == '.' || ch == '!' || ch == '?' || ch == '\n' || ch == '\t' || ch == ' ') {
            if (!normalized.empty() && normalized.back() != ' ') normalized += ' ';
        } else {
            normalized += static_cast<char>(ch);
        }
    }
    if (!normalized.empty() && normalized.back() == ' ') normalized.pop_back();
    return normalized == "выключись" || normalized == "алиса выключись" ||
           normalized == "выключись пожалуйста" || normalized == "алиса выключись пожалуйста" ||
           normalized == "пожалуйста выключись" || normalized == "алиса пожалуйста выключись";
}

inline bool block_power_tool_for_stop(bool stop_requested, const std::string& tool) {
    return stop_requested && (tool == "tv_hdmi_cec" || tool == "remote_control" || tool == "device_power");
}

inline bool block_music_tool_for_dictation(const std::string& transcript, const std::string& tool) {
    if (tool != "music_control" && tool != "radio_control") return false;
    auto text = ascii_and_ru_lower(transcript);
    const auto trim_start = [&]() {
        const auto start = text.find_first_not_of(" ,.:!?\t\r\n");
        text.erase(0, start);
    };
    trim_start();
    if (text.rfind("алиса ", 0) == 0 || text.rfind("алиса,", 0) == 0) {
        text.erase(0, std::string("алиса").size());
        trim_start();
    }
    for (const std::string prefix : {"повтори мои слова", "повтори за мной", "прочитай вслух", "скажи дословно"}) {
        if (text.rfind(prefix, 0) == 0 &&
            (text.size() == prefix.size() || std::string(" ,.:!?\t\r\n").find(text[prefix.size()]) != std::string::npos))
            return true;
    }
    return false;
}

inline std::string normalize_device_power_action(const std::string& raw) {
    if (raw == "wake" || raw == "wakeup" || raw == "wake_screen" || raw == "screen_on") {
        return "screen_wake";
    }
    if (raw == "sleep" || raw == "sleep_screen" || raw == "screen_off") {
        return "screen_sleep";
    }
    if (raw == "restart" || raw == "restart_daemon" || raw == "reboot_daemon" ||
        raw == "reload_daemon" || raw == "restart_service") {
        return "restart_daemon";
    }
    return raw;
}

} // namespace openstation

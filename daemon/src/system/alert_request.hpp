#pragma once
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <vector>

namespace openstation {

inline std::string alarm_trim_copy(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

inline std::string alarm_utf8_lower(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            out.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : static_cast<char>(c));
            ++i;
            continue;
        }
        if (i + 1 < s.size()) {
            const unsigned char c2 = static_cast<unsigned char>(s[i + 1]);
            if (c == 0xD0 && c2 >= 0x90 && c2 <= 0x9F) {
                out.push_back(static_cast<char>(0xD0));
                out.push_back(static_cast<char>(c2 + 0x20));
                i += 2;
                continue;
            }
            if (c == 0xD0 && c2 >= 0xA0 && c2 <= 0xAF) {
                out.push_back(static_cast<char>(0xD1));
                out.push_back(static_cast<char>(c2 - 0x20));
                i += 2;
                continue;
            }
            if (c == 0xD0 && c2 == 0x81) {
                out.push_back(static_cast<char>(0xD1));
                out.push_back(static_cast<char>(0x91));
                i += 2;
                continue;
            }
        }
        out.push_back(static_cast<char>(c));
        ++i;
    }
    return out;
}

// Generic stops may silence either signal. Explicit targets are checked under
// the ringing-state lock so a newly started signal of the other kind survives.
enum class AlarmTarget { Any, Timer, Alarm };

inline bool alert_digits(const std::string& value) {
    return !value.empty() && value.find_first_not_of("0123456789") == std::string::npos;
}

// Accept an explicit clock time only. atoi("x") would otherwise cancel midnight.
inline std::string alert_time(const std::string& raw) {
    const auto colon = raw.find(':');
    if ((colon != 1 && colon != 2) || raw.size() != colon + 3 ||
        !alert_digits(raw.substr(0,colon)) || !alert_digits(raw.substr(colon+1))) return {};
    const std::string time = colon == 1 ? "0"+raw : raw;
    return time.substr(0,2) <= "23" && time[3] <= '5' ? time : std::string();
}

inline bool all_alerts(const std::string& q) {
    return q == "all" || q == "все" || q == "*" || q == "все таймеры" || q == "все будильники";
}

struct AlertRequest {
    AlarmTarget kind = AlarmTarget::Any;
    std::string target;
    bool valid = true;

    bool matches_ring(bool timer, int id, const std::string& label, const std::string& time) const {
        if (!valid || (kind != AlarmTarget::Any && (kind == AlarmTarget::Timer) != timer)) return false;
        if (target.empty() || all_alerts(target)) return true;
        if (alert_digits(target)) return target == std::to_string(id);
        if (!timer && !time.empty() && alert_time(target) == time) return true;
        return target == alarm_utf8_lower(alarm_trim_copy(label));
    }
};

// IDs and clock times are never substring queries. A single target may
// remove one entry only, preferring exact labels to a unique partial match.
template<class T, class Rank>
int erase_unique_alert(std::vector<T>& entries, Rank rank) {
    int best = 0;
    auto selected = entries.end();
    for (auto it = entries.begin(); it != entries.end(); ++it) {
        const int score = rank(*it);
        if (score > best) { best = score; selected = it; }
        else if (score == best) selected = entries.end();
    }
    if (selected == entries.end()) return 0;
    entries.erase(selected);
    return 1;
}

inline int alert_label_rank(const std::string& label, const std::string& lower) {
    const auto value = alarm_utf8_lower(alarm_trim_copy(label));
    return value == lower ? 2 : value.find(lower) != std::string::npos ? 1 : 0;
}

} // namespace openstation

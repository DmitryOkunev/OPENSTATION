#pragma once

#include "config.hpp"
#include "system/alert_request.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

namespace openstation {

// Alarm clock scheduling (pure). An alarm minute must not be lost when the checking loop stalls
// or the daemon restarts around it (an OTA restart takes up to ~90 s), and it must not ring twice
// when a restarted daemon looks back over minutes the previous instance already handled.

inline constexpr int64_t kAlarmCatchUpMinutes = 5;

// First epoch-minute to examine on this tick: everything after the last examined minute, but
// never further back than the catch-up window (also on the first tick after start).
inline int64_t alarm_scan_from(int64_t last_checked_minute, int64_t now_minute,
                               int64_t catch_up = kAlarmCatchUpMinutes) {
    const int64_t floor_minute = now_minute - catch_up;
    if (last_checked_minute < 0) return floor_minute;
    return std::max(last_checked_minute + 1, floor_minute);
}

inline bool alarm_is_one_shot(const AlarmEntry& a) {
    return std::none_of(a.days.begin(), a.days.end(), [](bool b) { return b; });
}

// Does `a` ring at local time `lt` (tm_wday: Sun=0)?
inline bool alarm_matches(const AlarmEntry& a, const struct tm& lt) {
    if (!a.enabled) return false;
    char hhmm[8];
    std::snprintf(hhmm, sizeof(hhmm), "%02d:%02d", lt.tm_hour, lt.tm_min);
    if (a.time != hhmm) return false;
    const int dow = (lt.tm_wday + 6) % 7;  // Mon=0..Sun=6
    return alarm_is_one_shot(a) || a.days[static_cast<size_t>(dow)];
}

struct AlarmFired {
    int id = 0;
    int64_t minute = 0;  // epoch minute the alarm was due
};

inline bool alarm_already_fired(const std::vector<AlarmFired>& fired, int id, int64_t minute) {
    return std::any_of(fired.begin(), fired.end(),
                       [&](const AlarmFired& f) { return f.id == id && f.minute == minute; });
}

// Keeps only records that can still matter for the catch-up window.
inline void alarm_prune_fired(std::vector<AlarmFired>& fired, int64_t now_minute,
                              int64_t catch_up = kAlarmCatchUpMinutes) {
    fired.erase(std::remove_if(fired.begin(), fired.end(),
                               [&](const AlarmFired& f) { return f.minute < now_minute - catch_up - 1; }),
                fired.end());
}

inline std::string alarm_fired_serialize(const std::vector<AlarmFired>& fired) {
    std::string out;
    for (const auto& f : fired) out += std::to_string(f.id) + " " + std::to_string(f.minute) + "\n";
    return out;
}

inline std::string alarm_fired_read(const char* path) {
    std::string text;
    if (FILE* f = std::fopen(path, "r")) {
        char buf[512];
        size_t n = 0;
        while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0 && text.size() < 4096) text.append(buf, n);
        std::fclose(f);
    }
    return text;
}

inline std::vector<AlarmFired> alarm_fired_parse(const std::string& text) {
    std::vector<AlarmFired> out;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        const std::string line = text.substr(pos, end - pos);
        long long id = 0, minute = 0;
        if (std::sscanf(line.c_str(), "%lld %lld", &id, &minute) == 2 && minute > 0) {
            out.push_back({static_cast<int>(id), static_cast<int64_t>(minute)});
        }
        pos = end + 1;
    }
    return out;
}

enum class AlarmMusicKind { Chime, MyWave, CalmWave, Liked, Radio, MusicQuery };

struct AlarmMusicPlan {
    AlarmMusicKind kind = AlarmMusicKind::Chime;
    std::string query;
};

inline AlarmMusicPlan classify_alarm_music(const AlarmEntry& a) {
    const std::string q = alarm_trim_copy(a.music_query);
    if (q.empty()) {
        if (a.sound == "calm") return {AlarmMusicKind::CalmWave, ""};
        if (a.sound == "wave") return {AlarmMusicKind::MyWave, ""};
        return {AlarmMusicKind::Chime, ""};
    }
    const std::string low = alarm_utf8_lower(q);
    if (low.find("спокойн") != std::string::npos ||
        (low.find("релакс") != std::string::npos && low.find("волн") != std::string::npos) ||
        low == "calm" || low == "calm wave") {
        return {AlarmMusicKind::CalmWave, ""};
    }
    if (low.find("моя волн") != std::string::npos || low.find("мою волн") != std::string::npos ||
        low == "wave" || low == "my wave") {
        return {AlarmMusicKind::MyWave, ""};
    }
    if (low.find("любим") != std::string::npos || low.find("избран") != std::string::npos ||
        low.find("мне нравит") != std::string::npos) {
        return {AlarmMusicKind::Liked, ""};
    }
    auto strip_radio_prefix = [&](const std::string& orig, const std::string& orig_low) -> std::string {
        static constexpr const char* kPrefixes[] = {
            "радиостанцию ", "радиостанция ", "радио ", "radio "
        };
        for (const char* p : kPrefixes) {
            const size_t len = std::char_traits<char>::length(p);
            if (orig_low.rfind(p, 0) == 0 && orig.size() > len) {
                std::string tail = alarm_trim_copy(orig.substr(len));
                if (!tail.empty()) return tail;
            }
        }
        return orig;
    };
    if (low.rfind("радио", 0) == 0 || low.rfind("radio", 0) == 0 ||
        low.find(" fm") != std::string::npos || low.find(" фм") != std::string::npos ||
        low.find(" радио") != std::string::npos) {
        return {AlarmMusicKind::Radio, strip_radio_prefix(q, low)};
    }
    return {AlarmMusicKind::MusicQuery, q};
}

// Fail the whole request on an unknown day. A partial set or an empty
// set would silently change the recurrence or overwrite a one-shot alarm.
inline std::array<bool, 7> parse_alarm_days_csv(const std::string& csv, bool& valid) {
    std::array<bool, 7> days{};
    valid = true;
    if (alarm_trim_copy(csv).empty()) return days;
    size_t pos = 0;
    while (true) {
        size_t comma = csv.find(',', pos);
        if (comma == std::string::npos) comma = csv.size();
        std::string tok = alarm_utf8_lower(alarm_trim_copy(csv.substr(pos, comma - pos)));
        if (tok == "1" || tok == "mon" || tok == "пн" || tok == "понедельник") days[0] = true;
        else if (tok == "2" || tok == "tue" || tok == "вт" || tok == "вторник") days[1] = true;
        else if (tok == "3" || tok == "wed" || tok == "ср" || tok == "среда") days[2] = true;
        else if (tok == "4" || tok == "thu" || tok == "чт" || tok == "четверг") days[3] = true;
        else if (tok == "5" || tok == "fri" || tok == "пт" || tok == "пятница") days[4] = true;
        else if (tok == "6" || tok == "sat" || tok == "сб" || tok == "суббота") days[5] = true;
        else if (tok == "7" || tok == "0" || tok == "sun" || tok == "вс" || tok == "воскресенье") days[6] = true;
        else if (tok == "daily" || tok == "ежедневно" || tok == "каждый день") days.fill(true);
        else if (tok == "weekdays" || tok == "будни" || tok == "по будням" ||
                 tok == "1-5" || tok == "пн-пт" || tok == "пн–пт") {
            for (int d = 0; d < 5; ++d) days[d] = true;
        } else if (tok == "weekend" || tok == "выходные" || tok == "по выходным" ||
                   tok == "6-7" || tok == "сб-вс" || tok == "сб–вс") {
            days[5] = true;
            days[6] = true;
        } else {
            valid = false;
            return {};
        }
        if (comma == csv.size()) break;
        pos = comma + 1;
    }
    return days;
}

inline int alarm_clock_field(const json::Value* value, int maximum) {
    const double n = value ? value->as_double(-1) : -1;
    return n >= 0 && n <= maximum && std::trunc(n) == n ? static_cast<int>(n) : -1;
}

inline bool upsert_alarm(std::vector<AlarmEntry>& alarms,
                         int hour,
                         int minute,
                         const std::string& label,
                         const std::string& music_query,
                         const std::array<bool, 7>& days,
                         bool morning,
                         AlarmEntry& out_saved,
                         bool& out_replaced) {
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) return false;
    char hhmm[8];
    std::snprintf(hhmm, sizeof(hhmm), "%02d:%02d", hour, minute);

    AlarmEntry next;
    next.time = hhmm;
    next.days = days;
    next.label = alarm_trim_copy(label);
    next.music_query = alarm_trim_copy(music_query);
    next.enabled = true;
    next.morning = morning;
    if (!next.music_query.empty()) {
        const auto plan = classify_alarm_music(next);
        if (plan.kind == AlarmMusicKind::CalmWave) {
            next.sound = "calm";
            next.music_query.clear();
        } else if (plan.kind == AlarmMusicKind::MyWave) {
            next.sound = "wave";
            next.music_query.clear();
        } else {
            next.sound = "music";
        }
    } else {
        next.sound = "chime";
    }

    out_replaced = false;
    for (auto& existing : alarms) {
        if (existing.time == next.time && existing.days == next.days) {
            next.id = existing.id;
            existing = next;
            out_saved = existing;
            out_replaced = true;
            return true;
        }
    }
    if (alarms.size() >= 20) return false;
    int max_id = 0;
    for (const auto& a : alarms) max_id = std::max(max_id, a.id);
    next.id = max_id + 1;
    alarms.push_back(next);
    out_saved = alarms.back();
    return true;
}

inline int cancel_matching_alarms(std::vector<AlarmEntry>& alarms, const std::string& target) {
    const std::string q = alarm_trim_copy(target);
    const std::string low = alarm_utf8_lower(q);
    if (low == "all" || low == "все" || low == "все будильники") {
        const int n = static_cast<int>(alarms.size());
        alarms.clear();
        return n;
    }
    const auto time = alert_time(low);
    const bool generic = low.empty() || low == "будильник" || low == "alarm";
    return erase_unique_alert(alarms, [&](const AlarmEntry& item) -> int {
        if (generic) return item.enabled ? 1 : 0;
        if (alert_digits(low)) return std::to_string(item.id) == low ? 1 : 0;
        if (!time.empty()) return item.time == time ? 1 : 0;
        return std::max(alert_label_rank(item.label,low), alert_label_rank(item.music_query,low));
    });
}

}  // namespace openstation

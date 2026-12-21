#pragma once

#include "system/alert_request.hpp"
#include <initializer_list>
#include <string>
#include <string_view>

namespace openstation {

namespace detail {

inline std::string normalize_intent_text(std::string_view text) {
    std::string out;
    out.reserve(text.size());
    bool prev_space = true;
    for (size_t i = 0; i < text.size();) {
        unsigned char c = static_cast<unsigned char>(text[i]);
        // Collapse ASCII whitespace and punctuation used around standalone requests.
        if (c <= 0x20 || c == ',' || c == '.' || c == '!' || c == '?' ||
            c == ':' || c == ';' || c == '"' || c == '\'' || c == '-' || c == '_') {
            if (!prev_space) {
                out.push_back(' ');
                prev_space = true;
            }
            ++i;
            continue;
        }
        if (c >= 'A' && c <= 'Z') {
            out.push_back(static_cast<char>(c - 'A' + 'a'));
            prev_space = false;
            ++i;
            continue;
        }
        // UTF-8 Cyrillic uppercase (А-Я, Ё) and guillemets « ».
        if (i + 1 < text.size()) {
            unsigned char c1 = static_cast<unsigned char>(text[i + 1]);
            if (c == 0xC2 && (c1 == 0xAB || c1 == 0xBB)) {
                if (!prev_space) {
                    out.push_back(' ');
                    prev_space = true;
                }
                i += 2;
                continue;
            }
            if (c == 0xD0 && c1 >= 0x90 && c1 <= 0x9F) {
                out.push_back(static_cast<char>(0xD0));
                out.push_back(static_cast<char>(c1 + 0x20));
                prev_space = false;
                i += 2;
                continue;
            }
            if (c == 0xD0 && c1 >= 0xA0 && c1 <= 0xAF) {
                out.push_back(static_cast<char>(0xD1));
                out.push_back(static_cast<char>(c1 - 0x20));
                prev_space = false;
                i += 2;
                continue;
            }
            if (c == 0xD0 && c1 == 0x81) {
                // Fold Ё -> е for tolerant matching.
                out.push_back(static_cast<char>(0xD0));
                out.push_back(static_cast<char>(0xB5));
                prev_space = false;
                i += 2;
                continue;
            }
            if (c == 0xD1 && c1 == 0x91) {
                out.push_back(static_cast<char>(0xD0));
                out.push_back(static_cast<char>(0xB5));
                prev_space = false;
                i += 2;
                continue;
            }
        }
        out.push_back(static_cast<char>(c));
        prev_space = false;
        ++i;
    }
    if (!out.empty() && out.back() == ' ') out.pop_back();
    return out;
}

} // namespace detail

// Checks if a music search query refers to the user's liked/favorites collection ("Избранное" / "Мне нравится").
inline bool is_liked_music_query(std::string_view query,
                                 std::string_view track_title = {},
                                 std::string_view artist = {}) {
    if (!detail::normalize_intent_text(artist).empty()) return false;
    std::string nq = detail::normalize_intent_text(query);
    if (nq.empty()) nq = detail::normalize_intent_text(track_title);
    if (nq.empty()) return false;

    auto strip_prefix = [](std::string_view s, std::string_view pfx) -> std::string_view {
        if (s.size() > pfx.size() && s.substr(0, pfx.size()) == pfx) {
            return s.substr(pfx.size());
        }
        return s;
    };
    std::string_view sv(nq);
    sv = strip_prefix(sv, "включи ");
    sv = strip_prefix(sv, "поставь ");
    sv = strip_prefix(sv, "мой ");
    sv = strip_prefix(sv, "мои ");
    sv = strip_prefix(sv, "моя ");
    sv = strip_prefix(sv, "раздел ");
    sv = strip_prefix(sv, "плейлист ");

    return sv == "избранное" || sv == "избранные" || sv == "избранные треки" ||
           sv == "избранные песни" || sv == "избранная музыка" ||
           sv == "мне нравится" || sv == "треки мне нравится" ||
           sv == "любимое" || sv == "любимые" || sv == "любимые треки" ||
           sv == "любимые песни" || sv == "любимая музыка" ||
           sv == "лайки" || sv == "лайкнутые" || sv == "лайкнутые треки" ||
           sv == "liked" || sv == "liked tracks" || sv == "liked songs" ||
           sv == "favorites" || sv == "favourites" ||
           nq == "мои любимые" || nq == "мои любимые треки" || nq == "мои любимые песни" ||
           nq == "мои лайки" || nq == "мои мне нравится";
}

namespace detail {

inline bool intent_in(std::string_view text, std::initializer_list<std::string_view> phrases) {
    for (auto phrase : phrases) if (text == phrase) return true;
    return false;
}

// Keep the full request, including negations, other targets and qualifiers.
// In particular, normalization alone would turn a quoted command into a real one.
inline std::string direct_request(std::string_view text, std::string_view wake_name) {
    for (auto quote : {"\"", "'", "«", "»", "“", "”", "„", "‘", "’"})
        if (text.find(quote) != std::string_view::npos) return {};
    auto words = normalize_intent_text(text);
    auto strip = [&](std::string_view prefix) {
        if (!prefix.empty() && words.size() > prefix.size() && words[prefix.size()] == ' ' &&
            words.compare(0, prefix.size(), prefix) == 0) words.erase(0, prefix.size() + 1);
    };
    if (!wake_name.empty()) strip(normalize_intent_text(wake_name));
    else { strip("алиса"); strip("alice"); }
    words = " " + words + " ";
    for (auto filler : {" пожалуйста ", " please "}) {
        const auto pos = words.find(filler);
        if (pos != std::string::npos) words.erase(pos, std::string_view(filler).size() - 1);
    }
    if (words.size() <= 2) return {};
    words = words.substr(1, words.size() - 2);
    return words;
}

// Accept either word order ("отключи микрофон", "микрофон отключи").
// Requiring the remaining phrase to match a verb keeps questions and speech
// about a phone's or television's microphone out of the local device path.
inline std::string_view request_verb(std::string_view text,
                                     std::initializer_list<std::string_view> targets) {
    for (auto target : targets) {
        if (text.size() <= target.size()) continue;
        const size_t offset = text.size() - target.size();
        if (text[offset - 1] == ' ' && text.substr(offset) == target)
            return text.substr(0, offset - 1);
        if (text[target.size()] == ' ' && text.substr(0, target.size()) == target)
            return text.substr(target.size() + 1);
    }
    return {};
}

inline bool switch_on(std::string_view verb) {
    return intent_in(verb, {"включи", "включить", "вруби", "включите", "активируй",
                            "turn on", "switch on", "enable", "on"});
}
inline bool switch_off(std::string_view verb) {
    return intent_in(verb, {"выключи", "выключить", "выключите", "отключи", "отключить",
                            "отключите", "выруби", "деактивируй", "turn off", "switch off",
                            "disable", "off"});
}

} // namespace detail

// A spoken noun disambiguates overlapping timer/alarm IDs. Stop is
// limited to the currently ringing signal.
inline AlertRequest alert_request(const std::string& speech, const std::string& target,
                                  bool stop, std::string_view wake_name = {}) {
    AlertRequest out;
    auto& q = out.target;
    q = alarm_utf8_lower(alarm_trim_copy(target));
    const auto request = detail::direct_request(speech, wake_name);
    const auto text = " " + request + " ";
    const auto word = [&](const std::string& w) { return text.find(" "+w+" ") != std::string::npos; };
    const bool alarm = word("будильник") || word("будильники") || word("будильника") ||
                       word("будильников") || word("alarm") || word("alarms");
    const bool timer = word("таймер") || word("таймеры") || word("таймера") ||
                       word("таймеров") || word("timer") || word("timers");
    const bool alarm_arg = q == "alarm" || q == "будильник" || q == "все будильники" || !alert_time(q).empty();
    const bool timer_arg = q == "timer" || q == "таймер" || q == "все таймеры";
    const auto cancel_verb = [](std::string_view verb) {
        return detail::intent_in(verb, {"отмени", "отменить", "отмените", "сними", "удали", "удалить",
            "удалите", "сбрось", "убери", "очисти", "останови", "отключи", "выключи",
            "отключить", "выключить", "выруби", "cancel", "delete", "remove", "clear"});
    };
    const std::string_view words(request);
    const bool cancel = cancel_verb(words.substr(0, words.find(' '))) ||
                        cancel_verb(words.substr(words.rfind(' ') + 1));
    if ((alarm && timer) || (timer && alarm_arg) || (alarm && timer_arg) ||
        speech.find('?') != std::string::npos || (!speech.empty() && request.empty()) ||
        word("не") || word("зачем") || word("почему") || word("как") || word("если") ||
        word("кроме") || word("ли") || word("когда") || word("только") || word("кто") ||
        word("который") || word("что") || word("покажи") || word("скажи") ||
        word("do") || word("not") || word("except") ||
        (!stop && (!cancel || (!timer && !alarm)))) {
        out.valid = false;
        return out;
    }
    out.kind = alarm || alarm_arg ? AlarmTarget::Alarm :
               timer || timer_arg || !stop ? AlarmTarget::Timer : AlarmTarget::Any;
    if (q == "alarm" || q == "будильник" || q == "timer" || q == "таймер") q.clear();
    if (stop && !request.empty() && !alarm && !timer &&
        !detail::intent_in(request, {"стоп", "останови", "хватит", "выключи", "отключи", "замолчи",
                                    "выключи сигнал", "отключи сигнал", "останови звонок", "выключи звонок",
                                    "прекрати", "тихо", "стоп сигнал", "stop", "dismiss", "silence"}))
        out.valid = false;
    if (all_alerts(q)) {
        // Only a complete, unqualified request authorizes an entire group.
        // "Удали все будильники на семь" needs clarification, never a wipe.
        if (!stop && !cancel_verb(detail::request_verb(request,
                {"все будильники", "все мои будильники", "все таймеры", "все мои таймеры",
                 "all timers", "all alarms", "all my timers", "all my alarms"}))) out.valid = false;
        q = "all";
    } else if (!stop) {
        if (word("все") || word("всех") || word("all")) out.valid = false;
        // An omitted target would delete the most recent timer or the
        // only enabled alarm. Allow that fallback only for a generic request.
        const bool generic = cancel_verb(detail::request_verb(request,
            {"последний таймер", "мой таймер", "таймер", "мой будильник", "будильник",
             "last timer", "the timer", "the alarm", "timer", "alarm"}));
        if (generic != q.empty()) out.valid = false;
        // A clock explicitly present in the transcript wins over a conflicting
        // inferred time, label or ID. Ask rather than deleting the wrong entry.
        if (alarm) {
            const auto colon = speech.find(':');
            if (colon != std::string::npos) {
                const auto left = speech.find_last_not_of("0123456789", colon ? colon - 1 : 0);
                const auto start = left == std::string::npos ? 0 : left + 1;
                const auto end = speech.find_first_not_of("0123456789", colon + 1);
                const auto clock = alert_time(speech.substr(start, end - start));
                if (clock.empty() || clock != alert_time(q) || speech.find(':', colon + 1) != std::string::npos)
                    out.valid = false;
            }
        }
    }
    return out;
}

inline bool is_assistant_stop_request(const std::string& text, std::string_view wake_name = {}) {
    return detail::intent_in(detail::direct_request(text, wake_name),
        {"выключись", "отключись", "заверши разговор", "закончи разговор", "заверши диалог",
         "закончи диалог", "прекрати разговор", "прекрати диалог"});
}

// Goodnight / bedtime phrases should still allow smart-home scene tools to execute on the turn,
// then close the microphone immediately after the brief confirmation instead of waiting for follow-up.
inline bool is_goodnight_or_farewell_sleep_phrase(const std::string& text, std::string_view wake_name = {}) {
    if (text.find('?') != std::string::npos) return false;
    auto req = detail::direct_request(text, wake_name);
    if (req.empty()) return false;
    for (std::string_view pfx : {"выполни сценарий ", "запусти сценарий ", "включи сценарий ",
                                 "активируй сценарий ", "сценарий ", "включи ", "выполни ", "запусти "}) {
        if (req.size() > pfx.size() && req.compare(0, pfx.size(), pfx) == 0) {
            req.erase(0, pfx.size());
            break;
        }
    }
    return detail::intent_in(req,
        {"спокойной ночи", "доброй ночи", "сладких снов", "приятных снов",
         "я спать", "ложусь спать", "я ложусь спать", "пора спать",
         "good night", "goodnight"});
}

// Both directions change privacy settings. Only an explicit request in the
// current turn can authorize either one, including when ASR is unavailable.
inline bool microphone_change_conflicts(std::string_view text, bool muted,
                                         std::string_view wake_name = {}) {
    if (text.find('?') != std::string_view::npos) return true;
    const auto request = detail::direct_request(text, wake_name);
    const auto verb = detail::request_verb(request,
        {"микрофон на колонке", "микрофоны на колонке", "микрофон на станции", "микрофоны на станции",
         "свой микрофон", "свои микрофоны", "микрофон", "микрофоны",
         "the microphone", "the mic", "microphone", "mic"});
    if (muted)
        return !(detail::switch_off(verb) || detail::intent_in(verb, {"замьюти", "заглуши", "mute"}) ||
                 detail::intent_in(request, {"turn mic off", "turn the mic off", "turn the microphone off"}));
    return !(detail::switch_on(verb) || detail::intent_in(verb, {"размьюти", "unmute"}) ||
             detail::intent_in(request, {"turn mic on", "turn the mic on", "turn the microphone on"}));
}

inline bool bluetooth_change_conflicts(std::string_view text, std::string_view action,
                                       std::string_view wake_name = {}) {
    if (action == "status") return false;
    if (text.find('?') != std::string_view::npos) return true;
    auto request = detail::direct_request(text, wake_name);
    if (request.empty()) return true;
    for (std::string_view alias : {"блютуз", "блютус", "блютут", "блютуф", "blue tooth"}) {
        const auto pos = request.find(alias);
        if (pos != std::string::npos) request.replace(pos, alias.size(), "bluetooth");
    }
    const auto verb = detail::request_verb(request, {"режим bluetooth", "bluetooth на колонке",
                                                     "bluetooth на станции", "bluetooth"});
    if (action == "toggle") return !detail::intent_in(verb, {"переключи", "toggle"});
    if (action == "disable" || action == "off")
        return !detail::switch_off(verb) && request != "turn bluetooth off";
    if (!detail::intent_in(action, {"enable", "discoverable", "on"})) return true;
    return !(detail::switch_on(verb) ||
             detail::intent_in(verb, {"в режим", "перейди в", "переключись в", "запусти", "открой",
                                      "подключи", "подключи телефон по", "подключи мой телефон по",
                                      "подключи телефон через", "подключи планшет по"}) ||
             detail::intent_in(request, {"режим bluetooth", "turn bluetooth on",
                                         "подключи телефон по bluetooth к колонке",
                                         "подключи телефон к колонке по bluetooth"}));
}

// Assistant voice switching must NEVER happen spontaneously or on questions / volume / speed phrases;
// only an explicit direct voice-change request in the current user turn can authorize set_assistant_voice.
inline bool voice_change_conflicts(std::string_view text, std::string_view wake_name = {}) {
    if (text.find('?') != std::string_view::npos) return true;
    const auto request = detail::direct_request(text, wake_name);
    if (request.empty()) return true;
    const std::string padded = " " + request + " ";
    const auto has_word = [&](std::string_view w) {
        std::string needle = " ";
        needle.append(w);
        needle.push_back(' ');
        return padded.find(needle) != std::string::npos;
    };
    for (std::string_view bad : {"не", "оставь", "зачем", "почему", "какой", "каким", "чей",
                                 "ли", "кто", "громче", "погромче", "тише", "потише",
                                 "громкость", "убавь", "прибавь", "увеличь", "уменьши",
                                 "быстрее", "медленнее", "шепотом", "шоу",
                                 "песню", "песня", "трек", "видео", "голосовой", "голосовое",
                                 "not", "dont", "don", "louder", "quieter", "volume", "why", "what"}) {
        if (has_word(bad)) return true;
    }
    const bool mentions_voice_noun =
        has_word("голос") || has_word("голоса") || has_word("голосом") ||
        has_word("тембр") || has_word("озвучку") || has_word("voice");
    if (!mentions_voice_noun) return true;

    const bool has_switch_verb =
        has_word("смени") || has_word("сменить") || has_word("поменяй") || has_word("поменять") ||
        has_word("измени") || has_word("изменить") || has_word("переключи") || has_word("переключить") ||
        has_word("поставь") || has_word("поставить") || has_word("включи") || has_word("включить") ||
        has_word("выбери") || has_word("выбрать") || has_word("установи") || has_word("установить") ||
        has_word("сделай") || has_word("верни") || has_word("хочу") ||
        has_word("change") || has_word("switch") || has_word("set") || has_word("use") || has_word("pick");
    if (has_switch_verb) return false;

    const bool has_speak_verb =
        has_word("говори") || has_word("поговори") || has_word("отвечай") ||
        has_word("разговаривай") || has_word("читай") ||
        has_word("speak") || has_word("talk");
    const bool has_voice_qualifier =
        has_word("мужской") || has_word("мужским") || has_word("женский") || has_word("женским") ||
        has_word("другой") || has_word("другим") || has_word("обычный") || has_word("обычным") ||
        has_word("стандартный") || has_word("стандартным") || has_word("нормальным") ||
        has_word("голосом") ||
        has_word("male") || has_word("female") || has_word("another") || has_word("different");
    if (has_speak_verb && has_voice_qualifier) return false;
    if ((has_word("другой") || has_word("мужской") || has_word("женский")) && has_word("голос")) return false;
    return true;
}

inline bool assistant_name_change_conflicts(std::string_view text, std::string_view wake_name = {}) {
    if (text.find('?') != std::string_view::npos) return true;
    const auto request = detail::direct_request(text, wake_name);
    if (request.empty()) return true;
    const std::string padded = " " + request + " ";
    const auto has_word = [&](std::string_view w) {
        std::string needle = " ";
        needle.append(w);
        needle.push_back(' ');
        return padded.find(needle) != std::string::npos;
    };
    for (std::string_view bad : {"не", "зачем", "почему", "как", "какое", "кто", "ли", "not", "why", "what"}) {
        if (has_word(bad)) return true;
    }
    if ((has_word("смени") || has_word("поменяй") || has_word("измени") || has_word("поставь") ||
         has_word("установи") || has_word("верни") || has_word("change") || has_word("set")) &&
        (has_word("имя") || has_word("название") || has_word("отклик") || has_word("name"))) {
        return false;
    }
    if (padded.find(" тебя теперь зовут ") != std::string::npos ||
        padded.find(" теперь тебя зовут ") != std::string::npos ||
        padded.find(" будешь зваться ") != std::string::npos ||
        padded.find(" называйся ") != std::string::npos ||
        padded.find(" зовись ") != std::string::npos ||
        padded.find(" откликайся на ") != std::string::npos ||
        padded.find(" call yourself ") != std::string::npos ||
        padded.find(" your name is now ") != std::string::npos) {
        return false;
    }
    return true;
}

inline std::string spoken_timer_duration(int seconds, bool remaining = false) {
    const auto unit = [](int n, const char* one, const char* few, const char* many) {
        const int last = n % 10, tail = n % 100;
        const char* word = tail >= 11 && tail <= 14 ? many :
                           last == 1 ? one : (last >= 2 && last <= 4 ? few : many);
        return std::to_string(n) + " " + word;
    };
    std::string result;
    if (seconds >= 3600) result = unit(seconds / 3600, "час", "часа", "часов");
    if (int m = seconds / 60 % 60) {
        if (!result.empty()) result += " ";
        result += unit(m, remaining ? "минута" : "минуту", "минуты", "минут");
    }
    if (seconds % 60 || result.empty()) {
        if (!result.empty()) result += " ";
        result += unit(seconds % 60, remaining ? "секунда" : "секунду", "секунды", "секунд");
    }
    return result;
}

inline bool block_power_tool_for_stop(bool stop_requested, const std::string& tool) {
    return stop_requested && tool != "stop_assistant";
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

// If the user explicitly asked to turn the TV on or off (without asking to sleep the
// speaker/station itself) and the model mistakenly chose device_power(screen_wake/sleep),
// map it to the matching tv_hdmi_cec action so the station LED ring and music stay awake.
inline std::string reroute_tv_power_tool(std::string_view speech,
                                         const std::string& raw_action,
                                         std::string_view wake_name = {}) {
    const std::string act = normalize_device_power_action(raw_action);
    if (act != "screen_wake" && act != "screen_sleep") return {};
    std::string req = detail::direct_request(speech, wake_name);
    if (req.empty()) req = detail::normalize_intent_text(speech);
    if (req.empty()) return {};
    const std::string padded = " " + req + " ";
    const bool mentions_station =
        padded.find(" колонк") != std::string::npos ||
        padded.find(" станци") != std::string::npos ||
        padded.find(" speaker") != std::string::npos ||
        padded.find(" station") != std::string::npos;
    if (mentions_station) return {};
    const bool mentions_tv =
        padded.find(" телевизор") != std::string::npos ||
        padded.find(" телек") != std::string::npos ||
        padded.find(" телик") != std::string::npos ||
        padded.find(" тв ") != std::string::npos ||
        padded.find(" tv ") != std::string::npos ||
        padded.find(" hdmi") != std::string::npos;
    if (!mentions_tv) return {};
    return act == "screen_wake" ? "wake" : "standby";
}

} // namespace openstation

#pragma once

#include "assistant/assistant_intents.hpp"
#include "utils/json_min.hpp"

#include <algorithm>
#include <set>
#include <string>
#include <vector>

namespace openstation::soundcloud::voice {

// Keep digits and word boundaries: "Би-2" must not match "Би-20". Use the
// same key for a Cyrillic pronunciation and a Latin spelling on SoundCloud.
inline std::string key(const std::string& value) {
    static constexpr const char* letters[] = {
        "a", "b", "v", "g", "d", "e", "zh", "z", "i", "y", "k", "l", "m", "n", "o", "p",
        "r", "s", "t", "u", "f", "kh", "ts", "ch", "sh", "shch", "", "y", "", "e", "yu", "ya"
    };
    const auto text = detail::normalize_intent_text(value);
    std::string out;
    bool space = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c < 128 && !std::isalnum(c)) { space = true; continue; }
        if (text.compare(i, 3, "—") == 0 || text.compare(i, 3, "–") == 0 ||
            text.compare(i, 3, "“") == 0 || text.compare(i, 3, "”") == 0 ||
            text.compare(i, 3, "’") == 0 || text.compare(i, 3, "‘") == 0 ||
            text.compare(i, 3, "…") == 0) {
            space = true;
            i += 2;
            continue;
        }
        if (text.compare(i, 2, "«") == 0 || text.compare(i, 2, "»") == 0) {
            space = true;
            ++i;
            continue;
        }
        if (space && !out.empty()) out += ' ';
        space = false;
        const auto next = i + 1 < text.size() ? static_cast<unsigned char>(text[i + 1]) : 0;
        if (c == 0xd0 && next >= 0xb0 && next <= 0xbf) {
            out += letters[next - 0xb0];
            ++i;
        } else if (c == 0xd1 && next >= 0x80 && next <= 0x8f) {
            out += letters[16 + next - 0x80];
            ++i;
        } else {
            out += text[i];
        }
    }
    return out;
}

inline bool phrase(const std::string& text, const std::string& words) {
    return !words.empty() && (" " + text + " ").find(" " + words + " ") != std::string::npos;
}

// An uploader can put the credit in the title. Require a real separator
// before treating the first words of the title as a different artist.
inline bool artist_credit(const std::string& title, const std::string& wanted) {
    if (wanted.empty()) return false;
    for (const std::string sep : {" - ", "—", "–", " | ", ": "}) {
        const auto pos = title.find(sep);
        if (pos != std::string::npos && pos > 0 && pos + sep.size() < title.size() &&
            key(title.substr(0, pos)) == wanted) return true;
    }
    return false;
}

struct Search {
    std::string text, artist, title;
    bool direct = false;

    // A standalone «группа …» might be the title of a song. Only retry as
    // an artist after the full phrase failed, and only without explicit fields.
    std::string optional_artist() const {
        const std::string prefix = "группа ";
        return !direct && artist.empty() && title.empty() && text.rfind(prefix, 0) == 0
                   ? text.substr(prefix.size()) : "";
    }

    std::string alternate() const {
        if (direct) return {};
        const auto who = optional_artist();
        return who.empty() ? key(text) : who;
    }
};

inline Search make_search(const std::string& query, const std::string& artist,
                          const std::string& title, bool direct) {
    if (direct) return {query, {}, {}, true};
    auto q = detail::normalize_intent_text(query);
    auto who = detail::normalize_intent_text(artist);
    auto what = detail::normalize_intent_text(title);
    for (const std::string prefix : {"включи ", "поставь "}) {
        if (q.rfind(prefix, 0) == 0) q.erase(0, prefix.size());
    }
    bool any = false;
    for (const std::string filler : {"любой трек", "любая песня", "любую песню",
                                     "любую композицию", "any track", "any song"}) {
        if (what == filler) what.clear();
        if (q == filler) { q.clear(); any = true; }
        else if (q.rfind(filler + " ", 0) == 0) { q.erase(0, filler.size() + 1); any = true; }
        else if (q.size() > filler.size() && q.compare(q.size() - filler.size() - 1,
                 filler.size() + 1, " " + filler) == 0) {
            q.resize(q.size() - filler.size() - 1);
            any = true;
        }
    }
    // Leave explicit track names such as «Группа крови» intact.
    if (what.empty()) {
        for (const std::string prefix : {"группа ", "группу ", "группы ", "от группы ", "от "}) {
            if (who.empty() && !any && (prefix == "группа " || prefix == "от ")) continue;
            if (who.rfind(prefix, 0) == 0) who.erase(0, prefix.size());
            if (q.rfind(prefix, 0) == 0) {
                q.erase(0, prefix.size());
                if (who.empty()) who = q;
            }
        }
        if (who.empty() && any) who = q;
    }
    // Structured fields take precedence over a generic or incomplete spoken query.
    if (!who.empty() && !what.empty()) q = who + " " + what;
    else if (!who.empty() && (q.empty() || !phrase(key(q), key(who)))) q = who;
    else if (!what.empty() && (q.empty() || !phrase(key(q), key(what)))) q = what;
    return {q, key(who), key(what)};
}

struct Selection {
    json::Value queue = json::Value::make_arr();
    bool matched_unavailable = false;
};

inline Selection select(const Search& search, const json::Value& items) {
    struct Hit { const json::Value* track; int rank; bool by_artist; };
    std::vector<Hit> hits;
    Selection result;
    const auto query = key(search.text);
    const bool structured = !search.artist.empty() || !search.title.empty();
    bool artist_found = false;
    for (const auto& track : items.arr_val) {
        const auto str = [&](const char* name) {
            const auto* field = track.get(name);
            return field ? field->as_str() : std::string{};
        };
        const auto flag = [&](const char* name) {
            const auto* field = track.get(name);
            return field && field->as_bool();
        };
        if (str("id").empty()) continue;
        int rank = 0;
        bool by_artist = false;
        if (!search.direct) {
            if (query.empty()) continue;
            const auto artist = key(str("artist"));
            const auto title = key(str("title"));
            const auto& wanted = search.artist.empty() ? query : search.artist;
            // SoundCloud often credits the uploader. In those cases the
            // artist is commonly a separate prefix in "Artist — Song".
            const bool exact_artist = artist == wanted;
            const bool credited = phrase(artist, wanted);
            const bool embedded = artist_credit(str("title"), wanted);
            by_artist = exact_artist || embedded || (structured && credited);
            if (!search.artist.empty() && !by_artist) continue;
            if (!search.title.empty() && !phrase(title, search.title)) continue;
            const bool title_hit = phrase(title, query);
            const bool combined = phrase(artist + " " + title, query) || phrase(title + " " + artist, query);
            if (!by_artist && !credited && !title_hit && !combined && !phrase(key(str("genre")), query)) continue;
            if (structured && !search.artist.empty() && search.title.empty() && query != wanted &&
                !title_hit && !combined) continue;
            if (!structured && exact_artist) artist_found = true;
            rank = exact_artist ? 50 : credited ? 35 : embedded ? 30 : combined ? 20 : 10;
            if (title == (search.title.empty() ? query : search.title)) rank += 15;
            if (flag("snip")) rank -= 100;
        }
        if (!flag("playable") || flag("drmProtected")) {
            result.matched_unavailable = true;
            continue;
        }
        hits.push_back({&track, rank, by_artist});
    }
    // Only compatible candidates can enter the queue, including automatic
    // retries after a failed stream. Preserve provider order for equal ranks.
    std::stable_sort(hits.begin(), hits.end(), [](const Hit& a, const Hit& b) { return a.rank > b.rank; });
    std::set<std::string> seen;
    for (const auto& hit : hits) {
        if (artist_found && !hit.by_artist) continue;
        if (seen.insert(hit.track->get("id")->as_str()).second) result.queue.push(*hit.track);
    }
    if (result.queue.arr_val.empty() && !result.matched_unavailable) {
        const auto who = search.optional_artist();
        if (!who.empty()) return select({who, key(who), {}}, items);
    }
    return result;
}

} // namespace openstation::soundcloud::voice

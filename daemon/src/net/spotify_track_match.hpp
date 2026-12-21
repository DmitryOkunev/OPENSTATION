#pragma once

#include "utils/text.hpp"

#include <algorithm>
#include <string>
#include <vector>

namespace openstation {

struct SpotifyTrackRequest {
    std::string query;
    std::string title;
    std::string artist;

    static std::string quote_filter(const std::string& raw) {
        std::string clean;
        clean.reserve(raw.size());
        for (char c : raw) {
            if (c == '"' || c == '\r' || c == '\n') continue;
            clean.push_back(c);
        }
        if (clean.find(' ') != std::string::npos) return "\"" + clean + "\"";
        return clean;
    }

    std::string search_term() const {
        if (title.empty() && artist.empty()) return query;
        if (title.empty()) return "artist:" + artist;
        if (artist.empty()) return "track:" + title;
        return "track:" + title + " artist:" + artist;
    }

    std::string quoted_search_term() const {
        if (title.empty() && artist.empty()) return query;
        if (title.empty()) return "artist:" + quote_filter(artist);
        if (artist.empty()) return "track:" + quote_filter(title);
        return "track:" + quote_filter(title) + " artist:" + quote_filter(artist);
    }
};

inline std::string spotify_catalog_name(const std::string& value) {
    const std::string lowered = ascii_and_ru_lower(value);
    std::string result;
    result.reserve(lowered.size());
    auto push_space = [&]() {
        if (!result.empty() && result.back() != ' ') result.push_back(' ');
    };
    for (size_t i = 0; i < lowered.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(lowered[i]);
        // Normalize common UTF-8 punctuation (« » — – ‘ ’ “ ” …) to spaces.
        if (c == 0xC2 && i + 1 < lowered.size()) {
            const unsigned char c1 = static_cast<unsigned char>(lowered[i + 1]);
            if (c1 == 0xAB || c1 == 0xBB || c1 == 0xA0) {
                push_space();
                ++i;
                continue;
            }
        }
        if (c == 0xE2 && i + 2 < lowered.size()) {
            const unsigned char c1 = static_cast<unsigned char>(lowered[i + 1]);
            const unsigned char c2 = static_cast<unsigned char>(lowered[i + 2]);
            if (c1 == 0x80 && (c2 == 0x93 || c2 == 0x94 || c2 == 0x98 || c2 == 0x99 ||
                               c2 == 0x9C || c2 == 0x9D || c2 == 0xA6)) {
                push_space();
                i += 2;
                continue;
            }
        }
        if (c >= 0x80 || std::isalnum(c)) {
            result.push_back(static_cast<char>(c));
        } else {
            push_space();
        }
    }
    if (!result.empty() && result.back() == ' ') result.pop_back();
    return result;
}

inline bool spotify_track_matches(const SpotifyTrackRequest& request, const std::string& title,
                                  const std::vector<std::string>& artists) {
    const auto full_title = spotify_catalog_name(title);
    // Spotify commonly appends edition or featured-artist metadata to a track name.
    const auto suffix = std::min(title.find(" ("), std::min(title.find(" ["), title.find(" - ")));
    const auto base_title = spotify_catalog_name(title.substr(0, suffix));
    const auto requested_title = spotify_catalog_name(request.title);
    const auto requested_artist = spotify_catalog_name(request.artist);
    const auto term = spotify_catalog_name(request.query);
    const auto title_matches = [&](const std::string& name) { return full_title == name || base_title == name; };

    if (!request.title.empty() && (requested_title.empty() || !title_matches(requested_title))) return false;
    if (!request.artist.empty()) {
        return !requested_artist.empty() && std::any_of(artists.begin(), artists.end(), [&](const std::string& artist) {
            return spotify_catalog_name(artist) == requested_artist;
        });
    }
    if (!requested_title.empty()) return true;
    if (term.empty()) return false;
    if (title_matches(term)) return true;

    return std::any_of(artists.begin(), artists.end(), [&](const std::string& artist) {
        const auto name = spotify_catalog_name(artist);
        if (name.empty()) return false;
        return term == name || term == full_title + " " + name || term == base_title + " " + name ||
               term == name + " " + full_title || term == name + " " + base_title;
    });
}

} // namespace openstation

#pragma once

#include "utils/text.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <string>
#include <vector>

namespace openstation {

struct SpotifyTrackRequest {
    std::string query;
    std::string title;
    std::string artist;

    std::string search_term() const {
        if (title.empty() && artist.empty()) return query;
        if (title.empty()) return "artist:" + artist;
        if (artist.empty()) return "track:" + title;
        return "track:" + title + " artist:" + artist;
    }
};

inline std::string spotify_catalog_name(const std::string& value) {
    std::string result;
    for (unsigned char c : ascii_and_ru_lower(value)) {
        if (c >= 0x80 || std::isalnum(c)) {
            result.push_back(static_cast<char>(c));
        } else if (!result.empty() && result.back() != ' ') {
            result.push_back(' ');
        }
    }
    if (!result.empty() && result.back() == ' ') result.pop_back();
    return result;
}

inline std::string spotify_collapse_vowels(const std::string& value) {
    std::string result;
    for (char c : value) {
        const auto lower = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (!result.empty() && std::string_view("aeiouy").find(lower) != std::string_view::npos &&
            std::tolower(static_cast<unsigned char>(result.back())) == lower) continue;
        result.push_back(c);
    }
    return result;
}

inline std::string spotify_transliterated_name(const std::string& normalized) {
    constexpr std::array<std::string_view, 32> letters{
        "a", "b", "v", "g", "d", "e", "zh", "z", "i", "y", "k", "l", "m", "n", "o", "p",
        "r", "s", "t", "u", "f", "kh", "ts", "ch", "sh", "shch", "", "y", "", "e", "yu", "ya"
    };
    std::string result;
    for (size_t i = 0; i < normalized.size(); ++i) {
        const auto first = static_cast<unsigned char>(normalized[i]);
        const auto next = i + 1 < normalized.size() ? static_cast<unsigned char>(normalized[i + 1]) : 0;
        if (first == 0xd0 && next >= 0xb0 && next <= 0xbf) {
            result += letters[next - 0xb0];
            ++i;
        } else if (first == 0xd1 && next >= 0x80 && next <= 0x8f) {
            result += letters[16 + next - 0x80];
            ++i;
        } else {
            result.push_back(normalized[i]);
        }
    }
    return result;
}

inline bool spotify_catalog_names_match(const std::string& left, const std::string& right) {
    if (left.empty() || right.empty()) return false;
    if (left == right) return true;
    const auto transliterated = spotify_transliterated_name(left);
    return !transliterated.empty() && transliterated == spotify_transliterated_name(right);
}

inline bool spotify_artist_names_match(const std::string& catalog, const std::string& requested) {
    if (spotify_catalog_names_match(catalog, requested)) return true;
    const auto transliterated = spotify_transliterated_name(catalog);
    const auto request_name = spotify_transliterated_name(requested);
    return !transliterated.empty() && transliterated == spotify_collapse_vowels(request_name);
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
    const auto title_matches = [&](const std::string& name) { return spotify_catalog_names_match(full_title, name) || spotify_catalog_names_match(base_title, name); };

    if (!request.title.empty() && (requested_title.empty() || !title_matches(requested_title))) return false;
    if (!request.artist.empty()) {
        return !requested_artist.empty() && std::any_of(artists.begin(), artists.end(), [&](const std::string& artist) {
            return spotify_artist_names_match(spotify_catalog_name(artist), requested_artist);
        });
    }
    if (!requested_title.empty()) return true;
    if (term.empty()) return false;
    if (title_matches(term)) return true;

    return std::any_of(artists.begin(), artists.end(), [&](const std::string& artist) {
        const auto name = spotify_catalog_name(artist);
        if (name.empty()) return false;
        return spotify_catalog_names_match(term, name) ||
               spotify_catalog_names_match(term, full_title + " " + name) ||
               spotify_catalog_names_match(term, base_title + " " + name) ||
               spotify_catalog_names_match(term, name + " " + full_title) ||
               spotify_catalog_names_match(term, name + " " + base_title);
    });
}

} // namespace openstation

#pragma once

#include "net/spotify_track_match.hpp"

#include <algorithm>
#include <initializer_list>
#include <string>
#include <string_view>

namespace openstation {

struct SpotifyVoiceSearch {
    std::string kind;
    std::string query;
};

namespace spotify_voice {

inline bool one_of(std::string_view term, std::initializer_list<std::string_view> choices) {
    return std::find(choices.begin(), choices.end(), term) != choices.end();
}

// Require a word boundary and at least one word after the prefix.
inline bool starts_with_words(std::string_view term, std::initializer_list<std::string_view> prefixes) {
    for (auto prefix : prefixes) {
        if (term.size() > prefix.size() && term[prefix.size()] == ' ' && term.rfind(prefix, 0) == 0)
            return true;
    }
    return false;
}

inline bool era(std::string_view term) {
    if (one_of(term, {"нулевых", "девяностых", "восьмидесятых", "семидесятых", "двухтысячных"}))
        return true;
    // spotify_catalog_name folds both "90-х" and "90 х" to "90 х".
    const auto digits = term.find_first_not_of("0123456789");
    if (digits != 2 && digits != 4) return false;
    return term[digits - 1] == '0' && one_of(term.substr(digits), {" х", " ых", "s"});
}

inline bool collection(std::string_view term) {
    if (starts_with_words(term, {"сборник", "плейлист", "подборка", "подборку", "playlist",
                                 "музыка для", "музыку для", "песни для", "музыка под",
                                 "музыку под", "музыка в стиле", "музыку в стиле", "music for",
                                 "хиты", "лучшие песни", "лучшие треки", "best of"}))
        return true;

    if (one_of(term, {"детские песенки", "песенки для детей", "детских песен",
                      "детской музыки", "рок", "джаз", "поп", "рэп", "хип хоп", "классика",
                      "электроника", "шансон", "блюз", "метал", "техно", "инди рок", "лоу фай",
                      "диско", "хаус", "фанк", "соул", "регги", "панк рок", "к поп", "k pop",
                      "rock", "jazz", "pop", "hip hop", "lo fi"}))
        return true;

    // Keep these patterns anchored rather than treating every song containing
    // "музыка" or "песни" as a collection.
    const auto space = term.find(' ');
    if (space == std::string_view::npos) return false;
    const auto first = term.substr(0, space);
    const auto rest = term.substr(space + 1);
    if (one_of(first, {"музыка", "музыку", "песни", "дискотека", "рок"})) return era(rest);
    if (one_of(rest, {"hits", "music", "playlist", "mix"}) &&
        (era(first) || one_of(first, {"chill", "party", "workout", "sleep", "study", "rock", "pop", "jazz"})))
        return true;
    if (one_of(first, {"русская", "русскую", "детская", "детскую", "танцевальная", "танцевальную",
                       "классическая", "классическую", "спокойная", "спокойную", "веселая", "веселую",
                       "грустная", "грустную", "фоновая", "фоновую", "новогодняя", "новогоднюю"}))
        return one_of(rest, {"музыка", "музыку"}) || starts_with_words(rest, {"музыка для", "музыку для"});
    if (one_of(first, {"русские", "зарубежные", "детские", "новогодние", "советские", "летние",
                       "грустные", "веселые", "танцевальные", "лучшие", "популярные"}))
        return one_of(rest, {"песни", "хиты", "треки"}) || starts_with_words(rest, {"хиты"}) ||
               (starts_with_words(rest, {"песни"}) && era(rest.substr(rest.find(' ') + 1)));
    if (one_of(first, {"русский", "классический", "тяжелый", "альтернативный"}))
        return one_of(rest, {"рок", "рэп", "метал", "джаз"});
    return false;
}

} // namespace spotify_voice

inline SpotifyVoiceSearch spotify_voice_search(const std::string& action, const std::string& kind,
                                               bool podcast, const SpotifyTrackRequest& request) {
    if (podcast) return {"episode", request.query};
    if (action == "play_liked") return {"track", request.query};
    if (action != "queue_query" && !kind.empty() && kind != "track") return {kind, request.query};

    // As in YandexMusicSearchPolicy, only infer a collection without explicit
    // track/artist hints. Never retry a failed exact search as a playlist.
    if (action == "play_query" && kind.empty() && request.title.empty() && request.artist.empty()) {
        const auto normalized = spotify_catalog_name(request.query);
        std::string_view term(normalized);
        while (spotify_voice::starts_with_words(term, {"алиса", "включи", "поставь", "выбери", "найди",
                                                      "запусти", "сыграй", "мне", "пожалуйста", "play"}))
            term.remove_prefix(term.find(' ') + 1);
        // This runs only after the dispatcher has selected Spotify.
        for (std::string_view prefix : {"в spotify ", "на spotify ", "в спотифай ", "на спотифай ", "на музыке "}) {
            if (term.rfind(prefix, 0) == 0) {
                term.remove_prefix(prefix.size());
                break;
            }
        }
        if (spotify_voice::collection(term))
            return {"playlist", term.size() == normalized.size() ? request.query : std::string(term)};
    }
    return {"track", request.quoted_search_term()};
}

} // namespace openstation

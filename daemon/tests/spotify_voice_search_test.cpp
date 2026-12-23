#include "net/spotify_voice_search.hpp"

#include <cassert>
#include <iostream>

int main() {
    using namespace openstation;
    const auto play = [](const std::string& query) {
        return spotify_voice_search("play_query", "", false, {query, "", ""});
    };
    for (const char* query : {
             "сборник русских песен", "Алиса, выбери сборник русских песен.",
             "Поставь мне подборку джаза", "Подборка для вечеринки", "Плейлист «Дорога»",
             "РУССКИЕ ХИТЫ", "русские песни", "русский рок", "хип-хоп", "рок", "джаз",
             "детские песни", "песни для детей", "включи детскую музыку", "музыка для сна",
             "спокойная музыка", "грустные песни", "весёлую музыку", "музыка под дождь",
             "музыка для тренировки", "хиты 90-х", "зарубежные хиты нулевых",
             "лучшие песни 2020", "Play workout music", "playlist Summer", "lo-fi",
             "музыка 90-х", "песни восьмидесятых", "Дискотека 2000-х", "90s hits", "Chill mix",
             "русские песни 90-х", "спокойная музыка для чтения", "музыку в стиле фанк"}) {
        const auto search = play(query);
        if (search.kind != "playlist") std::cerr << "Expected playlist for " << query << '\n';
        assert(search.kind == "playlist");
    }
    assert(play("Алиса, выбери сборник русских песен.").query == "сборник русских песен");
    assert(play("Алиса, включи на Музыке сборник русских песен.").query == "сборник русских песен");
    assert(play("Включи в Spotify русский рок").query == "русский рок");
    assert(play("хиты 90-х").query == "хиты 90-х");

    for (const char* query : {"Get Lucky", "песня про сборник", "плейлистика", "Рок-острова",
                              "Рок-н-ролл мёртв", "Группа крови", "Музыка нас связала",
                              "трек Джаз", "альбом Хиты", "my playlist", "песни Кино", "Дискотека Авария",
                              "Рок 24", "Музыка 2023 года", "Песни о любви", "", "..."}) {
        const auto search = play(query);
        assert(search.kind == "track" && search.query == query);
    }
    const SpotifyTrackRequest collection{"сборник русских песен", "", ""};
    for (const char* kind : {"album", "track", "playlist"}) {
        const auto search = spotify_voice_search("play_query", kind, false, collection);
        assert(search.kind == kind && search.query == collection.query);
    }
    const auto title = spotify_voice_search("play_query", "", false, {"русские хиты", "Русские хиты", ""});
    assert(title.kind == "track" && title.query == "track:\"Русские хиты\"");
    const auto artist = spotify_voice_search("play_query", "", false, {"джаз", "", "Джаз"});
    assert(artist.kind == "track" && artist.query == "artist:Джаз");
    assert(spotify_voice_search("play_query", "", true, collection).kind == "episode");
    assert(spotify_voice_search("queue_query", "playlist", false, collection).kind == "track");
    assert(spotify_voice_search("play_liked", "", false, collection).kind == "track");
}

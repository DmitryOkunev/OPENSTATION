#include "assistant/artist_request.hpp"
#include <cassert>
#include <iostream>

int main() {
    using namespace openstation;
    ArtistRequestContext context;
    const std::string name = "▁мак с @макс";
    assert(context.resolve("Макс, группа НАИВ!", name, true, 1000) == "наив");
    assert(context.resolve("Король и Шут.", name, true, 46000).empty());
    const auto artist = context.resolve("Любая песня.", name, true, 56000);
    assert(artist == "король и шут");
    const auto args = artist_play_args(artist);
    assert(args.get("action")->as_str() == "play_query");
    assert(args.get("artist")->as_str() == artist && args.get("query")->as_str() == artist);
    assert(!args.get("service") && !args.get("trackTitle"));
    assert(context.resolve("Любая песня", name, true, 56500).empty());
    assert(context.resolve("Макс, Макс! Король и Шут. Король и Шут.", name, true, 57000).empty());
    assert(context.resolve("Любой трек", name, true, 58500) == "король и шут");
    assert(context.resolve("Duran Duran.", name, true, 59000).empty());
    assert(context.resolve("Любую песню", name, true, 60500) == "duran duran");
    assert(context.resolve("Поставь Скази любой трек.", name, true, 80500) == "скази");
    assert(context.resolve("Алиса, включи любую песню группы Би-2", "алиса", false, 1) == "би 2");
    assert(context.resolve("Запусти любой трек от Daft Punk", name, false, 2) == "daft punk");
    assert(context.resolve("Включи группу «Кино», пожалуйста.", name, false, 3) == "кино");

    for (auto text : {"Группа Наив?", "Нет, не группа Наив", "Кто такая группа Наив",
                      "Включи любой трек для сна", "Включи что-нибудь из рока",
                      "Поставь любой трек из плейлиста", "Любую песню для тренировки",
                      "Включи «Группа крови»", "Группа крови", "Поставь «Группа из четырёх»",
                      "Группа Наив когда появилась", "Не включай группу Кино",
                      "Поставь любой трек на Spotify", "Включи группу Кино в Яндекс Музыке",
                      "Поставь любой трек через радио", "Группа Кино песня Звезда",
                      "Сколько сейчас времени", "Дальше", "Таймер на пять минут",
                      "Поставь подкаст", "Поставь трек на паузу", "Да", "Спасибо", "Кто поёт?"}) {
        assert(context.resolve(text, name, true, 10).empty());
        assert(context.resolve("Любая песня", name, true, 11).empty());
    }
    assert(context.resolve("Группа Кино", name, false, 20).empty());
    assert(context.resolve("Queen", name, true, 20000).empty());
    assert(context.resolve("любой трек", name, true, 35000).empty());
    assert(context.resolve("Muse", name, true, 40000).empty());
    context.clear();
    assert(context.resolve("любой трек", name, true, 41000).empty());
    assert(context.resolve("Queen", name, true, 42000).empty());
    assert(context.resolve("Любая песня", name, false, 43000).empty());
    auto result = json::Value::make_obj();
    assert(!artist_play_error(result).empty());
    result["ok"] = json::Value::make_bool(true);
    assert(!artist_play_error(result).empty());
    result["silent"] = json::Value::make_bool(true);
    assert(artist_play_error(result).empty());
    std::cout << "artist requests and context OK\n";
}

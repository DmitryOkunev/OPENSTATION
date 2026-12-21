#include "net/soundcloud_selection.hpp"
#include "assistant/artist_request.hpp"
#include <cassert>
#include <cstdio>

namespace {
using openstation::json::Value;
using namespace openstation::soundcloud::voice;

Value track(const char* id, const char* artist, const char* title,
            bool playable = true, bool preview = false) {
    auto t = Value::make_obj();
    t["id"] = Value::make_str(id);
    t["artist"] = Value::make_str(artist);
    t["title"] = Value::make_str(title);
    t["playable"] = Value::make_bool(playable);
    t["snip"] = Value::make_bool(preview);
    return t;
}

void check(const Search& search, const Value& items, std::initializer_list<std::string> ids) {
    const auto queue = select(search, items).queue;
    assert(queue.arr_val.size() == ids.size());
    size_t i = 0;
    for (const auto& id : ids) assert(queue.arr_val[i++].get("id")->as_str() == id);
}
}

int main() {
    auto items = Value::make_arr();
    items.push(track("1", "Juice WRLD", "K Like A Russian"));
    items.push(track("2", "Архив", "Король и Шут — Фокусник"));
    items.push(track("3", "Король и Шут", "Кукла колдуна", true, true));
    items.push(track("4", "Король И Шут", "Лесник"));
    items.push(track("4", "Король И Шут", "Лесник"));
    items.push(track("5", "Король", "Шут"));
    items.push(track("6", "Наивный", "Наив"));
    items.push(track("7", "НАИВ", "Суперзвезда"));
    items.push(track("8", "Skazi", "Out of Space"));
    items.push(track("9", "Би-20", "Кавер"));
    items.push(track("10", "Кино", "Группа крови"));
    items.push(track("11", "Лёд", "Снег", false));
    items.push(track("12", "Неизвестный", "Лед"));
    items.push(track("13", "Би-2", "Полковнику никто не пишет"));
    items.push(track("14", "Крови", "Другой трек"));

    // Exercise the same path as a settled live transcript, including the
    // model's clarification and an unrelated but playable first result.
    openstation::ArtistRequestContext context;
    const auto spoken = [&](const char* text, int ms) {
        const auto who = context.resolve(text, "макс", true, ms);
        assert(!who.empty());
        const auto args = openstation::artist_play_args(who);
        assert(args.get("action")->as_str() == "play_query");
        return make_search(args.get("query")->as_str(), args.get("artist")->as_str(), "", false);
    };
    check(spoken("Макс, группа Наив", 14000), items, {"7"});
    assert(context.resolve("Король и Шут", "макс", true, 48000).empty());
    check(spoken("Любая песня", 56000), items, {"4","2","3"});
    check(spoken("Поставь Скази любой трек", 80000), items, {"8"});
    check(spoken("Включи группу Queen", 90000), items, {});
    auto titles = Value::make_arr();
    titles.push(track("100", "Другой автор", "Кино без звука"));
    titles.push(track("101", "Архив", "Кино - Пачка сигарет"));
    titles.push(track("102", "Архив", "Кино — Группа крови"));
    check(spoken("Поставь группу Кино", 92000), titles, {"101", "102"});

    check(make_search("Группа Наив", "", "", false), items, {"7"});
    assert(make_search("Группа Наив", "", "", false).alternate() == "наив");
    check(make_search("НАИВ", "", "", false), items, {"7"});
    check(make_search("любая песня", "Король и Шут", "", false), items, {"4","2","3"});
    check(make_search("Король и Шут", "Король и Шут", "любой трек", false), items, {"4","2","3"});
    check(make_search("включи любую песню группы Король и Шут", "", "", false), items, {"4","2","3"});
    check(make_search("Король и Шут", "Король и Шут", "Лесник", false), items, {"4"});
    check(make_search("Король и Шут", "Король и Шут", "Фокусник", false), items, {"2"});
    check(make_search("Лесник", "Наив", "Лесник", false), items, {});
    check(make_search("Группа крови", "", "Группа крови", false), items, {"10"});
    check(make_search("Группа крови", "", "", false), items, {"10"});
    check(make_search("БИ-2", "", "", false), items, {"13"});
    const auto foreign = make_search("Поставь Скази любой трек", "", "", false);
    assert(key(foreign.text) == "skazi");
    check(foreign, items, {"8"});
    check(make_search("Скази", "Skazi", "", false), items, {"8"});
    check(make_search("K Like A Russian", "", "K Like A Russian", false), items, {"1"});
    check(make_search("любая песня", "", "", false), items, {});
    check(make_search("Ничего похожего", "", "", false), items, {});
    const auto unavailable = select(make_search("Лед", "", "", false), items);
    assert(unavailable.matched_unavailable && unavailable.queue.arr_val.empty());

    const std::string url = "https://soundcloud.com/test/sets/playlist-1";
    const auto direct = make_search(url, "", "", true);
    assert(direct.text == url);
    check(direct, items, {"1","2","3","4","5","6","7","8","9","10","12","13","14"});
    std::puts("soundcloud_selection_test: OK");
}

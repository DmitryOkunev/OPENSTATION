#include "system/alarm_schedule.hpp"
#include "assistant/assistant_intents.hpp"

#include <cassert>
#include <ctime>

using namespace openstation;

static struct tm at(int wday, int hour, int min) {
    struct tm t {};
    t.tm_wday = wday;  // Sun=0
    t.tm_hour = hour;
    t.tm_min = min;
    return t;
}

int main() {
    // 1. Scan window: normal ticks look at the new minute only.
    assert(alarm_scan_from(1000, 1001) == 1001);
    // A loop that stalled for 3 minutes re-checks the skipped minutes...
    assert(alarm_scan_from(1000, 1003) == 1001);
    // ...but never more than the catch-up window back.
    assert(alarm_scan_from(1000, 1100) == 1100 - kAlarmCatchUpMinutes);
    // First tick after a (re)start looks back over the window (an OTA restart takes ~90 s).
    assert(alarm_scan_from(-1, 2000) == 2000 - kAlarmCatchUpMinutes);
    // Clock stepped backwards: nothing to scan on this tick.
    assert(alarm_scan_from(3000, 2990) > 2990);

    // 2. Matching: repeat days (Mon=0 in AlarmEntry, tm_wday Sun=0).
    AlarmEntry weekday;
    weekday.id = 1;
    weekday.time = "07:30";
    for (int d = 0; d < 5; ++d) weekday.days[d] = true;  // Mon..Fri
    assert(alarm_matches(weekday, at(1, 7, 30)));   // Monday
    assert(alarm_matches(weekday, at(5, 7, 30)));   // Friday
    assert(!alarm_matches(weekday, at(6, 7, 30)));  // Saturday
    assert(!alarm_matches(weekday, at(0, 7, 30)));  // Sunday
    assert(!alarm_matches(weekday, at(1, 7, 31)));
    weekday.enabled = false;
    assert(!alarm_matches(weekday, at(1, 7, 30)));

    AlarmEntry once;
    once.id = 2;
    once.time = "06:05";
    assert(alarm_is_one_shot(once));
    assert(alarm_matches(once, at(3, 6, 5)));
    assert(!alarm_matches(once, at(3, 6, 50)));

    // 3. Already rung (e.g. by the previous daemon instance) -> skipped during catch-up.
    std::vector<AlarmFired> fired{{1, 5000}, {2, 4000}};
    assert(alarm_already_fired(fired, 1, 5000));
    assert(!alarm_already_fired(fired, 1, 5001));
    assert(!alarm_already_fired(fired, 3, 5000));
    alarm_prune_fired(fired, 5003);
    assert(fired.size() == 1 && fired[0].id == 1);

    // 4. Persistence round trip; garbage lines are ignored.
    const auto text = alarm_fired_serialize({{7, 123456}, {8, 123457}});
    const auto back = alarm_fired_parse(text + "junk\n\n9\n");
    assert(back.size() == 2 && back[0].id == 7 && back[1].minute == 123457);
    assert(alarm_fired_parse("").empty());

    // 5. Music/radio query classification for wake alarms.
    {
        AlarmEntry a;
        a.sound = "chime";
        assert(classify_alarm_music(a).kind == AlarmMusicKind::Chime);
        a.sound = "wave";
        assert(classify_alarm_music(a).kind == AlarmMusicKind::MyWave);
        a.sound = "calm";
        assert(classify_alarm_music(a).kind == AlarmMusicKind::CalmWave);
        a.sound = "chime";
        a.music_query = "радио Европа Плюс";
        auto p1 = classify_alarm_music(a);
        assert(p1.kind == AlarmMusicKind::Radio && p1.query == "Европа Плюс");
        a.music_query = "DFM";
        auto p2 = classify_alarm_music(a);
        assert(p2.kind == AlarmMusicKind::MusicQuery && p2.query == "DFM");
        a.music_query = "Record fm";
        auto p3 = classify_alarm_music(a);
        assert(p3.kind == AlarmMusicKind::Radio && p3.query == "Record fm");
        a.music_query = "Моя волна";
        assert(classify_alarm_music(a).kind == AlarmMusicKind::MyWave);
        a.music_query = "Спокойная волна";
        assert(classify_alarm_music(a).kind == AlarmMusicKind::CalmWave);
        a.music_query = "Любимые треки";
        assert(classify_alarm_music(a).kind == AlarmMusicKind::Liked);
    }

    // 6. Days parsing, deduplicating upsert, and Cyrillic/time cancel matching.
    {
        bool valid = false;
        const auto wd = parse_alarm_days_csv("1,2,3,4,5", valid);
        assert(valid);
        assert(wd[0] && wd[4] && !wd[5] && !wd[6]);
        assert(parse_alarm_days_csv("будни", valid) == wd && valid);
        assert(parse_alarm_days_csv("по будням", valid) == wd && valid);
        assert(parse_alarm_days_csv("ПН–ПТ", valid) == wd && valid);
        assert(parse_alarm_days_csv("Понедельник, Вт, среда, четверг, пятница", valid) == wd && valid);
        const auto weekend = parse_alarm_days_csv("по выходным", valid);
        assert(valid && weekend[5] && weekend[6] && !weekend[4]);
        assert(parse_alarm_days_csv("суббота, воскресенье", valid) == weekend && valid);
        const std::array<bool, 7> none{};
        for (auto bad : {"1,8", "будни,завтра", "пн,,вт", ",", "1,", ",1", "все кроме пятницы"})
            assert(parse_alarm_days_csv(bad, valid) == none && !valid);
        assert(parse_alarm_days_csv("", valid) == none && valid);
        auto n = json::Value::make_num(7.5);
        assert(alarm_clock_field(&n, 23) == -1);
        n = json::Value::make_num(-0.2);
        assert(alarm_clock_field(&n, 59) == -1);
        n = json::Value::make_int(59);
        assert(alarm_clock_field(&n, 59) == 59 && alarm_clock_field(&n, 23) == -1);
        assert(alarm_clock_field(nullptr, 59) == -1);
        n = json::Value::make_str("8");
        assert(alarm_clock_field(&n, 23) == -1);

        std::vector<AlarmEntry> list;
        AlarmEntry saved;
        bool replaced = false;
        assert(!upsert_alarm(list, 24, 0, "", "", {}, false, saved, replaced));
        assert(upsert_alarm(list, 7, 5, "Утро", "", {}, true, saved, replaced));
        assert(!replaced && list.size() == 1 && saved.time == "07:05" && saved.sound == "chime");
        const int first_id = saved.id;

        // Duplicate time + same days updates in place instead of piling duplicates.
        assert(upsert_alarm(list, 7, 5, "Бодрое утро", "радио Европа Плюс", {}, false, saved, replaced));
        assert(replaced && list.size() == 1 && saved.id == first_id);
        assert(saved.sound == "music" && saved.music_query == "радио Европа Плюс");

        assert(upsert_alarm(list, 8, 30, "Йога", "Моя волна", wd, true, saved, replaced));
        assert(!replaced && list.size() == 2 && saved.sound == "wave" && saved.music_query.empty());

        // Case-insensitive Cyrillic label match removes only Yoga alarm.
        assert(cancel_matching_alarms(list, "йога") == 1 && list.size() == 1);
        assert(cancel_matching_alarms(list, "7:05") == 1 && list.empty());
    }
    {
        const auto timer = alert_request("Алиса, выключи таймер", "", true);
        const auto alarm = alert_request("Останови будильник!", "", true);
        assert(timer.matches_ring(true, 1, "Чай", ""));
        assert(!timer.matches_ring(false, 1, "Работа", "07:00"));
        assert(!alarm.matches_ring(true, 1, "Чай", ""));
        assert(alarm.matches_ring(false, 1, "Работа", "07:00"));
        assert(alert_request("Стоп", "", true).matches_ring(true, 4, "Кухня", ""));
        assert(alert_request("Стоп", "", true).matches_ring(false, 4, "Подъём", "08:00"));
        assert(!alert_request("Выключи таймер", "2", true).matches_ring(true, 1, "Чай", ""));
        assert(alert_request("Выключи таймер", "чай", true).matches_ring(true, 1, "ЧАЙ", ""));
        assert(!alert_request("Отмени таймер", "все будильники", false).valid);
        assert(!alert_request("Отмени будильник", "all", false).valid);
        assert(!alert_request("Не отменяй все будильники", "all", false).valid);
        assert(!alert_request("Как отменить все таймеры?", "all", false).valid);
        assert(!alert_request("Отмени все таймеры", "", false).valid);
        for (auto text : {"Все будильники включены?", "Удали все будильники кроме семи",
                          "Удали все будильники на семь", "Скажи удали все будильники",
                          "Что произойдёт если удалить все таймеры", "«Отмени все таймеры»",
                          "Удалить все таймеры?", "Проверь все таймеры", "Отключи все таймеры на кухне"})
            assert(!alert_request(text, "all", false).valid);
        assert(!alert_request("Выключи музыку", "alarm", false).valid);
        assert(!alert_request("Покажи таймер на кухне", "кухня", false).valid);
        assert(alert_request("Алиса, отмени, пожалуйста, все будильники!", "all", false).valid);
        assert(alert_request("Лада, все таймеры удали", "all", false, "Лада").valid);
        assert(alert_request("Cancel all alarms", "all", false).kind == AlarmTarget::Alarm);
        assert(alert_request("Отмени таймер на кухне", "кухня", false).valid);
        assert(!alert_request("Отмени таймер на кухне", "", false).valid);
        assert(!alert_request("Отмени будильник на семь", "alarm", false).valid);
        assert(!alert_request("Отмени последний таймер", "1", false).valid);
        assert(!alert_request("Отмени будильник на 7:00", "08:00", false).valid);
        assert(!alert_request("Отмени будильник на 7:00", "73", false).valid);
        assert(!alert_request("Отмени будильники на 7:00 и 9:00", "7:00", false).valid);
        assert(alert_request("Алиса, отмени будильник на 7:00!", "07:00", false).valid);
        assert(alert_request("Отмени будильник на семь", "7:00", false).valid);
        assert(alert_request("Отмени последний таймер", "", false).valid);
        assert(alert_request("Алиса, отключи будильник", "", false).valid);
        assert(!alert_request("Поставь музыку на паузу", "", true).valid);
        assert(alert_request("Хватит", "", true).valid);
        const auto all_timers = alert_request("Отмени все таймеры", "all", false);
        assert(all_timers.valid && all_timers.kind == AlarmTarget::Timer);
        const auto all_alarms = alert_request("Удали все будильники", "все", false);
        assert(all_alarms.valid && all_alarms.kind == AlarmTarget::Alarm);
        assert(alert_request("Отмени будильник на семь", "7:00", false).kind == AlarmTarget::Alarm);
        assert(alert_request("Отмени последний таймер", "", false).kind == AlarmTarget::Timer);
        assert(!alert_request("Останови таймер", "будильник", true).valid);
    }
    {
        AlarmEntry a, b;
        a.id=1; a.enabled=true; a.time="00:00"; a.label="Работа";
        b.id=2; b.enabled=true; b.time="07:00"; b.label="Работа 1";
        std::vector<AlarmEntry> list{a,b};
        assert(cancel_matching_alarms(list,"") == 0 && list.size() == 2);
        assert(cancel_matching_alarms(list,"рабо") == 0 && list.size() == 2);
        assert(cancel_matching_alarms(list,"0:xx") == 0 && list.size() == 2);
        assert(cancel_matching_alarms(list,"7:0x") == 0 && list.size() == 2);
        assert(cancel_matching_alarms(list,"работа") == 1 && list.front().id == 2);
        assert(cancel_matching_alarms(list,"1") == 0 && list.front().id == 2);
        assert(cancel_matching_alarms(list,"7:00") == 1 && list.empty());
        a.time=b.time;
        list={a,b};
        assert(cancel_matching_alarms(list,"7:00") == 0 && list.size() == 2);
        assert(cancel_matching_alarms(list,"all") == 2 && list.empty());
    }
    return 0;
}

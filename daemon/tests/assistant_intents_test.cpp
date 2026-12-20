#include "assistant/assistant_intents.hpp"
#include <cassert>

int main() {
    using openstation::is_assistant_stop_request;
    using openstation::bluetooth_change_conflicts;
    using openstation::microphone_change_conflicts;
    using openstation::spoken_timer_duration;
    for (const auto* q : {"Как включить блютуз?", "Не включай Bluetooth",
                          "Алиса, не включи блютуз", "Подключи телефон к телевизору",
                          "Повтори фразу «включи блютуз»", "Выключи блютуз"})
        assert(bluetooth_change_conflicts(q, "discoverable"));
    assert(bluetooth_change_conflicts("Не выключай блютуз", "disable"));
    assert(!bluetooth_change_conflicts("Как включить Bluetooth?", "status"));
    assert(!bluetooth_change_conflicts("Алиса, включи блютуз", "discoverable"));
    assert(!bluetooth_change_conflicts("Пожалуйста, отключи Bluetooth", "disable"));
    for (const auto* q : {"", "Алиса", "Который час?", "Отключить Bluetooth?", "Режим блютуз?",
                          "Переключи Bluetooth?", "Включить блютуз?", "Включи музыку", "Покажи список устройств",
                          "Скажи как мне включить блютуз", "Блютуз включён?", "Не врубай блютус",
                          "Алиса, не выключи Bluetooth", "Включи Bluetooth на телефоне",
                          "Пусть поёт песня включи Bluetooth", "“Включи блютуз”",
                          "Включи блютуз через час", "Включи блютуз, хотя нет, отмени"}) {
        assert(!bluetooth_change_conflicts(q, "status"));
        for (const auto* action : {"discoverable", "disable", "enable", "toggle"})
            assert(bluetooth_change_conflicts(q, action));
    }
    for (const auto* q : {"Включи БЛЮТУС", "Вруби блютуз", "Включить блютуз",
                          "Алиса, подключи телефон по блютуз", "Режим блютуз",
                          "Перейди в режим Bluetooth", "включи пожалуйста bluetooth на колонке",
                          "Включите bluetooth", "Turn Bluetooth on"}) {
        assert(!bluetooth_change_conflicts(q, "discoverable"));
        assert(bluetooth_change_conflicts(q, "disable"));
        assert(bluetooth_change_conflicts(q, "toggle"));
    }
    assert(!bluetooth_change_conflicts("Переключи Bluetooth", "toggle"));
    assert(!bluetooth_change_conflicts("Джарвис, выключи Bluetooth", "disable", "джарвис"));
    assert(bluetooth_change_conflicts("Джарвис, выключи Bluetooth", "disable", "макс"));
    for (const auto* q : {"", "Как отключить микрофон?", "Алиса, не выключай микрофон",
                          "Не знаю, включён ли микрофон", "«Включи микрофон»", "Переведи mute the mic",
                          "Микрофон работает?", "Включить микрофон?", "Отключить микрофон?",
                          "Замутим вечеринку", "Заглуши музыку", "Mute",
                          "Включи микрофон телевизора", "Выключи микрофон на телефоне",
                          "Отключи микрофон через час", "Не надо включать микрофон"}) {
        assert(microphone_change_conflicts(q, true));
        assert(microphone_change_conflicts(q, false));
    }
    for (const auto* q : {"Микрофон выключи", "Отключи, пожалуйста, микрофоны на колонке",
                          "Алиса, заглуши свой микрофон!", "MUTE THE MIC", "turn the microphone off"}) {
        assert(!microphone_change_conflicts(q, true));
        assert(microphone_change_conflicts(q, false));
    }
    assert(!microphone_change_conflicts("Макс, включи микрофон", false, "макс"));
    assert(!microphone_change_conflicts("Пожалуйста, включи микрофоны", false));
    assert(microphone_change_conflicts("unmute the microphone", true));
    assert(!microphone_change_conflicts("unmute the microphone", false));
    assert(spoken_timer_duration(5400) == "1 час 30 минут");
    assert(spoken_timer_duration(3661) == "1 час 1 минуту 1 секунду");
    assert(spoken_timer_duration(61,true) == "1 минута 1 секунда");
    assert(spoken_timer_duration(1344) == "22 минуты 24 секунды");
    assert(spoken_timer_duration(11*3600+14*60+11) == "11 часов 14 минут 11 секунд");
    assert(spoken_timer_duration(0) == "0 секунд");
    assert(is_assistant_stop_request("выключись"));
    assert(is_assistant_stop_request("алиса, выключись!"));
    assert(is_assistant_stop_request("алиса, пожалуйста выключись."));
    assert(is_assistant_stop_request("Алиса, выключись, пожалуйста!"));
    assert(is_assistant_stop_request("Макс, закончи диалог", "макс"));
    assert(!is_assistant_stop_request("Джарвис, закончи диалог", "макс"));
    assert(!is_assistant_stop_request("\"выключись\""));
    assert(!is_assistant_stop_request("заверши разговор в приложении"));
    assert(!is_assistant_stop_request("выключи телевизор"));
    assert(!is_assistant_stop_request("телевизор выключись"));
    assert(!is_assistant_stop_request("не выключись"));
    assert(!is_assistant_stop_request("выключи музыку"));
    assert(openstation::block_power_tool_for_stop(true, "tv_hdmi_cec"));
    assert(openstation::block_power_tool_for_stop(true, "device_power"));
    assert(openstation::block_power_tool_for_stop(true, "remote_control"));
    assert(openstation::block_power_tool_for_stop(true, "set_mic_mute"));
    assert(openstation::block_power_tool_for_stop(true, "manage_apps"));
    assert(!openstation::block_power_tool_for_stop(false, "tv_hdmi_cec"));
    assert(!openstation::block_power_tool_for_stop(true, "stop_assistant"));
    assert(openstation::normalize_device_power_action("restart_daemon") == "restart_daemon");
    assert(openstation::normalize_device_power_action("restart") == "restart_daemon");
    assert(openstation::normalize_device_power_action("reboot_daemon") == "restart_daemon");
    assert(openstation::normalize_device_power_action("wake") == "screen_wake");
    assert(openstation::normalize_device_power_action("sleep") == "screen_sleep");
    assert(openstation::normalize_device_power_action("reboot") == "reboot");

    assert(openstation::reroute_tv_power_tool("Алиса, выключи телевизор", "screen_sleep") == "standby");
    assert(openstation::reroute_tv_power_tool("Алиса, включи телевизор", "screen_wake") == "wake");
    assert(openstation::reroute_tv_power_tool("выключи тв", "sleep") == "standby");
    assert(openstation::reroute_tv_power_tool("вруби телек", "wake") == "wake");
    assert(openstation::reroute_tv_power_tool("выключи колонку", "screen_sleep").empty());
    assert(openstation::reroute_tv_power_tool("выключи станцию и телевизор", "screen_sleep").empty());
    assert(openstation::reroute_tv_power_tool("выключи телевизор", "restart_daemon").empty());

    using openstation::is_liked_music_query;
    assert(is_liked_music_query("Избранное"));
    assert(is_liked_music_query("мой плейлист Избранное"));
    assert(is_liked_music_query("Мне нравится"));
    assert(is_liked_music_query("мои любимые треки"));
    assert(is_liked_music_query("", "Избранное", ""));
    assert(!is_liked_music_query("Любэ - Конь", "Конь", "Любэ"));
    assert(!is_liked_music_query("Избранное", "", "Би-2"));
    assert(!is_liked_music_query("мой плейлист Дорога"));
}

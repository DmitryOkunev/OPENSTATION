#include "assistant/assistant_intents.hpp"
#include <cassert>

int main() {
    using openstation::is_assistant_stop_request;
    assert(is_assistant_stop_request("выключись"));
    assert(is_assistant_stop_request("алиса, выключись!"));
    assert(is_assistant_stop_request("алиса, пожалуйста выключись."));
    assert(!is_assistant_stop_request("выключи телевизор"));
    assert(!is_assistant_stop_request("телевизор выключись"));
    assert(!is_assistant_stop_request("не выключись"));
    assert(!is_assistant_stop_request("выключи музыку"));
    assert(openstation::block_power_tool_for_stop(true, "tv_hdmi_cec"));
    assert(openstation::block_power_tool_for_stop(true, "device_power"));
    assert(openstation::block_power_tool_for_stop(true, "remote_control"));
    assert(!openstation::block_power_tool_for_stop(false, "tv_hdmi_cec"));
    assert(!openstation::block_power_tool_for_stop(true, "stop_assistant"));
    using openstation::block_music_tool_for_dictation;
    assert(block_music_tool_for_dictation("Повтори мои слова. Группа Биртман, песня Катя Лель.", "music_control"));
    assert(block_music_tool_for_dictation("  Алиса, повтори за мной: Включи Spotify.", "music_control"));
    assert(!block_music_tool_for_dictation("Алиса, повтори песню Катя Лель группы Биртман.", "music_control"));
    assert(!block_music_tool_for_dictation("Алиса, включи в Spotify группу Биртман.", "music_control"));
    assert(!block_music_tool_for_dictation("Прочитай вслух этот текст", "system_info"));
    assert(openstation::normalize_device_power_action("restart_daemon") == "restart_daemon");
    assert(openstation::normalize_device_power_action("restart") == "restart_daemon");
    assert(openstation::normalize_device_power_action("reboot_daemon") == "restart_daemon");
    assert(openstation::normalize_device_power_action("wake") == "screen_wake");
    assert(openstation::normalize_device_power_action("sleep") == "screen_sleep");
    assert(openstation::normalize_device_power_action("reboot") == "reboot");
}

#include "net/zigbee_mqtt.hpp"

#include <cassert>
#include <set>

using namespace openstation;
using namespace openstation::zigbee;

static json::Value parse(const std::string& payload) {
    json::Value result;
    assert(json::Parser::parse(payload, result) && result.is_obj());
    return result;
}

int main() {
    MqttConfig cfg;
    cfg.base_topic = "room";
    cfg.enabled = true;
    {
        struct Radio {
            std::vector<std::pair<std::string, int>> sent;
            void control_device(const std::string&, const std::string& command, int n = -1) {
                sent.emplace_back(command, n);
            }
        } radio;
        auto send = [&](const char* json) { handle_mqtt_command("zigbee/abcd/set", json, radio); };
        send(R"({"state":"ON","color":{"r":255,"g":100,"b":0},"brightness":127})");
        send(R"({"color":"#0000ff"})");
        send(R"({"color":{"hex":"#1200aa"}})");
        send(R"({"color":{"r":0,"g":120,"b":255},"state":"OFF"})");
        send(R"({"color":{"r":0,"g":120,"b":255},"brightness":0})");
        send(R"({"state":"ON","color":{"r":1,"b":0}})");
        send(R"({"color":{"r":1.1,"g":0,"b":0}})");
        send(R"({"color":{"r":256,"g":0,"b":0}})");
        send(R"({"state":"ON","color":"#rrggbb"})");
        send(R"({"color_temp":300,"color_mode":"color_temp","color":"#44ff66"})");
        assert((radio.sent == std::vector<std::pair<std::string, int>>{
            {"color", 0xFF6400}, {"brightness", 50}, {"color", 255}, {"color", 0x1200AA},
            {"off", -1}, {"brightness", 0}, {"color_temp", 300}}));
        radio.sent.clear();
        send(R"({"state":"OFF","color_mode":"color_temp","color_temp":300,"brightness":127})");
        send(R"({"state":"off","brightness":200})");
        send(R"({"state":"ON","color_temp":320,"brightness":0})");
        assert((radio.sent == std::vector<std::pair<std::string, int>>{
            {"off", -1}, {"off", -1}, {"brightness", 0}}));
        ZigbeeDevice lamp;
        lamp.ieee = 0x2334;
        lamp.category = "light";
        lamp.in_clusters = {0x0006, 0x0008, 0x0300};
        const auto id = ieee_to_hex(lamp.ieee);
        auto config = [&] {
            return parse(make_topics(cfg, {lamp}, false).at(
                "homeassistant/light/openstation_zb_" + id + "/config"));
        };
        assert(!config().get("supported_color_modes"));
        lamp.color_device_type = 0x010C;
        assert(!lamp.supports_color() && lamp.supports_color_temp());
        assert(config()["supported_color_modes"].dump() == R"(["color_temp"])");
        lamp.color_capabilities = kColorHS | kColorCT;
        assert(config()["supported_color_modes"].dump() == R"(["rgb","color_temp"])");
        lamp.color_mode = 0;
        lamp.color_rgb = 0xFD04AA;
        lamp.has_color_temp = true;
        auto state = device_state(lamp);
        assert(state["color_mode"].as_str() == "rgb" && !state.get("color_temp"));
        assert(state["color"]["r"].as_int() == 253 && state["color"]["g"].as_int() == 4 &&
               state["color"]["b"].as_int() == 170);
        lamp.color_mode = 2;
        state = device_state(lamp);
        assert(state["color_mode"].as_str() == "color_temp" && state.get("color_temp") && !state.get("color"));
    }
    ZigbeeDevice button;
    button.ieee = 0x1234;
    button.category = "button";
    button.model = "lumi.remote.b1acn02";
    button.manufacturer = "LUMI";
    button.name = "Hall";
    button.lqi = 10;
    button.has_battery = true;
    button.battery_pct = 82;
    button.last_action = "single";
    button.reported = {"action"};

    const auto address = ieee_to_hex(button.ieee);
    const std::string id = "openstation_zb_" + address;
    const std::string prefix = "room/zigbee/" + address;
    const auto topics = make_topics(cfg, {button}, false);
    assert(!topics.count(prefix + "/action"));
    assert(!parse(topics.at(prefix + "/state")).get("action"));
    const auto sensor = "homeassistant/sensor/" + id;
    assert(parse(topics.at(sensor + "/config"))["val_tpl"].as_str() == "{{ value_json.linkquality }}");
    assert(parse(topics.at(sensor + "_bat/config"))["device"]["identifiers"].arr_val.at(0).as_str() == id);

    const std::vector<std::string> actions = {
        "single", "double", "triple", "quadruple", "quintuple", "many", "hold", "release"
    };
    std::set<std::string> trigger_types;
    ButtonEvents events;
    for (const auto& action : actions) {
        auto trigger = parse(topics.at("homeassistant/device_automation/" + id + "/action_" + action + "/config"));
        assert(trigger["automation_type"].as_str() == "trigger");
        assert(trigger["topic"].as_str() == prefix + "/action");
        assert(trigger["payload"].as_str() == action);
        assert(trigger["device"]["identifiers"].arr_val.at(0).as_str() == id);
        assert(trigger["subtype"].as_str() == "button_1");
        assert(!trigger["type"].as_str().empty() && trigger_types.insert(trigger["type"].as_str()).second);
        button.last_action = action;
        assert(events.push(button));
    }

    std::vector<std::pair<std::string, std::string>> sent;
    auto publish = [&](const std::string& topic, const std::string& data) {
        sent.emplace_back(topic, data);
        return true;
    };
    // Neither repeated identical actions nor hold/release may be coalesced.
    assert(events.push(button));
    events.flush(cfg, {button}, false, publish);
    assert(sent.size() == (actions.size() + 1) * 2);
    for (size_t i = 0; i <= actions.size(); ++i) {
        const auto& expected = i == actions.size() ? actions.back() : actions[i];
        assert(sent[i * 2].first == prefix + "/action" && sent[i * 2].second == expected);
        assert(sent[i * 2 + 1].first == prefix + "/state");
        auto state = parse(sent[i * 2 + 1].second);
        assert(state["action"].as_str() == expected);
        assert(state["battery"].as_int() == 82 && state["linkquality"].as_int() == 10);
    }
    sent.clear();
    button.reported = {"battery"};
    assert(!events.push(button));
    assert(make_topics(cfg, {button}, false) == topics);
    button.reported = {"action"};
    button.last_action = "invalid";
    assert(!events.push(button));
    button.last_action = "double";
    events.flush(cfg, {button}, false, publish);
    assert(sent.empty());

    // No delayed command after reconnect, send failure or device removal.
    assert(events.push(button));
    events.flush(cfg, {button}, true, publish);
    assert(events.push(button));
    events.flush(cfg, {}, false, publish);
    assert(events.push(button));
    events.flush(cfg, {button}, false, [](const auto&, const auto&) { return false; });
    events.flush(cfg, {button}, false, publish);
    assert(sent.empty());

    cfg.discovery = false;
    cfg.zigbee_mirror = true;
    auto mirrored = make_topics(cfg, {button}, false);
    assert(mirrored.size() == 2 && !parse(mirrored.at("zigbee2mqtt/Hall")).get("action"));
    assert(events.push(button));
    events.flush(cfg, {button}, false, publish);
    assert(sent.size() == 4 && sent[2].first == "zigbee2mqtt/Hall/action" && sent[2].second == "double");
    assert(sent[3].first == "zigbee2mqtt/Hall" && sent[3].second == sent[1].second);
    sent.clear();
    auto other = button;
    ++other.ieee;
    other.model = "unrelated";
    assert(!events.push(other));
    assert(events.push(button));
    events.flush(cfg, {button, other}, false, publish);
    assert(sent.size() == 2); // Ambiguous mirror name, only publish by IEEE.
    return 0;
}

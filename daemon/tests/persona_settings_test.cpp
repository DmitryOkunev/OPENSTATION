#include "plugins/live_personas_plugin.hpp"
#include <cassert>

int main() {
    using namespace openstation;
    AssistantProfile applied;
    int calls = 0;
    PluginHost host;
    host.apply_assistant_profile = [&](const AssistantProfile& p) { applied = p; ++calls; return true; };
    std::map<std::string, json::Value> settings;
    LivePersonasPlugin plugin;
    plugin.attach_host(host);
    assert(plugin.on_init(settings, true));
    json::Value args;
    assert(json::Parser::parse(R"({"name":"Макс","voice":"Puck","followUpSec":3})", args));
    assert(plugin.on_action("configure_assistant", args, settings)["ok"].as_bool());
    assert(applied.id == "bro_max" && applied.name == "Макс");
    assert(applied.voice_name == "Puck" && applied.follow_up_sec == 3);
    int previous = calls;
    assert(plugin.on_action("configure_assistant", args, settings)["ok"].as_bool());
    assert(calls == previous); // Unchanged saves must not stop/reconnect a live session.
    LivePersonasPlugin restored;
    restored.attach_host(host);
    assert(restored.on_init(settings, true));
    assert(applied.id == "bro_max" && applied.voice_name == "Puck" && applied.follow_up_sec == 3);
    assert(json::Parser::parse(R"({"persona":"Джарвис","greet":false})", args));
    assert(restored.on_action("select", args, settings)["ok"].as_bool());
    assert(applied.id == "jarvis" && applied.voice_name == "Charon");
    assert(applied.follow_up_sec == 3);
    assert(settings["voiceOverride"].as_str().empty());
    assert(json::Parser::parse(R"({"voice":"Puck"})", args));
    assert(restored.on_action("configure_assistant", args, settings)["ok"].as_bool());
    assert(applied.voice_name == "Puck");
    assert(restored.on_action("next_persona", json::Value::make_obj(), settings)["ok"].as_bool());
    assert(settings["voiceOverride"].as_str().empty());
}

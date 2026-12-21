#include "plugins/volume_display_plugin.hpp"
namespace openstation {
json::Value VolumeDisplayPlugin::manifest_json() const {
    json::Value v;
    json::Parser::parse(R"({"schemaVersion":2,"id":"volume_display","name":"Громкость 1–10","version":"1.1.0","author":"OpenStation","category":"Аудио","icon":"/sprites/speaker.svg","builtin":true,"description":"Дробная шкала 0–10 штатной прокруткой Max 053: 15% показывает положение между 1 и 2. Звуковая громкость и микрофоны не меняются. Требуются штатные GIF в /system/vendor/quasar/frontal_animation/25x16/rcu_volume.","settingsSchema":[],"actions":[{"id":"preview","label":"Показать громкость","runner":{"type":"native"}}],"tools":[]})",v);
    return v;
}
bool VolumeDisplayPlugin::on_init(const std::map<std::string,json::Value>&, bool enabled) {
    std::string error; return on_set_enabled(enabled,error);
}
bool VolumeDisplayPlugin::on_set_enabled(bool enabled, std::string&) {
    std::lock_guard<std::mutex> lock(mu_);
    enabled_ = enabled;
    if (host_.apply) host_.apply(enabled);
    return true;
}
json::Value VolumeDisplayPlugin::on_action(const std::string& id, const json::Value&, std::map<std::string,json::Value>&) {
    std::lock_guard<std::mutex> lock(mu_);
    auto v = json::Value::make_obj();
    const bool ok = id == "preview" && static_cast<bool>(host_.preview);
    if (ok) host_.preview();
    v["ok"] = json::Value::make_bool(ok);
    if (!ok) v["error"] = json::Value::make_str("Неизвестное действие или экран недоступен");
    return v;
}
json::Value VolumeDisplayPlugin::on_tool(const std::string&, const json::Value&, std::map<std::string,json::Value>&) {
    auto v=json::Value::make_obj(); v["ok"]=json::Value::make_bool(false); return v;
}
json::Value VolumeDisplayPlugin::get_runtime_json() const {
    std::lock_guard<std::mutex> lock(mu_);
    auto v=json::Value::make_obj(); v["enabled"]=json::Value::make_bool(enabled_); return v;
}
void VolumeDisplayPlugin::on_stop() { std::string error; on_set_enabled(false,error); }
}

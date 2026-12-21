#pragma once
#include "plugins/plugin_manager.hpp"
namespace openstation {
struct VolumeDisplayHost {
    std::function<void(bool)> apply;
    std::function<void()> preview;
};
class VolumeDisplayPlugin : public INativePlugin {
public:
    explicit VolumeDisplayPlugin(VolumeDisplayHost host) : host_(std::move(host)) {}
    std::string id() const override { return "volume_display"; }
    bool default_enabled() const override { return false; }
    json::Value manifest_json() const override;
    bool on_init(const std::map<std::string,json::Value>&, bool enabled) override;
    bool on_set_enabled(bool enabled, std::string&) override;
    bool on_settings_changed(std::map<std::string,json::Value>&, std::string&) override { return true; }
    json::Value on_action(const std::string&, const json::Value&, std::map<std::string,json::Value>&) override;
    json::Value on_tool(const std::string& id, const json::Value& args, std::map<std::string,json::Value>& settings) override;
    json::Value get_runtime_json() const override;
    void on_stop() override;
private:
    mutable std::mutex mu_;
    VolumeDisplayHost host_;
    bool enabled_ = false;
};
}

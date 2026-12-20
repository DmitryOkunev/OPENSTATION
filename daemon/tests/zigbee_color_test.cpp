#include "zigbee/zigbee_manager.hpp"

#include <cassert>

namespace openstation {

struct ZigbeeColorTest {
    static void run() {
        using namespace zigbee;
        ZigbeeManager mgr;
        mgr.hw_present_ = true;
        mgr.ready_ = true;
        mgr.coord_ieee_ = 0x00124B0000000001ULL;
        auto& lamp = mgr.devices_[0x1234];
        lamp.ieee = 0x1234;
        lamp.short_addr = 0x2010;
        lamp.name = "Strip";
        lamp.endpoints = {1, 11};
        const auto id = ieee_to_hex(lamp.ieee);
        std::string err;
        assert(!mgr.control_device(id, "color", 0xFF0000, &err));
        assert(err == "unsupported_color" && mgr.indirect_queue_.empty());

        // Color server on EP 11, while EP 1 is the first endpoint in the database.
        mgr.handle_zdo_message(lamp, 0x8004, {0, 0, 0x10, 0x20, 14,
            11, 0x04, 0x01, 0x0D, 0x01, 0, 3, 6, 0, 8, 0, 0, 3, 0});
        assert(lamp.category == "light" && lamp.color_ep == 11);
        assert(lamp.supports_color() && lamp.supports_color_temp());
        // The TV can offer a dimmer before a lamp sends its first level report.
        auto paired = mgr.get_status_json()["devices"].arr_val.at(0);
        assert(paired["supportsBrightness"].as_bool());
        assert(!paired["state"].get("brightness"));
        auto frame = [&](size_t n) {
            MacFrame mac;
            NwkFrame nwk;
            ApsFrame aps;
            assert(parse_mac_frame(mgr.indirect_queue_.at(n).mac_psdu, mac));
            assert(parse_nwk_frame(mac.payload, mgr.nwk_key_, mgr.coord_ieee_, nwk));
            assert(parse_aps_frame(nwk.payload, lamp.link_key, mgr.coord_ieee_, aps));
            assert(aps.dst_ep == 11);
            return aps;
        };
        auto read = frame(mgr.indirect_queue_.size() - 1);
        assert(read.cluster_id == 0x0300 && read.payload[2] == 0 && read.payload[3] == 0x0A && read.payload[4] == 0x40);
        auto report = [&](std::vector<uint8_t> data) {
            lamp.reported.clear();
            mgr.handle_zcl_message(lamp, 0x0300, 11, data);
        };
        // Explicit CT-only capabilities override a generic descriptor and dummy HS.
        report({0x18, 1, 0x01, 0x0A, 0x40, 0, 0x19, 0x10, 0, 0, 0, 0, 0x20, 0,
                1, 0, 0, 0x20, 0, 7, 0, 0, 0x21, 0x2C, 1});
        assert(lamp.supports_color_temp() && !lamp.supports_color() && lamp.color_temp_mireds == 300);
        const auto reporting = frame(mgr.indirect_queue_.size() - 1);
        assert(reporting.cluster_id == 0x0300 && reporting.payload[2] == 6);
        assert(reporting.payload.size() == 3 + 8 + 10 && reporting.payload[4] == 8 && reporting.payload[12] == 7);
        assert(!mgr.control_device(id, "color", 0, &err) && err == "unsupported_color");
        mgr.indirect_queue_.clear();
        report({0x18, 2, 0x0A, 0x0A, 0x40, 0x19, kColorXY | kColorCT, 0});
        assert(!mgr.control_device(id, "color", -1, &err) && err == "invalid_color");
        assert(!mgr.control_device(id, "color", 0x1000000, &err) && err == "invalid_color");
        assert(mgr.indirect_queue_.empty());
        lamp.has_brightness = true;
        lamp.brightness_pct = 28;
        lamp.has_on = true;
        lamp.on_state = false;
        assert(mgr.control_device(id, "color", 0xFF0000));
        assert(lamp.on_state && lamp.brightness_pct == 28 && lamp.color_rgb == 0xFF0000);
        assert(mgr.indirect_queue_.size() == 2);
        assert(frame(0).cluster_id == 6 && frame(0).payload[2] == 1);
        auto xy = frame(1);
        auto red = rgb_to_xy(0xFF0000);
        assert(xy.cluster_id == 0x0300 && xy.payload.size() == 9 && xy.payload[2] == 7);
        assert(read_le16(&xy.payload[3]) == red.first && read_le16(&xy.payload[5]) == red.second);
        assert(read_le16(&xy.payload[7]) == 3);
        assert(mgr.get_assistant_summary().find("RGB #FF0000") != std::string::npos);
        auto status = mgr.get_status_json()["devices"].arr_val.at(0);
        assert(status["supportsColor"].as_bool() && status["supportsColorTemp"].as_bool());
        assert(status["state"]["color"].as_str() == "#FF0000" && status["state"]["colorMode"].as_str() == "rgb");
        assert(mgr.control_device(id, "color_temp", 315) && lamp.color_mode == 2);
        assert(frame(2).payload[2] == 0x0A && lamp.color_temp_mireds == 315);
        assert(mgr.control_device(id, "color", 0) && !lamp.on_state && lamp.color_rgb == 0xFF0000);
        assert(frame(3).cluster_id == 6 && frame(3).payload[2] == 0);

        // Partial attribute reports, distinct endpoints and dual-mode responses.
        report({0x18, 3, 0x0A, 3, 0, 0x21, 0, 0x40});
        report({0x18, 4, 0x0A, 4, 0, 0x21, 0, 0x60});
        assert(lamp.color_rgb == xy_to_rgb(0x4000, 0x6000) && lamp.color_mode == 1);
        mgr.handle_zcl_message(lamp, 0x0300, 1, {0x18, 4, 0x0A, 0x0A, 0x40, 0x19, 0x10, 0});
        assert(lamp.supports_color());
        report({0x18, 5, 0x0A, 0x0A, 0x40, 0x19, kColorHS | kColorCT, 0,
            8, 0, 0x30, 0, 0, 0, 0x20, 0, 1, 0, 0x20, 254, 7, 0, 0x21, 0x2D, 1});
        assert(lamp.color_rgb == 0xFF0000 && lamp.color_mode == 0 && lamp.color_temp_mireds == 301);
        mgr.indirect_queue_.clear();
        lamp.on_state = true;
        assert(mgr.control_device(id, "color", 0x00FFFF));
        const auto hs = frame(0);
        assert(hs.cluster_id == 0x0300 && hs.payload.size() == 7 && hs.payload[2] == 6);
        assert(hs.payload[3] == 127 && hs.payload[4] == 254 && read_le16(&hs.payload[5]) == 3);
        assert(mgr.control_device(id, "refresh"));
        assert(frame(1).cluster_id == 0x0300 && frame(1).payload[2] == 0);
    }
};

} // namespace openstation

int main() {
    openstation::ZigbeeColorTest::run();
    return 0;
}

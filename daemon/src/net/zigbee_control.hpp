#pragma once

#include "utils/json_min.hpp"
#include "zigbee/zigbee_color.hpp"

#include <cmath>
#include <string>

namespace openstation::zigbee {

// Shared by the HTTP panel and assistant tools. Never convert a malformed
// colour to zero: #000000 explicitly switches the light off.
inline bool control_value(const json::Value& args, std::string& command, int& value) {
    for (char& ch : command)
        if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    const auto* val=args.get("value");
    const auto* rgb=args.get("rgb");
    if (command=="color") {
        if (rgb) return !val && parse_rgb(rgb->as_str(),value);
        if (!val) return false;
        if (val->is_str()) return parse_rgb(val->as_str(),value);
        value=val->as_int(-1);
        return value>=0 && value<=0xffffff && val->as_double(-1)==value;
    }
    if (rgb) return false;
    value=val ? val->as_int(-1) : -1;
    // Missing or malformed values must not silently become zero brightness,
    // the lowest setpoint, or HVAC off via rounding/clamping.
    if (command=="brightness")
        return value>=0 && value<=100 && val && val->as_double(-1)==value;
    if (command=="color_temp")
        return value>=153 && value<=500 && val && val->as_double(-1)==value;
    if (command=="hvac_mode")
        return value>=0 && val && val->as_double(-1)==value;
    if (command=="target_temp" || command=="setpoint" || command=="temperature") {
        const double degrees=val ? val->as_double(-1) : -1;
        if (degrees>=5 && degrees<=45) {
            if (degrees!=value) value=static_cast<int>(std::llround(degrees*10));
            return true;
        }
        return value>=50 && value<=450 && degrees==value;
    }
    return true;
}

} // namespace openstation::zigbee

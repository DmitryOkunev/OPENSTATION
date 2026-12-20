#pragma once
#include <cstdint>
#include <string>

namespace openstation {
// Android's hdmi_control dump contains the station's own mPowerStatus too.
// Only use incoming reports from logical address 0 and never refresh a stale
// report just because it is still the last item in the history.
struct TvPowerPolicy {
    std::string previous_report;
    int64_t last_report_ms = -1;
    bool reported_on = false;

    void observe(const std::string& dump, int64_t now, bool baseline = false) {
        size_t end = dump.size();
        while (end > 0) {
            const size_t pos = dump.rfind('\n', end - 1);
            const size_t begin = pos == std::string::npos ? 0 : pos + 1;
            const auto line = dump.substr(begin, end - begin);
            end = begin ? begin - 1 : 0;
            if (line.find("[R]") == std::string::npos ||
                line.find("src: 0,") == std::string::npos ||
                line.find("<Report Power Status>") == std::string::npos) continue;
            const size_t param = line.find("params: 0");
            if (param == std::string::npos || param + 9 >= line.size()) continue;
            const char state = line[param + 9];
            if (state < '0' || state > '3') continue;
            if (line == previous_report) return;
            previous_report = line;
            if (baseline) return;
            last_report_ms = now;
            // Do not open HDMI while the sink is still transitioning to on.
            reported_on = state == '0';
            return;
        }
    }

    bool active(int64_t now, bool plugged, bool ready, int receiver, bool boost_on) const {
        if (!plugged || !ready) return false;
        if (last_report_ms >= 0 && now - last_report_ms < 25000) return reported_on;
        if (boost_on) return true;
        if (receiver >= 0) return receiver == 1;
        // A sink that used to answer CEC and stopped answering may be asleep.
        // On a CEC-less display HPD + ready are the only available signals.
        return last_report_ms < 0;
    }
};
} // namespace openstation

#pragma once
#include <cstdint>
#include <string>

namespace openstation {
// Android's hdmi_control dump contains the station's own mPowerStatus too.
// Observe incoming power reports and Standby broadcasts from both logical address 0 (TV)
// and logical address 5 (Audio System / AV Receiver), preserve CEC sink memory across
// standby HPD pass-through blips, and honor explicit station/CEC standby latches so an
// AV receiver re-asserting +5V/HPD in CEC standby never steals audio back to HDMI.
struct TvPowerPolicy {
    std::string previous_report;
    int64_t last_report_ms = -1;
    int64_t standby_latched_at_ms = -1;
    bool reported_on = false;
    bool ever_saw_cec = false;
    bool standby_latched = false;

    static bool is_tv_or_avr_src(const std::string& line) {
        return line.find("src: 0,") != std::string::npos ||
               line.find("src: 5,") != std::string::npos;
    }

    void latch_standby(int64_t now) {
        standby_latched = true;
        standby_latched_at_ms = now;
        reported_on = false;
    }

    void clear_standby_latch() {
        standby_latched = false;
        standby_latched_at_ms = -1;
    }

    void on_hpd_lost() {
        // Keep ever_saw_cec, previous_report, and standby_latched intact across transient
        // AVR standby HPD drops so re-asserted standby HPD is not mistaken for a fresh CEC-less monitor.
        reported_on = false;
    }

    void observe(const std::string& dump, int64_t now, bool baseline = false) {
        size_t end = dump.size();
        while (end > 0) {
            const size_t pos = dump.rfind('\n', end - 1);
            const size_t begin = pos == std::string::npos ? 0 : pos + 1;
            const auto line = dump.substr(begin, end - begin);
            end = begin ? begin - 1 : 0;
            if (line.find("[R]") == std::string::npos || !is_tv_or_avr_src(line)) continue;

            if (line.find("<Standby>") != std::string::npos) {
                if (line == previous_report) return;
                previous_report = line;
                if (baseline) return;
                ever_saw_cec = true;
                last_report_ms = now;
                reported_on = false;
                standby_latched = true;
                standby_latched_at_ms = now;
                return;
            }

            if (line.find("<Report Power Status>") == std::string::npos) continue;
            const size_t param = line.find("params: 0");
            if (param == std::string::npos || param + 9 >= line.size()) continue;
            const char state = line[param + 9];
            if (state < '0' || state > '3') continue;
            if (line == previous_report) return;
            if (baseline) {
                previous_report = line;
                return;
            }
            ever_saw_cec = true;
            const bool is_on = (state == '0');
            if (is_on && standby_latched && standby_latched_at_ms >= 0 &&
                (now - standby_latched_at_ms) < 3500) {
                // Suppress transient "on" reports during the 3.5s standby guard window,
                // but do NOT cache `previous_report` so a steady "on" line unlatches
                // on the next poll once the window has elapsed.
                last_report_ms = now;
                reported_on = false;
                return;
            }
            previous_report = line;
            last_report_ms = now;
            // Do not open HDMI while the sink is still transitioning to on.
            reported_on = is_on;
            if (is_on && standby_latched) {
                // Sink genuinely powered back on after standby transition completed (e.g. external CEC remote).
                clear_standby_latch();
            }
            return;
        }
    }

    bool active(int64_t now, bool plugged, bool ready, int receiver, bool boost_on) const {
        if (!plugged || !ready) return false;
        if (standby_latched) return false;
        if (last_report_ms >= 0 && now - last_report_ms < 25000) return reported_on;
        if (ever_saw_cec) {
            // A known CEC sink (TV or AV receiver) that stopped answering <Give Device Power Status>
            // is in deep standby (even if an AVR keeps HPD/RxSense high for HDMI standby pass-through).
            return false;
        }
        if (boost_on) return true;
        if (receiver >= 0) return receiver == 1;
        // On a genuinely CEC-less computer monitor, HPD + ready are the only available signals.
        return last_report_ms < 0;
    }
};
} // namespace openstation

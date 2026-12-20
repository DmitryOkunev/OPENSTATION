#include "config.hpp"
#include <cassert>

int main() {
    using openstation::AudioConfig;
    AudioConfig a;
    for (bool enabled : {false, true}) {
        AudioConfig::hdmi_max = enabled;
        for (bool on : {false, true}) {
            AudioConfig::tv_on.store(on);
            // TV power detection works with or without the optional HDMI boost.
            for (bool jack : {false, true}) {
                AudioConfig::jack_inserted.store(jack);
                a.output_route = "auto";
                assert(a.effective_route() == (jack ? "headphones" : on ? "hdmi" : "speakers"));
                assert(a.output_route == "auto");
                a.output_route = "speakers";
                assert(a.effective_route() == (jack ? "headphones" : "speakers"));
                assert(a.output_route == "speakers");
                for (auto r : {"hdmi", "headphones", "both"}) {
                    a.output_route = r;
                    assert(a.effective_route() == r);
                }
            }
        }
    }
}

#include "hw/stock_volume_animation.hpp"
#include "hw/volume_display_brightness.hpp"
#include "plugins/volume_display_plugin.hpp"
#include <cassert>
#include <iostream>
#include <array>
#include <algorithm>

int main(int argc, char** argv) {
    using namespace openstation;
    assert(stock_volume_phase(0).lower==0);
    assert(stock_volume_phase(-1).lower==0);
    assert(stock_volume_phase(15).lower==1 && stock_volume_phase(15).elapsed_ms==250);
    assert(stock_volume_phase(20).lower==2 && stock_volume_phase(20).elapsed_ms==0);
    assert(stock_volume_phase(99).lower==9 && stock_volume_phase(99).elapsed_ms==450);
    assert(stock_volume_phase(100).lower==10 && stock_volume_phase(101).lower==10);
    for (int p=0;p<=100;++p) {
        auto phase=stock_volume_phase(p);
        assert(phase.lower>=0 && phase.lower<=10 && phase.elapsed_ms>=0 && phase.elapsed_ms<=500);
    }
    assert(stock_volume_brightness(10)==1.0f && stock_volume_brightness(20)==1.0f);
    assert(stock_volume_brightness(15)==0.40f && stock_volume_brightness(19)==0.40f);
    assert(stock_volume_brightness(10.01f)==1.0f);
    bool applied=false; int previews=0;
    VolumeDisplayPlugin plugin({[&](bool enabled){applied=enabled;},[&]{++previews;}});
    std::map<std::string,json::Value> settings;
    std::string error;
    assert(!plugin.default_enabled());
    assert(plugin.on_init(settings,true) && applied);
    assert(plugin.on_action("preview",json::Value{},settings)["ok"].as_bool());
    assert(previews==1);
    assert(!plugin.on_action("bad",json::Value{},settings)["ok"].as_bool());
    plugin.on_stop(); assert(!applied);
    assert(plugin.on_set_enabled(true,error) && applied);
    // Reinitialization restores the persisted choice supplied by PluginManager.
    assert(plugin.on_init(settings,false) && !applied);
    StockVolumeClip clip; clip.delays={20,20}; clip.rgba.resize(3200);
    assert(clip.frame(0)==clip.rgba.data());
    assert(clip.frame(19)==clip.rgba.data());
    assert(clip.frame(20)==clip.rgba.data()+1600);
    assert(clip.frame(10000)==clip.rgba.data()+1600);
    StockVolumeAnimations missing("/does-not-exist/");
    assert(!missing.get("volume_edge/0.gif").frame(0));
    if (argc>1) {
        StockVolumeAnimations stock(argv[1]);
        int count=0;
        for (const char* family:{"volume_pulse","volume_rotation"}) {
            for (const char* direction:{"up","down"}) for(int n=0;n<=10;++n) {
                const std::string f=std::string(family)+"/"+direction+"/"+std::to_string(n)+".gif";
                if (std::string(family)=="volume_rotation" && ((std::string(direction)=="up" && n==10) || (std::string(direction)=="down" && n==0))) continue;
                const auto& c=stock.get(f);
                assert(c.delays.size()==(std::string(family)=="volume_pulse"?21:26));
                for(int d:c.delays) assert(d==20);
                assert(c.frame(0) && c.frame(100000)); ++count;
            }
        }
        for(int n:{0,10}) { const auto& c=stock.get("volume_edge/"+std::to_string(n)+".gif"); assert(c.delays.size()==50); ++count; }
        assert(count==44);
        for (int p=0;p<100;++p) {
            const auto phase=stock_volume_phase(p);
            assert(stock.at_percent(p)==stock.get("volume_rotation/up/"+std::to_string(phase.lower)+".gif").frame(phase.elapsed_ms));
        }
        assert(stock.at_percent(15)==stock.get("volume_rotation/up/1.gif").frame(250));
        assert(stock.at_percent(100)==stock.get("volume_pulse/up/10.gif").frame(0));
        // Scrubbing back returns exactly the same fractional frame, not a new whole-number animation.
        const auto* middle=stock.at_percent(15);
        stock.at_percent(18); stock.at_percent(12);
        assert(stock.at_percent(15)==middle);
        std::cout << "44 vendor GIFs decoded, frame counts and 20ms delays verified\n";
    }
    std::cout << "volume_display: PASS\n";
}

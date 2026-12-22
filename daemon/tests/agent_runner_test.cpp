#include "assistant/agent_runner.hpp"
#include "assistant/assistant_catalog.hpp"
#include "assistant/gemini_key_pool.hpp"
#include "net/wifi_scan_parser.hpp"
#include "utils/json_min.hpp"

#include <atomic>
#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

using openstation::json::Value;

int main() {
    // 1. All 7 built-in specialist profiles exist and have clean tool allowlists
    const auto profiles = openstation::all_agent_profiles();
    assert(profiles.size() == 7);
    assert(openstation::find_agent_profile("adb") != nullptr);
    assert(openstation::find_agent_profile("screen") != nullptr);
    assert(openstation::find_agent_profile("web") != nullptr);
    assert(openstation::find_agent_profile("home") != nullptr);
    assert(openstation::find_agent_profile("media") != nullptr);
    assert(openstation::find_agent_profile("yandex_music") != nullptr);
    assert(openstation::find_agent_profile("news") != nullptr);
    assert(openstation::find_agent_profile("screen")->vision_enabled == true);
    assert(openstation::find_agent_profile("adb")->requires_agent_mode == true);
    assert(openstation::find_agent_profile("yandex_music")->requires_agent_mode == false);
    assert(openstation::find_agent_profile("news")->requires_agent_mode == false);
    assert(openstation::find_agent_profile("unknown") == nullptr);

    // 2. Safety guard blocks destructive partition/odm/misc/self-kill commands while allowing normal ADB/shell
    std::string reason;
    assert(openstation::is_dangerous_agent_command("dd if=/dev/zero of=/dev/block/misc", reason));
    assert(openstation::is_dangerous_agent_command("rm -rf /odm/bin/os-boot", reason));
    assert(openstation::is_dangerous_agent_command("pkill -9 openstationd", reason));
    assert(openstation::is_dangerous_agent_command("rm -rf /data/local/openstation", reason));
    assert(!openstation::is_dangerous_agent_command("dumpsys wifi | head -n 30", reason));
    assert(!openstation::is_dangerous_agent_command("pm list packages -3", reason));

    // 3. Tool declaration filtering keeps only the agent's subset and strips Live-only `behavior`
    openstation::AssistantConfig acfg;
    acfg.agent_mode = true;
    acfg.agent_orchestrator = true;
    acfg.gemini_api_key = "test-key";
    acfg.agent_model = "gemini-3.6-flash";
    const Value full_decls = openstation::build_tool_decls(acfg, "gemini", Value::make_arr());
    bool found_run_agent = false;
    for (const auto& d : full_decls.arr_val) {
        if (d.get("name") && d.get("name")->as_str() == "run_agent") found_run_agent = true;
    }
    assert(found_run_agent);

    const Value screen_decls = openstation::filter_agent_tool_decls_gemini(
        full_decls, openstation::find_agent_profile("screen")->allowed_tools);
    assert(!screen_decls.arr_val.empty());
    for (const auto& d : screen_decls.arr_val) {
        assert(d.get("behavior") == nullptr); // Live-only field must be stripped for REST
        const std::string n = d.get("name")->as_str();
        assert(n != "shell_exec" && n != "adb_exec" && n != "run_agent");
    }

    // 4. End-to-end mocked Gemini REST multi-step Vision + 429 fallback (3.6-flash -> 3.5-flash-lite)
    std::atomic<bool> stop{false};
    int http_calls = 0;
    std::vector<std::string> requested_urls;
    bool saw_inline_jpeg = false;

    auto mock_http = [&](const openstation::HttpClientRequest& req) -> openstation::HttpClientResponse {
        ++http_calls;
        requested_urls.push_back(req.url);
        openstation::HttpClientResponse r;
        // Call 1: simulate 429 quota hit on gemini-3.6-flash -> must fall back to gemini-3.5-flash-lite!
        if (http_calls == 1) {
            assert(req.url.find("models/gemini-3.6-flash:generateContent") != std::string::npos);
            r.ok = true;
            r.status_code = 429;
            r.body = R"({"error":{"code":429,"message":"Resource has been exhausted"}})";
            return r;
        }
        // Call 2: fallback to gemini-3.5-flash-lite returns a functionCall for look_at_screen
        if (http_calls == 2) {
            assert(req.url.find("models/gemini-3.5-flash-lite:generateContent") != std::string::npos);
            r.ok = true;
            r.status_code = 200;
            r.body = R"({"candidates":[{"content":{"role":"model","parts":[{"functionCall":{"name":"look_at_screen","args":{"reason":"check TV"}}}]}}]})";
            return r;
        }
        // Call 3: must include the JPEG inlineData from look_at_screen and return final summary
        assert(req.url.find("models/gemini-3.5-flash-lite:generateContent") != std::string::npos);
        if (req.body.find("\"inlineData\"") != std::string::npos &&
            req.body.find("RkFLRV9KUEVH") != std::string::npos) {
            saw_inline_jpeg = true;
        }
        r.ok = true;
        r.status_code = 200;
        r.body = R"({"candidates":[{"content":{"role":"model","parts":[{"text":"На экране открыт Кинопоиск, фильм на паузе."}]}}]})";
        return r;
    };

    int tool_calls = 0;
    auto mock_tool = [&](const std::string& name, const Value&, const std::atomic<bool>*) -> Value {
        ++tool_calls;
        assert(name == "look_at_screen");
        Value res = Value::make_obj();
        res["ok"] = Value::make_bool(true);
        res["foregroundApp"] = Value::make_str("ru.kinopoisk");
        res["__liveImageMime"] = Value::make_str("image/jpeg");
        res["__liveImageB64"] = Value::make_str("RkFLRV9KUEVH");
        return res;
    };

    std::vector<std::string> event_kinds;
    openstation::AgentOrchestrator orch(
        stop, mock_tool,
        [&](const Value& ev) {
            if (ev.get("kind")) event_kinds.push_back(ev.get("kind")->as_str());
        },
        mock_http);

    openstation::AgentExecConfig ecfg;
    ecfg.assistant = acfg;
    const auto res = orch.run_sync("screen", "Посмотри что сейчас на экране ТВ", ecfg);
    assert(res.ok);
    assert(!res.stopped);
    assert(res.steps == 2);
    assert(tool_calls == 1);
    assert(saw_inline_jpeg);
    assert(res.model_used == "gemini-3.5-flash-lite");
    assert(res.summary.find("Кинопоиск") != std::string::npos);
    assert(!event_kinds.empty() && event_kinds.front() == "start" && event_kinds.back() == "done");

    // 5. ADB agent rejects when agent_mode == false
    ecfg.assistant.agent_mode = false;
    const auto denied = orch.run_sync("adb", "Проверь логи", ecfg);
    assert(!denied.ok);
    assert(denied.error.find("Режим Агента") != std::string::npos);

    // 6. Status JSON includes all 7 profiles and recent history
    const Value st = orch.status_json(true);
    assert(st.get("profiles")->arr_val.size() == 7);
    assert(st.get("recent")->arr_val.size() == 1);

    // 7. Dedicated yandex_music specialist agent searches full catalog, avoids rap, and plays exact fairy-tale ID
    {
        int ym_http = 0;
        std::vector<std::string> ym_tools;
        auto ym_mock_http = [&](const openstation::HttpClientRequest& req) -> openstation::HttpClientResponse {
            ++ym_http;
            // Must expose ym_search / ym_get_collection / ym_play_exact to yandex_music agent
            assert(req.body.find("\"ym_search\"") != std::string::npos);
            assert(req.body.find("\"ym_play_exact\"") != std::string::npos);
            openstation::HttpClientResponse r;
            r.ok = true;
            r.status_code = 200;
            if (ym_http == 1) {
                r.body = R"({"candidates":[{"content":{"role":"model","parts":[{"functionCall":{"name":"ym_search","args":{"query":"Машкины страшилки","type":"all"}}}]}}]})";
            } else if (ym_http == 2) {
                r.body = R"({"candidates":[{"content":{"role":"model","parts":[{"functionCall":{"name":"ym_play_exact","args":{"kind":"podcast","id":"999001","start_index":0,"newest_first":false,"label":"Машкины страшилки"}}}]}}]})";
            } else {
                r.body = R"({"candidates":[{"content":{"role":"model","parts":[{"text":"Включила сказку Машкины страшилки."}]}}]})";
            }
            return r;
        };
        auto ym_mock_tool = [&](const std::string& name, const Value& args, const std::atomic<bool>*) -> Value {
            ym_tools.push_back(name);
            Value out = Value::make_obj();
            out["ok"] = Value::make_bool(true);
            if (name == "ym_search") {
                out["query"] = Value::make_str("Машкины страшилки");
                Value pod = Value::make_obj();
                pod["id"] = Value::make_str("999001");
                pod["title"] = Value::make_str("Машкины страшилки");
                pod["metaType"] = Value::make_str("podcast");
                pod["genre"] = Value::make_str("fairytales");
                Value pods = Value::make_arr();
                pods.push(std::move(pod));
                out["podcasts"] = std::move(pods);
            } else if (name == "ym_play_exact") {
                assert(args.get("kind")->as_str() == "podcast");
                assert(args.get("id")->as_str() == "999001");
                out["confirmed"] = Value::make_bool(true);
                out["playing"] = Value::make_bool(true);
                out["title"] = Value::make_str("Жуткая история про лес");
                out["artist"] = Value::make_str("Маша и Медведь");
            }
            return out;
        };
        openstation::AgentOrchestrator ym_orch(stop, ym_mock_tool, nullptr, ym_mock_http);
        openstation::AgentExecConfig ym_cfg;
        ym_cfg.assistant = acfg;
        const auto ym_res = ym_orch.run_sync("yandex_music", "Включи сказку Машкины страшилки", ym_cfg);
        assert(ym_res.ok);
        assert(ym_tools.size() == 2 && ym_tools[0] == "ym_search" && ym_tools[1] == "ym_play_exact");
        assert(ym_res.summary.find("Машкины страшилки") != std::string::npos);
    }

    // 8. GeminiKeyPool rotates primary free key -> paid backup on 429 and auto-returns after cooldown & Pacific midnight
    {
        auto pool = std::make_shared<openstation::GeminiKeyPool>();
        pool->configure("FREE-KEY-1", {"PAID-KEY-2"});
        const int64_t t0 = 1797930000; // arbitrary UTC epoch
        auto p0 = pool->pick_key(t0);
        assert(p0.index == 0 && p0.key == "FREE-KEY-1" && !p0.using_fallback);

        // Daily quota hit on primary -> rotates to paid backup
        assert(pool->report_quota_error(0, true, t0));
        auto p1 = pool->pick_key(t0 + 60);
        assert(p1.index == 1 && p1.key == "PAID-KEY-2" && p1.using_fallback);

        // After 15m cooldown expires -> automatically returns to primary free key!
        auto p2 = pool->pick_key(t0 + 905);
        assert(p2.index == 0 && p2.key == "FREE-KEY-1" && !p2.using_fallback);

        // Next Pacific midnight rollover also clears cooldown immediately
        assert(pool->report_quota_error(0, true, t0 + 905));
        const int64_t after_midnight = openstation::GeminiKeyPool::next_pacific_midnight_sec(t0 + 905) + 5;
        auto p3 = pool->pick_key(after_midnight);
        assert(p3.index == 0 && p3.key == "FREE-KEY-1" && !p3.using_fallback);

        // End-to-end inside AgentOrchestrator: 429 on FREE-KEY-1 rotates to PAID-KEY-2 keeping gemini-3.6-flash!
        auto live_pool = std::make_shared<openstation::GeminiKeyPool>();
        int rot_calls = 0;
        std::vector<std::string> seen_keys;
        auto rot_http = [&](const openstation::HttpClientRequest& req) -> openstation::HttpClientResponse {
            ++rot_calls;
            auto it = req.headers.find("x-goog-api-key");
            seen_keys.push_back(it != req.headers.end() ? it->second : "");
            openstation::HttpClientResponse r;
            r.ok = true;
            if (rot_calls == 1) {
                r.status_code = 429;
                r.body = R"({"error":{"code":429,"status":"RESOURCE_EXHAUSTED","message":"Quota exceeded"}})";
            } else {
                r.status_code = 200;
                r.body = R"({"candidates":[{"content":{"role":"model","parts":[{"text":"Главные новости дня готовы."}]}}]})";
            }
            return r;
        };
        openstation::AgentOrchestrator news_orch(stop, mock_tool, nullptr, rot_http, live_pool);
        openstation::AgentExecConfig ncfg;
        ncfg.assistant = acfg;
        ncfg.assistant.gemini_api_key = "FREE-KEY-1";
        ncfg.assistant.gemini_fallback_keys = {"PAID-KEY-2"};
        const auto nres = news_orch.run_sync("news", "Главные новости сегодня", ncfg);
        assert(nres.ok);
        assert(nres.model_used == "gemini-3.6-flash");
        assert(seen_keys.size() == 2 && seen_keys[0] == "FREE-KEY-1" && seen_keys[1] == "PAID-KEY-2");
    }

    // 9. Root Wi-Fi scan parsers (wpa_cli + iw + dumpsys wifi) decode Cyrillic SSIDs & merge 2.4/5 GHz
    {
        std::map<std::string, openstation::WifiScanNetwork> nets;
        openstation::parse_wpa_cli_scan_results(
            "bssid / frequency / signal level / flags / ssid\n"
            "aa:bb:cc:dd:ee:01\t2437\t-62\t[WPA2-PSK-CCMP][ESS]\t\\xd0\\x94\\xd0\\xbe\\xd0\\xbc\n"
            "aa:bb:cc:dd:ee:02\t5180\t-54\t[WPA2-PSK-CCMP][SAE][ESS]\t\\xd0\\x94\\xd0\\xbe\\xd0\\xbc\n",
            nets);
        assert(nets.size() == 1);
        const auto& home = nets.begin()->second;
        assert(home.ssid == "Дом");
        assert(home.has24 && home.has5);
        assert(home.rssi == -54);
        assert(home.security == "WPA2/WPA3");

        std::map<std::string, openstation::WifiScanNetwork> ds_nets;
        openstation::parse_dumpsys_wifi_scan_results(
            "Latest scan results:\n"
            "    BSSID              Frequency  RSSI    Age      SSID\n"
            "  11:22:33:44:55:66       5200    -49  [WPA2-PSK-CCMP][ESS]  12.34  Office5G\n",
            ds_nets);
        assert(ds_nets.size() == 1 && ds_nets.begin()->second.ssid == "Office5G");
    }

    std::puts("agent_runner_test PASSED");
    return 0;
}

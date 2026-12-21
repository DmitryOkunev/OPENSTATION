#pragma once

#include "assistant/chatgpt_oauth.hpp"
#include "assistant/cloud_chat.hpp"
#include "config.hpp"
#include "net/http_client.hpp"

namespace openstation::deepseek_voice {

// Voice and text are separate permissions. Existing cloud configurations
// keep their previous speech provider until the user opts in.
inline bool selected(const AssistantConfig& cfg) {
    return cfg.enabled && cfg.mode == "gemini" && cfg.routing == "cloud" &&
        cfg.cloud_provider == "deepseek" && cfg.deepseek_voice;
}

inline constexpr const char* kBoundary = "OpenStationVoice7cd265401b144f65844f";

inline bool prepare_request(const AssistantConfig& cfg, HttpClientRequest& req) {
    req = HttpClientRequest{};
    if (!selected(cfg) || !cloud_chat::valid_key(cfg.cloud_api_key)) return false;
    req.method = "POST";
    req.url = "https://api.deepseek.com/v1/tools/asr";
    req.headers["Authorization"] = "Bearer " + cfg.cloud_api_key;
    req.headers["Content-Type"] = std::string("multipart/form-data; boundary=") + kBoundary;
    req.max_redirects = 0;
    req.max_body_bytes = 32 * 1024;
    req.timeout_ms = 15000;
    return true;
}

// Never pass a vendor error body (which may repeat credentials) into
// the spoken reply, history or log.
inline bool parse_response(const HttpClientResponse& response, std::string& text, std::string& error) {
    text.clear();
    error.clear();
    if (response.status_code == 401 || response.status_code == 403)
        error = "Проверьте ключ DeepSeek и доступ к распознаванию речи.";
    else if (response.status_code == 402)
        error = "Проверьте баланс DeepSeek.";
    else if (response.status_code == 429)
        error = "Слишком много запросов к DeepSeek. Повторите чуть позже.";
    else if (!response.ok || response.status_code != 200 || response.truncated)
        error = "Распознавание речи DeepSeek сейчас недоступно.";
    else {
        json::Value value;
        if (json::Parser::parse(response.body, value)) {
            const auto* transcript = value.get("text");
            if (transcript && transcript->is_str()) {
                const auto& raw = transcript->str_val;
                auto begin = raw.find_first_not_of(" \t\r\n");
                if (begin != std::string::npos && raw.size() <= 4096) {
                    text = raw.substr(begin, raw.find_last_not_of(" \t\r\n") - begin + 1);
                    return true;
                }
            }
        }
        error = "Не удалось разобрать речь.";
    }
    return false;
}

inline bool transcribe(const AssistantConfig& cfg, const std::vector<int16_t>& pcm,
                       std::string& text, std::string& error, const std::atomic<bool>* abort) {
    text.clear();
    error.clear();
    HttpClientRequest req;
    if (!prepare_request(cfg, req)) {
        error = "Укажите ключ DeepSeek для распознавания речи.";
        return false;
    }
    if (pcm.empty() || (abort && abort->load())) return false;
    // Both endpoints use the same local mono PCM16 WAV encoder and multipart
    // file format. No OAuth session, credentials or URLs are shared.
    req.body = chatgpt_oauth::build_multipart_wav_body(chatgpt_oauth::encode_pcm16k_wav(pcm), kBoundary);
    req.abort_req = abort;
    return parse_response(http_perform(req), text, error);
}

} // namespace openstation::deepseek_voice

#pragma once

#include "utils/json_min.hpp"

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

namespace openstation::soundcloud {

struct ResolvedTranscoding {
    std::string transcoding_url;
    std::string protocol;  // "progressive" | "hls"
    std::string mime_type;
    bool drm_only = false;
    bool is_snip = false;
};

// Extracts a 32-char alphanumeric client_id from SoundCloud JS bundle text without regex overhead.
inline std::string extract_client_id_from_js(const std::string& js) {
    static constexpr const char* kKeys[] = {"client_id:", "client_id=", "\"client_id\":"};
    for (const char* key : kKeys) {
        size_t pos = 0;
        const size_t klen = std::char_traits<char>::length(key);
        while ((pos = js.find(key, pos)) != std::string::npos) {
            size_t i = pos + klen;
            while (i < js.size() && (js[i] == ' ' || js[i] == '\t' || js[i] == '\n' || js[i] == '\r')) ++i;
            if (i < js.size() && (js[i] == '"' || js[i] == '\'')) {
                const char q = js[i++];
                const size_t start = i;
                while (i < js.size() && std::isalnum(static_cast<unsigned char>(js[i])) && (i - start) <= 40) ++i;
                if (i < js.size() && js[i] == q && (i - start) == 32) {
                    return js.substr(start, 32);
                }
            }
            pos += klen;
        }
    }
    return {};
}

// Extracts script URLs from https://soundcloud.com HTML (preferring sndcdn assets).
inline std::vector<std::string> extract_script_urls_from_html(const std::string& html) {
    std::vector<std::string> out;
    size_t pos = 0;
    while ((pos = html.find("https://a-v2.sndcdn.com/assets/", pos)) != std::string::npos) {
        size_t end = pos;
        while (end < html.size() && html[end] != '"' && html[end] != '\'' &&
               !std::isspace(static_cast<unsigned char>(html[end])) && html[end] != '>') {
            ++end;
        }
        std::string url = html.substr(pos, end - pos);
        if (url.size() > 35 && url.rfind(".js") == url.size() - 3) {
            out.push_back(std::move(url));
        }
        pos = end;
    }
    std::reverse(out.begin(), out.end()); // Config bundle with client_id is normally near the end.
    return out;
}

// Normalizes user-provided SoundCloud OAuth token or Cookie header snippet.
inline std::string normalize_oauth_token(std::string raw) {
    auto trim = [](std::string& s) {
        while (!s.empty() && (std::isspace(static_cast<unsigned char>(s.back())) ||
                              s.back() == '"' || s.back() == '\'' || s.back() == ';')) {
            s.pop_back();
        }
        size_t i = 0;
        while (i < s.size() && (std::isspace(static_cast<unsigned char>(s[i])) ||
                                s[i] == '"' || s[i] == '\'')) {
            ++i;
        }
        if (i > 0) s.erase(0, i);
    };
    trim(raw);
    if (raw.empty()) return {};
    const size_t ck = raw.find("oauth_token=");
    if (ck != std::string::npos) {
        raw = raw.substr(ck + 12);
        const size_t semi = raw.find_first_of(";& \r\n");
        if (semi != std::string::npos) raw.resize(semi);
    }
    std::string low = raw;
    std::transform(low.begin(), low.end(), low.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (low.rfind("oauth ", 0) == 0) raw = raw.substr(6);
    else if (low.rfind("bearer ", 0) == 0) raw = raw.substr(7);
    trim(raw);
    return raw;
}

// Picks the best playable non-DRM transcoding (progressive MP3 > hls mpegurl > hls audio/mp4 AAC).
inline ResolvedTranscoding select_best_transcoding(const json::Value& track) {
    ResolvedTranscoding best;
    const auto* media = track.get("media");
    const auto* tcs = media ? media->get("transcodings") : nullptr;
    if (!tcs || !tcs->is_arr() || tcs->arr_val.empty()) return best;

    auto score_of = [](const std::string& proto, const std::string& mime,
                       const std::string& preset, bool is_snip) -> int {
        if (proto.find("encrypted") != std::string::npos) return -1;
        int base = 0;
        if (proto == "progressive") {
            base = 300;
        } else if (proto == "hls") {
            if (mime.find("audio/mp4") != std::string::npos) base = 240;
            else if (mime.find("mpeg") != std::string::npos) base = 180;
            else base = 100;
        } else {
            return -1;
        }
        // Prefer 160k over 96k/64k when identical protocol/mime.
        if (preset.find("160k") != std::string::npos) base += 20;
        else if (preset.find("128k") != std::string::npos) base += 15;
        if (is_snip) base -= 50;
        return base;
    };

    int best_score = -1;
    bool saw_drm = false;
    for (const auto& item : tcs->arr_val) {
        if (!item.is_obj()) continue;
        const std::string url = item.get("url") ? item.get("url")->as_str() : "";
        if (url.empty()) continue;
        const auto* fmt = item.get("format");
        const std::string proto = (fmt && fmt->get("protocol")) ? fmt->get("protocol")->as_str() : "";
        const std::string mime = (fmt && fmt->get("mime_type")) ? fmt->get("mime_type")->as_str() : "";
        const std::string preset = item.get("preset") ? item.get("preset")->as_str() : "";
        const bool is_snip = item.get("snipped") ? item.get("snipped")->as_bool(false) : false;
        const int sc = score_of(proto, mime, preset, is_snip);
        if (sc < 0) {
            saw_drm = true;
            continue;
        }
        if (sc > best_score) {
            best_score = sc;
            best.transcoding_url = url;
            best.protocol = proto;
            best.mime_type = mime;
            best.is_snip = is_snip;
            best.drm_only = false;
        }
    }
    if (best_score < 0 && saw_drm) {
        best.drm_only = true;
    }
    return best;
}

inline std::string upgrade_artwork_url(std::string url) {
    if (url.empty()) return {};
    const size_t pos = url.find("-large.");
    if (pos != std::string::npos) {
        url.replace(pos, 7, "-t500x500.");
    }
    return url;
}

inline json::Value normalize_track_json(const json::Value& t, bool is_liked = false) {
    using json::Value;
    Value out = Value::make_obj();
    const int64_t tid = t.get("id") ? t.get("id")->as_i64(0) : 0;
    if (tid <= 0) return Value::make_null();
    const std::string title = t.get("title") ? t.get("title")->as_str() : "";
    const auto* usr = t.get("user");
    std::string artist = (usr && usr->get("username")) ? usr->get("username")->as_str() : "";
    if (const auto* pm = t.get("publisher_metadata"); pm && pm->get("artist") && !pm->get("artist")->as_str().empty()) {
        artist = pm->get("artist")->as_str();
    }
    std::string art = t.get("artwork_url") ? t.get("artwork_url")->as_str() : "";
    if (art.empty() && usr && usr->get("avatar_url")) art = usr->get("avatar_url")->as_str();
    art = upgrade_artwork_url(art);

    const ResolvedTranscoding best = select_best_transcoding(t);
    const std::string policy = t.get("policy") ? t.get("policy")->as_str() : "";
    const bool playable = !best.transcoding_url.empty() && !best.drm_only && policy != "BLOCK";

    out["id"] = Value::make_str(std::to_string(tid));
    out["kind"] = Value::make_str("track");
    out["title"] = Value::make_str(title);
    out["artist"] = Value::make_str(artist.empty() ? "SoundCloud" : artist);
    out["durationMs"] = Value::make_int(t.get("duration") ? t.get("duration")->as_i64(0) : 0);
    out["artworkUrl"] = Value::make_str(art);
    out["permalinkUrl"] = Value::make_str(t.get("permalink_url") ? t.get("permalink_url")->as_str() : "");
    out["trackAuth"] = Value::make_str(t.get("track_authorization") ? t.get("track_authorization")->as_str() : "");
    out["genre"] = Value::make_str(t.get("genre") ? t.get("genre")->as_str() : "");
    out["playbackCount"] = Value::make_int(t.get("playback_count") ? t.get("playback_count")->as_i64(0) : 0);
    out["playable"] = Value::make_bool(playable);
    out["drmProtected"] = Value::make_bool(best.drm_only);
    out["snip"] = Value::make_bool(best.is_snip);
    out["liked"] = Value::make_bool(is_liked);
    if (!best.transcoding_url.empty()) {
        out["transcodingUrl"] = Value::make_str(best.transcoding_url);
        out["protocol"] = Value::make_str(best.protocol);
        out["mimeType"] = Value::make_str(best.mime_type);
    }
    return out;
}

} // namespace openstation::soundcloud

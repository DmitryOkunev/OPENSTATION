#include "plugins/stereo_pair_plugin.hpp"

#include "net/http_client.hpp"
#include "utils/logger.hpp"

#include <arpa/inet.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace openstation {

namespace {

#pragma pack(push, 1)
struct StereoPacketHeader {
    uint32_t magic;       // kMagic ("OSST")
    uint16_t version;     // 1
    uint16_t flags;       // 1 = right channel, 2 = left channel, 3 = stereo
    uint32_t seq;
    uint32_t sample_rate; // 48000
    uint16_t frames;      // <= 512 mono int16 samples per UDP packet (<= 1044 B total)
    uint16_t reserved;
};
#pragma pack(pop)

constexpr size_t kMaxFramesPerPkt = 480; // 10 ms at 48 kHz (980 bytes payload, zero fragmentation)

std::string setting_str(const std::map<std::string, json::Value>& m, const char* key, const char* def) {
    auto it = m.find(key);
    if (it == m.end() || !it->second.is_str()) return def;
    return it->second.as_str();
}

int setting_int(const std::map<std::string, json::Value>& m, const char* key, int def) {
    auto it = m.find(key);
    if (it == m.end()) return def;
    if (it->second.is_num()) return static_cast<int>(std::lround(it->second.as_double(def)));
    if (it->second.is_str()) {
        char* end = nullptr;
        const std::string s = it->second.as_str();
        long v = std::strtol(s.c_str(), &end, 10);
        if (end != s.c_str()) return static_cast<int>(v);
    }
    return def;
}

bool setting_bool(const std::map<std::string, json::Value>& m, const char* key, bool def) {
    auto it = m.find(key);
    if (it == m.end()) return def;
    if (it->second.is_bool()) return it->second.as_bool(def);
    if (it->second.is_num()) return it->second.as_int(0) != 0;
    return def;
}

json::Value make_opt(const char* value, const char* label) {
    json::Value o = json::Value::make_obj();
    o["value"] = json::Value::make_str(value);
    o["label"] = json::Value::make_str(label);
    return o;
}

}  // namespace

StereoPairPlugin::StereoPairPlugin(StereoPairHost host) : host_(std::move(host)) {}

StereoPairPlugin::~StereoPairPlugin() {
    std::lock_guard<std::mutex> lk(mu_);
    stop_slave_locked();
    close_tx_locked();
}

void StereoPairPlugin::set_host(StereoPairHost host) {
    std::lock_guard<std::mutex> lk(mu_);
    host_ = std::move(host);
}

bool StereoPairPlugin::is_valid_lan_ip(const std::string& ip) {
    if (ip.empty()) return false;
    in_addr addr{};
    if (inet_pton(AF_INET, ip.c_str(), &addr) != 1) return false;
    const uint32_t h = ntohl(addr.s_addr);
    const uint8_t a = static_cast<uint8_t>((h >> 24) & 0xFF);
    const uint8_t b = static_cast<uint8_t>((h >> 16) & 0xFF);
    // Restrict peer streaming strictly to private RFC1918 LAN addresses.
    return a == 10 || (a == 172 && b >= 16 && b <= 31) || (a == 192 && b == 168);
}

StereoPairConfig StereoPairPlugin::parse_settings(const std::map<std::string, json::Value>& settings, bool enabled) {
    StereoPairConfig c;
    c.enabled = enabled;
    c.role = setting_str(settings, "role", "off");
    if (c.role != "master" && c.role != "slave") c.role = "off";
    c.peer_ip = setting_str(settings, "peerIp", "");
    while (!c.peer_ip.empty() && (c.peer_ip.front() == ' ' || c.peer_ip.front() == '\t')) c.peer_ip.erase(c.peer_ip.begin());
    while (!c.peer_ip.empty() && (c.peer_ip.back() == ' ' || c.peer_ip.back() == '\t')) c.peer_ip.pop_back();
    c.port = std::clamp(setting_int(settings, "port", static_cast<int>(kDefaultPort)), 1024, 65535);
    c.channel = setting_str(settings, "channel", "left");
    if (c.channel != "left" && c.channel != "right" && c.channel != "stereo") c.channel = "left";
    c.delay_ms = std::clamp(setting_int(settings, "delayMs", 0), -50, 100);
    c.sync_volume = setting_bool(settings, "syncVolume", true);
    return c;
}

json::Value StereoPairPlugin::manifest_json() const {
    using json::Value;
    Value m = Value::make_obj();
    m["id"] = Value::make_str(kId);
    m["name"] = Value::make_str("Стереопара");
    m["version"] = Value::make_str("1.0.0");
    m["category"] = Value::make_str("audio");
    m["author"] = Value::make_str("OpenStation Max");
    m["description"] = Value::make_str(
        "Объединяет две колонки OpenStation Max в локальной сети в стереопару (Левый / Правый канал) по UDP с задержкой и синхронизацией громкости.");

    Value schema = Value::make_arr();
    {
        Value f = Value::make_obj();
        f["key"] = Value::make_str("role");
        f["label"] = Value::make_str("Роль станции");
        f["type"] = Value::make_str("select");
        f["default"] = Value::make_str("off");
        Value opts = Value::make_arr();
        opts.push(make_opt("off", "Выключена"));
        opts.push(make_opt("master", "Ведущая (отправляет канал)"));
        opts.push(make_opt("slave", "Ведомая (принимает канал)"));
        f["options"] = std::move(opts);
        schema.push(std::move(f));
    }
    {
        Value f = Value::make_obj();
        f["key"] = Value::make_str("peerIp");
        f["label"] = Value::make_str("IP второй станции (LAN)");
        f["type"] = Value::make_str("text");
        f["placeholder"] = Value::make_str("192.168.1.50");
        f["default"] = Value::make_str("");
        schema.push(std::move(f));
    }
    {
        Value f = Value::make_obj();
        f["key"] = Value::make_str("channel");
        f["label"] = Value::make_str("Канал этой станции");
        f["type"] = Value::make_str("select");
        f["default"] = Value::make_str("left");
        Value opts = Value::make_arr();
        opts.push(make_opt("left", "Левый (L)"));
        opts.push(make_opt("right", "Правый (R)"));
        opts.push(make_opt("stereo", "Стерео-дубль (оба)"));
        f["options"] = std::move(opts);
        schema.push(std::move(f));
    }
    {
        Value f = Value::make_obj();
        f["key"] = Value::make_str("delayMs");
        f["label"] = Value::make_str("Коррекция задержки (мс)");
        f["type"] = Value::make_str("range");
        f["min"] = Value::make_int(-50);
        f["max"] = Value::make_int(100);
        f["step"] = Value::make_int(5);
        f["default"] = Value::make_int(0);
        schema.push(std::move(f));
    }
    {
        Value f = Value::make_obj();
        f["key"] = Value::make_str("port");
        f["label"] = Value::make_str("UDP-порт");
        f["type"] = Value::make_str("number");
        f["min"] = Value::make_int(1024);
        f["max"] = Value::make_int(65535);
        f["default"] = Value::make_int(static_cast<int>(kDefaultPort));
        schema.push(std::move(f));
    }
    {
        Value f = Value::make_obj();
        f["key"] = Value::make_str("syncVolume");
        f["label"] = Value::make_str("Синхронизировать громкость с ведущей");
        f["type"] = Value::make_str("checkbox");
        f["default"] = Value::make_bool(true);
        schema.push(std::move(f));
    }
    m["settingsSchema"] = std::move(schema);

    Value actions = Value::make_arr();
    auto add_action = [&](const char* id, const char* label) {
        Value a = Value::make_obj();
        a["id"] = Value::make_str(id);
        a["label"] = Value::make_str(label);
        actions.push(std::move(a));
    };
    add_action("ping", "Проверить связь (ping)");
    add_action("test_left", "Тест: Левый");
    add_action("test_right", "Тест: Правый");
    m["actions"] = std::move(actions);
    return m;
}

void StereoPairPlugin::close_tx_locked() {
    if (tx_sock_ >= 0) {
        ::close(tx_sock_);
        tx_sock_ = -1;
    }
    tx_peer_ip_.clear();
}

void StereoPairPlugin::stop_slave_locked() {
    slave_stop_.store(true);
    if (slave_sock_ >= 0) {
        ::shutdown(slave_sock_, SHUT_RDWR);
        ::close(slave_sock_);
        slave_sock_ = -1;
    }
    if (slave_thread_.joinable()) {
        auto th = std::move(slave_thread_);
        mu_.unlock();
        th.join();
        mu_.lock();
    }
}

void StereoPairPlugin::reconfigure_transport() {
    std::lock_guard<std::mutex> lk(mu_);
    stop_slave_locked();
    close_tx_locked();
    {
        std::lock_guard<std::mutex> slk(status_mu_);
        last_error_.clear();
    }

    if (!cfg_.enabled || cfg_.role == "off") return;

    if (cfg_.role == "master") {
        if (!is_valid_lan_ip(cfg_.peer_ip)) {
            std::lock_guard<std::mutex> slk(status_mu_);
            last_error_ = "Укажите корректный LAN IP второй станции (192.168.x.x / 10.x.x.x / 172.16-31.x.x)";
            return;
        }
        int s = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (s >= 0) {
            tx_sock_ = s;
            tx_peer_ip_ = cfg_.peer_ip;
            tx_port_ = cfg_.port;
            LOGI("StereoPair", "Master armed -> %s:%d (local=%s)", tx_peer_ip_.c_str(), tx_port_, cfg_.channel.c_str());
        } else {
            std::lock_guard<std::mutex> slk(status_mu_);
            last_error_ = "Не удалось создать UDP-сокет";
        }
    } else if (cfg_.role == "slave") {
        int s = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (s < 0) {
            std::lock_guard<std::mutex> slk(status_mu_);
            last_error_ = "Не удалось создать UDP-сокет приёмника";
            return;
        }
        int reuse = 1;
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons(static_cast<uint16_t>(cfg_.port));
        if (::bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
            ::close(s);
            std::lock_guard<std::mutex> slk(status_mu_);
            last_error_ = "Не удалось занять UDP-порт " + std::to_string(cfg_.port);
            return;
        }
        slave_sock_ = s;
        slave_stop_.store(false);
        const int dly = cfg_.delay_ms;
        slave_thread_ = std::thread([this, s, dly]() { slave_loop(s, dly); });
        LOGI("StereoPair", "Slave listening on UDP :%d (local=%s, delay=%dms)", cfg_.port, cfg_.channel.c_str(), dly);
    }
}

void StereoPairPlugin::slave_loop(int sock, int delay_ms) {
    struct BufChunk {
        std::vector<int16_t> samples;
        int sample_rate = 48000;
        int64_t ready_ms = 0;
    };
    std::deque<BufChunk> delay_q;
    std::vector<uint8_t> pkt(sizeof(StereoPacketHeader) + kMaxFramesPerPkt * sizeof(int16_t) + 64);
    uint32_t expected_seq = 0;
    bool have_seq = false;

    auto now_ms = []() -> int64_t {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    };

    while (!slave_stop_.load()) {
        pollfd pfd{sock, POLLIN, 0};
        const int pr = ::poll(&pfd, 1, 20);
        if (pr > 0 && (pfd.revents & POLLIN)) {
            sockaddr_in src{};
            socklen_t srclen = sizeof(src);
            const ssize_t n = ::recvfrom(sock, pkt.data(), pkt.size(), 0,
                                         reinterpret_cast<sockaddr*>(&src), &srclen);
            if (n >= static_cast<ssize_t>(sizeof(StereoPacketHeader))) {
                StereoPacketHeader hdr{};
                std::memcpy(&hdr, pkt.data(), sizeof(hdr));
                if (hdr.magic == kMagic && hdr.version == 1 && hdr.frames > 0 && hdr.frames <= kMaxFramesPerPkt &&
                    hdr.sample_rate >= 8000 && hdr.sample_rate <= 96000) {
                    const size_t expected_bytes = sizeof(StereoPacketHeader) + static_cast<size_t>(hdr.frames) * sizeof(int16_t);
                    if (static_cast<size_t>(n) == expected_bytes) {
                        if (have_seq && hdr.seq > expected_seq) {
                            rx_dropped_.fetch_add(hdr.seq - expected_seq, std::memory_order_relaxed);
                        }
                        expected_seq = hdr.seq + 1;
                        have_seq = true;
                        rx_packets_.fetch_add(1, std::memory_order_relaxed);

                        BufChunk ch;
                        ch.sample_rate = static_cast<int>(hdr.sample_rate);
                        ch.samples.resize(hdr.frames);
                        std::memcpy(ch.samples.data(), pkt.data() + sizeof(StereoPacketHeader),
                                    static_cast<size_t>(hdr.frames) * sizeof(int16_t));
                        ch.ready_ms = now_ms() + std::max(0, delay_ms);
                        if (delay_q.size() > 32) delay_q.pop_front();
                        delay_q.push_back(std::move(ch));
                    }
                }
            }
        }

        const int64_t t = now_ms();
        while (!delay_q.empty() && delay_q.front().ready_ms <= t) {
            BufChunk ch = std::move(delay_q.front());
            delay_q.pop_front();
            std::function<void(const int16_t*, size_t, int, int)> play;
            {
                std::lock_guard<std::mutex> lk(mu_);
                play = host_.play_pcm;
            }
            if (play && !ch.samples.empty()) {
                play(ch.samples.data(), ch.samples.size(), ch.sample_rate, 1);
            }
        }
    }
}

void StereoPairPlugin::on_master_pcm_48k_stereo(const int16_t* stereo_48k, size_t frames) {
    if (!stereo_48k || frames == 0) return;
    int sock = -1;
    std::string peer_ip;
    int port = static_cast<int>(kDefaultPort);
    std::string channel;
    uint32_t seq_base = 0;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!cfg_.enabled || cfg_.role != "master" || tx_sock_ < 0 || tx_peer_ip_.empty()) return;
        sock = tx_sock_;
        peer_ip = tx_peer_ip_;
        port = tx_port_;
        channel = cfg_.channel;
        seq_base = tx_seq_;
        tx_seq_ += static_cast<uint32_t>((frames + kMaxFramesPerPkt - 1) / kMaxFramesPerPkt);
    }

    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(static_cast<uint16_t>(port));
    if (inet_pton(AF_INET, peer_ip.c_str(), &dst.sin_addr) != 1) return;

    const bool pick_right = (channel == "left"); // Master plays Left -> sends Right to peer
    uint8_t buf[sizeof(StereoPacketHeader) + kMaxFramesPerPkt * sizeof(int16_t)];
    size_t off = 0;
    uint32_t seq = seq_base;
    while (off < frames) {
        const size_t n = std::min(kMaxFramesPerPkt, frames - off);
        StereoPacketHeader hdr{};
        hdr.magic = kMagic;
        hdr.version = 1;
        hdr.flags = pick_right ? 1 : 2;
        hdr.seq = seq++;
        hdr.sample_rate = 48000;
        hdr.frames = static_cast<uint16_t>(n);
        std::memcpy(buf, &hdr, sizeof(hdr));
        int16_t* out = reinterpret_cast<int16_t*>(buf + sizeof(hdr));
        if (channel == "stereo") {
            for (size_t i = 0; i < n; ++i) {
                const int32_t l = stereo_48k[(off + i) * 2];
                const int32_t r = stereo_48k[(off + i) * 2 + 1];
                out[i] = static_cast<int16_t>((l + r) / 2);
            }
        } else {
            const size_t src_ch = pick_right ? 1 : 0;
            for (size_t i = 0; i < n; ++i) {
                out[i] = stereo_48k[(off + i) * 2 + src_ch];
            }
        }
        const ssize_t sent = ::sendto(sock, buf, sizeof(hdr) + n * sizeof(int16_t), MSG_DONTWAIT,
                                      reinterpret_cast<sockaddr*>(&dst), sizeof(dst));
        if (sent > 0) tx_packets_.fetch_add(1, std::memory_order_relaxed);
        off += n;
    }
}

void StereoPairPlugin::notify_master_volume(int pct) {
    std::string peer_ip;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!cfg_.enabled || cfg_.role != "master" || !cfg_.sync_volume || !is_valid_lan_ip(cfg_.peer_ip)) return;
        peer_ip = cfg_.peer_ip;
    }
    const int clamped = std::clamp(pct, 0, 100);
    std::thread([peer_ip, clamped]() {
        HttpClientRequest req;
        req.method = "POST";
        req.url = "http://" + peer_ip + ":8080/api/audio/volume";
        req.headers["Content-Type"] = "application/json";
        req.body = "{\"percent\":" + std::to_string(clamped) + "}";
        req.timeout_ms = 1200;
        req.max_redirects = 0;
        http_perform(req);
    }).detach();
}

json::Value StereoPairPlugin::probe_peer(const std::string& peer_ip, int timeout_ms) const {
    using json::Value;
    Value out = Value::make_obj();
    if (!is_valid_lan_ip(peer_ip)) {
        out["ok"] = Value::make_bool(false);
        out["error"] = Value::make_str("Некорректный LAN IP второй станции");
        return out;
    }
    const auto t0 = std::chrono::steady_clock::now();
    HttpClientRequest req;
    req.method = "GET";
    req.url = "http://" + peer_ip + ":8080/api/status";
    req.timeout_ms = timeout_ms;
    req.max_redirects = 0;
    req.max_body_bytes = 64 * 1024;
    const auto r = http_perform(req);
    const int rtt = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count());
    if (!r.ok || r.status_code != 200) {
        out["ok"] = Value::make_bool(false);
        out["error"] = Value::make_str("Вторая станция не отвечает (" + peer_ip + ")");
        return out;
    }
    std::string ver;
    json::Value parsed;
    if (json::Parser::parse(r.body, parsed) && parsed.get("firmwareVersion")) {
        ver = parsed.get("firmwareVersion")->as_str();
    }
    out["ok"] = Value::make_bool(true);
    out["rttMs"] = Value::make_int(rtt);
    out["peerIp"] = Value::make_str(peer_ip);
    out["version"] = Value::make_str(ver);
    return out;
}

bool StereoPairPlugin::on_init(const std::map<std::string, json::Value>& settings, bool enabled) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        cfg_ = parse_settings(settings, enabled);
    }
    reconfigure_transport();
    return true;
}

bool StereoPairPlugin::on_set_enabled(bool enabled, std::string& /*out_error*/) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        cfg_.enabled = enabled;
    }
    reconfigure_transport();
    return true;
}

bool StereoPairPlugin::on_settings_changed(std::map<std::string, json::Value>& io_settings,
                                           std::string& out_error) {
    StereoPairConfig next;
    {
        std::lock_guard<std::mutex> lk(mu_);
        next = parse_settings(io_settings, cfg_.enabled);
        if (next.enabled && next.role == "master" && !next.peer_ip.empty() && !is_valid_lan_ip(next.peer_ip)) {
            out_error = "IP второй станции должен быть в локальной сети (192.168.x.x / 10.x.x.x / 172.16-31.x.x)";
            return false;
        }
        cfg_ = next;
    }
    reconfigure_transport();
    return true;
}

json::Value StereoPairPlugin::on_action(const std::string& action_id,
                                        const json::Value& /*args*/,
                                        std::map<std::string, json::Value>& /*io_settings*/) {
    using json::Value;
    StereoPairConfig snap;
    std::function<void(int, int)> tone;
    {
        std::lock_guard<std::mutex> lk(mu_);
        snap = cfg_;
        tone = host_.play_test_tone;
    }
    if (action_id == "ping") {
        auto res = probe_peer(snap.peer_ip, 2000);
        if (res.get("ok") && res.get("ok")->as_bool(false)) {
            last_rtt_ms_.store(res.get("rttMs") ? res.get("rttMs")->as_int(-1) : -1);
            std::lock_guard<std::mutex> slk(status_mu_);
            last_peer_version_ = res.get("version") ? res.get("version")->as_str() : "";
            last_error_.clear();
            res["message"] = Value::make_str("Связь OK (" + std::to_string(last_rtt_ms_.load()) + " мс, v" + last_peer_version_ + ")");
        }
        return res;
    }
    if (action_id == "test_left" || action_id == "test_right") {
        const bool is_left = (action_id == "test_left");
        const int freq = is_left ? 440 : 660;
        const bool local = (is_left && snap.channel == "left") || (!is_left && snap.channel == "right") ||
                           snap.role == "off" || snap.channel == "stereo";
        if (local && tone) {
            tone(freq, 450);
        }
        if (snap.role == "master" && is_valid_lan_ip(snap.peer_ip) && !local) {
            HttpClientRequest req;
            req.method = "POST";
            req.url = "http://" + snap.peer_ip + ":8080/api/audio/test_tone";
            req.headers["Content-Type"] = "application/json";
            req.body = "{\"freq\":" + std::to_string(freq) + ",\"duration\":450}";
            req.timeout_ms = 1800;
            http_perform(req);
        }
        Value out = Value::make_obj();
        out["ok"] = Value::make_bool(true);
        out["message"] = Value::make_str(is_left ? "Тест левого канала (440 Гц)" : "Тест правого канала (660 Гц)");
        return out;
    }
    Value err = Value::make_obj();
    err["ok"] = Value::make_bool(false);
    err["error"] = Value::make_str("Неизвестное действие: " + action_id);
    return err;
}

json::Value StereoPairPlugin::on_tool(const std::string& /*tool_name*/,
                                      const json::Value& /*args*/,
                                      std::map<std::string, json::Value>& /*io_settings*/) {
    json::Value out = json::Value::make_obj();
    out["ok"] = json::Value::make_bool(false);
    out["error"] = json::Value::make_str("unsupported");
    return out;
}

json::Value StereoPairPlugin::get_runtime_json() const {
    using json::Value;
    StereoPairConfig snap;
    {
        std::lock_guard<std::mutex> lk(mu_);
        snap = cfg_;
    }
    std::string ver, err;
    {
        std::lock_guard<std::mutex> slk(status_mu_);
        ver = last_peer_version_;
        err = last_error_;
    }
    Value out = Value::make_obj();
    out["role"] = Value::make_str(snap.role);
    out["channel"] = Value::make_str(snap.channel);
    out["peerIp"] = Value::make_str(snap.peer_ip);
    out["port"] = Value::make_int(snap.port);
    out["delayMs"] = Value::make_int(snap.delay_ms);
    out["syncVolume"] = Value::make_bool(snap.sync_volume);
    out["txPackets"] = Value::make_int(static_cast<int64_t>(tx_packets_.load()));
    out["rxPackets"] = Value::make_int(static_cast<int64_t>(rx_packets_.load()));
    out["rxDropped"] = Value::make_int(static_cast<int64_t>(rx_dropped_.load()));
    out["rttMs"] = Value::make_int(last_rtt_ms_.load());
    if (!ver.empty()) out["peerVersion"] = Value::make_str(ver);
    if (!err.empty()) out["error"] = Value::make_str(err);
    return out;
}

}  // namespace openstation

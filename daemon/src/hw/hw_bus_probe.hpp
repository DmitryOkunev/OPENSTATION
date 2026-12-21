#pragma once

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <dirent.h>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace openstation::hw {

enum class WirelessChip {
    Unknown,
    Intel,
    Realtek,
    Unisoc,
};

struct HwBusPaths {
    std::string sys_pci = "/sys/bus/pci/devices";
    std::string sys_sdio = "/sys/bus/sdio/devices";
    std::string sys_usb = "/sys/bus/usb/devices";
    std::string sys_i2c = "/sys/bus/i2c/devices";
    std::string wifi_power_bin = "/vendor/bin/wifi_power";
};

struct I2cAudioScan {
    bool tas_bound = false;
    int tas_total = 0;
    int tas_online = 0;
    int sy_total = 0;
    int sy_bound = 0;
};

namespace detail {

inline std::string bus_trim_ascii(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) {
        s.pop_back();
    }
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    if (start > 0) s.erase(0, start);
    return s;
}

inline std::string bus_lower_hex(const std::string& raw) {
    std::string t = bus_trim_ascii(raw);
    for (char& c : t) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (t.rfind("0x", 0) == 0) t.erase(0, 2);
    return t;
}

inline bool bus_read_small_text(const std::string& path, std::string& out, size_t max_bytes = 256) {
    out.clear();
    int fd = ::open(path.c_str(), O_RDONLY);
    if (fd < 0) return false;
    char buf[256];
    while (out.size() < max_bytes) {
        const size_t want = std::min(sizeof(buf), max_bytes - out.size());
        const ssize_t n = ::read(fd, buf, want);
        if (n < 0) {
            if (errno == EINTR) continue;
            ::close(fd);
            return false;
        }
        if (n == 0) break;
        out.append(buf, static_cast<size_t>(n));
    }
    ::close(fd);
    return true;
}

inline bool bus_path_exists(const std::string& p) {
    struct stat st {};
    return !p.empty() && ::stat(p.c_str(), &st) == 0;
}

}  // namespace detail

inline WirelessChip scan_wireless_buses_once(const HwBusPaths& paths = HwBusPaths{}) {
    // 1. SDIO (Realtek 024c:a822 or Unisoc 0000:0000 on 00053 boards)
    if (DIR* d = ::opendir(paths.sys_sdio.c_str())) {
        struct dirent* ent = nullptr;
        while ((ent = ::readdir(d)) != nullptr) {
            if (ent->d_name[0] == '.') continue;
            std::string vendor, device;
            const std::string base = paths.sys_sdio + "/" + ent->d_name;
            if (!detail::bus_read_small_text(base + "/vendor", vendor, 64)) continue;
            if (!detail::bus_read_small_text(base + "/device", device, 64)) continue;
            const std::string v = detail::bus_lower_hex(vendor);
            const std::string dev = detail::bus_lower_hex(device);
            if (v == "024c" && dev == "a822") {
                ::closedir(d);
                return WirelessChip::Realtek;
            }
            if (v == "0000" && dev == "0000") {
                ::closedir(d);
                return WirelessChip::Unisoc;
            }
        }
        ::closedir(d);
    }

    // 2. PCIe (Intel 7265 0x8086:0x095a on 0008 / 00052 boards)
    if (DIR* d = ::opendir(paths.sys_pci.c_str())) {
        struct dirent* ent = nullptr;
        while ((ent = ::readdir(d)) != nullptr) {
            if (ent->d_name[0] == '.') continue;
            std::string vendor, device;
            const std::string base = paths.sys_pci + "/" + ent->d_name;
            if (!detail::bus_read_small_text(base + "/vendor", vendor, 64)) continue;
            if (detail::bus_lower_hex(vendor) == "8086") {
                if (detail::bus_read_small_text(base + "/device", device, 64)) {
                    if (detail::bus_lower_hex(device) != "095a") continue;
                }
                ::closedir(d);
                return WirelessChip::Intel;
            }
        }
        ::closedir(d);
    }

    // 3. Fallback: USB Bluetooth radio (Intel 7265 BT 8087:0a2a)
    if (DIR* d = ::opendir(paths.sys_usb.c_str())) {
        struct dirent* ent = nullptr;
        while ((ent = ::readdir(d)) != nullptr) {
            if (ent->d_name[0] == '.') continue;
            std::string idv, idp;
            const std::string base = paths.sys_usb + "/" + ent->d_name;
            if (!detail::bus_read_small_text(base + "/idVendor", idv, 64)) continue;
            if (!detail::bus_read_small_text(base + "/idProduct", idp, 64)) continue;
            if (detail::bus_lower_hex(idv) == "8087" && detail::bus_lower_hex(idp) == "0a2a") {
                ::closedir(d);
                return WirelessChip::Intel;
            }
        }
        ::closedir(d);
    }

    return WirelessChip::Unknown;
}

inline WirelessChip detect_wireless_chip(const HwBusPaths& paths = HwBusPaths{}, bool try_wifi_power = true) {
    WirelessChip chip = scan_wireless_buses_once(paths);
    if (chip != WirelessChip::Unknown || !try_wifi_power) return chip;
    if (paths.wifi_power_bin.empty() || ::access(paths.wifi_power_bin.c_str(), X_OK) != 0) {
        return WirelessChip::Unknown;
    }
    const std::string cmd = paths.wifi_power_bin + " 1 >/dev/null 2>&1";
    if (std::system(cmd.c_str()) != 0) return WirelessChip::Unknown;
    for (int i = 0; i < 6; ++i) {
        ::usleep(180000);
        chip = scan_wireless_buses_once(paths);
        if (chip != WirelessChip::Unknown) return chip;
    }
    return WirelessChip::Unknown;
}

inline I2cAudioScan scan_i2c_audio(const HwBusPaths& paths = HwBusPaths{}) {
    I2cAudioScan r;
    if (paths.sys_i2c.empty()) return r;
    DIR* d = ::opendir(paths.sys_i2c.c_str());
    if (!d) return r;
    struct dirent* ent = nullptr;
    while ((ent = ::readdir(d)) != nullptr) {
        if (ent->d_name[0] == '.') continue;
        const std::string base = paths.sys_i2c + "/" + ent->d_name;
        std::string name;
        if (!detail::bus_read_small_text(base + "/name", name, 64)) continue;
        name = detail::bus_trim_ascii(name);
        const bool bound = detail::bus_path_exists(base + "/driver");
        if (name.rfind("tas5825", 0) == 0) {
            ++r.tas_total;
            if (bound) {
                ++r.tas_online;
                r.tas_bound = true;
            }
        }
        if (name.rfind("sy6045", 0) == 0) {
            ++r.sy_total;
            if (bound) ++r.sy_bound;
        }
    }
    ::closedir(d);
    return r;
}

}  // namespace openstation::hw

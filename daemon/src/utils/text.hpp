#pragma once

#include <cctype>
#include <string>

namespace openstation {

inline std::string ascii_and_ru_lower(const std::string& in) {
    std::string out;
    out.reserve(in.size());
    for (size_t i = 0; i < in.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(in[i]);
        if (c < 0x80) {
            out.push_back(static_cast<char>(std::tolower(c)));
        } else if (c == 0xD0 && i + 1 < in.size()) {
            unsigned char n = static_cast<unsigned char>(in[i + 1]);
            if (n == 0x81) {
                out.push_back(static_cast<char>(0xD0));
                out.push_back(static_cast<char>(0xB5)); // Ё -> е
            } else if (n >= 0x90 && n <= 0x9F) {
                out.push_back(static_cast<char>(0xD0));
                out.push_back(static_cast<char>(n + 0x20)); // А..П -> а..п
            } else if (n >= 0xA0 && n <= 0xAF) {
                out.push_back(static_cast<char>(0xD1));
                out.push_back(static_cast<char>(n - 0x20)); // Р..Я -> р..я
            } else {
                out.push_back(static_cast<char>(c));
                out.push_back(static_cast<char>(n));
            }
            ++i;
        } else if (c == 0xD1 && i + 1 < in.size()) {
            unsigned char n = static_cast<unsigned char>(in[i + 1]);
            if (n == 0x91) {
                out.push_back(static_cast<char>(0xD0));
                out.push_back(static_cast<char>(0xB5)); // ё -> е
            } else {
                out.push_back(static_cast<char>(c));
                out.push_back(static_cast<char>(n));
            }
            ++i;
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

} // namespace openstation

#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace openstation {

enum class ChunkedStatus {
    Ok,
    TooLarge,
    BadRequest,
    Timeout,
    IoError,
    SinkError,
};

// Streaming RFC 9112 Transfer-Encoding: chunked decoder.
// read_fn(void* dst, size_t cap) must return:
//   > 0 : bytes read
//     0 : EOF
//    -2 : timeout
//   < 0 : IO error
// sink_fn(const char* data, size_t len) returns false on storage/write error.
template <typename ReadFn, typename SinkFn>
ChunkedStatus read_chunked_body(ReadFn&& read_fn,
                                std::string& leftover,
                                size_t max_body,
                                SinkFn&& sink_fn,
                                size_t& out_total) {
    out_total = 0;
    size_t pos = 0;
    std::vector<char> io_buf(65536);

    auto compact_leftover = [&]() {
        if (pos > 0) {
            if (pos >= leftover.size()) {
                leftover.clear();
            } else {
                leftover.erase(0, pos);
            }
            pos = 0;
        }
    };

    auto refill = [&](size_t cap) -> ChunkedStatus {
        compact_leftover();
        const size_t want = std::min(cap, io_buf.size());
        const auto n = read_fn(io_buf.data(), want);
        if (n == -2) return ChunkedStatus::Timeout;
        if (n <= 0) return ChunkedStatus::IoError;
        leftover.append(io_buf.data(), static_cast<size_t>(n));
        return ChunkedStatus::Ok;
    };

    auto read_line = [&](std::string& line, size_t max_len) -> ChunkedStatus {
        line.clear();
        while (true) {
            const size_t avail = leftover.size() - pos;
            if (avail > 0) {
                const size_t nl = leftover.find('\n', pos);
                if (nl != std::string::npos) {
                    const size_t seg_len = nl - pos + 1;
                    if (line.size() + seg_len > max_len) return ChunkedStatus::BadRequest;
                    line.append(leftover.data() + pos, seg_len);
                    pos = nl + 1;
                    if (line.size() < 2 || line[line.size() - 2] != '\r') {
                        return ChunkedStatus::BadRequest;
                    }
                    line.resize(line.size() - 2);
                    return ChunkedStatus::Ok;
                }
                if (line.size() + avail > max_len) return ChunkedStatus::BadRequest;
                line.append(leftover.data() + pos, avail);
                pos = leftover.size();
            }
            const ChunkedStatus st = refill(4096);
            if (st != ChunkedStatus::Ok) return st;
        }
    };

    auto read_exact_crlf = [&]() -> ChunkedStatus {
        char crlf[2] = {};
        size_t got = 0;
        while (got < 2) {
            const size_t avail = leftover.size() - pos;
            if (avail > 0) {
                const size_t take = std::min(avail, 2 - got);
                std::memcpy(crlf + got, leftover.data() + pos, take);
                pos += take;
                got += take;
                continue;
            }
            const ChunkedStatus st = refill(4096);
            if (st != ChunkedStatus::Ok) return st;
        }
        return (crlf[0] == '\r' && crlf[1] == '\n') ? ChunkedStatus::Ok : ChunkedStatus::BadRequest;
    };

    std::string line;
    while (true) {
        ChunkedStatus st = read_line(line, 4096);
        if (st != ChunkedStatus::Ok) return st;

        // Parse hex chunk-size before optional ';chunk-ext'
        size_t semi = line.find(';');
        size_t end = (semi == std::string::npos) ? line.size() : semi;
        size_t beg = 0;
        while (beg < end && (line[beg] == ' ' || line[beg] == '\t')) ++beg;
        while (end > beg && (line[end - 1] == ' ' || line[end - 1] == '\t')) --end;
        if (beg >= end) return ChunkedStatus::BadRequest;

        size_t chunk_size = 0;
        for (size_t i = beg; i < end; ++i) {
            unsigned char ch = static_cast<unsigned char>(line[i]);
            unsigned digit = 0;
            if (ch >= '0' && ch <= '9') digit = static_cast<unsigned>(ch - '0');
            else if (ch >= 'a' && ch <= 'f') digit = static_cast<unsigned>(10 + (ch - 'a'));
            else if (ch >= 'A' && ch <= 'F') digit = static_cast<unsigned>(10 + (ch - 'A'));
            else return ChunkedStatus::BadRequest;

            if (digit > max_body || chunk_size > (max_body - digit) / 16) {
                return ChunkedStatus::TooLarge;
            }
            chunk_size = chunk_size * 16 + digit;
        }

        if (chunk_size == 0) {
            // Consume optional trailer fields until empty line
            size_t trailer_bytes = 0;
            while (true) {
                st = read_line(line, 4096);
                if (st != ChunkedStatus::Ok) return st;
                if (line.empty()) break;
                trailer_bytes += line.size() + 2;
                if (trailer_bytes > 16384) return ChunkedStatus::BadRequest;
            }
            compact_leftover();
            return ChunkedStatus::Ok;
        }

        if (chunk_size > max_body - out_total) {
            return ChunkedStatus::TooLarge;
        }

        size_t rem = chunk_size;
        while (rem > 0) {
            const size_t avail = leftover.size() - pos;
            if (avail > 0) {
                const size_t take = std::min(avail, rem);
                if (!sink_fn(leftover.data() + pos, take)) return ChunkedStatus::SinkError;
                pos += take;
                rem -= take;
                out_total += take;
                continue;
            }
            // Stream directly from read_fn into io_buf when leftover is empty
            leftover.clear();
            pos = 0;
            const size_t want = std::min(io_buf.size(), rem);
            const auto n = read_fn(io_buf.data(), want);
            if (n == -2) return ChunkedStatus::Timeout;
            if (n <= 0) return ChunkedStatus::IoError;
            const size_t got = static_cast<size_t>(n);
            if (!sink_fn(io_buf.data(), got)) return ChunkedStatus::SinkError;
            rem -= got;
            out_total += got;
        }

        st = read_exact_crlf();
        if (st != ChunkedStatus::Ok) return st;
    }
}

} // namespace openstation

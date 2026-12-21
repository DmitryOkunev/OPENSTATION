#include "web/http_chunked.hpp"

#include <cassert>
#include <cstdio>
#include <string>

using namespace openstation;

namespace {

ChunkedStatus decode_chunks(const std::string& wire,
                            size_t initial_leftover,
                            size_t read_step,
                            size_t max_body,
                            std::string& out_body,
                            size_t& out_total) {
    out_body.clear();
    std::string leftover = wire.substr(0, std::min(initial_leftover, wire.size()));
    size_t cursor = leftover.size();
    auto reader = [&](void* dst, size_t cap) -> ptrdiff_t {
        if (cursor >= wire.size()) return 0;
        const size_t n = std::min({cap, read_step, wire.size() - cursor});
        std::memcpy(dst, wire.data() + cursor, n);
        cursor += n;
        return static_cast<ptrdiff_t>(n);
    };
    auto sink = [&](const char* data, size_t len) -> bool {
        out_body.append(data, len);
        return true;
    };
    return read_chunked_body(reader, leftover, max_body, sink, out_total);
}

} // namespace

int main() {
    // 1. Multi-chunk with extensions, trailers, and 1-byte fragmented reads
    {
        const std::string wire =
            "4;ext=val\r\n"
            "PK\x03\x04\r\n"
            "b\r\n"
            "Hello World\r\n"
            "0;last=1\r\n"
            "X-Checksum: abc\r\n"
            "\r\n";
        for (size_t init : {size_t(0), size_t(3), size_t(10), wire.size()}) {
            for (size_t step : {size_t(1), size_t(2), size_t(7), size_t(64)}) {
                std::string body;
                size_t total = 0;
                ChunkedStatus st = decode_chunks(wire, init, step, 1024, body, total);
                assert(st == ChunkedStatus::Ok);
                assert(total == 15);
                assert(body == std::string("PK\x03\x04Hello World", 15));
            }
        }
    }

    // 2. Empty chunked body
    {
        std::string body;
        size_t total = 99;
        ChunkedStatus st = decode_chunks("0\r\n\r\n", 0, 4, 1024, body, total);
        assert(st == ChunkedStatus::Ok);
        assert(total == 0 && body.empty());
    }

    // 3. Exceeds max_body -> TooLarge (413)
    {
        const std::string wire = "5\r\n12345\r\n5\r\n67890\r\n0\r\n\r\n";
        std::string body;
        size_t total = 0;
        ChunkedStatus st = decode_chunks(wire, 0, 8, 8, body, total);
        assert(st == ChunkedStatus::TooLarge);
    }

    // 4. Huge hex overflow -> TooLarge
    {
        const std::string wire = "ffffffffffffffff\r\nabc\r\n";
        std::string body;
        size_t total = 0;
        ChunkedStatus st = decode_chunks(wire, 0, 8, 1024, body, total);
        assert(st == ChunkedStatus::TooLarge);
    }

    // 5. Invalid hex / missing CRLF -> BadRequest
    {
        std::string body;
        size_t total = 0;
        assert(decode_chunks("xyz\r\n", 0, 8, 1024, body, total) == ChunkedStatus::BadRequest);
        assert(decode_chunks("3\r\nabcXX0\r\n\r\n", 0, 8, 1024, body, total) == ChunkedStatus::BadRequest);
    }

    // 6. Premature EOF -> IoError
    {
        std::string body;
        size_t total = 0;
        assert(decode_chunks("5\r\nabc", 0, 8, 1024, body, total) == ChunkedStatus::IoError);
    }

    // 7. Timeout propagation
    {
        std::string leftover;
        size_t total = 0;
        auto timeout_reader = [](void*, size_t) -> ptrdiff_t { return -2; };
        auto sink = [](const char*, size_t) -> bool { return true; };
        assert(read_chunked_body(timeout_reader, leftover, 1024, sink, total) == ChunkedStatus::Timeout);
    }

    // 8. Sink error propagation
    {
        std::string leftover = "4\r\nabcd\r\n0\r\n\r\n";
        size_t total = 0;
        auto reader = [](void*, size_t) -> ptrdiff_t { return 0; };
        auto fail_sink = [](const char*, size_t) -> bool { return false; };
        assert(read_chunked_body(reader, leftover, 1024, fail_sink, total) == ChunkedStatus::SinkError);
    }

    std::puts("http_chunked_test PASSED");
    return 0;
}

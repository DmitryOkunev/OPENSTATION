#ifndef PULSAR_LAN_TEST_LOOPBACK
#error "Compile BOTH pulsar_lan.cpp and this test with -DPULSAR_LAN_TEST_LOOPBACK"
#endif
#include "pulsar_lan.hpp"

#include <arpa/inet.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <poll.h>
#include <sys/socket.h>
#include <thread>
#include <unistd.h>

namespace openstation::pulsar { void require_loopback_build(); }

using namespace openstation::pulsar;
using namespace std::chrono_literals;

#define CHECK(test) do { if (!(test)) { \
    std::fprintf(stderr, "Check failed at line %d: %s\n", __LINE__, #test); std::abort(); \
} } while (false)

namespace {
std::int64_t now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

sockaddr_in local(unsigned offset) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(16054);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK + offset);
    return a;
}

int open_listener(unsigned offset) {
    int fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    CHECK(fd >= 0);
    const auto addr = local(offset);
    CHECK(::bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) == 0);
    return fd;
}

void inject(int fd, const std::string& bytes) {
    const auto addr = local(0);
    CHECK(::sendto(fd, bytes.data(), bytes.size(), 0, reinterpret_cast<const sockaddr*>(&addr),
                   sizeof addr) == static_cast<ssize_t>(bytes.size()));
}

void check_copies(int fd, const Claim& sent) {
    for (int i = 0; i < 3; ++i) {
        pollfd info{fd, POLLIN, 0};
        CHECK(::poll(&info, 1, 1000) == 1);
        CHECK(now_ms() - sent.at_ms >= i * 40);
        char bytes[255];
        sockaddr_in from{};
        socklen_t len = sizeof from;
        const auto n = ::recvfrom(fd, bytes, sizeof bytes, 0,
                                  reinterpret_cast<sockaddr*>(&from), &len);
        CHECK(n > 0 && std::string(bytes, n) == encode(sent));
        CHECK(from.sin_port == htons(16054) && from.sin_addr.s_addr == htonl(INADDR_LOOPBACK));
    }
}

Claim collect(LanArbiter& arb, const Claim& sent) {
    Claim answer;
    while (!arb.poll(answer)) {
        CHECK(arb.ready());
        CHECK(now_ms() - sent.at_ms < 1500);
        std::this_thread::sleep_for(2ms);
    }
    CHECK(now_ms() - sent.at_ms >= 250);
    CHECK(!arb.poll(answer));
    return answer;
}
}  // namespace

int main() {
    require_loopback_build();
    LanArbiter arb;
    Claim self{"station-max", "alisa", false, -212, now_ms()}, result;
    const Claim midi{"yandex-midi-aabbcc", "alisa", false, -167, 0};
    CHECK(!arb.ready() && !arb.begin(self) && !arb.poll(result));
    arb.stop();

    const int conflict = open_listener(0);
    CHECK(!arb.start() && !arb.ready());
    ::close(conflict);
    const int peer = open_listener(1);
    CHECK(arb.start() && arb.ready() && arb.start());

    // A malformed or truncated packet must not turn a solo win into a loss.
    inject(peer, "garbage");
    inject(peer, encode(midi) + std::string(500, ' '));
    inject(peer, "pulsar-wake/1 station-max alisa 1 -1.0");
    inject(peer, "pulsar-wake/1 yandex-midi-aabbcc yandex 1 -1.0");
    self.at_ms = now_ms();
    CHECK(arb.begin(self) && !arb.begin(self) && !arb.poll(result));
    check_copies(peer, self);
    CHECK(collect(arb, self).name == self.name);
    pollfd extra{peer, POLLIN, 0};
    CHECK(::poll(&extra, 1, 10) == 0);

    // Packets may arrive before the local detection and during its window.
    inject(peer, encode(midi));
    std::this_thread::sleep_for(45ms);
    self.at_ms = now_ms();
    CHECK(arb.begin(self));
    inject(peer, encode(midi));
    check_copies(peer, self);
    inject(peer, encode(midi));
    const auto best = collect(arb, self);
    CHECK(best.name == midi.name && best.at_ms < self.at_ms);

    // Suppress a canceled generation and immediately start a fresh request.
    self.at_ms = now_ms();
    CHECK(arb.begin(self));
    arb.cancel();
    self.wake = "new-model";
    self.at_ms = now_ms();
    CHECK(arb.begin(self));
    CHECK(collect(arb, self).wake == self.wake);

    self.at_ms = now_ms();
    CHECK(arb.begin(self));
    arb.stop();
    CHECK(!arb.ready() && !arb.poll(result));
    CHECK(arb.start());
    std::this_thread::sleep_for(270ms);
    CHECK(!arb.poll(result));

    // Exercise join and fd lifetime while another thread submits and polls.
    std::atomic<bool> done{false};
    std::thread audio([&] {
        while (!done.load()) {
            self.at_ms = now_ms();
            arb.begin(self);
            arb.poll(result);
            arb.cancel();
            std::this_thread::yield();
        }
    });
    for (int i = 0; i < 20; ++i) {
        arb.stop();
        CHECK(arb.start());
    }
    done.store(true);
    audio.join();
    arb.stop();
    arb.stop();
    ::close(peer);
    std::puts("Pulsar LAN loopback tests passed");
}

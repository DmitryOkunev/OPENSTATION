#include "pulsar_lan.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <deque>
#include <netinet/in.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>

namespace openstation::pulsar {
namespace {
using Millis = std::int64_t;
Millis now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

constexpr Millis kWindow = 250, kInterval = 40, kRetention = 2000;
constexpr int kCopies = 3, kDrainLimit = 64;
constexpr std::size_t kMaxPackets = 256;

#ifdef PULSAR_LAN_TEST_LOOPBACK
constexpr std::uint16_t kPort = 16054;
constexpr std::uint32_t kBind = INADDR_LOOPBACK, kDest = INADDR_LOOPBACK + 1;
#else
constexpr std::uint16_t kPort = 6054;
constexpr std::uint32_t kBind = INADDR_ANY, kDest = INADDR_BROADCAST;
#endif

sockaddr_in endpoint(std::uint32_t host) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons(kPort);
    a.sin_addr.s_addr = htonl(host);
    return a;
}

bool accept_peer(const sockaddr_in& from, msghdr& msg) {
    if (from.sin_family != AF_INET || from.sin_port != htons(kPort)) return false;
    const auto src = ntohl(from.sin_addr.s_addr);
#ifdef PULSAR_LAN_TEST_LOOPBACK
    (void)msg;
    return src == kDest;
#else
    // Only RFC 1918 sources sending IPv4 limited broadcasts, never ordinary
    // unicast from another subnet. This is a scope filter, not peer identity.
    if ((src >> 24) != 10 && (src >> 20) != 0xac1 && (src >> 16) != 0xc0a8) return false;
    for (auto* c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
        if (c->cmsg_level != IPPROTO_IP || c->cmsg_type != IP_PKTINFO ||
            c->cmsg_len < CMSG_LEN(sizeof(in_pktinfo))) continue;
        in_pktinfo info{};
        std::memcpy(&info, CMSG_DATA(c), sizeof info);
        return info.ipi_addr.s_addr == htonl(INADDR_BROADCAST);
    }
    return false;
#endif
}

struct Packet {
    Millis at;
    std::string bytes;
};

void prune(std::deque<Packet>& q, Millis now) {
    while (!q.empty() && now - q.front().at > kRetention) q.pop_front();
}

bool receive_batch(int fd, std::deque<Packet>& q) {
    // Limit each pass so incoming traffic cannot indefinitely defer a timer.
    for (int i = 0; i < kDrainLimit; ++i) {
        char buf[255];
        alignas(cmsghdr) unsigned char control[CMSG_SPACE(sizeof(in_pktinfo))]{};
        sockaddr_in from{};
        iovec vec{buf, sizeof buf};
        msghdr msg{};
        msg.msg_name = &from;
        msg.msg_namelen = sizeof from;
        msg.msg_iov = &vec;
        msg.msg_iovlen = 1;
        msg.msg_control = control;
        msg.msg_controllen = sizeof control;
        const auto n = ::recvmsg(fd, &msg, MSG_DONTWAIT);
        if (n < 0) return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
        if (n == 0 || n >= 255 || (msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) ||
            !accept_peer(from, msg)) continue;
        const auto at = now_ms();
        prune(q, at);
        if (q.size() == kMaxPackets) q.pop_front();
        // Preserve every copy and its own arrival time. winner() implements
        // Pulsar's deduplication including the early-claim lookback rule.
        q.push_back({at, std::string(buf, static_cast<std::size_t>(n))});
    }
    return true;
}
}  // namespace

#ifdef PULSAR_LAN_TEST_LOOPBACK
// Tests link only with the isolated variant, even with separate compile flags.
void require_loopback_build() {}
#endif

bool LanArbiter::start() {
    std::lock_guard<std::mutex> life(lifecycle_);
    if (ready()) return true;
    stop_locked();  // also joins a worker that previously hit a network error
    const auto addr = endpoint(kBind);
    const int one = 1;
    socket_ = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (socket_ < 0 ||
#ifndef PULSAR_LAN_TEST_LOOPBACK
        ::setsockopt(socket_, SOL_SOCKET, SO_BROADCAST, &one, sizeof one) < 0 ||
#endif
        ::setsockopt(socket_, IPPROTO_IP, IP_PKTINFO, &one, sizeof one) < 0 ||
        ::bind(socket_, reinterpret_cast<const sockaddr*>(&addr), sizeof addr) < 0 ||
        (wake_fd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)) < 0) {
        stop_locked();
        return false;
    }
    {
        std::lock_guard<std::mutex> lock(state_);
        const auto entry = [](void* arg) -> void* {
            static_cast<LanArbiter*>(arg)->run();
            return nullptr;
        };
        joinable_ = ::pthread_create(&thread_, nullptr, entry, this) == 0;
        up_.store(joinable_);
    }
    if (!joinable_) stop_locked();
    return joinable_;
}

void LanArbiter::stop() {
    std::lock_guard<std::mutex> life(lifecycle_);
    stop_locked();
}

void LanArbiter::stop_locked() {
    {
        std::lock_guard<std::mutex> lock(state_);
        up_.store(false);
        reset_locked();
        if (joinable_) notify_locked();
    }
    if (joinable_) ::pthread_join(thread_, nullptr);
    joinable_ = false;
    if (socket_ >= 0) ::close(socket_);
    if (wake_fd_ >= 0) ::close(wake_fd_);
    socket_ = wake_fd_ = -1;
}

void LanArbiter::notify_locked() {
    const std::uint64_t one = 1;
    // EAGAIN means the event counter is already signaled.
    while (::write(wake_fd_, &one, sizeof one) < 0 && errno == EINTR) {}
}

void LanArbiter::reset_locked() {
    ++generation_;
    pending_.reset();
    result_.reset();
}

bool LanArbiter::begin(const Claim& self) {
    const auto now = now_ms();
    if (self.at_ms > now || self.at_ms < now - kWindow || self.name.size() > 31 ||
        self.wake.size() > 15 || encode(self).empty()) return false;
    std::lock_guard<std::mutex> lock(state_);
    if (!ready() || pending_ || result_) return false;
    ++generation_;
    pending_ = self;
    notify_locked();
    return true;
}

void LanArbiter::cancel() {
    std::lock_guard<std::mutex> lock(state_);
    reset_locked();
    if (ready()) notify_locked();
}

bool LanArbiter::poll(Claim& result) {
    std::lock_guard<std::mutex> lock(state_);
    if (!ready() || !result_) return false;
    result = std::move(*result_);
    result_.reset();
    return true;
}

void LanArbiter::run() {
    const auto dest = endpoint(kDest);
    std::deque<Packet> q;
    std::optional<Claim> self;
    std::uint64_t seen = 0;
    int copies = 0;
    std::string bytes;
    for (;;) {
        {
            std::lock_guard<std::mutex> lock(state_);
            if (!ready()) return;
            if (seen != generation_) {
                seen = generation_;
                self = pending_;
                copies = 0;
                bytes.clear();
            }
        }
        int timeout = -1;
        const auto now = now_ms();
        prune(q, now);
        if (!q.empty()) timeout = static_cast<int>(q.front().at + kRetention + 1 - now);
        if (self) {
            const auto deadline = self->at_ms + kWindow;
            if (now >= deadline) {
                if (copies != kCopies) break;  // stalled worker: no unannounced win
                std::vector<Claim> peers;
                peers.reserve(q.size());
                for (const auto& p : q) {
                    Claim c;
                    if (!decode(p.bytes, p.at, c)) continue;
                    // A winning device name is also included in UTF-8 web telemetry.
                    if (c.name.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") !=
                        std::string::npos) continue;
                    peers.push_back(std::move(c));
                }
                auto best = winner(*self, peers);
                {
                    std::lock_guard<std::mutex> lock(state_);
                    if (ready() && generation_ == seen) {
                        pending_.reset();
                        result_ = std::move(best);
                    }
                }
                self.reset();
                continue;
            }
            const auto next = copies < kCopies ? self->at_ms + copies * kInterval : deadline;
            if (now >= next) {
                if (bytes.empty()) bytes = encode(*self);
                const auto n = ::sendto(socket_, bytes.data(), bytes.size(), MSG_DONTWAIT,
                                        reinterpret_cast<const sockaddr*>(&dest), sizeof dest);
                if (n < 0 && errno == EINTR) continue;
                if (n < 0 || static_cast<std::size_t>(n) != bytes.size()) break;
                ++copies;
                continue;
            }
            timeout = static_cast<int>(next - now);
        }
        pollfd fds[] = {{wake_fd_, POLLIN, 0}, {socket_, POLLIN, 0}};
        const int n = ::poll(fds, 2, timeout);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 || ((fds[0].revents | fds[1].revents) & (POLLERR | POLLHUP | POLLNVAL))) break;
        if (fds[0].revents & POLLIN) {
            std::uint64_t value;
            if (::read(wake_fd_, &value, sizeof value) < 0 && errno != EINTR && errno != EAGAIN) break;
        }
        if ((fds[1].revents & POLLIN) && !receive_batch(socket_, q)) break;
    }
    // Fail closed on a real bind/send/receive error. A control-thread call
    // to start() can reopen the transport without restarting the process.
    std::lock_guard<std::mutex> lock(state_);
    up_.store(false);
    reset_locked();
}

}  // namespace openstation::pulsar

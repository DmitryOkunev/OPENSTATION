#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string_view>

#ifndef _WIN32
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
#endif

namespace openstation {

// Parses /data/local/openstation/assistant_duck content ("1\n", "0\n", or "1 <pid>\n").
// When a daemon PID is included and that PID is no longer alive, returns false so an
// abnormal daemon exit can never leave Spotify Connect permanently ducked.
inline bool parse_duck_flag_content(std::string_view content,
                                    const std::function<bool(int64_t)>& pid_alive = nullptr) {
    size_t i = 0;
    while (i < content.size() && (content[i] == ' ' || content[i] == '\t' || content[i] == '\r' || content[i] == '\n')) {
        ++i;
    }
    if (i >= content.size()) return false;
    const char c = content[i];
    const bool enabled = (c == '1' || c == 't' || c == 'T' || c == 'y' || c == 'Y');
    if (!enabled) return false;
    if (!pid_alive) return true;

    // Advance past the flag token ("1" / "true" / "yes") to check for optional daemon PID.
    while (i < content.size() && content[i] != ' ' && content[i] != '\t' && content[i] != '\r' && content[i] != '\n') {
        ++i;
    }
    while (i < content.size() && (content[i] == ' ' || content[i] == '\t')) {
        ++i;
    }
    if (i >= content.size() || content[i] < '0' || content[i] > '9') {
        return true; // Legacy flag without PID
    }
    int64_t pid = 0;
    while (i < content.size() && content[i] >= '0' && content[i] <= '9') {
        if (pid > 100000000LL) return false;
        pid = pid * 10 + (content[i] - '0');
        ++i;
    }
    return pid > 0 && pid_alive(pid);
}

// Click-free S16LE stereo PCM ducking filter used between librespot and audiosink.
// Smoothly attenuates audio to kDuckGain (~-16 dB) while the assistant is active.
class PcmDuckFilter {
public:
    static constexpr float kFullGain = 1.0f;
    static constexpr float kDuckGain = 0.16f;

    explicit PcmDuckFilter(int sample_rate = 44100, int channels = 2)
        : channels_(std::max(1, channels)) {
        const float sr = static_cast<float>(std::max(8000, sample_rate));
        // ~25 ms attack (instant ducking on wake), ~120 ms release (smooth music return).
        alpha_down_ = 1.0f - std::exp(-1.0f / (sr * 0.025f));
        alpha_up_ = 1.0f - std::exp(-1.0f / (sr * 0.120f));
    }

    void set_ducked(bool ducked) {
        ducked_ = ducked;
        target_ = ducked ? kDuckGain : kFullGain;
    }

    bool ducked() const { return ducked_; }
    float gain() const { return gain_; }

    // Scales interleaved S16LE PCM in-place. `sample_count` is total int16 samples
    // (must be a multiple of channels_ for balanced stereo gain stepping).
    void process_s16le(int16_t* samples, size_t sample_count) {
        if (!samples || sample_count == 0) return;
        if (!ducked_ && std::fabs(gain_ - kFullGain) < 1e-4f) {
            gain_ = kFullGain;
            return; // Bit-exact passthrough when idle
        }
        const float alpha = (target_ < gain_) ? alpha_down_ : alpha_up_;
        const size_t ch = static_cast<size_t>(channels_);
        size_t i = 0;
        while (i + ch <= sample_count) {
            gain_ += (target_ - gain_) * alpha;
            const float g = gain_;
            for (size_t c = 0; c < ch; ++c) {
                const float scaled = static_cast<float>(samples[i + c]) * g;
                const int32_t rounded = static_cast<int32_t>(std::lrintf(scaled));
                samples[i + c] = static_cast<int16_t>(std::clamp<int32_t>(rounded, -32768, 32767));
            }
            i += ch;
        }
        while (i < sample_count) {
            const float scaled = static_cast<float>(samples[i]) * gain_;
            const int32_t rounded = static_cast<int32_t>(std::lrintf(scaled));
            samples[i] = static_cast<int16_t>(std::clamp<int32_t>(rounded, -32768, 32767));
            ++i;
        }
        if (std::fabs(gain_ - target_) < 1e-4f) {
            gain_ = target_;
        }
    }

private:
    int channels_ = 2;
    bool ducked_ = false;
    float gain_ = kFullGain;
    float target_ = kFullGain;
    float alpha_down_ = 0.0009f;
    float alpha_up_ = 0.00019f;
};

#ifndef _WIN32

namespace detail {
inline volatile sig_atomic_t g_pcm_duck_stop = 0;
inline volatile sig_atomic_t g_pcm_duck_child = -1;

inline void pcm_duck_signal_handler(int sig) {
    g_pcm_duck_stop = 1;
    const pid_t child = static_cast<pid_t>(g_pcm_duck_child);
    if (child > 0) {
        ::kill(child, sig);
    }
}

inline bool read_duck_flag_file(const char* flag_path) {
    if (!flag_path || !flag_path[0]) return false;
    const int fd = ::open(flag_path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    char buf[48] {};
    const ssize_t n = ::read(fd, buf, sizeof(buf) - 1);
    ::close(fd);
    if (n <= 0) return false;
    return parse_duck_flag_content(
        std::string_view(buf, static_cast<size_t>(n)),
        [](int64_t pid) -> bool {
            if (pid <= 1) return false;
            return ::kill(static_cast<pid_t>(pid), 0) == 0 || errno == EPERM;
        });
}

inline bool write_all_fd(int fd, const uint8_t* data, size_t len) {
    size_t off = 0;
    while (off < len) {
        const ssize_t n = ::write(fd, data + off, len - off);
        if (n > 0) {
            off += static_cast<size_t>(n);
            continue;
        }
        if (n < 0 && errno == EINTR) {
            if (g_pcm_duck_stop) return false;
            continue;
        }
        return false;
    }
    return true;
}
} // namespace detail

// Runs as a minimal single-process stdin -> S16LE duck filter -> child sink proxy.
// Invoked via `openstationd --pcm-duck <flag_path> <target_bin> [target_args...]`.
inline int run_pcm_duck_proxy(const char* flag_path, int target_argc, char** target_argv) {
    if (!flag_path || target_argc < 1 || !target_argv || !target_argv[0]) return 64;

    ::signal(SIGPIPE, SIG_IGN);
    ::signal(SIGTERM, detail::pcm_duck_signal_handler);
    ::signal(SIGINT, detail::pcm_duck_signal_handler);

    int pipefd[2] {-1, -1};
    if (::pipe(pipefd) != 0) {
        // Fallback: exec target directly so audio still plays even if pipe() fails.
        std::vector<char*> args;
        args.reserve(static_cast<size_t>(target_argc) + 1);
        for (int i = 0; i < target_argc; ++i) args.push_back(target_argv[i]);
        args.push_back(nullptr);
        ::execv(args[0], args.data());
        return 127;
    }

    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(pipefd[0]);
        ::close(pipefd[1]);
        std::vector<char*> args;
        args.reserve(static_cast<size_t>(target_argc) + 1);
        for (int i = 0; i < target_argc; ++i) args.push_back(target_argv[i]);
        args.push_back(nullptr);
        ::execv(args[0], args.data());
        return 127;
    }
    if (pid == 0) {
        ::close(pipefd[1]);
        if (pipefd[0] != STDIN_FILENO) {
            ::dup2(pipefd[0], STDIN_FILENO);
            ::close(pipefd[0]);
        }
        ::signal(SIGPIPE, SIG_DFL);
        ::signal(SIGTERM, SIG_DFL);
        ::signal(SIGINT, SIG_DFL);
        std::vector<char*> args;
        args.reserve(static_cast<size_t>(target_argc) + 1);
        for (int i = 0; i < target_argc; ++i) args.push_back(target_argv[i]);
        args.push_back(nullptr);
        ::execv(args[0], args.data());
        ::_exit(127);
    }

    detail::g_pcm_duck_child = pid;
    ::close(pipefd[0]);

    PcmDuckFilter filter(44100, 2);
    filter.set_ducked(detail::read_duck_flag_file(flag_path));

    // Align to 4-byte stereo S16LE frames; preserve any partial frame bytes across short reads.
    uint8_t buf[2052] {};
    size_t carry = 0;
    size_t frames_since_poll = 0;
    constexpr size_t kPollEveryFrames = 660; // ~15 ms @ 44.1 kHz

    while (!detail::g_pcm_duck_stop) {
        const ssize_t n = ::read(STDIN_FILENO, buf + carry, sizeof(buf) - carry);
        if (n == 0) break;
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        const size_t total = carry + static_cast<size_t>(n);
        const size_t aligned = total & ~static_cast<size_t>(3);
        const size_t rem = total - aligned;

        if (aligned > 0) {
            const size_t stereo_frames = aligned / 4;
            frames_since_poll += stereo_frames;
            if (frames_since_poll >= kPollEveryFrames) {
                frames_since_poll = 0;
                filter.set_ducked(detail::read_duck_flag_file(flag_path));
            }
            int16_t pcm[sizeof(buf) / 2];
            std::memcpy(pcm, buf, aligned);
            filter.process_s16le(pcm, aligned / 2);
            if (!detail::write_all_fd(pipefd[1], reinterpret_cast<const uint8_t*>(pcm), aligned)) {
                break;
            }
        }
        if (rem > 0) {
            std::memmove(buf, buf + aligned, rem);
        }
        carry = rem;
    }

    if (carry > 0 && !detail::g_pcm_duck_stop) {
        (void)detail::write_all_fd(pipefd[1], buf, carry);
    }

    ::close(pipefd[1]);
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    detail::g_pcm_duck_child = -1;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return 0;
}

#endif // !_WIN32

} // namespace openstation

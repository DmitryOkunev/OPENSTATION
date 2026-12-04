#include "net/local_home_assistant.hpp"

#include "utils/json_min.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <climits>
#include <csignal>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef OPENSTATION_HA_PACKAGE_URL
#define OPENSTATION_HA_PACKAGE_URL ""
#define OPENSTATION_HA_PACKAGE_SHA256 ""
#endif

namespace openstation {
namespace {
constexpr char kStaging[] = "/data/local/tmp/openstation-home-assistant";
constexpr int kShellId = 2000;
constexpr gid_t kInetGroup = 3003;
constexpr char kPackageUrl[] = OPENSTATION_HA_PACKAGE_URL;
constexpr char kPackageSha[] = OPENSTATION_HA_PACKAGE_SHA256;
constexpr char kInstall[] = R"SH(
set -eu
umask 077
cd /data/local/tmp/openstation-home-assistant
stage=$(/system/bin/mktemp -d "$PWD/.install.XXXXXX")
trap 'rm -rf -- "$stage"' EXIT
ulimit -f 2097152
if [ -f incoming-package.tar ]; then
    ln -- incoming-package.tar "$stage/package.tar"
else
    /vendor/xbin/wget -q -T 40 -O "$stage/package.tar" "$1"
fi
printf '%s  %s\n' "$2" "$stage/package.tar" | /system/bin/sha256sum -c -
/system/bin/tar -xf "$stage/package.tar" -C "$stage"
rm -f -- "$stage/package.tar"
mkdir "$stage/ha-root"
"$stage/ld-musl-aarch64.so.1" "$stage/busybox" tar -xzf "$stage/home-assistant-arm64.tar.gz" -C "$stage/ha-root"
rm -f -- "$stage/home-assistant-arm64.tar.gz"
test -x "$stage/ha-root/usr/local/bin/python3"
test -x "$stage/proot"
test -x "$stage/loader"
test ! -e runtime
mv -- "$stage" runtime
rm -f -- incoming-package.tar
)SH";
constexpr char kPrepare[] = R"SH(
set -eu
umask 077
cd /data/local/tmp/openstation-home-assistant
mkdir -p ha-config/.storage work
export TMPDIR="$PWD/work"
set -C
if [ ! -e ha-config/configuration.yaml ]; then
    # Home Assistant 2026.12 requires confirmation for migrated YAML HTTP settings.
    if [ ! -e ha-config/.storage/http ]; then
        created_at=$(/system/bin/date -u +%Y-%m-%dT%H:%M:%SZ)
        cat > ha-config/.storage/http <<JSON
{
  "version": 3,
  "minor_version": 2,
  "key": "http",
  "data": {
    "stable": {
      "server_host": ["0.0.0.0"],
      "server_port": 8123,
      "ssl_peer_certificate_remote": false,
      "cors_allowed_origins": ["https://cast.home-assistant.io"],
      "login_attempts_threshold": -1,
      "ip_ban_enabled": true,
      "ssl_profile": "intermediate_v6",
      "use_x_frame_options": true,
      "created_at": "$created_at",
      "error": null,
      "error_message": null
    },
    "pending": null,
    "yaml_migration_done": true
  }
}
JSON
    fi
    cat > ha-config/configuration.yaml <<'YAML'
homeassistant:
  name: Station Max
frontend:
YAML
fi
)SH";
constexpr char kRun[] = R"SH(
set -eu
cd /data/local/tmp/openstation-home-assistant
export LD_LIBRARY_PATH="$PWD/runtime"
export PROOT_LOADER="$PWD/runtime/loader"
export PROOT_TMP_DIR="$PWD/work"
export PATH=/bin:/usr/bin:/sbin:/usr/sbin:/usr/local/bin
while true; do
    code=0
    /system/bin/nice -n 10 "$PWD/runtime/proot" --kill-on-exit -r "$PWD/runtime/ha-root" -b "$PWD/ha-config:/config" \
        -b /dev/null -b /dev/urandom -b /proc -w / \
        /usr/local/bin/python3 -m homeassistant --config /config --skip-pip || code=$?
    # Home Assistant asks its process supervisor to restart by exiting with 100.
    [ "$code" -eq 100 ] || exit "$code"
    /system/bin/sleep 1
done
)SH";

bool available(const char* component, int mode) {
    return access((std::string(kStaging) + component).c_str(), mode) == 0;
}

bool package_ready() {
    return available("/runtime/proot", X_OK) && available("/runtime/loader", X_OK) &&
           available("/runtime/ha-root/usr/local/bin/python3", X_OK);
}

bool package_source_available() {
    return sizeof(kPackageSha) == 65 && (*kPackageUrl || available("/incoming-package.tar", R_OK));
}

bool prepare_directory() {
    if (mkdir(kStaging, 0700) == 0) return chown(kStaging, kShellId, kShellId) == 0;
    struct stat info{};
    return errno == EEXIST && lstat(kStaging, &info) == 0 && S_ISDIR(info.st_mode) &&
           info.st_uid == kShellId && (info.st_mode & 0777) == 0700;
}

bool enough_storage() {
    struct statvfs info{};
    return statvfs(kStaging, &info) == 0 && info.f_frsize != 0 &&
           info.f_bavail >= (4ULL * 1024 * 1024 * 1024) / info.f_frsize;
}

bool listening() {
    const int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return false;
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(8123);
    local.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int rc = connect(fd, reinterpret_cast<sockaddr*>(&local), sizeof(local));
    if (rc < 0 && errno == EINPROGRESS) {
        pollfd ready{fd, POLLOUT, 0};
        int error = 0;
        socklen_t len = sizeof(error);
        rc = poll(&ready, 1, 25) == 1 &&
             getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &len) == 0 && error == 0 ? 0 : -1;
    }
    close(fd);
    return rc == 0;
}

pid_t spawn_shell(const char* command, const char* url = "", const char* sha = "") {
    const long fd_limit = sysconf(_SC_OPEN_MAX);
    if (fd_limit < 0 || fd_limit > INT_MAX) return -1;
    const pid_t child = fork();
    if (child != 0) return child;
    // Older Android kernels require AID_INET even for listening on loopback.
    if (setsid() < 0 || setgroups(1, &kInetGroup) < 0 || setgid(kShellId) < 0 || setuid(kShellId) < 0)
        _exit(126);
    for (int fd = STDERR_FILENO + 1; fd < fd_limit; ++fd) close(fd);
    const int fd = open("/dev/null", O_RDWR);
    if (fd < 0) _exit(126);
    for (int stream : {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO}) {
        if (dup2(fd, stream) < 0) _exit(126);
    }
    if (fd > STDERR_FILENO) close(fd);
    const char* const environment[] = {"PATH=/system/bin:/system/xbin", nullptr};
    execle("/system/bin/sh", "sh", "-c", command, "openstation-ha", url, sha,
           static_cast<char*>(nullptr), environment);
    _exit(127);
}

HttpResponse result(const std::string& state, bool managed, int code = 200) {
    auto out = json::Value::make_obj();
    out["state"] = json::Value::make_str(state);
    out["managed"] = json::Value::make_bool(managed);
    return HttpResponse::json(out.dump(), code);
}
} // namespace

LocalHomeAssistant::~LocalHomeAssistant() {
    stop();
    if (pid_ > 0) {
        kill(pid_, SIGKILL);
        waitpid(pid_, nullptr, 0);
    }
}

void LocalHomeAssistant::reap() {
    if (pid_ <= 0) return;
    int code = 0;
    const auto rc = waitpid(pid_, &code, WNOHANG);
    if (rc == pid_ || (rc < 0 && errno == ECHILD)) {
        const bool succeeded = rc == pid_ && WIFEXITED(code) && WEXITSTATUS(code) == 0;
        if (installing_) install_failed_ = !succeeded && !stopping_;
        failed_ = !succeeded && !stopping_;
        installing_ = false;
        stopping_ = false;
        pid_ = -1;
    }
}

void LocalHomeAssistant::stop() {
    reap();
    if (pid_ <= 0) return;
    stopping_ = true;
    if (kill(-pid_, SIGTERM) < 0) kill(pid_, SIGTERM);
}

HttpResponse LocalHomeAssistant::handle(const HttpRequest& request) {
    std::lock_guard<std::mutex> lock(mutex_);
    reap();
    const auto status = [&] {
        if (stopping_) return result("stopping", true);
        if (installing_ && package_ready() && available("/ha-config/configuration.yaml", R_OK)) installing_ = false;
        if (installing_) return result("installing", true);
        if (listening()) return result("running", pid_ > 0);
        if (pid_ > 0) return result("starting", true);
        if (!package_ready()) {
            if (!package_source_available()) return result("package_missing", false);
            return result(install_failed_ ? "install_failed" : "not_installed", false);
        }
        if (failed_) return result("start_failed", false);
        return result(available("/ha-config/configuration.yaml", R_OK) ? "stopped" : "staged", false);
    };
    if (request.method == "GET") return status();
    if (request.method != "POST" ||
        (request.content_type != "application/json" && request.content_type.rfind("application/json;", 0) != 0) ||
        (!request.origin.empty() && request.origin != "http://" + request.host &&
         request.origin != "https://" + request.host)) return result("invalid_request", false, 400);

    json::Value input;
    if (!json::Parser::parse(request.body, input) || !input.is_obj()) return result("invalid_request", false, 400);
    const auto* value = input.get("action");
    const auto action = value ? value->as_str() : "";
    if (action == "stop") {
        if (pid_ <= 0) return result("not_managed", false, 409);
        stop();
        return result("stopping", true, 202);
    }
    if (action != "install" && action != "prepare" && action != "start") return result("invalid_request", false, 400);
    if (pid_ > 0 || listening()) return status();
    if (action == "install") {
        if (package_ready() || !package_source_available()) return status();
        if (!prepare_directory()) return result("directory_failed", false, 500);
        if (!enough_storage()) return result("disk_full", false, 409);
        const std::string command = std::string(kInstall) + kPrepare + kRun;
        pid_ = spawn_shell(command.c_str(), kPackageUrl, kPackageSha);
        installing_ = pid_ > 0;
        install_failed_ = !installing_;
        return installing_ ? result("installing", true, 202) : result("install_failed", false, 500);
    }
    if (!package_ready()) return result("package_missing", false, 409);
    if (action == "start") {
        if (!available("/ha-config/configuration.yaml", R_OK)) return result("staged", false, 409);
        pid_ = spawn_shell(kRun);
        failed_ = pid_ <= 0;
        return pid_ > 0 ? result("starting", true, 202) : result("start_failed", false, 500);
    }

    const pid_t prep = spawn_shell(kPrepare);
    int code = -1;
    if (prep <= 0 || waitpid(prep, &code, 0) != prep || !WIFEXITED(code) || WEXITSTATUS(code) != 0)
        return result("prepare_failed", false, 500);
    return status();
}

} // namespace openstation

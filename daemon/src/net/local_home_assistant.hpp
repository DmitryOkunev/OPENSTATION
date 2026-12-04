#pragma once

#include "web/http_ws_server.hpp"

#include <mutex>
#include <sys/types.h>

namespace openstation {

class LocalHomeAssistant {
public:
    ~LocalHomeAssistant();
    HttpResponse handle(const HttpRequest& request);

private:
    void reap();
    void stop();
    std::mutex mutex_;
    pid_t pid_ = -1;
    bool stopping_ = false;
    bool failed_ = false;
    bool installing_ = false;
    bool install_failed_ = false;
};

} // namespace openstation

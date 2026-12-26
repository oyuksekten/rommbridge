#pragma once
#include "shared/ui/ps/server.hpp"

namespace rb::preview {
// Call on one worker only. Uses system TLS defaults and disables redirects.
// Internal paths are built from constants and validated numeric IDs. Body and bearer must be null when unused.
CheckResult send_https(const ServerAddress& server, const char* method, const char* path, const char* body,
                       const char* bearer, char* data, size_t capacity, size_t& used);
CheckResult heartbeat(const ServerAddress& server);
}

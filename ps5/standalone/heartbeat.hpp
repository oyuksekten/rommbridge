#pragma once
#include "shared/ui/ps/server.hpp"

namespace rb::preview {
// Call on one worker only. Uses system TLS defaults, no authentication and no redirects.
CheckResult heartbeat(const ServerAddress& server);
}

// Same UI and worker loop as the connected build. No server or account access.
#include "heartbeat.hpp"
#include "session.hpp"

namespace rb::preview {
CheckResult heartbeat(const ServerAddress&) { return {CheckState::Unavailable}; }
}

namespace rb::tv {
Answer Session::perform(const Request&) { return {Result::Offline}; }
}

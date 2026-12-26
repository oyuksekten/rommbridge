// Diagnostic builds keep the UI and worker loop, with no account access.
#include "heartbeat.hpp"
#include "session.hpp"

#ifndef RB_PS_VERSION_ONLY
namespace rb::preview {
CheckResult heartbeat(const ServerAddress&) { return {CheckState::Unavailable}; }
}
#endif

namespace rb::tv {
Answer Session::perform(const Request&) { return {Result::Offline}; }
}

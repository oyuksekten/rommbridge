#pragma once
#include "shared/ui/ps/browser.hpp"

namespace rb::tv {

// The sole network worker owns this session. No disk storage or log output.
class Session {
public:
    constexpr Session() = default;
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    // Only call while the worker is idle. No connection or pairing request.
    bool prepare_device();
    Answer perform(const Request& request);
private:
    Answer start(const Request& request);
    Answer poll();
    Answer load(const Request& request);
    Answer disconnect();
    preview::ServerAddress server_{};
    bool ps5_ = false;
    char installation_[33]{}, device_[129]{}, token_[513]{};
    int tokenId_ = 0;
};
}  // namespace rb::tv

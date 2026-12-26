#pragma once
#include "shared/ui/ps/browser.hpp"

namespace rb::tv {

// The sole network worker owns this session. No disk storage or log output.
class Session {
public:
    constexpr Session() = default;
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    int cover(int platform, int id, unsigned char* bytes, size_t capacity);
    Answer perform(const Request& request);
private:
    bool prepare_device();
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

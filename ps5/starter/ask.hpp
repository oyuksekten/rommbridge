// The starter's question to the helper. It has no exceptions and none of the C++ library, so it can't use rb::Http.
#pragma once
#include <cstdint>

namespace rb::ps5 {

enum class Helper {
    Silent,  // none answered
    Busy,    // one is there, but didn't take the request
    Comes,   // it wants to put the app into this process
};
struct HelperAnswer {
    Helper helper = Helper::Silent;
    uint64_t nonce = 0;  // Comes: what the mark has to show
};

// Asks the helper on this port of 127.0.0.1 (rb/starter_desk.hpp) until it comes, or for this long.
HelperAnswer ask_helper(uint16_t port, int pid, const char* version, const char* modules, int milliseconds);

int64_t now_milliseconds();

}  // namespace rb::ps5

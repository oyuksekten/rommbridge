// What an app needs to talk to its helper.
#pragma once
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

#include "rb/http.hpp"

namespace rb {

// The first bytes of a file, `most` at most. Nothing when it can't be read.
std::optional<std::string> read_file(const std::string& path, size_t most);
// The text of a small file, such as a token or key, without the white space around it. Empty when there is none.
std::string read_secret(const std::string& path);

struct Hello {
    std::string version;
    uint64_t seconds = 0;  // since the helper's start
};
// Asks the helper on this port of 127.0.0.1. Nothing without the right answer in this time.
std::optional<Hello> ask_hello(Http&, uint16_t port, const std::string& key, std::chrono::milliseconds atMost);

}  // namespace rb

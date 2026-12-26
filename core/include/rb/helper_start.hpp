// How a console's helper starts, as far as a PC can test it.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>

#include "rb/hello_client.hpp"
#include "rb/hello_server.hpp"
#include "rb/stream_server.hpp"

namespace rb {

// Whole or not at all, also when the console loses power.
bool replace_file(const std::string& path, std::string_view data, unsigned mode);

// The key of /hello, 64 hexadecimal digits. When the file has none, one is made from the system's random numbers, and only the owner
// of the file may read it. Empty: that didn't work.
std::string own_key(const std::string& path);

enum class HelperStart {
    First,    // both servers run
    Second,   // another helper with this key runs already
    Blocked,  // something else has one of the ports, or a helper with another key or without an answer
};
struct ServersStart {
    HelperStart how = HelperStart::Blocked;
    std::string running = {};  // Second: the version of the other one
};
ServersStart start_servers(HelloServer&, StreamServer&, Http&, const std::string& key);

struct HelperWords {
    std::string log;
    std::string notice;  // for the screen. Empty: nothing
};
// Of a helper that isn't the first. own: its own version.
HelperWords words_for(const ServersStart&, const std::string& own, uint16_t helloPort, uint16_t streamPort);

// A file that is only a switch: true when it was there, and it is deleted.
bool take_switch(const std::string& path);

}  // namespace rb

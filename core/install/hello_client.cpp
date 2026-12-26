#include "rb/hello_client.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <string_view>

#include "../source/text.hpp"

namespace rb {

std::optional<std::string> read_file(const std::string& path, size_t most) {
    const int file = open(path.c_str(), O_RDONLY);
    if (file < 0) return {};
    std::string data;
    char piece[4096];
    ssize_t got = 1;
    while (data.size() < most && got != 0) {
        got = read(file, piece, std::min(sizeof piece, most - data.size()));
        if (got > 0) data.append(piece, static_cast<size_t>(got));
        else if (got < 0 && errno != EINTR) break;
    }
    close(file);
    if (got < 0) return {};
    return data;
}

std::string read_secret(const std::string& path) {
    constexpr std::string_view white = " \t\r\n";
    std::string text = read_file(path, 4096).value_or("");
    if (text.substr(0, 3) == "\xEF\xBB\xBF") text.erase(0, 3);  // some editors begin with it
    text.erase(0, std::min(text.find_first_not_of(white), text.size()));
    text.erase(text.find_last_not_of(white) + 1);
    return text;
}

std::optional<Hello> ask_hello(Http& http, uint16_t port, const std::string& key, std::chrono::milliseconds atMost) {
    const auto end = std::chrono::steady_clock::now() + atMost;
    Request request;
    request.method = "GET";
    request.url = "http://127.0.0.1:" + std::to_string(port) + "/hello?key=" + key;
    request.maxBytes = 1024;
    request.keepGoing = [end] { return std::chrono::steady_clock::now() < end; };
    Reply reply;
    if (http.send(request, reply) != Net::Ok || reply.status != 200) return {};
    const auto [version, rest] = split(reply.body, '\n');
    const auto seconds = number<uint64_t>(split(rest.value_or(""), '\n').first);
    if (version.empty() || !seconds) return {};
    return Hello{clean(version), *seconds};
}

}  // namespace rb

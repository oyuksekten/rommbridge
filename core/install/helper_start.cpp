#include "rb/helper_start.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>

#include "../source/text.hpp"
#include "write_all.hpp"

namespace rb {

using namespace std::chrono_literals;

constexpr size_t keyBytes = 32;

bool replace_file(const std::string& path, std::string_view data, unsigned mode) {
    const std::string fresh = path + ".new";
    unlink(fresh.c_str());  // an old one would keep its own mode
    const int file = open(fresh.c_str(), O_WRONLY | O_CREAT | O_EXCL, static_cast<mode_t>(mode));
    if (file < 0) return false;
    bool good = write_all(file, data.data(), data.size()) == data.size() && fsync(file) == 0;
    good = close(file) == 0 && good;
    good = good && rename(fresh.c_str(), path.c_str()) == 0;
    if (!good) unlink(fresh.c_str());
    return good;
}

std::string own_key(const std::string& path) {
    const std::string old = read_secret(path);
    if (old.size() == keyBytes * 2 && old.find_first_not_of("0123456789abcdef") == old.npos) {
        chmod(path.c_str(), 0600);  // it may have been copied there by hand
        return old;
    }
    const std::string random = read_file("/dev/urandom", keyBytes).value_or("");
    if (random.size() != keyBytes) return "";
    const std::string key = hex(reinterpret_cast<const uint8_t*>(random.data()), random.size());
    return replace_file(path, key + "\n", 0600) ? key : "";
}

ServersStart start_servers(HelloServer& hello, StreamServer& stream, Http& http, const std::string& key) {
    if (hello.start()) return {stream.start() ? HelperStart::First : HelperStart::Blocked};
    // Longer than a silent client can hold the other one.
    const std::optional<Hello> other = ask_hello(http, hello.port(), key, 3s);
    if (!other) return {HelperStart::Blocked};
    return {HelperStart::Second, other->version};
}

HelperWords words_for(const ServersStart& start, const std::string& own, uint16_t helloPort, uint16_t streamPort) {
    if (start.how == HelperStart::Second) {
        HelperWords words{"helper " + start.running + " runs already, so this one (" + own + ") only opens the test app", ""};
        if (start.running != own)
            words.notice = "Helper " + start.running + " still runs, not the new one (" + own + "). The file \"stop\" ends it.";
        return words;
    }
    const std::string text = "Port " + std::to_string(helloPort) + " or " + std::to_string(streamPort) +
                             " is taken: by a helper with another key or one that hangs (the file \"stop\" ends it), or by another program.";
    return {text, text + " This helper has ended."};
}

bool take_switch(const std::string& path) { return unlink(path.c_str()) == 0; }

}  // namespace rb

// The file that a player can send when something doesn't work. It has no address, no name of a server, game or file, and no sign-in.
#pragma once
#include "rb/queue.hpp"
#include "rb/romm.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace rb {

struct ProblemReport {
    bool signedIn = false, https = false;
    std::optional<Api> server = {};  // what a question to it gave; nothing when it wasn't asked
    std::string romm = {};           // its version, empty when it isn't known
    std::optional<uint64_t> freeBytes = {};
    size_t consoles = 0, playable = 0;
    std::vector<std::pair<std::string, std::string>> settings = {};
    Line line = Line::Idle;
    std::vector<Item> items = {};
    std::vector<std::pair<std::string, std::string>> logs = {};  // a file's name and what is in it
};
// secrets: what may not be in it, in any case of its letters. The text has nothing of them anyway; this is for the logs, and in case
// something is added later. Only whole words count. Very short ones are left out, because they would also be a part of other words.
std::string report_text(const ProblemReport&, const std::vector<std::string>& secrets);
// The words that look like an address, a sign-in or an e-mail go too.
std::string without_secrets(std::string text, std::vector<std::string> secrets);

}  // namespace rb

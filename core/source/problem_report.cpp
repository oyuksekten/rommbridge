#include "problem_report.hpp"

#include "rb/name.hpp"
#include "text.hpp"

#include <algorithm>

namespace rb {
namespace {

constexpr char removed[] = "(removed)";
constexpr size_t shortest = 4;  // letters of a secret

const char* name_of(Api api) {
    switch (api) {
        case Api::Ok: return "answers";
        case Api::Offline: return "can't be reached";
        case Api::BadCertificate: return "its certificate is refused";
        case Api::SignedOut: return "refuses the question";
        case Api::TooOld: return "answers, but RomM is too old";
        case Api::Busy: return "is busy";
        case Api::BadReply: return "answers something else than RomM";
        case Api::NoMemory: return "not known, the memory was short";
    }
    return "";
}
const char* name_of(State state) {
    switch (state) {
        case State::Waiting: return "waiting";
        case State::Downloading: return "downloading";
        case State::Checking: return "checking";
        case State::Unpacking: return "unpacking";
        case State::Ready: return "ready";
        case State::Paused: return "paused";
        case State::NeedsAttention: return "needs attention";
    }
    return "";
}
const char* name_of(Line line) {
    switch (line) {
        case Line::Running: return "running";
        case Line::WaitingForNetwork: return "waiting for the network";
        case Line::SignedOut: return "signed out";
        case Line::Idle: return "idle";
    }
    return "";
}

bool is_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }
bool is_space(char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }
// Four numbers with dots between them, perhaps with more around them. A version has fewer.
bool has_ip_address(std::string_view word) {
    int dots = 0;
    bool digit = false;
    for (const char c : word) {
        if (c >= '0' && c <= '9') {
            if (dots == 3) return true;
            digit = true;
        } else {
            dots = c == '.' && digit ? dots + 1 : 0;
            digit = false;
        }
    }
    return false;
}
bool looks_private(const std::string& word) {
    return word.find("://") != word.npos || word.find("rmm_") != word.npos || word.find('@') != word.npos || has_ip_address(word);
}

// Only what a version can have, because the server sends it.
std::string version_text(std::string_view version) {
    const bool good = version.size() <= 24 && std::ranges::all_of(version, [](char c) {
        return (c >= '0' && c <= '9') || (lower(c) >= 'a' && lower(c) <= 'z') || c == '.' || c == '-' || c == '+';
    });
    return version.empty() || !good ? "not known" : std::string(version);
}

std::string line_of(const Item& item) {
    // The slug comes from the server. Those of RomM have only these letters.
    std::string text = std::ranges::all_of(item.rom.platformSlug, [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    }) ? item.rom.platformSlug : "another console";
    if (is_licence_only(item)) text += ", only a licence";
    text += std::string(", ") + name_of(item.state) + ", " + std::to_string(item.done) + " of " + std::to_string(item.total) + " bytes, files: " +
            std::to_string(item.place.files.size());
    if (item.replace) text += ", replaces a game";
    if (item.sizeOnly) text += ", without a checksum";
    if (item.silent > 0) text += ", silent for seconds: " + std::to_string(item.silent);
    if (!item.reason.empty()) text += ", " + item.reason;
    return text + "\n";
}

}  // namespace

std::string without_secrets(std::string text, std::vector<std::string> secrets) {
    std::erase_if(secrets, [](const std::string& one) { return one.size() < shortest; });
    // The longest first: a shorter one can be a part of it.
    std::ranges::sort(secrets, [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
    for (std::string& secret : secrets) {
        secret = lower(secret);
        std::string all = lower(text);
        size_t next = 0;
        for (size_t at = all.find(secret); at != all.npos; at = all.find(secret, next)) {
            next = at + 1;
            // Only whole words: a server can be called "romm".
            const size_t end = at + secret.size();
            if ((at > 0 && is_letter(all[at - 1])) || (end < all.size() && is_letter(all[end]))) continue;
            text.replace(at, secret.size(), removed);
            all.replace(at, secret.size(), removed);
            next = at + sizeof removed - 1;
        }
    }
    std::string result;
    for (size_t at = 0; at < text.size();) {
        const size_t start = at;
        while (at < text.size() && !is_space(text[at])) ++at;
        const std::string word = text.substr(start, at - start);
        result += looks_private(word) ? removed : word;
        while (at < text.size() && is_space(text[at])) result += text[at++];
    }
    return result;
}

std::string report_text(const ProblemReport& report, const std::vector<std::string>& secrets) {
    std::string text = std::string(appName) + " " + appVersion + " on " RB_DEVICE ", problem report 1\n";
    text += "This file has no address, no names of games or files, and no sign-in.\n\n";
    text += std::string("signed in: ") + (report.signedIn ? "yes" : "no") + "\n";
    if (report.signedIn) text += std::string("connection: ") + (report.https ? "HTTPS" : "HTTP") + "\n";
    if (report.server) text += std::string("server: ") + name_of(*report.server) + "\nRomM: " + version_text(report.romm) + "\n";
    text += "free bytes: " + (report.freeBytes ? std::to_string(*report.freeBytes) : std::string("not known")) + "\n";
    text += "consoles: " + std::to_string(report.consoles) + ", of which playable: " + std::to_string(report.playable) + "\n";
    for (const auto& [name, value] : report.settings) text += name + ": " + value + "\n";
    text += std::string("\ndownloads: ") + std::to_string(report.items.size()) + ", " + name_of(report.line) + "\n";
    for (size_t i = 0; i < report.items.size(); ++i) text += std::to_string(i + 1) + ". " + line_of(report.items[i]);
    for (const auto& [name, log] : report.logs) text += "\n---- " + name + "\n" + log + (log.empty() || log.ends_with('\n') ? "" : "\n");
    return without_secrets(std::move(text), secrets);
}

}  // namespace rb

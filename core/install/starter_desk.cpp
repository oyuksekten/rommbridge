#include "rb/starter_desk.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>

#include "../source/text.hpp"

namespace rb {

using namespace std::chrono_literals;

namespace {

constexpr auto quiet = 1s;

// They go into the log.
bool plain(std::string_view text, size_t most) {
    return text.size() <= most && std::all_of(text.begin(), text.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '.' || c == ',' || c == ':' || c == '+';
    });
}

// The value behind "name=", or nothing.
std::optional<std::string_view> value(std::string_view part, std::string_view name) {
    const auto [key, text] = split(part, '=');
    return key == name ? text : std::nullopt;
}

}  // namespace

std::optional<StarterRequest> read_starter_request(std::string_view query) {
    const auto [first, rest] = split(query, '&');
    const auto [second, third] = split(rest.value_or(""), '&');
    const auto pid = value(first, "pid"), version = value(second, "version"), modules = value(third.value_or(""), "modules");
    if (!pid || !version || !modules || version->empty() || !plain(*version, 40) || !plain(*modules, 300)) return {};
    StarterRequest request;
    const auto [end, error] = std::from_chars(pid->data(), pid->data() + pid->size(), request.pid);
    // The console's calls take -1 and 0 for the caller itself, and 1 is the system's first process.
    if (error != std::errc{} || end != pid->data() + pid->size() || request.pid <= 1) return {};
    request.version = *version;
    request.modules = *modules;
    return request;
}

std::optional<std::string> StarterDesk::answer(std::string_view query) {
    std::optional<StarterRequest> request = read_starter_request(query);
    if (!request) return {};
    const std::lock_guard guard(mutex_);
    if (closed_ || request_ || taken_ || std::chrono::steady_clock::now() < closedUntil_ || !(request->nonce = random_())) return "busy\n";
    char text[32];
    std::snprintf(text, sizeof text, "wait %016llx\n", static_cast<unsigned long long>(request->nonce));
    request_ = std::move(request);
    came_.notify_one();
    return text;
}

std::optional<StarterRequest> StarterDesk::wait(std::chrono::milliseconds atMost) {
    std::unique_lock lock(mutex_);
    if (!came_.wait_for(lock, atMost, [&] { return request_.has_value(); })) return {};
    taken_ = true;
    return std::exchange(request_, std::nullopt);
}

void StarterDesk::done(bool good) {
    const std::lock_guard guard(mutex_);
    taken_ = false;
    if (!good) closedUntil_ = std::chrono::steady_clock::now() + quiet;
}

std::optional<StarterRequest> StarterDesk::close() {
    const std::lock_guard guard(mutex_);
    closed_ = true;
    return std::exchange(request_, std::nullopt);
}

bool Seldom::due(std::chrono::steady_clock::time_point now) {
    if (last_ && now - *last_ < pause_) return false;
    last_ = now;
    return true;
}

}  // namespace rb

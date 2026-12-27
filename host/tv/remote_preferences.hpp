#pragma once
#include "channel.hpp"
#include "lists_wire.hpp"
#include "shared/ui/ps/server.hpp"
#include <cstdio>
#include <fcntl.h>

extern "C" int sceUserServiceGetForegroundUser(int*);

namespace rb::tv {
class RemotePreferences {
    static int current() {
        int id = -1;
        return sceUserServiceGetForegroundUser(&id) ? -1 : id;
    }
    const int profile_ = current();
    preview::ServerAddress saved_{};
    const char* message_ = nullptr;
    bool request(std::string_view command, LocalLists* read = nullptr, Progress* progress = nullptr) {
        using namespace rb::host;
        message_ = "Active user changed. Reopen RomMBridge.";
        if (profile_ <= 0 || current() != profile_) return false;
        char packet[limit];
        const int length = std::snprintf(packet, sizeof packet, "%d %.*s", profile_, int(command.size()), command.data());
        if (length <= 0 || length >= int(sizeof packet)) return false;
        message_ = "Settings service unavailable. You can still pair.";
        if (!privateDirectory()) return false;
        Socket client(socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0));
        auto addr = address();
        if (client.fd < 0 || connect(client.fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr)) return false;
        if (fcntl(client.fd, F_SETFL, 0) || !client.ready(true) || !client.put({packet, size_t(length)})) return false;
        char buffer[limit];
        auto response = client.get(buffer);
        if (response.empty()) return false;
        message_ = "Settings request failed.";
        if (progress) {
            if (!response.starts_with("RB3 ")) return false;
            response.remove_prefix(4);
            const auto at = response.find(' ');
            if (!at || at >= sizeof progress->state.value) return false;
            Progress next{};
            std::memcpy(next.state.value, response.data(), at);
            response.remove_prefix(at + 1);
            auto number = [&](auto& n, bool last = false) {
                const auto end = response.data() + response.size();
                const auto parsed = std::from_chars(response.data(), end, n);
                if (parsed.ec != std::errc{}) return false;
                if (last) return parsed.ptr == end;
                if (parsed.ptr == end || *parsed.ptr != ' ') return false;
                response.remove_prefix(size_t(parsed.ptr - response.data()) + 1);
                return true;
            };
            if (!number(next.file) || !number(next.count) || !number(next.bytes) || !number(next.total, true) ||
                next.file < 0 || next.count < next.file || next.count > 64 || next.bytes > next.total) return false;
            *progress = next;
        } else if (command.starts_with("RB3 ")) {
            if (response != "RB3 OK") return false;
        } else if (read) {
            if (!response.starts_with("RB2 LISTS ") || !rb::host::decode(response.substr(10), *read)) return false;
        } else if (command.starts_with("RB2 SET ")) {
            if (response != "RB2 OK") return false;
        } else if (command == "RB1 GET") {
            if (!response.starts_with("RB1 HOST ")) return false;
            response.remove_prefix(9);
            if (!response.empty() && !saved_.valid(response)) return false;
            saved_ = {};
            std::memcpy(saved_.host, response.data(), response.size());
        } else if (response != "RB1 OK") return false;
        message_ = nullptr;
        return true;
    }
public:
    RemotePreferences() { request("RB1 GET"); }
    ListStorage lists() {
        return {this,
            [](void* context, const char* host, LocalLists& data) {
                auto& prefs = *static_cast<RemotePreferences*>(context);
                return std::string_view(host) == prefs.saved_.host &&
                       prefs.request(std::string("RB2 GET ") + host, &data);
            },
            [](void* context, const char* host, LocalLists& data) {
                auto& prefs = *static_cast<RemotePreferences*>(context);
                if (std::string_view(host) != prefs.saved_.host ||
                    !prefs.request(std::string("RB2 SET ") + host + " " + rb::host::encode(data))) return false;
                ++data.revision;
                return true;
            },
            [](void* context, const char* host, uint64_t version, const char* action, Progress& progress) {
                auto& prefs = *static_cast<RemotePreferences*>(context);
                if (std::string_view(host) != prefs.saved_.host) return false;
                const auto prefix = std::string("RB3 ") + host + " ";
                if (std::string_view(action) != "STATUS") {
                    auto request = prefix + action;
                    if (std::string_view(action) == "PREPARE")
                        request += " " + std::to_string(version);
                    if (!prefs.request(request)) return false;
                }
                return prefs.request(prefix + "STATUS", nullptr, &progress);
            }};
    }
    const preview::ServerAddress& saved() const { return saved_; }
    const char* status() const {
        if (message_) return message_;
        return *saved_.host ? "Server address saved by the settings service." : "Press Options to test the settings service.";
    }
    void test() {
        if (request("RB1 TEST")) message_ = "Storage test passed.";
    }
    bool remember(const preview::ServerAddress& address) {
        char command[preview::ServerAddress::capacity + 10]{};
        if (*address.host) {
            if (!address.valid(address.host)) return false;
            std::snprintf(command, sizeof command, "RB1 PUT %s", address.host);
        } else std::strcpy(command, "RB1 FORGET");
        if (!request(command)) return false;
        saved_ = address;
        return true;
    }
};
}

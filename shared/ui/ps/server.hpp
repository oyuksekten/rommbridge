// Fixed-size settings state for the TV preview. No credentials or saved server configuration.
#pragma once
#include <cstddef>
#include <cstring>
#include <string_view>

namespace rb::preview {

enum class CheckState { Idle, Queued, Checking, Ready, TooOld, Redirect, HttpError, BadReply, TooLarge, Unavailable, Failed };
struct CheckResult {
    CheckState state = CheckState::Idle;
    char version[49]{};
    int status = 0;
};

struct ServerAddress {
    static constexpr int capacity = 96;
    char host[capacity + 1]{};

    // The keyboard supplies lowercase DNS names or dotted decimal IPv4, and optionally a TCP port.
    // Reject numeric shorthand and leading zeroes, which URL parsers may interpret differently.
    static bool valid(std::string_view input) {
        if (input.empty() || input.size() > capacity) return false;
        const auto colon = input.find(':');
        if (colon != input.npos) {
            auto port = input;
            port.remove_prefix(colon + 1);
            if (port.empty() || port.size() > 5 || port.front() == '0') return false;
            unsigned value = 0;
            for (char c : port) {
                if (c < '0' || c > '9') return false;
                value = value * 10 + c - '0';
            }
            if (value > 65535) return false;
            input.remove_suffix(input.size() - colon);
        }
        int labels = 0;
        bool numeric = true, ipv4 = true;
        while (true) {
            const auto dot = input.find('.');
            auto part = input;
            if (dot != input.npos) part.remove_suffix(input.size() - dot);
            if (part.empty() || part.size() > 63 || part.front() == '-' || part.back() == '-') return false;
            ++labels;
            bool digits = true;
            unsigned value = 0;
            for (char c : part) {
                if (c >= '0' && c <= '9') {
                    if (value <= 255) value = value * 10 + c - '0';
                } else {
                    if ((c < 'a' || c > 'z') && c != '-') return false;
                    digits = false;
                }
            }
            numeric = numeric && digits;
            if (!digits || value > 255 || (part.size() > 1 && part.front() == '0')) ipv4 = false;
            if (dot == input.npos) {
                if (numeric) return labels == 4 && ipv4;
                return !digits && !part.starts_with("0x");
            }
            input.remove_prefix(dot + 1);
        }
    }
};

struct ServerEditor {
    // Four rows of ten. The last cell clears the draft.
    static constexpr char keys[] = "1234567890" "qwertyuiop" "asdfghjkl-" "zxcvbnm.:";
    ServerAddress draft{};
    int key = 10;
    bool invalid = false, full = false;

    void type() {
        invalid = full = false;
        const auto used = std::strlen(draft.host);
        if (key == 39) draft = {};
        else if (used == ServerAddress::capacity) full = true;
        else {
            draft.host[used] = keys[key];
            draft.host[used + 1] = 0;
        }
    }
    void erase() {
        invalid = full = false;
        const auto used = std::strlen(draft.host);
        if (used) draft.host[used - 1] = 0;
    }
};

}  // namespace rb::preview

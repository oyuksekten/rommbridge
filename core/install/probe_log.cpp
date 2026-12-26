#include "rb/probe_log.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <utility>

#include "../source/text.hpp"
#include "encoded.hpp"
#include "rb/url.hpp"
#include "write_all.hpp"

namespace rb {

ProbeLog::ProbeLog(std::string path, const std::vector<std::string>& secrets, Clock now, std::function<uint64_t()> freeMemory)
    : path_(std::move(path)), now_(std::move(now)), freeMemory_(std::move(freeMemory)) {
    for (const std::string& each : secrets) hide(each);
}

ProbeLog::~ProbeLog() {
    if (file_ >= 0) close(file_);
}

void ProbeLog::hide(std::string_view secret) {
    const auto add = [this](std::string text) {
        if (!text.empty() && std::find(secrets_.begin(), secrets_.end(), text) == secrets_.end()) secrets_.push_back(std::move(text));
    };
    // A file typed by hand ends with a line end.
    secret.remove_prefix(std::min(secret.find_first_not_of(" \t\r\n"), secret.size()));
    secret = secret.substr(0, secret.find_last_not_of(" \t\r\n") + 1);
    const bool address = secret.find("://") != secret.npos;
    if (address || secret.find_first_of("/?#@") == secret.npos) {
        // "https://romm.example.com:443", of which only the name is secret.
        const std::string origin = origin_of(address ? std::string(secret) : "http://" + std::string(secret));
        if (!origin.empty()) {
            const size_t start = origin.find("://") + 3;
            std::string host = origin.substr(start, origin.rfind(':') - start);
            if (host.front() == '[') host = host.substr(1, host.size() - 2);
            add(std::move(host));
            if (address) return;
        }
    }
    add(lower(secret));
}

std::string ProbeLog::hidden(std::string_view text) const {
    constexpr size_t shortestPart = 8;
    std::vector<bool> secret(text.size());
    // Looked at as it is, and then decoded again and again. from: where each character of it begins in the text, and the end.
    std::string layer = lower(text);
    std::vector<size_t> from(text.size() + 1);
    for (size_t i = 0; i < from.size(); ++i) from[i] = i;
    for (int depth = 0; depth < 4; ++depth) {
        for (const std::string& each : secrets_) {
            const size_t least = std::min(shortestPart, each.size());
            for (size_t at = 0; at + least <= layer.size(); ++at) {
                size_t longest = 0;
                for (size_t part = 0; part + least <= each.size(); ++part) {
                    size_t same = 0;
                    while (part + same < each.size() && at + same < layer.size() && each[part + same] == layer[at + same]) ++same;
                    longest = std::max(longest, same);
                }
                if (longest < least) continue;
                size_t end = at + longest;
                // A port belongs to the address before it.
                const auto digit = [&](size_t place) { return place < layer.size() && layer[place] >= '0' && layer[place] <= '9'; };
                if (end < layer.size() && layer[end] == ':' && digit(end + 1))
                    for (++end; digit(end);) ++end;
                std::fill(secret.begin() + static_cast<ptrdiff_t>(from[at]), secret.begin() + static_cast<ptrdiff_t>(from[end]), true);
            }
        }
        std::string next;
        std::vector<size_t> nextFrom;
        for (size_t at = 0; at < layer.size();) {
            const auto [c, length] = character_at(layer, at);
            next += lower(c);
            nextFrom.push_back(from[at]);
            at += length;
        }
        if (next.size() == layer.size()) break;
        nextFrom.push_back(text.size());
        layer = std::move(next);
        from = std::move(nextFrom);
    }

    std::string result;
    for (size_t at = 0; at < text.size(); ++at) {
        if (!secret[at]) result += text[at];
        else if (at == 0 || !secret[at - 1]) result += "[hidden]";
    }
    return result;
}

std::string ProbeLog::written(const Line& line) const {
    char number[48];
    const long long now = now_().count();
    std::snprintf(number, sizeof number, "%5lld.%03lld | ", now / 1000, now % 1000);
    std::string text = number + hidden(clean(line.step + " | " + line.result)) + " | ";
    text += line.bytes ? std::to_string(*line.bytes) + " bytes | " : "- | ";
    std::snprintf(number, sizeof number, "%.1f MB/s | ", line.speed.value_or(0) / 1e6);
    text += line.speed ? number : "- | ";
    return text + std::to_string(freeMemory_() / 1'000'000) + " MB free\n";
}

bool ProbeLog::write_waiting() {
    if (file_ < 0) file_ = open(path_.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0666);
    if (file_ < 0) return false;
    waiting_.erase(0, write_all(file_, waiting_.data(), waiting_.size()));
    return waiting_.empty();
}

bool ProbeLog::add(const Line& line) {
    constexpr size_t mostWaiting = 64 << 10;
    // The lines stay in their order, so after one that was left out all are, until those before it are written.
    if (leftOut_ > 0 && write_waiting()) {
        waiting_ = written({"log", std::to_string(leftOut_) + " lines were left out, because the disk took none"});
        leftOut_ = 0;
    }
    const std::string text = written(line);
    if (leftOut_ > 0 || waiting_.size() + text.size() > mostWaiting) {
        ++leftOut_;
        return false;
    }
    waiting_ += text;
    return write_waiting() && fsync(file_) == 0;
}

}  // namespace rb

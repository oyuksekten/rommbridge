#pragma once
#include "shared/ui/ps/browser.hpp"
#include <charconv>
#include <string>

namespace rb::host {
// The wire representation is canonical decimal, delimited by single spaces.
// Bounded counts keep both lists together in one atomic message.
inline std::string encode(const tv::LocalLists& lists) {
    std::string out = std::to_string(lists.revision);
    auto add = [&](auto n) { out.push_back(' '); out += std::to_string(n); };
    add(lists.favorites.size());
    for (int id : lists.favorites) add(id);
    add(lists.pending.size());
    for (const auto& item : lists.pending) {
        add(item.ps5 ? 5 : 4);
        add(item.package.game);
        add(item.package.file);
        add(item.package.bytes);
    }
    return out;
}

inline bool decode(std::string_view input, tv::LocalLists& lists) {
    tv::LocalLists next{};
    auto take = [&](auto& n) {
        if (input.empty()) return false;
        const char* end = input.data() + input.size();
        auto result = std::from_chars(input.data(), end, n);
        if (result.ec != std::errc{} || (result.ptr != end && *result.ptr != ' ')) return false;
        input.remove_prefix(size_t(result.ptr - input.data()) + (result.ptr != end));
        return true;
    };
    const auto original = input;
    int count = 0;
    if (!take(next.revision) || next.revision >= INT64_MAX || !take(count) || count < 0 || count > 64) return false;
    for (int i = 0; i < count; ++i) {
        int id = 0;
        if (!take(id) || id <= 0) return false;
        for (int other : next.favorites) if (other == id) return false;
        next.favorites.add(id);
    }
    if (!take(count) || count < 0 || count > 64) return false;
    uint64_t total = 0;
    for (int i = 0; i < count; ++i) {
        int generation = 0;
        tv::Package p{};
        if (!take(generation) || (generation != 4 && generation != 5) ||
            !take(p.game) || p.game <= 0 || !take(p.file) || p.file <= 0 ||
            !take(p.bytes) || !p.bytes || p.bytes > INT64_MAX || p.bytes > UINT64_MAX - total) return false;
        for (const auto& other : next.pending) {
            if (other.package.file == p.file ||
                (other.package.game == p.game && other.ps5 != (generation == 5))) return false;
        }
        total += p.bytes;
        next.pending.add({p, generation == 5});
    }
    if (!input.empty() || original != encode(next)) return false;
    lists = next;
    return true;
}
}

// The server's old and new address, while queue.tsv can still have the old one: account.txt and queue.tsv can't be written together.
// It is written before account.txt, so after a power loss the next start knows whether the queue still has to follow.
#pragma once
#include "rb/files.hpp"
#include "rb/places.hpp"
#include "rb/url.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace rb {

// Both as origin_of gives them.
struct MovedServer {
    std::string from, to;
};

inline std::string moved_server_path() { return std::string(data_folder()) + "/moved-server.txt"; }
inline constexpr std::string_view movedServerStart = "RomMBridge moved server 1\n";

inline bool save_moved_server(Files& files, const MovedServer& moved) {
    return files.write_atomic(moved_server_path(), std::string(movedServerStart) + moved.from + "\n" + moved.to + "\n");
}
// Nothing when there is none, or when it is damaged.
inline std::optional<MovedServer> load_moved_server(Files& files) {
    std::string text(4096, '\0');
    size_t got = 0;
    if (files.read(moved_server_path(), 0, text.data(), text.size(), got) != FileResult::Ok) return {};
    text.resize(got);
    if (!text.starts_with(movedServerStart) || !text.ends_with('\n')) return {};
    const size_t first = movedServerStart.size(), second = text.find('\n', first) + 1;
    if (second == text.size()) return {};
    MovedServer moved{text.substr(first, second - 1 - first), text.substr(second, text.size() - 1 - second)};
    if (moved.from.empty() || origin_of(moved.from) != moved.from || origin_of(moved.to) != moved.to) return {};
    return moved;
}

}  // namespace rb

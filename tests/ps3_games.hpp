// Files as a PS3's games are, for the tests about making room. All names are made up.
#pragma once
#include "psp/games.hpp"

#include <cstdint>
#include <string>

inline const std::string gameId = "UP9999-BLUS00001_00-MADEUPGAME000001";

inline std::string big(uint64_t value, int bytes) {
    std::string text;
    for (int i = bytes; i-- > 0;) text += static_cast<char>(value >> (8 * i) & 255);
    return text;
}
inline std::string entry(uint32_t id, const std::string& value) { return big(id, 4) + big(value.size(), 4) + value; }

// The start of a package, as in PSL1GHT's pkg.py. type 5 is a game, 4 its data. flags: 0x10 is an update.
struct Made3 {
    std::string id = gameId;
    size_t size = 50000;
    uint32_t type = 5, flags = 0x4e;
    std::string more = {};  // other entries
    uint32_t extra = 0;     // so many of them
};
inline std::string a_package(const Made3& made = {}) {
    const std::string about = entry(1, big(3, 4)) + entry(2, big(made.type, 4)) + entry(3, big(made.flags, 4)) + made.more;
    std::string text = std::string("\x7fPKG\x80\0\0\x01", 8) + big(0xc0, 4) + big(3 + made.extra, 4) + big(0x80, 4) + big(1, 4) +
                       big(made.size, 8) + big(0x400, 8) + big(made.size - 0x400 - 0x60, 8) + made.id;
    text.resize(0xc0, '\0');
    text += about;
    text.resize(made.size, 'x');
    return text;
}
inline std::string a_sfo(const std::string& id, const std::string& category = "HG", const std::string& title = "Alpha") {
    return a_pbp({{"CATEGORY", category}, {"TITLE", title}, {"TITLE_ID", id}}).substr(40);
}
inline std::string a_disc(size_t size = 50000, char fill = 'd') {
    std::string iso(size, fill);
    iso.replace(0x8001, 5, "CD001");
    return iso;
}

// Made-up files of a game.
#pragma once
#include "rb/romm.hpp"

#include <string>
#include <utility>

inline const std::string sha1(40, 'a'), md5(32, 'b');

inline rb::RomFile file(std::string name, std::string folder = "", std::string category = "") {
    return {1, std::move(name), std::move(folder), std::move(category), 1000, "2026-01-01", sha1, md5, false};
}
// Made-up content IDs.
inline const std::string contentId = "UP0001-ABCD12345_00-ABCDEFGHIJKLMNOP", otherId = "EP9999-WXYZ00000_01-0123456789ABCDEF";
inline rb::RomFile rap(std::string name) {
    rb::RomFile result = file(std::move(name));
    result.size = 16;
    return result;
}

// What a PSP or PS1 game on the memory stick says of itself: its name, what it is, and its picture. From an EBOOT.PBP, a plain disc image
// or a .cso. All of it reads the drive, so it is for jobs. A file can be damaged in any way, so nothing in it is believed.
#pragma once
#ifdef RB_PSP
#include "rb/files.hpp"

#include <cstddef>
#include <optional>
#include <string>

namespace rb {

struct GameFacts {
    std::string title = {}, category = {}, id = {};  // as in Sfo. Empty when it doesn't say, or is damaged
};
inline constexpr size_t largestPicture = 256 << 10;  // 144 x 80 without any packing is 46 KB

// file: a disc image, or an EBOOT.PBP. Nothing when it can't be read now.
std::optional<GameFacts> facts_of(Files&, const std::string& file);
// Its ICON0.PNG as it is. Empty without one, or when that is damaged or too large. Nothing when the file can't be read now.
std::optional<std::string> picture_of(Files&, const std::string& file);

}  // namespace rb
#endif

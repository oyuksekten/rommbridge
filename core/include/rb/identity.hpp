// Which games are the same, by their names: those on the server and those on the console.
#pragma once
#include "rb/romm.hpp"

#include <string>
#include <string_view>

namespace rb {

struct GameKey {
    std::string id, stem;  // id such as "ABCD12345", empty without one; stem in lower case
    bool operator==(const GameKey&) const = default;
};
// Four capital letters and five digits, such as a disc's id.
bool is_disc_id(std::string_view);
GameKey key_of_name(std::string_view fileOrFolderName);
// From Rom::fsName, else its first file.
GameKey key_of(const Rom&);
// By id when both have one, else by stem.
bool same_game(const GameKey&, const GameKey&);

}  // namespace rb

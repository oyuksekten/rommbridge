// Finds a game of RomM on a PS3 by the game's own id, such as BLUS00001, when no file has the name that a download would give it: a
// package that was installed and deleted, or a disc image with another name. RomM reads the id from the game's file.
//
// The same id isn't always the same game: a hack, a translation, an update and an add-on have that of their game. So what says in its
// name that it is one of these is never found by its id, and neither are two games of RomM that have the same one.
#pragma once
#ifndef RB_PSP
#include "rb/batch.hpp"
#include "rb/files.hpp"
#include "rb/places.hpp"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// Such as BLUS00001, from BLUS-00001 or a whole content id. Empty when it is something else.
std::string plain_title_id(std::string_view);

// For one thread. Remembers the ids of the disc images, so that each one is read once.
class SameIds {
public:
    explicit SameIds(Files& files) : files_(files) {}

    // Call it before find, with all games that are looked for together. From then on the drive is looked at again.
    void begin(const std::vector<Rom>&);
    // Only looks. placed: what place gave for the game.
    std::optional<OtherName> find(const Rom&, const Placement& placed);

    void forget_games() { games_.clear(); }

private:
    using Discs = std::map<std::string, std::string>;  // name -> id, which is empty when it has none
    const Discs& discs_in(const std::string& folder);
    bool is_installed(const std::string& id);

    Files& files_;
    std::map<std::string, std::set<int>> games_;  // console and id -> the games in RomM that have it, as far as they were seen
    std::map<std::string, Discs> discs_;
    std::set<std::string> listed_;  // the folders of discs_ that were listed since begin
};

}  // namespace rb
#endif

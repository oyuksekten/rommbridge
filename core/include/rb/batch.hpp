#pragma once
#include "rb/queue.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace rb {

class Stick;
class SameIds;

// Of a game that is on a PS3, but not as a file with the name that a download would give it.
struct OtherName {
    bool installed = false;  // from a package
    std::string name = {};   // else the name of its disc image
    bool operator==(const OtherName&) const = default;
};

// What becomes of the games chosen together. A game chosen twice counts once. Each one ends in exactly one of start,
// existing, noSpace, unsupported or nameClash, unless it is in queued.
//
// A licence never decides whether a game is there or replaces one, and is left out when it is on the PS3 already.
struct BatchPlan {
    // For Queue::add. One that replaces a game can still end as NeedsAttention there: when a folder has the file's name,
    // or an older file with .old after its name is left.
    std::vector<Item> start;
    std::vector<Rom> existing, noSpace;
    std::vector<std::pair<Rom, std::string>> unsupported;  // with the reason, to show the player
    // Names of the games left out because they are in the queue and neither Ready nor NeedsAttention. For only a licence,
    // also because the whole game from the same server is NeedsAttention there.
    std::vector<std::string> queued;
    std::vector<std::string> nameClash;  // games that would use the file name of another one that is queued or starting
    uint64_t bytes = 0;  // to download, of all in start
    // 0 also when it couldn't be read. Then nothing is in noSpace, and the queue's own check decides for each game.
    uint64_t freeBytes = 0;
    bool spaceKnown = false;  // whether freeBytes was read
    // On a PSP: ids of games of other consoles that are there only with another ending, so a download wouldn't replace them.
    std::set<int> otherEnding;
    // On a PSP: games of other consoles that a download would unpack, by id, when only a zip with their name is in the folder.
    struct Zip {
        std::string path;
        uint64_t bytes = 0;   // 0 when it couldn't be read
        uint64_t served = 0;  // the size of RomM's
    };
    std::map<int, Zip> onlyZip;
    // On a PS3, by their id in RomM: games that were found only by their own id. They are in existing, or with replaceExisting in
    // start, but then as a second one that replaces nothing.
    std::map<int, OtherName> otherNames;
};

// Only looks at the files. existing stays empty with replaceExisting. origin: the server of the games. It tells a queued
// licence, or the game a licence belongs to, from one with the same id on another server; when empty, all are the same.
// keepZips: a zip that is to stay counts as there too when there is one with its name. Without it only its game counts.
// On a PSP a zip needs three times its size to fit: for itself and for the game in it.
// anySize: noSpace stays empty, because the player can make room.
// On a PSP a game counts as there too when `stick` has it anywhere, and a game of another console when its folder has a file
// with the same name and another ending. stick: scanned before; without it only the game's own place counts.
// sameIds: on a PS3, a game counts as there too when this finds it.
BatchPlan plan_batch(const std::vector<Rom>&, const Folders&, Files&, const std::vector<Item>& queued,
                     bool replaceExisting, const std::string& origin = {}, bool keepZips = false,
                     const Stick* stick = nullptr, bool anySize = false, SameIds* sameIds = nullptr);

// What the download still takes on the drive, with the games that are in its zips.
uint64_t bytes_needed(const Item&);
// What the games in its zips are taken to need, besides the zips.
uint64_t unpacked_bytes(const Item&);

// Why nothing of the game can be downloaded: the first reason among those that say the most. placed: what place gave for it.
std::string why_not(const Rom&, const Placement& placed);

}  // namespace rb

#pragma once
#include "rb/queue.hpp"

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace rb {

// What becomes of the games chosen together. A game chosen twice counts once. Each one ends in exactly one of start,
// existing, noSpace, unsupported or nameClash, unless it is left out because it is queued and neither Ready nor
// NeedsAttention.
struct BatchPlan {
    // For Queue::add. One that replaces a game can still end as NeedsAttention there: when a folder has the file's name,
    // or an older file with .old after its name is left.
    std::vector<Item> start;
    std::vector<Rom> existing, noSpace;
    std::vector<std::pair<Rom, std::string>> unsupported;  // with the reason, to show the player
    std::vector<std::string> nameClash;  // games that would use the file name of another one that is queued or starting
    uint64_t bytes = 0;  // of all in start
    // 0 also when it couldn't be read. Then nothing is in noSpace, and the queue's own check decides for each game.
    uint64_t freeBytes = 0;
};

// Only looks at the files. existing stays empty with replaceExisting.
BatchPlan plan_batch(const std::vector<Rom>&, const Folders&, Files&, const std::vector<Item>& queued,
                     bool replaceExisting);

}  // namespace rb

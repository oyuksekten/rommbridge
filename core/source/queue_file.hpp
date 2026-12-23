// What the queue knows about its items, and the text of queue.tsv.
#pragma once
#include "rb/queue.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// The state of the .part file of one file of an item.
struct Part {
    // This many bytes are on the disk for certain. 0 starts again, whatever the .part file holds.
    uint64_t position = 0;
    std::string hash;  // Sha1::save() at that position; empty for a licence
    std::string validator;
    bool checked = false;  // complete and passed its checks
    // While Placing: a file had the final name before, and goes to .old. While Placed: that .old is still to be deleted.
    // Of a licence, only while Placing: the final name is somebody else's file, and this one is being dropped.
    bool hadOld = false;
};
// Placing: from the moment any file gets another name until all have their final ones.
enum class Stage { Fetching, Placing, Placed };

struct Entry {
    Item item;
    std::vector<Part> parts;  // one for each of item.place.files
    Stage stage = Stage::Fetching;
    bool removed = false;  // hidden, until its files are deleted
    bool clash = false;    // has the same file as an earlier item, so the .part file isn't its own

    // Not saved.
    int busy = 0;  // tries in a row that the server refused without sending a byte
    std::optional<uint64_t> movedAt;  // the count of downloads when it was moved behind the others for that
    bool stuck = false;  // removed, but its files couldn't be deleted yet. The next run tries again
};
using Entries = std::vector<std::unique_ptr<Entry>>;

// Whether from_text would accept the item again: it has an id, no negative numbers, and safe and different file names.
bool usable(const Item&);

std::string to_text(const Entries&, bool allPaused);
// SomeLost: damaged records were left out, each with the rest of its item, or it isn't known whether all was paused, and
// then allPaused is true. None: the first line is damaged or of a newer version.
enum class Loaded { All, SomeLost, None };
Loaded from_text(std::string_view text, Entries&, bool& allPaused);

}  // namespace rb

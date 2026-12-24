// What the queue knows about its items, and the text of queue.tsv.
#pragma once
#include "rb/queue.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rb {

// The state of the .part file of one file of an item.
struct Part {
    // This many bytes are on the disk for certain. 0 starts again, whatever the .part file holds.
    uint64_t position = 0;
    // Sha1::save() at that position; empty for a licence. Once the file is checked only on a drive that isn't the app's, until
    // the item is Placed.
    std::string hash = {};
    std::string validator = {};
    bool checked = false;  // complete and passed its checks
    // While Placing: a file had the final name before, and goes to .old. While Placed: that .old is still to be deleted.
    // Of a licence, only while Placing: the final name is somebody else's file, and this one is being dropped.
    bool hadOld = false;
    bool again = false;  // of a zip: it was damaged once and is being downloaded for the second time
    // Only while Placed: a download that finished later has put a file with this name there, in any case of its letters.
    bool replaced = false;
    uint64_t sureAt = 0;  // not saved. Of a checked file on another drive than the app's: see Queue::Work::sure
};
// Placing: from the moment any file gets another name until all have their final ones.
enum class Stage { Fetching, Placing, Placed };

struct Entry {
    Item item;
    std::vector<Part> parts;  // one for each of item.place.files
    // Only of an item with a zip to unpack: the files that get their names in the end, with a part for each. These are the
    // games from its zips, its other files, and a zip that is kept. They are recorded before the first one is made.
    // The part of a zip that has to be deleted stays checked until that is done.
    std::vector<std::pair<RomFile, Place>> games;
    std::vector<Part> gameParts;
    Stage stage = Stage::Fetching;
    bool removed = false;  // hidden, until its files are deleted
    bool clash = false;    // has the same file as an earlier item, so the .part file isn't its own
    bool top = false;      // the player moved it to the top: small ones that are added later stay behind it

    // Not saved.
    int busy = 0;  // tries in a row that the server refused without sending a byte
    std::optional<uint64_t> movedAt;  // the count of downloads when it was moved behind the others for that
    int turns = 0;  // in a row that brought no byte although the server answered something else
    bool behind = false;  // was moved behind the others, and hasn't been tried again since
    // With canLoseDrive. The first two are over once something is recorded, the third once the file is checked.
    bool failedOnce = false;    // the drive failed
    bool cutFailed = false;     // a .part file couldn't be cut
    bool startedOver = false;   // and was started again for that
    std::optional<uint64_t> notBefore;  // the time of the next attempt
    bool stuck = false;  // removed, but its files couldn't be deleted yet. The next run tries again
};
inline bool has_zip(const Item& item) {
    return std::ranges::any_of(item.place.files, [](const auto& file) { return is_unpacked(file.second); });
}
using Entries = std::vector<std::unique_ptr<Entry>>;

// Whether from_text would accept the item again: it has an id, no negative numbers, and safe and different file names.
bool usable(const Item&);

std::string to_text(const Entries&, bool allPaused, const std::vector<Deletion>& = {});
// SomeLost: damaged records were left out, each with the rest of its item, or it isn't known whether all was paused, and
// then allPaused is true. None: the first line is damaged or of a newer version.
enum class Loaded { All, SomeLost, None };
// deletions: with canMakeRoom, those whose path can be a game's.
Loaded from_text(std::string_view text, Entries&, bool& allPaused, std::vector<Deletion>* deletions = nullptr);

}  // namespace rb

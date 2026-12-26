// How long a download takes with all that follows it, and how far it is. Only the PS3's pages use it.
#pragma once
#include "rb/queue.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

// Bytes a second, 0: not measured yet. unpack: of the zip, with the reading back of what came out of it.
struct Speeds {
    uint64_t download = 0, check = 0, unpack = 0;
    bool operator==(const Speeds&) const = default;
};
// For speeds.txt. Any other text than speeds_text gives means that nothing is measured.
std::string speeds_text(const Speeds&);
Speeds read_speeds(std::string_view text);

struct JobSeconds {
    uint64_t download, check, unpack;
    uint64_t all() const { return download + check + unpack; }
};
// Nothing until all speeds are known that the game needs, and all sizes. Nor from 100 hours on: then a speed can't be right.
// Every file is read back after its download.
std::optional<JobSeconds> expected(const Placement&, const Speeds&);

// The item's download, check and unpacking as one.
class WholeJob {
public:
    // Weighted by time, or by bytes without speeds. Never less than before for the same item, and 100 only when it is Ready.
    int percent(const Item&, const Speeds&);
    // The seconds until it is Ready. speedNow: of the step it is in, 0 when it isn't known. While Unpacking it is that of
    // unpackWork.
    std::optional<uint64_t> left(const Item&, const Speeds&, uint64_t speedNow) const;
    // Forgets the items that aren't in this list any more or are Ready: with the same id they begin again.
    void keep_only(const std::vector<Item>&);

private:
    std::map<std::string, int> shown_;
};

// Measures the speeds. Only a step that was finished and took long enough counts: a file's download or check, or the unpacking.
class StepTimer {
public:
    // Call it about once a second. True when a step has just ended that changed the speeds.
    bool look(const std::vector<Item>&, uint64_t second, Speeds&);

private:
    std::string id_;  // empty: no step
    State state_ = State::Waiting;
    int file_ = -1;
    uint64_t begun_ = 0, seen_ = 0;    // seconds
    uint64_t first_ = 0, last_ = 0;    // bytes
    double share_ = 1;                 // of the zip in one byte of unpackWork
};

}  // namespace rb

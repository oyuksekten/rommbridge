#include "rb/batch.hpp"

#include "text.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <set>

namespace rb {
namespace {

constexpr uint64_t most = std::numeric_limits<uint64_t>::max();

uint64_t sum(uint64_t a, uint64_t b) { return a > most - b ? most : a + b; }
uint64_t less(uint64_t a, uint64_t b) { return a > b ? a - b : 0; }
std::string target(const Place& place) { return place.folder + "/" + place.name; }

// Why nothing of the game can be downloaded: the first reason among those that say the most.
std::string why_not(const Rom& rom, const Placement& placed) {
    std::string why;
    if (!supported(rom.platformSlug, why)) return why;
    if (placed.refused.empty()) return "This game has no files";
    return std::ranges::min_element(placed.refused, {}, [](const auto& refusal) {
               if (refusal.second == extraFile) return 2;
               return refusal.second == badType || lower(refusal.first.name).ends_with(".rap") ? 1 : 0;
           })->second;
}

constexpr char licenceThere[] = "Its licence is already on this PS3";

}  // namespace

BatchPlan plan_batch(const std::vector<Rom>& roms, const Folders& folders, Files& files, const std::vector<Item>& queued,
                     bool replaceExisting, const std::string& origin) {
    BatchPlan plan;
    const bool spaceKnown = files.free_bytes("/dev_hdd0", plan.freeBytes) == FileResult::Ok;
    if (!spaceKnown) plan.freeBytes = 0;
    uint64_t space = plan.freeBytes, needed = spareBytes;

    // An item's key is its id, with elsewhere after it for only a licence from another server.
    const std::string elsewhere = "@";
    const auto from_here = [&](const Item& item) {
        return origin.empty() || item.origin.empty() || item.origin == origin;
    };
    const auto key = [&](const Item& item) {
        return item.id + (is_licence_only(item) && !from_here(item) ? elsewhere : "");
    };
    std::set<std::string> unfinished;                    // keys of queued items that can't be chosen again
    std::set<std::string> gamesHere;                     // ids of whole games from this server that aren't Ready
    std::map<std::string, uint64_t> parts;               // id of a failed item -> bytes that Queue::add frees with its part
    using Owners = std::map<std::string, std::set<std::string>>;  // target -> keys of the items that have it
    // failedLicences: of downloads of only a licence that are NeedsAttention. Queue::add replaces them with a whole game.
    Owners taken, failedLicences;
    const auto take = [&](const Item& item) {
        Owners& owners = is_licence_only(item) && item.state == State::NeedsAttention ? failedLicences : taken;
        for (const auto& [file, place] : item.place.files) owners[target(place)].insert(key(item));
    };
    for (const Item& item : queued) {
        if (item.state == State::Ready) continue;
        take(item);
        if (!is_licence_only(item) && from_here(item)) gamesHere.insert(item.id);
        if (item.state == State::NeedsAttention) {
            parts[item.id] = item.done;
            continue;
        }
        unfinished.insert(key(item));
        needed = sum(needed, less(item.total, item.done));
    }

    std::set<int> seen;
    // target -> whether something may be there, or for a licence, whether a file certainly is
    std::map<std::string, bool> looked;
    const auto there = [&](const auto& file) {
        const auto [entry, added] = looked.try_emplace(target(file.second));
        uint64_t size = 0;
        if (added)
            entry->second = is_licence(file.second) ? files.size(entry->first, size) == FileResult::Ok
                                                    : files.exists(entry->first);
        return entry->second;
    };
    for (const Rom& rom : roms) {
        if (!seen.insert(rom.id).second) continue;
        Item item;
        item.rom = rom;
        item.place = place(rom, folders);
        const bool onlyLicence = only_licences(item.place);
        item.id = item_id(rom.id, onlyLicence);
        // The items that stop this one, or that Queue::add replaces with it when they are NeedsAttention.
        const std::string whole = item_id(rom.id, false), licence = item_id(rom.id, true);
        const std::set<std::string> own = {licence, onlyLicence ? licence + elsewhere : whole};
        if (std::ranges::any_of(own, [&](const std::string& one) { return unfinished.contains(one); }) ||
            (onlyLicence && gamesHere.contains(whole))) {
            plan.queued.push_back(rom.name);
            continue;
        }
        if (item.place.files.empty()) {
            plan.unsupported.emplace_back(rom, why_not(rom, item.place));
            continue;
        }
        item.replace = std::ranges::any_of(item.place.files, [&](const auto& file) {
            return !is_licence(file.second) && there(file);
        });
        if (item.replace && !replaceExisting) {
            plan.existing.push_back(rom);
            continue;
        }
        std::erase_if(item.place.files, [&](const auto& file) { return is_licence(file.second) && there(file); });
        if (item.place.files.empty()) {
            plan.unsupported.emplace_back(rom, licenceThere);
            continue;
        }
        // Its own failed item is replaced by Queue::add, so that one's names are free for it.
        const auto others_have = [&](const Owners& owners, const Place& place) {
            const auto found = owners.find(target(place));
            return found != owners.end() && !std::ranges::includes(own, found->second);
        };
        if (std::ranges::any_of(item.place.files, [&](const auto& file) {
                return others_have(taken, file.second) || (onlyLicence && others_have(failedLicences, file.second));
            })) {
            plan.nameClash.push_back(rom.name);
            continue;
        }
        for (const auto& [file, to] : item.place.files) item.total = sum(item.total, file.size);
        const auto part = parts.find(item.id);
        const uint64_t withPart = part == parts.end() ? space : sum(space, part->second);
        if (spaceKnown && item.total > less(withPart, needed)) {
            plan.noSpace.push_back(rom);
            continue;
        }
        space = withPart;
        needed = sum(needed, item.total);
        take(item);
        plan.bytes = sum(plan.bytes, item.total);
        plan.start.push_back(std::move(item));
    }
    return plan;
}

}  // namespace rb

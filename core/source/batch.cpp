#include "rb/batch.hpp"

#include "place_names.hpp"
#ifdef RB_PSP
#include "rb/identity.hpp"
#include "rb/room.hpp"
#else
#include "same_ids.hpp"
#endif

#include <algorithm>
#include <limits>
#include <map>
#include <optional>
#include <set>

namespace rb {
namespace {

constexpr uint64_t most = std::numeric_limits<uint64_t>::max();

uint64_t sum(uint64_t a, uint64_t b) { return a > most - b ? most : a + b; }
uint64_t less(uint64_t a, uint64_t b) { return a > b ? a - b : 0; }
std::string target(const Place& place) { return place.folder + "/" + place.name; }

constexpr char licenceThere[] = "Its licence is already on this " RB_DEVICE;

#ifdef RB_PSP
// The games of other consoles in one folder, by their names without ending.
class RetroFolder {
public:
    RetroFolder(Files& files, const std::string& folder) : files_(files), folder_(folder) {
        std::vector<std::string> names;
        read_ = files_.list(folder, names) != FileResult::Failed;
        for (const std::string& name : names) {
            const std::string stem = key_of_name(name).stem;
            // Without a game's ending it is a save, a picture or a folder.
            if (stem != lower(name)) games_.emplace(stem, name);
        }
    }
    // False when the folder couldn't be read.
    bool read() const { return read_; }
    bool has(const Place& place, bool keepZips) const {
        const auto [first, last] = games_.equal_range(key_of_name(place.name).stem);
        return std::any_of(first, last, [&](const auto& game) {
            const std::string& name = game.second;
            return (keepZips || !is_unpacked(place) || !same_text(ending_of(name), "zip")) && !is_folder(folder_ + "/" + name);
        });
    }
    // One with something in it.
    std::optional<BatchPlan::Zip> zip_of(const Place& place) const {
        const auto [first, last] = games_.equal_range(key_of_name(place.name).stem);
        for (auto game = first; game != last; ++game) {
            BatchPlan::Zip zip{folder_ + "/" + game->second};
            if (!same_text(ending_of(game->second), "zip")) continue;
            const FileResult found = files_.size(zip.path, zip.bytes);
            if (found == FileResult::Ok ? zip.bytes > 0 : found == FileResult::Failed && !lists(zip.path)) return zip;
        }
        return std::nullopt;
    }

private:
    bool lists(const std::string& path) const {
        std::vector<std::string> names;
        return files_.list(path, names) == FileResult::Ok;
    }
    bool is_folder(const std::string& path) const {
        uint64_t size = 0;
        return files_.size(path, size) == FileResult::Failed && lists(path);
    }

    Files& files_;
    std::string folder_;
    bool read_ = false;
    std::multimap<std::string, std::string> games_;  // by stem: the names
};
#endif

}  // namespace

uint64_t unpacked_bytes(const Item& item) {
    uint64_t bytes = 0;
    for (const auto& [file, place] : item.place.files)
        if (is_unpacked(place)) bytes = sum(bytes, file.size * unpackedZips);
    return bytes;
}

uint64_t bytes_needed(const Item& item) { return sum(less(item.total, sum(item.done, item.oldBytes)), unpacked_bytes(item)); }

std::string why_not(const Rom& rom, const Placement& placed) {
    std::string why;
    if (!supported(rom.platformSlug, why)) return why;
    if (placed.refused.empty()) return "This game has no files";
    return std::ranges::min_element(placed.refused, {}, [](const auto& refusal) {
               if (refusal.second == extraFile) return 2;
               return refusal.second == badType || lower(refusal.first.name).ends_with(".rap") ? 1 : 0;
           })->second;
}

BatchPlan plan_batch(const std::vector<Rom>& roms, const Folders& folders, Files& files, const std::vector<Item>& queued,
                     bool replaceExisting, const std::string& origin, bool keepZips, [[maybe_unused]] const Stick* stick,
                     bool anySize, [[maybe_unused]] SameIds* sameIds) {
    BatchPlan plan;
#ifndef RB_PSP
    if (sameIds) sameIds->begin(roms);
#endif
    const std::string drive = folders.drive.empty() ? games_drive() : folders.drive;
    const bool spaceKnown = plan.spaceKnown = files.free_bytes(drive, plan.freeBytes) == FileResult::Ok;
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
    // Folder and name without ending -> the files there and the keys of the items that have them. A zip's game can be in
    // another folder than the zip.
    using Owners = std::map<std::string, std::vector<std::pair<Place, std::string>>>;
    const auto stems = [](const Place& place) {
        const std::string stem = "/" + place.name.substr(0, place.name.rfind('.'));
        std::set<std::string> all = {name_key(place.folder + stem)};
        if (is_unpacked(place)) all.insert(name_key(place.gameFolder + stem));
        return all;
    };
    // failedLicences: of downloads of only a licence that are NeedsAttention. Queue::add replaces them with a whole game.
    Owners taken, failedLicences;
    const auto take = [&](const Item& item) {
        Owners& owners = is_licence_only(item) && item.state == State::NeedsAttention ? failedLicences : taken;
        for (const auto& [file, place] : item.place.files)
            for (const std::string& stem : stems(place)) owners[stem].emplace_back(place, key(item));
    };
    for (const Item& item : queued) {
        if (item.state == State::Ready) continue;
        take(item);
        if (!is_licence_only(item) && from_here(item)) gamesHere.insert(item.id);
        if (item.state == State::NeedsAttention) {
            parts[item.id] = sum(item.done, item.oldBytes);
            continue;
        }
        unfinished.insert(key(item));
        needed = sum(needed, bytes_needed(item));
    }

    std::set<int> seen;
    // target -> whether something may be there, or for a licence, whether a file certainly is
    std::map<std::string, bool> looked;
    const auto path_there = [&](const auto& file, const std::string& path) {
        const auto [entry, added] = looked.try_emplace(path);
        uint64_t size = 0;
        if (added)
            entry->second = is_licence(file.second) ? files.size(entry->first, size) == FileResult::Ok
                                                    : files.exists(entry->first);
        return entry->second;
    };
    // Folder of unpacked games -> the paths in it, with small endings. None when it can't be listed.
    std::map<std::string, std::optional<std::set<std::string>>> listed;
    const auto games_in = [&](const std::string& folder) -> const std::optional<std::set<std::string>>& {
        const auto [entry, added] = listed.try_emplace(folder);
        std::vector<std::string> names;
        if (added && files.list(folder, names) != FileResult::Failed) {
            entry->second.emplace();
            for (const std::string& name : names) entry->second->insert(name_key(folder + "/" + with_small_ending(name)));
        }
        return entry->second;
    };
    const auto there = [&](const Rom& rom, const auto& file) {
        const auto& [made, place] = file;
        if (!is_unpacked(place)) return path_there(file, target(place));
        const auto& games = games_in(place.gameFolder);
        return std::ranges::any_of(game_paths(rom.platformSlug, place),
                                   [&](const std::string& path) { return games ? games->contains(name_key(path)) : path_there(file, path); }) ||
               (keepZips && path_there(file, target(place)));
    };
#ifdef RB_PSP
    std::map<std::string, RetroFolder> retro;
    // What `there` says, but a game counts also elsewhere or with another ending, and of a retro game's names only files do.
    const auto on_this_psp = [&](const Rom& rom, const Placement& placed) {
        const bool isRetro = !zip_endings(rom.platformSlug).empty();
        return (!isRetro && stick && stick->find(rom)) || std::ranges::any_of(placed.files, [&](const auto& file) {
            const std::string& folder = file.second.folder;
            if (!isRetro) return there(rom, file);
            const RetroFolder& games = retro.try_emplace(name_key(folder), files, folder).first->second;
            return games.read() ? games.has(file.second, keepZips) : there(rom, file);
        });
    };
    const auto only_zip = [&](const Placement& placed) -> std::optional<BatchPlan::Zip> {
        for (const auto& [file, to] : placed.files) {
            const auto games = retro.find(name_key(to.folder));
            if (!is_unpacked(to) || games == retro.end()) continue;
            if (std::optional<BatchPlan::Zip> zip = games->second.zip_of(to)) {
                zip->served = file.size;
                return zip;
            }
        }
        return std::nullopt;
    };
#endif
    for (const Rom& rom : roms) {
        if (!seen.insert(rom.id).second) continue;
        Item item;
        bool hasOtherName = false;  // so a download would be a second one and replace nothing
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
#ifdef RB_PSP
        item.replace = on_this_psp(rom, item.place);
        if (!item.replace)
            if (const auto zip = only_zip(item.place)) plan.onlyZip.emplace(rom.id, *zip);
        if (item.replace && !zip_endings(rom.platformSlug).empty() &&
            std::ranges::none_of(item.place.files, [&](const auto& file) { return there(rom, file); }))
            plan.otherEnding.insert(rom.id);
#else
        item.replace = std::ranges::any_of(item.place.files, [&](const auto& file) {
            return !is_licence(file.second) && there(rom, file);
        });
        if (!item.replace && sameIds)
            if (std::optional<OtherName> found = sameIds->find(rom, item.place)) {
                hasOtherName = true;
                plan.otherNames.emplace(rom.id, std::move(*found));
            }
#endif
        if ((item.replace || hasOtherName) && !replaceExisting) {
            plan.existing.push_back(rom);
            continue;
        }
        std::erase_if(item.place.files, [&](const auto& file) { return is_licence(file.second) && there(rom, file); });
        if (item.place.files.empty()) {
            plan.unsupported.emplace_back(rom, licenceThere);
            continue;
        }
        // Its own failed item is replaced by Queue::add, so that one's names are free for it.
        const auto others_have = [&](const Owners& owners, const Place& place) {
            return std::ranges::any_of(stems(place), [&](const std::string& stem) {
                const auto found = owners.find(stem);
                return found != owners.end() && std::ranges::any_of(found->second, [&](const auto& other) {
                           return same_file(place, other.first) && !own.contains(other.second);
                       });
            });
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
        const uint64_t itsSpace = sum(item.total, unpacked_bytes(item));
        if (spaceKnown && !anySize && itsSpace > less(withPart, needed)) {
            plan.noSpace.push_back(rom);
            continue;
        }
        space = withPart;
        needed = sum(needed, itsSpace);
        take(item);
        plan.bytes = sum(plan.bytes, item.total);
        plan.start.push_back(std::move(item));
    }
    return plan;
}

}  // namespace rb

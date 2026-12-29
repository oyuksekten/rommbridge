#include "saved_lists.hpp"

#include "about.hpp"
#include "packing.hpp"
#include "rb/console.hpp"
#include "rb/sha1.hpp"

#include <algorithm>
#include <charconv>
#include <mutex>
#include <set>
#include <utility>

namespace rb {
namespace {

constexpr uint8_t formatVersion = 1;
constexpr uint32_t sinceName = 0;  // the record with `since`. No game has this id
constexpr char beforeUnread = '@';  // behind `since`, before the number of each part that couldn't be read then
constexpr std::string_view unknown = "-";  // takes the place of a `since` that no longer counts
constexpr const char icons[] = "icons";
#ifdef RB_PSP
constexpr const char abouts[] = "about";
#endif
constexpr uint32_t iconVersion = 1;
constexpr size_t mostPlatforms = 10000;
constexpr std::string_view orders = ".order", platforms = "consoles", sets = "collections";
// What write_atomic can leave behind after a power loss.
bool is_ours(std::string_view name) { return name.find(orders) != name.npos || name.starts_with(platforms) || name.starts_with(sets); }

// All that the server gave. RomFile::leftOut is the player's, and discId is only read before a download.
std::string packed(const Rom& rom) {
    Writer to;
    to.number(static_cast<uint32_t>(rom.id), 4);
    for (const std::string* text : {&rom.name, &rom.platformSlug, &rom.cover, &rom.console, &rom.fsName, &rom.consoleFolder, &rom.updatedAt}) to.text(*text);
    to.number(rom.files.size(), 4);
    for (const RomFile& file : rom.files) {
        to.number(static_cast<uint32_t>(file.id), 4);
        to.number(file.size, 8);
        to.number(file.missing, 1);
        for (const std::string* text : {&file.name, &file.folder, &file.category, &file.updatedAt, &file.sha1, &file.md5}) to.text(*text);
    }
    return std::move(to.data);
}
std::optional<Rom> unpacked(std::string_view data) {
    Reader from(data);
    Rom rom{};
    rom.id = from.whole();
    for (std::string* text : {&rom.name, &rom.platformSlug, &rom.cover, &rom.console, &rom.fsName, &rom.consoleFolder, &rom.updatedAt}) *text = from.text();
    const uint64_t files = from.number(4);
    if (files > from.left()) return {};
    rom.files.reserve(files);
    for (uint64_t i = 0; i < files && from.good(); ++i) {
        RomFile& file = rom.files.emplace_back();
        file.id = from.whole();
        file.size = from.number(8);
        file.missing = from.number(1) != 0;
        for (std::string* text : {&file.name, &file.folder, &file.category, &file.updatedAt, &file.sha1, &file.md5}) *text = from.text();
    }
    if (!from.done()) return {};
    return rom;
}

Parts::Key key_for(uint32_t name, std::string_view content) { return {name, std::max<uint32_t>(sum_of(content), 1)}; }
Parts::Key icon_key(const std::string& name) {
    Sha1 hash;
    hash.add(name.data(), name.size());
    const auto bytes = hash.done();
    return {static_cast<uint32_t>(bytes[0] | bytes[1] << 8 | bytes[2] << 16) | static_cast<uint32_t>(bytes[3]) << 24, iconVersion};
}

}  // namespace

SavedLists::SavedLists(Files& files, std::string folder, std::function<uint64_t()> seconds, uint32_t longest)
    : files_(files), folder_(folder), longest_(longest),
      parts_(files, std::move(folder), std::move(seconds),
             {.magic = "RBGM", .ending = ".games", .version = formatVersion, .partBytes = partBytes, .mostRecords = 4000, .longest = longestRecord,
              .readBytes = 64 << 10, .movesLast = true, .mends = true, .others = is_ours}) {}

// ---- The files that are written whole: "RBL", the kind, the version, the content, and the sum of all that.

std::optional<std::string> SavedLists::read_whole(const std::string& path, char kind) {
    constexpr size_t before = 5, behind = 4;
    uint64_t size = 0;
    size_t got = 0;
    if (parts_.away() || files_.size(path, size) != FileResult::Ok || size < before + behind || size > (Romm::mostIds + 1000) * 4) return {};
    std::string data(static_cast<size_t>(size), '\0');
    if (files_.read(path, 0, data.data(), data.size(), got) != FileResult::Ok || got != data.size()) return {};
    const std::string_view all(data);
    const uint64_t sum = Reader(all.substr(all.size() - behind)).number(behind);
    if (!all.starts_with("RBL") || data[3] != kind || data[4] != formatVersion || sum != sum_of(all.substr(0, all.size() - behind))) return {};
    data.resize(data.size() - behind);
    data.erase(0, before);
    return data;
}

SavedLists::Result SavedLists::write_whole(const std::string& path, char kind, std::string content) {
    if (parts_.away()) return Result::Failed;
    content.insert(0, {'R', 'B', 'L', kind, static_cast<char>(formatVersion)});
    Writer sum;
    sum.number(sum_of(content), 4);
    content += sum.data;

    uint64_t before = 0, free = 0;
    const FileResult result = files_.size(path, before);
    if (result == FileResult::Failed) return Result::Failed;
    if (result == FileResult::Ok && before == content.size()) {
        std::string part(std::min<size_t>(content.size(), 16 << 10), '\0');
        size_t at = 0, got = 0;
        while (at < content.size() && files_.read(path, at, part.data(), part.size(), got) == FileResult::Ok && got > 0 &&
               std::string_view(content).substr(at, got) == std::string_view(part).substr(0, got))
            at += got;
        if (at == content.size()) return Result::Ok;
    }
    if (files_.free_bytes(folder_, free) != FileResult::Ok) return Result::Failed;
    if (free < spareBytes + content.size()) return Result::NoRoom;
    if (!files_.write_atomic(path, content)) return Result::Failed;
    parts_.other_changed(before, content.size());
    return Result::Ok;
}

// ---- Consoles

bool SavedLists::consoles(const std::string& origin, std::vector<Platform>& found) {
    found.clear();
    const std::lock_guard<Lock> guard(lock_);
    const auto data = read_whole(parts_.server_folder(origin) + "/" + std::string(platforms), 'C');
    if (!data) return false;
    Reader from(*data);
    const uint64_t count = from.number(4);
    if (count > mostPlatforms) return false;
    std::vector<Platform> read;
    for (uint64_t i = 0; i < count && from.good(); ++i) {
        Platform& one = read.emplace_back();
        one.id = from.whole();
        one.romCount = from.whole();
        for (std::string* text : {&one.slug, &one.name, &one.folder}) *text = from.text();
    }
    if (!from.done()) return false;
    found = std::move(read);
    return true;
}

SavedLists::Result SavedLists::save_consoles(const std::string& origin, const std::vector<Platform>& consoles) {
    if (consoles.size() > mostPlatforms) return Result::TooLong;
    Writer to;
    to.number(consoles.size(), 4);
    for (const Platform& one : consoles) {
        to.number(static_cast<uint32_t>(one.id), 4);
        to.number(static_cast<uint32_t>(one.romCount), 4);
        for (const std::string* text : {&one.slug, &one.name, &one.folder}) to.text(*text);
    }
    const std::lock_guard<Lock> guard(lock_);
    return write_whole(parts_.server_folder(origin) + "/" + std::string(platforms), 'C', std::move(to.data));
}

// ---- Orders

std::string SavedLists::order_path(const std::string& origin, const ListOf& list, Sort sort) const {
    const char* name = "name-up";
    switch (sort) {
        case Sort::NameUp: break;
        case Sort::NameDown: name = "name-down"; break;
        case Sort::Added: name = "added"; break;
        case Sort::Largest: name = "largest"; break;
        case Sort::Released: name = "released"; break;
        case Sort::Rated: name = "rated"; break;
    }
    return parts_.server_folder(origin) + "/" + list.name + "-" + name + std::string(orders);
}

bool SavedLists::order(const std::string& origin, const ListOf& list, Sort sort, RomOrder& found) {
    found = {};
    const std::lock_guard<Lock> guard(lock_);
    const auto data = read_whole(order_path(origin, list, sort), 'O');
    if (!data) return false;
    Reader from(*data);
    RomOrder read;
    const uint64_t letters = from.number(1);
    for (uint64_t i = 0; i < letters; ++i) {
        const char name = static_cast<char>(from.number(1));
        read.letters.push_back({name, from.whole()});
    }
    const uint64_t count = from.number(4);
    if (!from.good() || count > from.left() / 4) return false;
    read.ids.reserve(count);
    for (uint64_t i = 0; i < count; ++i) read.ids.push_back(from.whole());
#ifdef RB_PSP
    if (list.made && from.text() != *list.made) return false;
#endif
    if (!from.done()) return false;
    found = std::move(read);
    return true;
}

SavedLists::Result SavedLists::save_order(const std::string& origin, const ListOf& list, Sort sort, const RomOrder& order) {
    if (order.ids.size() > Romm::mostIds || order.letters.size() > 255) return Result::TooLong;
    Writer to;
    to.data.reserve(order.ids.size() * 4 + order.letters.size() * 5 + 16);
    to.number(order.letters.size(), 1);
    for (const Letter& letter : order.letters) {
        to.number(static_cast<uint8_t>(letter.name), 1);
        to.number(static_cast<uint32_t>(letter.first), 4);
    }
    to.number(order.ids.size(), 4);
    for (const int id : order.ids) to.number(static_cast<uint32_t>(id), 4);
#ifdef RB_PSP
    if (list.made) to.text(*list.made);
#endif
    const std::lock_guard<Lock> guard(lock_);
    return write_whole(order_path(origin, list, sort), 'O', std::move(to.data));
}

bool SavedLists::has_all_orders(const std::string& origin, const ListOf& list) {
    const std::lock_guard<Lock> guard(lock_);
    return std::ranges::all_of(allSorts, [&](Sort sort) {
        uint64_t size = 0;
        return !parts_.away() && files_.size(order_path(origin, list, sort), size) == FileResult::Ok;
    });
}

// ---- Games

bool SavedLists::read_on(const std::string& origin, const ListOf& list) {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.read_on(origin, list.name);
}
bool SavedLists::known(const std::string& origin, const ListOf& list) {
    const std::lock_guard<Lock> guard(lock_);
    const Parts::Known known = parts_.look(origin, list.name, {sinceName, 1});
    return known == Parts::Known::Here || known == Parts::Known::Missing;
}
size_t SavedLists::count(const std::string& origin, const ListOf& list) {
    const std::lock_guard<Lock> guard(lock_);
    const std::string& shelf = list.name;
    return parts_.saved(origin, shelf) - (parts_.version_of(origin, shelf, sinceName) != Parts::damaged ? 1 : 0);
}
bool SavedLists::holds(const std::string& origin, const ListOf& list, int game) {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.version_of(origin, list.name, static_cast<uint32_t>(game)) != Parts::damaged;
}

std::string SavedLists::since(const std::string& origin, const ListOf& list) {
    const std::lock_guard<Lock> guard(lock_);
    const std::string& shelf = list.name;
    if (!gaps_are_known(origin, shelf)) return {};
    const auto found = parts_.read_all(origin, shelf, {sinceName});
    const std::string since = found[0] ? found[0]->substr(0, found[0]->find(beforeUnread)) : "";
    return since != unknown ? since : "";
}
// Whether what is hidden doesn't matter for `since`. A part that can't be read doesn't once `since` was forgotten because of it: from
// then on all games were read again, and what was in that part is saved in a later one.
bool SavedLists::gaps_are_known(const std::string& origin, const std::string& shelf) {
    if (parts_.has_gaps(origin, shelf)) return false;
    const std::string unread = unread_parts(origin, shelf);
    if (unread.empty()) return true;
    const auto found = parts_.read_all(origin, shelf, {sinceName});
    const size_t at = found[0] ? found[0]->find(beforeUnread) : std::string::npos;
    return at != std::string::npos && found[0]->substr(at) == unread;
}
// As it is behind `since` in its record. Empty when all can be read.
std::string SavedLists::unread_parts(const std::string& origin, const std::string& shelf) {
    std::string text;
    for (const uint32_t part : parts_.unread(origin, shelf)) text += beforeUnread + std::to_string(part);
    return text;
}

std::vector<std::optional<Rom>> SavedLists::games(const std::string& origin, const ListOf& list, const std::vector<int>& ids) {
    const std::vector<uint32_t> names(ids.begin(), ids.end());
    std::vector<std::optional<Rom>> roms(ids.size());
    const std::string& shelf = list.name;
    const std::lock_guard<Lock> guard(lock_);
    const auto records = parts_.read_all(origin, shelf, names);
    for (size_t i = 0; i < ids.size(); ++i) {
        if (!records[i]) continue;
        roms[i] = unpacked(*records[i]);
        if (roms[i] && roms[i]->id == ids[i]) continue;
        roms[i].reset();
        parts_.spoiled(origin, shelf, {names[i], parts_.version_of(origin, shelf, names[i])});
    }
    return roms;
}

SavedLists::Result SavedLists::save_games(const std::string& origin, const ListOf& list, const std::vector<Rom>& roms, const std::string& since,
                                          const std::vector<int>& unread) {
    std::vector<Parts::Record> records;
    records.reserve(roms.size() + unread.size() + 1);
    for (const int id : unread) records.push_back({key_for(static_cast<uint32_t>(id), ""), ""});
    for (const Rom& rom : roms) {
        std::string data = packed(rom);
        const Parts::Key key = key_for(static_cast<uint32_t>(rom.id), data);
        if (data.size() > longest_) data.clear();  // an older one of it must not stay
        records.push_back({key, std::move(data)});
    }
    const std::string& shelf = list.name;
    const std::lock_guard<Lock> guard(lock_);
    // The last, so that it is never there without the games. With gaps it can't be true: another program has damaged the files since
    // the changes were first asked for.
    if (!since.empty() && gaps_are_known(origin, shelf)) {
        std::string text = since + unread_parts(origin, shelf);
        const Parts::Key key = key_for(sinceName, text);
        records.push_back({key, std::move(text)});
    }
    return records.empty() ? Result::Ok : parts_.save_all(origin, shelf, records, 0);
}

SavedLists::Result SavedLists::mend(const std::string& origin, const ListOf& list) {
    const std::string& shelf = list.name;
    const std::lock_guard<Lock> guard(lock_);
    const bool broken = parts_.is_broken(origin, shelf);
    if (!gaps_are_known(origin, shelf)) {
        const std::string none = std::string(unknown) + unread_parts(origin, shelf);
        if (const Result result = parts_.save_all(origin, shelf, {{key_for(sinceName, none), none}}, 0); result != Result::Ok) return result;
    }
    return !broken || parts_.mend(origin, shelf) ? Result::Ok : Result::Failed;
}

void SavedLists::keep_only(const std::string& origin, const ListOf& list, const std::vector<int>& ids) {
    std::vector<int> sorted = ids;
    std::ranges::sort(sorted);
    const std::lock_guard<Lock> guard(lock_);
    parts_.keep_only(origin, list.name, [&](uint32_t record) {
        return record == sinceName || std::ranges::binary_search(sorted, static_cast<int>(record));
    });
}

// ---- Icons

bool SavedLists::icon(const std::string& origin, const std::string& name, std::string& png) {
    const std::lock_guard<Lock> guard(lock_);
    while (parts_.read_on(origin, icons)) {}
    const Parts::Read result = parts_.read(origin, icons, icon_key(name), png);
    return result != Parts::Read::Failed;
}
SavedLists::Result SavedLists::save_icon(const std::string& origin, const std::string& name, const std::string& png) {
    const std::lock_guard<Lock> guard(lock_);
    while (parts_.read_on(origin, icons)) {}
    return parts_.save(origin, icons, icon_key(name), png, 0);
}

#ifdef RB_PSP
bool SavedLists::about(const std::string& origin, const Rom& game, RomAbout& about) {
    const std::lock_guard<Lock> guard(lock_);
    while (parts_.read_on(origin, abouts)) {}
    const auto name = static_cast<uint32_t>(game.id);
    const uint32_t version = parts_.version_of(origin, abouts, name);
    std::string data;
    if (version == Parts::damaged || parts_.read(origin, abouts, {name, version}, data) != Parts::Read::Ok) return false;
    std::optional<RomAbout> found = unpack_about(game, data);
    if (!found) return false;
    about = std::move(*found);
    return true;
}
SavedLists::Result SavedLists::save_about(const std::string& origin, const Rom& game, const RomAbout& about) {
    const std::string data = pack_about(game, about);
    const std::lock_guard<Lock> guard(lock_);
    while (parts_.read_on(origin, abouts)) {}
    const auto name = static_cast<uint32_t>(game.id);
    if (!about.any() && parts_.version_of(origin, abouts, name) == Parts::damaged) return parts_.away() ? Result::Failed : Result::Ok;
    return parts_.save(origin, abouts, key_for(name, data), data, 0);
}

// ---- Collections

bool SavedLists::collections(const std::string& origin, std::vector<Collection>& found) {
    found.clear();
    const std::lock_guard<Lock> guard(lock_);
    const auto data = read_whole(parts_.server_folder(origin) + "/" + std::string(sets), 'S');
    if (!data) return false;
    Reader from(*data);
    const uint64_t count = from.number(4);
    if (count > mostCollections) return false;
    std::vector<Collection> read;
    for (uint64_t i = 0; i < count && from.good(); ++i) {
        Collection& one = read.emplace_back();
        one.id.id = from.whole();
        one.games = from.whole();
        const uint64_t marks = from.number(1);
        one.id.smart = marks & 1;
        one.favourites = marks & 2;
        one.name = from.text();
        one.made = from.text();
    }
    if (!from.done()) return false;
    found = std::move(read);
    return true;
}
SavedLists::Result SavedLists::save_collections(const std::string& origin, const std::vector<Collection>& collections) {
    if (collections.size() > mostCollections) return Result::TooLong;
    Writer to;
    to.number(collections.size(), 4);
    for (const Collection& one : collections) {
        to.number(static_cast<uint32_t>(one.id.id), 4);
        to.number(static_cast<uint32_t>(one.games), 4);
        to.number((one.id.smart ? 1 : 0) + (one.favourites ? 2 : 0), 1);
        to.text(one.name);
        to.text(one.made);
    }
    const std::lock_guard<Lock> guard(lock_);
    return write_whole(parts_.server_folder(origin) + "/" + std::string(sets), 'S', std::move(to.data));
}
bool SavedLists::remove_collection(const std::string& origin, CollectionId id) {
    const ListOf list(id, "");
    const std::lock_guard<Lock> guard(lock_);
    if (parts_.away()) return false;
    bool all = true;
    for (const Sort sort : allSorts) {
        const std::string path = order_path(origin, list, sort);
        uint64_t size = 0;
        const FileResult found = files_.size(path, size);
        if (found == FileResult::Failed) return false;
        if (found != FileResult::Ok) continue;
        if (files_.remove(path)) parts_.other_changed(size, 0);
        else all = false;
    }
    return parts_.remove_shelf(origin, list.name) && all;
}
bool SavedLists::keep_collections(const std::string& origin, const std::vector<Collection>& now, bool cut, bool save) {
    std::vector<Collection> before;
    const bool none = collections(origin, before) && before.empty();
    const auto stays = [&](const Collection& one) {
        const auto same = std::ranges::find(now, one.id, &Collection::id);
        return same == now.end() ? cut : same->made == one.made;
    };
    bool all = true;
    std::set<std::pair<bool, int>> kept;
    {
        const std::lock_guard<Lock> guard(lock_);
        const std::string at = parts_.server_folder(origin);
        std::vector<std::string> names;
        if (parts_.away() || files_.list(at, names) == FileResult::Failed) return false;
        for (const std::string& name : names) {
            int id = 0;
            const char* const end = name.data() + name.size();
            if (name.size() < 3 || (name[0] != 'c' && name[0] != 's')) continue;
            const auto [behind, error] = std::from_chars(name.data() + 1, end, id);
            if (error == std::errc() && behind != end && *behind == '-') kept.emplace(name[0] == 's', id);
        }
        // First, so that none of them is shown again, whatever becomes of the others.
        if (now.empty() && !save && !none && std::ranges::contains(names, sets)) all = files_.remove(at + "/" + std::string(sets));
    }
    for (const auto& [smart, number] : kept) {
        const CollectionId id{number, smart};
        const auto was = std::ranges::find(before, id, &Collection::id);
        bool good = false;
        if (was != before.end()) {
            good = stays(*was);
        } else if (const auto same = std::ranges::find(now, id, &Collection::id); same != now.end()) {
            RomOrder order;
            good = this->order(origin, *same, Sort::NameUp, order);  // it says whose it is
        } else {
            good = cut;
        }
        if (!good) all = remove_collection(origin, id) && all;
    }
    if (!all) return false;
    if (save) save_collections(origin, now);
    else if (!now.empty() && std::erase_if(before, [&](const Collection& one) { return !stays(one); }) > 0) save_collections(origin, before);
    return true;
}
#endif

// ---- All of them

bool SavedLists::remove_old() {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.remove_old();
}
uint64_t SavedLists::used() {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.used();
}
bool SavedLists::count_used() {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.count();
}
bool SavedLists::remove_server(const std::string& origin, const std::function<bool()>& goesOn) {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.remove_server(origin, goesOn);
}
bool SavedLists::remove_all(const std::function<bool()>& goesOn) {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.remove_all(goesOn);
}
size_t SavedLists::index_bytes() {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.index_bytes();
}

}  // namespace rb

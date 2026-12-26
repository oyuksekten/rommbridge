#include "saved_lists.hpp"

#include "rb/console.hpp"
#include "rb/sha1.hpp"

#include <zlib.h>

#include <algorithm>
#include <mutex>
#include <utility>

namespace rb {
namespace {

constexpr uint8_t formatVersion = 1;
constexpr uint32_t sinceName = 0;  // the record with `since`. No game has this id
constexpr char beforeUnread = '@';  // behind `since`, before the number of each part that couldn't be read then
constexpr std::string_view unknown = "-";  // takes the place of a `since` that no longer counts
constexpr const char icons[] = "icons";
constexpr uint32_t iconVersion = 1;
constexpr size_t mostPlatforms = 10000;
constexpr std::string_view orders = ".order", platforms = "consoles";
// What write_atomic can leave behind after a power loss.
bool is_ours(std::string_view name) { return name.find(orders) != name.npos || name.starts_with(platforms); }

uint32_t sum_of(std::string_view data, uint32_t before = 0) {
    return static_cast<uint32_t>(crc32(before, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size())));
}

// Numbers and texts one after the other. A text is its length and its bytes.
class Writer {
public:
    std::string data;

    void number(uint64_t value, size_t bytes) {
        for (size_t i = 0; i < bytes; ++i) data += static_cast<char>(value >> (8 * i) & 255);
    }
    void text(std::string_view value) {
        const size_t size = std::min<size_t>(value.size(), 0xFFFF);  // no longer one is real, and the reader's sum is of this
        number(size, 2);
        data += value.substr(0, size);
    }
};
// After anything that doesn't fit all is 0 or empty, and good() is false.
class Reader {
public:
    explicit Reader(std::string_view data) : data_(data) {}
    uint64_t number(size_t bytes) {
        uint64_t value = 0;
        const std::string_view from = take(bytes);
        for (size_t i = from.size(); i-- > 0;) value = value << 8 | static_cast<uint8_t>(from[i]);
        return value;
    }
    int whole() { return static_cast<int>(number(4) & 0x7FFFFFFF); }
    std::string text() { return std::string(take(static_cast<size_t>(number(2)))); }
    size_t left() const { return data_.size(); }
    bool good() const { return good_; }
    bool done() const { return good_ && data_.empty(); }

private:
    std::string_view take(size_t bytes) {
        good_ = good_ && bytes <= data_.size();
        if (!good_) return {};
        const std::string_view part = data_.substr(0, bytes);
        data_.remove_prefix(bytes);
        return part;
    }
    std::string_view data_;
    bool good_ = true;
};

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

std::string SavedLists::order_path(const std::string& origin, int console, Sort sort) const {
    const char* name = "name-up";
    switch (sort) {
        case Sort::NameUp: break;
        case Sort::NameDown: name = "name-down"; break;
        case Sort::Added: name = "added"; break;
        case Sort::Largest: name = "largest"; break;
        case Sort::Released: name = "released"; break;
        case Sort::Rated: name = "rated"; break;
    }
    return parts_.server_folder(origin) + "/" + std::to_string(console) + "-" + name + std::string(orders);
}

bool SavedLists::order(const std::string& origin, int console, Sort sort, RomOrder& found) {
    found = {};
    const std::lock_guard<Lock> guard(lock_);
    const auto data = read_whole(order_path(origin, console, sort), 'O');
    if (!data) return false;
    Reader from(*data);
    RomOrder read;
    const uint64_t letters = from.number(1);
    for (uint64_t i = 0; i < letters; ++i) {
        const char name = static_cast<char>(from.number(1));
        read.letters.push_back({name, from.whole()});
    }
    const uint64_t count = from.number(4);
    if (!from.good() || from.left() != count * 4) return false;
    read.ids.reserve(count);
    for (uint64_t i = 0; i < count; ++i) read.ids.push_back(from.whole());
    found = std::move(read);
    return true;
}

SavedLists::Result SavedLists::save_order(const std::string& origin, int console, Sort sort, const RomOrder& order) {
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
    const std::lock_guard<Lock> guard(lock_);
    return write_whole(order_path(origin, console, sort), 'O', std::move(to.data));
}

bool SavedLists::has_all_orders(const std::string& origin, int console) {
    const std::lock_guard<Lock> guard(lock_);
    return std::ranges::all_of(allSorts, [&](Sort sort) {
        uint64_t size = 0;
        return !parts_.away() && files_.size(order_path(origin, console, sort), size) == FileResult::Ok;
    });
}

// ---- Games

bool SavedLists::read_on(const std::string& origin, int console) {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.read_on(origin, std::to_string(console));
}
bool SavedLists::known(const std::string& origin, int console) {
    const std::lock_guard<Lock> guard(lock_);
    const Parts::Known known = parts_.look(origin, std::to_string(console), {sinceName, 1});
    return known == Parts::Known::Here || known == Parts::Known::Missing;
}
size_t SavedLists::count(const std::string& origin, int console) {
    const std::lock_guard<Lock> guard(lock_);
    const std::string shelf = std::to_string(console);
    return parts_.saved(origin, shelf) - (parts_.version_of(origin, shelf, sinceName) != Parts::damaged ? 1 : 0);
}
bool SavedLists::holds(const std::string& origin, int console, int game) {
    const std::lock_guard<Lock> guard(lock_);
    return parts_.version_of(origin, std::to_string(console), static_cast<uint32_t>(game)) != Parts::damaged;
}

std::string SavedLists::since(const std::string& origin, int console) {
    const std::lock_guard<Lock> guard(lock_);
    const std::string shelf = std::to_string(console);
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

std::vector<std::optional<Rom>> SavedLists::games(const std::string& origin, int console, const std::vector<int>& ids) {
    const std::vector<uint32_t> names(ids.begin(), ids.end());
    std::vector<std::optional<Rom>> roms(ids.size());
    const std::string shelf = std::to_string(console);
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

SavedLists::Result SavedLists::save_games(const std::string& origin, int console, const std::vector<Rom>& roms, const std::string& since,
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
    const std::string shelf = std::to_string(console);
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

SavedLists::Result SavedLists::mend(const std::string& origin, int console) {
    const std::string shelf = std::to_string(console);
    const std::lock_guard<Lock> guard(lock_);
    const bool broken = parts_.is_broken(origin, shelf);
    if (!gaps_are_known(origin, shelf)) {
        const std::string none = std::string(unknown) + unread_parts(origin, shelf);
        if (const Result result = parts_.save_all(origin, shelf, {{key_for(sinceName, none), none}}, 0); result != Result::Ok) return result;
    }
    return !broken || parts_.mend(origin, shelf) ? Result::Ok : Result::Failed;
}

void SavedLists::keep_only(const std::string& origin, int console, const std::vector<int>& ids) {
    std::vector<int> sorted = ids;
    std::ranges::sort(sorted);
    const std::lock_guard<Lock> guard(lock_);
    parts_.keep_only(origin, std::to_string(console), [&](uint32_t record) {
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

#include "saved_covers.hpp"

#ifdef RB_PSP
#include "place_names.hpp"
#include "rb/console.hpp"
#include "rb/sha1.hpp"

#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <mutex>
#include <tuple>
#include <utility>

namespace rb {
namespace {

constexpr uint32_t formatVersion = 2;  // 1: not compressed
constexpr size_t sectorBytes = 512, headBytes = 32, listEntryBytes = 10;
constexpr uint32_t sectorBits = 13;  // of Entry::place: a part has 2^13 sectors
static_assert(SavedCovers::partBytes == sectorBytes << sectorBits);
constexpr uint32_t mostCovers = 200;  // in a part, so that its list stays short
constexpr size_t mostListSectors = (headBytes + mostCovers * listEntryBytes + sectorBytes - 1) / sectorBytes;
constexpr size_t usualRead = 16 << 10;    // more than nearly every cover takes, so that it comes with one read
constexpr size_t searchBytes = 16 << 10;  // read at once while looking for the next good head
constexpr char magic[] = {'R', 'B', 'C', 'V'};
enum Kind : uint8_t { Start = 1, Picture = 2, NoPicture = 3, List = 4 };

void put_number(std::string& to, uint64_t value, size_t bytes) {
    for (size_t i = 0; i < bytes; ++i) to += static_cast<char>(value >> (8 * i) & 255);
}
uint64_t number_at(const char* from, size_t bytes) {
    uint64_t value = 0;
    for (size_t i = bytes; i-- > 0;) value = value << 8 | static_cast<uint8_t>(from[i]);
    return value;
}
uint32_t sum_of(const char* data, size_t size) {
    return static_cast<uint32_t>(crc32(0, reinterpret_cast<const Bytef*>(data), static_cast<uInt>(size)));
}
uint64_t hash_of(std::string_view text) {
    Sha1 hash;
    hash.add(text.data(), text.size());
    const auto bytes = hash.done();
    return number_at(reinterpret_cast<const char*>(bytes.data()), 8);
}
void fill_sector(std::string& data) { data.resize((data.size() + sectorBytes - 1) / sectorBytes * sectorBytes); }

}  // namespace

CoverName cover_name(std::string path) {
    constexpr std::string_view before = "/roms/";
    const std::string_view all = std::string_view(path).substr(0, path.find('?'));
    std::string console;
    if (const size_t at = all.find(before); at != all.npos)
        if (const auto [name, rest] = split(all.substr(at + before.size()), '/'); rest) console = name;
    if (console.empty()) console = "other";
    return {std::move(console), std::move(path)};
}

// ---- The format

SavedCovers::Key SavedCovers::key_of(const std::string& path) {
    const std::string_view all = path;
    const size_t end = std::min(all.find('?'), all.size());
    const auto version = static_cast<uint32_t>(hash_of(all.substr(end)));
    return {hash_of(all.substr(0, end)), version == damaged ? 1 : version};
}

// "RBCV", the kind, three zeros, the key, the length and the sum of what follows, and the sum of all that.
std::string SavedCovers::head_of(const Record& record) {
    std::string head(magic, sizeof magic);
    put_number(head, record.kind, 4);
    put_number(head, record.key.name, 8);
    put_number(head, record.key.version, 4);
    put_number(head, record.length, 4);
    put_number(head, record.sum, 4);
    put_number(head, sum_of(head.data(), head.size()), 4);
    return head;
}
std::optional<SavedCovers::Record> SavedCovers::read_head(const char* sector) {
    if (std::memcmp(sector, magic, sizeof magic) != 0 || number_at(sector + 28, 4) != sum_of(sector, 28)) return {};
    const Record record{static_cast<uint8_t>(number_at(sector + 4, 4)),
                        {number_at(sector + 8, 8), static_cast<uint32_t>(number_at(sector + 16, 4))},
                        static_cast<uint32_t>(number_at(sector + 20, 4)), static_cast<uint32_t>(number_at(sector + 24, 4))};
    if (record.length > (record.kind == List ? mostListSectors * sectorBytes : longestPicture)) return {};
    return record;
}
uint32_t SavedCovers::sectors(const Record& record) {
    return static_cast<uint32_t>((headBytes + record.length + sectorBytes - 1) / sectorBytes);
}

// ---- What is known of a console

std::string SavedCovers::server_folder(const std::string& origin) const {
    std::string name;
    const uint64_t hash = hash_of(origin);
    for (int shift = 60; shift >= 0; shift -= 4) name += "0123456789abcdef"[hash >> shift & 15];
    return folder_ + "/" + name;
}

SavedCovers::Shelf& SavedCovers::shelf_of(const std::string& origin, const std::string& console) {
    if (origin != origin_) {
        shelves_.clear();
        origin_ = origin;
    }
    // Two consoles with one name here share their parts, which does no harm: the covers' names are different.
    std::string name = lower(clean_name(console)).substr(0, 60);
    const auto [at, added] = shelves_.try_emplace(name);
    if (added) at->second.start = server_folder(origin) + "/" + name + "-";
    return at->second;
}

// Always false.
bool SavedCovers::failed() {
    awayUntil_ = seconds_() + pauseSeconds;
    return false;
}

// After one file has failed: whether it is only that file.
bool SavedCovers::stick_answers() {
    uint64_t free = 0;
    return files_.free_bytes(folder_, free) == FileResult::Ok;
}
// These two try it once more, for a stick that was only out for a moment.
FileResult SavedCovers::size_of(const std::string& path, uint64_t& bytes) {
    const FileResult result = files_.size(path, bytes);
    return result == FileResult::Failed && stick_answers() ? files_.size(path, bytes) : result;
}
FileResult SavedCovers::read_file(const std::string& path, uint64_t at, char* buffer, size_t length, size_t& got) {
    const FileResult result = files_.read(path, at, buffer, length, got);
    return result == FileResult::Failed && stick_answers() ? files_.read(path, at, buffer, length, got) : result;
}

SavedCovers::Entry* SavedCovers::find(Shelf& shelf, const Key& key) {
    const auto at = std::ranges::lower_bound(shelf.covers, key.index(), {}, &Entry::name);
    return at != shelf.covers.end() && at->name == key.index() ? &*at : nullptr;
}
// Grows in small steps, where a vector alone would double.
void SavedCovers::make_room(Shelf& shelf, size_t more) {
    const size_t size = shelf.covers.size();
    if (size + more > shelf.covers.capacity()) shelf.covers.reserve(size + more + size / 8 + 32);
}
// Takes the place of an older one.
void SavedCovers::put(Shelf& shelf, const Entry& entry) {
    const auto at = std::ranges::lower_bound(shelf.covers, entry.name, {}, &Entry::name);
    if (at != shelf.covers.end() && at->name == entry.name) *at = entry;
    else shelf.covers.insert(at, entry);
}
SavedCovers::Part* SavedCovers::part_of(Shelf& shelf, uint32_t number) {
    const auto at = std::ranges::find(shelf.parts, number, &Part::number);
    return at == shelf.parts.end() ? nullptr : &*at;
}
uint32_t SavedCovers::live(const Shelf& shelf, uint32_t number) {
    return static_cast<uint32_t>(
        std::ranges::count(shelf.covers, number, [](const Entry& entry) { return entry.place >> sectorBits; }));
}
void SavedCovers::forget_part(Shelf& shelf, uint32_t number) {
    std::erase_if(shelf.covers, [&](const Entry& entry) { return entry.place >> sectorBits == number; });
    if (const Part* part = part_of(shelf, number)) used_ -= std::min(used_, part->size);
    std::erase_if(shelf.parts, [&](const Part& part) { return part.number == number; });
}

// ---- Reading a console's parts

bool SavedCovers::read_on(const std::string& origin, const std::string& console) {
    const std::lock_guard<Lock> guard(lock_);
    return !away() && read_next(shelf_of(origin, console));
}

bool SavedCovers::read_next(Shelf& shelf) {
    if (shelf.known) return false;
    if (!shelf.listed) return list_parts(shelf);
    if (shelf.next < shelf.parts.size()) return read_part(shelf, shelf.parts[shelf.next]);
    finish(shelf);
    return true;
}

bool SavedCovers::list_parts(Shelf& shelf) {
    const size_t slash = shelf.start.rfind('/');
    const std::string folder = shelf.start.substr(0, slash), start = shelf.start.substr(slash + 1);
    std::vector<std::string> names;
    if (files_.list(folder, names) == FileResult::Failed) return failed();
    std::vector<Part> parts;
    for (const std::string& name : names) {
        const std::string lowered = lower(name);  // as FAT gives it back
        if (!lowered.starts_with(start) || !lowered.ends_with(ending) || lowered.size() < start.size() + sizeof ending) continue;
        const std::string_view digits = std::string_view(lowered).substr(start.size(), lowered.size() - start.size() - (sizeof ending - 1));
        const auto found = number<uint32_t>(digits);
        if (found && *found < 1u << (32 - sectorBits) && std::to_string(*found) == digits) parts.push_back({.number = *found});
    }
    std::ranges::sort(parts, {}, &Part::number);
    shelf.covers.reserve(parts.size() * mostCovers);  // so that it doesn't have to move
    shelf.parts = std::move(parts);
    shelf.next = 0;
    return shelf.listed = true;
}

bool SavedCovers::read_part(Shelf& shelf, Part& part) {
    const std::string path = path_of(shelf, part.number);
    char sector[sectorBytes];
    size_t got = 0;
    FileResult result = size_of(path, part.size);
    if (result == FileResult::Ok) result = read_file(path, 0, sector, sizeof sector, got);
    if (result == FileResult::Failed) return skip_part(shelf);
    const auto start = got == sectorBytes ? read_head(sector) : std::nullopt;
    if (!start || start->kind != Start) {
        // It was begun and never finished, or it is damaged. Without its start nobody can say what it holds.
        files_.remove(path);
        shelf.parts.erase(shelf.parts.begin() + static_cast<std::ptrdiff_t>(shelf.next));
        return true;
    }
    if (start->key.version != formatVersion) {  // another version of the app made it. An older one goes with remove_old
        ++shelf.next;
        return true;
    }
    const size_t before = shelf.covers.size();
    if (!read_list(shelf, part)) {
        shelf.covers.resize(before);
        if (!scan(shelf, part)) {
            shelf.covers.resize(before);
            return skip_part(shelf);
        }
        // Only the newest one of each kind goes on.
        if (part.open) {
            part.open = start->key.name == 0 ? From::Browsing : From::All;
            for (Part& other : shelf.parts)
                if (&other != &part && other.open == part.open) other.open.reset();
        }
    }
    ++shelf.next;
    return true;
}

// The next part can't be read. When only that one can't, its covers are missing until the next start of the app, and new ones go
// into a later part, so that they count when it can be read again. False when the stick is away.
bool SavedCovers::skip_part(Shelf& shelf) {
    if (!stick_answers()) return failed();
    Part& part = shelf.parts[shelf.next++];
    part.covers = part.none = 0;
    for (Part& one : shelf.parts) one.open.reset();
    return true;
}

// The list at the end of a full part. False when there is none.
bool SavedCovers::read_list(Shelf& shelf, Part& part) {
    if (part.size % sectorBytes != 0 || part.size > partBytes) return false;
    char end[mostListSectors * sectorBytes];
    const size_t wanted = static_cast<size_t>(std::min<uint64_t>(sizeof end, part.size));
    size_t got = 0;
    if (read_file(path_of(shelf, part.number), part.size - wanted, end, wanted, got) != FileResult::Ok || got != wanted) return false;
    for (size_t from = sectorBytes; from <= wanted; from += sectorBytes) {
        const char* const at = end + wanted - from;
        const auto head = read_head(at);
        if (!head || head->kind != List || sectors(*head) * sectorBytes != from) continue;
        const char* const list = at + headBytes;
        const uint32_t entries = head->length / listEntryBytes, all = head->key.version;
        if (head->length % listEntryBytes != 0 || sum_of(list, head->length) != head->sum) return false;
        // Each cover takes a sector or more.
        if (all > mostCovers || all < entries || all > part.size / sectorBytes || head->key.name > all) return false;
        make_room(shelf, entries);
        for (size_t i = 0; i < head->length; i += listEntryBytes) {
            const auto sector = static_cast<uint32_t>(number_at(list + i + 8, 2));
            if (sector >= part.size / sectorBytes) return false;
            shelf.covers.push_back({static_cast<uint32_t>(number_at(list + i, 4)), static_cast<uint32_t>(number_at(list + i + 4, 4)),
                                    part.number << sectorBits | sector});
        }
        part.covers = all;
        part.none = static_cast<uint32_t>(head->key.name);
        return true;
    }
    return false;
}

// Goes from head to head. Past anything else to the next good one. False when it can't be read.
bool SavedCovers::scan(Shelf& shelf, Part& part) {
    const std::string path = path_of(shelf, part.number);
    const uint64_t size = std::min(part.size, partBytes);
    bool good = part.size % sectorBytes == 0 && part.size <= partBytes;
    std::string window(searchBytes, '\0');
    uint64_t from = 0;
    size_t held = 0;
    part.covers = part.none = 0;
    for (uint64_t at = sectorBytes; at + sectorBytes <= size;) {
        if (at < from || at + sectorBytes > from + held) {
            from = at;
            if (read_file(path, at, window.data(), good ? sectorBytes : searchBytes, held) != FileResult::Ok) return false;
            if (held < sectorBytes) break;  // it became shorter
        }
        const auto record = read_head(window.data() + (at - from));
        if (!record || at + uint64_t{sectors(*record)} * sectorBytes > size) {
            good = false;
            at += sectorBytes;
            continue;
        }
        if (record->kind == Picture || record->kind == NoPicture) {
            make_room(shelf, 1);
            shelf.covers.push_back({record->key.index(), record->key.version, part.number << sectorBits | static_cast<uint32_t>(at / sectorBytes)});
            ++part.covers;
            if (record->kind == NoPicture) ++part.none;
        } else {
            good = false;  // its list is damaged
        }
        at += uint64_t{sectors(*record)} * sectorBytes;
    }
    if (good) part.open = From::Browsing;  // read_part knows which one it is
    return true;
}

// The later one of two with the same name is the newer one.
void SavedCovers::finish(Shelf& shelf) {
    std::vector<Entry>& covers = shelf.covers;
    std::ranges::sort(covers, {}, [](const Entry& entry) { return std::pair(entry.name, entry.place); });
    const auto older = [&](size_t i) { return i + 1 < covers.size() && covers[i + 1].name == covers[i].name; };
    size_t kept = 0;
    for (size_t i = 0; i < covers.size(); ++i)
        if (!older(i)) covers[kept++] = covers[i];
    covers.resize(kept);
    if (covers.capacity() > kept + kept / 8 + 32) covers.shrink_to_fit();
    shelf.known = true;
}

// ---- Covers

size_t SavedCovers::saved(const std::string& origin, const std::string& console) {
    const std::lock_guard<Lock> guard(lock_);
    return static_cast<size_t>(std::ranges::count_if(shelf_of(origin, console).covers, [](const Entry& one) { return one.version != damaged; }));
}

SavedCovers::Known SavedCovers::look(const std::string& origin, const CoverName& name) {
    const std::lock_guard<Lock> guard(lock_);
    if (away()) return Known::Away;
    Shelf& shelf = shelf_of(origin, name.console);
    if (!shelf.known) return Known::Unread;
    const Key key = key_of(name.path);
    const Entry* const entry = find(shelf, key);
    return entry && entry->version == key.version ? Known::Here : Known::Missing;
}

SavedCovers::Read SavedCovers::read(const std::string& origin, const CoverName& name, std::string& picture) {
    const std::lock_guard<Lock> guard(lock_);
    picture.clear();
    Shelf& shelf = shelf_of(origin, name.console);
    const Key key = key_of(name.path);
    Entry* const entry = away() || !shelf.known ? nullptr : find(shelf, key);
    if (!entry || entry->version != key.version) return Read::Failed;
    const uint32_t place = entry->place, number = place >> sectorBits;
    const std::string path = path_of(shelf, number);
    const uint64_t at = uint64_t{place & ((1u << sectorBits) - 1)} * sectorBytes;

    size_t got = 0;
    picture.resize(usualRead);
    FileResult result = read_file(path, at, picture.data(), picture.size(), got);
    const auto record = result == FileResult::Ok && got >= headBytes ? read_head(picture.data()) : std::nullopt;
    bool good = record && record->key == key && (record->kind == Picture || record->kind == NoPicture);
    if (good) {
        const size_t whole = headBytes + record->length;
        const Part* const part = part_of(shelf, number);
        good = part && at + uint64_t{sectors(*record)} * sectorBytes <= part->size;
        if (good && whole > got) {
            picture.resize(whole);
            size_t more = 0;
            result = read_file(path, at + got, picture.data() + got, whole - got, more);
            got += more;
        }
        good = good && got >= whole && sum_of(picture.data() + headBytes, record->length) == record->sum;
        if (good) {
            picture.resize(whole);
            picture.erase(0, headBytes);
            return record->kind == Picture ? Read::Ok : Read::None;
        }
    }
    picture.clear();
    if (result == FileResult::Failed && !stick_answers()) failed();
    else if (result == FileResult::Missing) forget_part(shelf, number);  // the player deleted it
    else entry->version = damaged;
    return Read::Failed;
}

void SavedCovers::spoiled(const std::string& origin, const CoverName& name) {
    const std::lock_guard<Lock> guard(lock_);
    const Key key = key_of(name.path);
    if (Entry* const entry = find(shelf_of(origin, name.console), key); entry && entry->version == key.version) entry->version = damaged;
}

SavedCovers::Saved SavedCovers::save(const std::string& origin, const CoverName& name, const std::string& picture, From from) {
    const std::lock_guard<Lock> guard(lock_);
    if (picture.size() > longestPicture) return Saved::TooLong;
    const uint64_t now = seconds_();
    if (away() || (now < fullUntil_ && fullUntil_ - now <= pauseSeconds)) return Saved::Failed;
    const Key key = key_of(name.path);
    const Record record{picture.empty() ? NoPicture : Picture, key, static_cast<uint32_t>(picture.size()),
                        sum_of(picture.data(), picture.size())};
    std::string data = head_of(record);
    data.reserve(2 * sectorBytes + data.size() + picture.size());
    data += picture;
    fill_sector(data);

    uint64_t free = 0;
    if (files_.free_bytes(folder_, free) != FileResult::Ok) return failed(), Saved::Failed;
    if (free < spareBytes + data.size() + sectorBytes) return Saved::NoRoom;

    Shelf& shelf = shelf_of(origin, name.console);
    // The second time after another program changed or deleted what is there.
    for (int tries = 0; tries < 2; ++tries) {
        while (read_next(shelf)) {}
        if (!shelf.known) return Saved::Failed;
        const Entry* const old = find(shelf, key);
        if (old && old->version == key.version) return Saved::Ok;
        const uint32_t oldPart = old ? old->place >> sectorBits : 0;
        const auto open = std::ranges::find(shelf.parts, std::optional(from), &Part::open);
        Part* part = open == shelf.parts.end() ? nullptr : &*open;
        if (part) {
            uint64_t size = 0;
            const FileResult result = size_of(path_of(shelf, part->number), size);
            if (result == FileResult::Failed && !stick_answers()) return failed(), Saved::Failed;
            if (result != FileResult::Ok || size != part->size) {
                shelf = Shelf{.start = shelf.start};
                continue;
            }
            // The newer one of two covers has to be in the later part.
            if (part->size + data.size() + mostListSectors * sectorBytes > partBytes || part->covers >= mostCovers || oldPart > part->number) {
                close_part(shelf, *part);
                part = nullptr;
            }
        }
        make_room(shelf, 1);  // so that nothing can throw once it is saved
        if (!part) {
            const uint32_t number = shelf.parts.empty() ? 1 : shelf.parts.back().number + 1;
            if (number >= 1u << (32 - sectorBits)) return Saved::NoRoom;
            std::string start = head_of({Start, {from == From::Browsing ? 0u : 1u, formatVersion}, 0, sum_of("", 0)});
            fill_sector(start);
            data.insert(0, start);
            shelf.parts.push_back({.number = number, .open = from});
            part = &shelf.parts.back();
        }
        const bool isNew = part->size == 0;
        const uint32_t number = part->number;
        const auto sector = static_cast<uint32_t>(part->size / sectorBytes + (isNew ? 1 : 0));
        if (!add(shelf, *part, data)) {
            fullUntil_ = now + pauseSeconds;
            if (part->size == 0) shelf.parts.pop_back();
            return Saved::Failed;
        }
        ++part->covers;
        if (picture.empty()) ++part->none;
        put(shelf, {key.index(), key.version, number << sectorBits | sector});
        if (oldPart != 0 && oldPart != number) remove_worn(shelf, oldPart);
        return Saved::Ok;
    }
    return Saved::Failed;
}

// False when it isn't surely on the stick. Then nothing more is added to this part, unless it is as it was.
bool SavedCovers::add(Shelf& shelf, Part& part, const std::string& data) {
    const std::string path = path_of(shelf, part.number);
    const bool done = files_.append(path, data) && files_.flush(path);
    uint64_t size = 0;
    const FileResult result = files_.size(path, size);
    // The queue's Files::drop can have come in between, and then bytes are missing although nothing failed.
    if (done && result == FileResult::Ok && size == part.size + data.size()) {
        part.size = size;
        used_ += data.size();
        return true;
    }
    if (part.size == 0) files_.remove(path);
    else if (result != FileResult::Ok || size != part.size) part.open.reset();
    return false;
}

// With the list of its covers, and in its head how many were added and how many of those have no picture. Without it, when that fails, it is only slower to read.
void SavedCovers::close_part(Shelf& shelf, Part& part) {
    std::string list;
    for (const Entry& entry : shelf.covers) {
        if (entry.place >> sectorBits != part.number) continue;
        put_number(list, entry.name, 4);
        put_number(list, entry.version, 4);
        put_number(list, entry.place & ((1u << sectorBits) - 1), 2);
    }
    std::string data = head_of({List, {part.none, part.covers}, static_cast<uint32_t>(list.size()), sum_of(list.data(), list.size())}) + list;
    fill_sector(data);
    add(shelf, part, data);
    part.open.reset();
}

// Deletes a part of which hardly anything is left. Those few covers are loaded again.
void SavedCovers::remove_worn(Shelf& shelf, uint32_t number) {
    const Part* const part = part_of(shelf, number);
    if (part && !part->open && live(shelf, number) * 4 < part->covers && files_.remove(path_of(shelf, number))) forget_part(shelf, number);
}

// ---- All of them

uint64_t SavedCovers::used() {
    const std::lock_guard<Lock> guard(lock_);
    return used_;
}

uint64_t SavedCovers::usual_bytes() {
    constexpr uint32_t enough = 100;
    const std::lock_guard<Lock> guard(lock_);
    uint64_t bytes = 0, covers = 0;
    for (const auto& [name, shelf] : shelves_)
        for (const Part& part : shelf.parts) {
            if (part.covers == 0) continue;  // another version's
            const uint64_t none = uint64_t{part.none} * sectorBytes;  // they say nothing about what a picture takes
            bytes += part.size - std::min(part.size, none);
            covers += part.covers - part.none;
        }
    return covers < enough ? coverBytes : std::max<uint64_t>(bytes / covers * 9 / 8, sectorBytes);
}

// Of the app's own. False when they can't be read.
bool SavedCovers::server_folders(std::vector<std::string>& folders) {
    std::vector<std::string> names;
    if (files_.list(folder_, names) == FileResult::Failed) return false;
    for (const std::string& name : names)
        if (name.size() == 16 && lower(name).find_first_not_of("0123456789abcdef") == name.npos) folders.push_back(folder_ + "/" + name);
    return true;
}

// The parts in a server's folder. False when it can't be read.
bool SavedCovers::files_below(const std::string& folder, std::vector<std::string>& paths) {
    std::vector<std::string> names;
    if (files_.list(folder, names) == FileResult::Failed) return false;
    for (const std::string& name : names)
        if (lower(name).ends_with(ending)) paths.push_back(folder + "/" + name);
    return true;
}

// All servers' parts. False when they can't be read.
bool SavedCovers::list_all(std::vector<std::string>& paths) {
    std::vector<std::string> servers;
    return server_folders(servers) && std::ranges::all_of(servers, [&](const std::string& server) { return files_below(server, paths); });
}

bool SavedCovers::remove_old() {
    const std::lock_guard<Lock> guard(lock_);
    if (away()) return false;
    if (!toLookAt_) {
        std::vector<std::string> servers, paths;
        if (!server_folders(servers)) return failed();
        for (const std::string& server : servers)
            if (!files_below(server, paths) && !stick_answers()) return failed();
        toLookAt_ = std::move(paths);
    }
    if (toLookAt_->empty()) return false;
    const std::string& path = toLookAt_->back();
    char sector[sectorBytes];
    size_t got = 0;
    uint64_t size = 0;
    FileResult result = read_file(path, 0, sector, sizeof sector, got);
    if (result == FileResult::Ok) result = size_of(path, size);
    if (result == FileResult::Failed && !stick_answers()) return failed();
    if (result == FileResult::Ok) {
        const auto start = got == sectorBytes ? read_head(sector) : std::nullopt;
        // A console that is being read finds out by itself that it is gone.
        if ((!start || start->kind != Start || start->key.version < formatVersion) && files_.remove(path)) used_ -= std::min(used_, size);
    }
    toLookAt_->pop_back();
    return true;
}

bool SavedCovers::count() {
    const std::lock_guard<Lock> guard(lock_);
    std::vector<std::string> paths;
    if (!list_all(paths)) return false;
    uint64_t all = 0;
    for (const std::string& path : paths) {
        uint64_t size = 0;
        if (files_.size(path, size) == FileResult::Failed) return false;
        all += size;
    }
    used_ = all;
    return true;
}

bool SavedCovers::remove_folder(const std::string& folder, const std::function<bool()>& goesOn) {
    std::vector<std::string> paths;
    bool all = files_below(folder, paths);
    for (const std::string& path : paths) {
        if (!goesOn()) return false;
        uint64_t size = 0;
        files_.size(path, size);
        if (files_.remove(path)) used_ -= std::min(used_, size);
        else all = false;
    }
    files_.remove_folder(folder);  // when nothing else is in it
    return all;
}

bool SavedCovers::remove_server(const std::string& origin, const std::function<bool()>& goesOn) {
    const std::lock_guard<Lock> guard(lock_);
    if (origin == origin_) shelves_.clear();
    return remove_folder(server_folder(origin), goesOn);
}

bool SavedCovers::remove_all(const std::function<bool()>& goesOn) {
    const std::lock_guard<Lock> guard(lock_);
    shelves_.clear();
    std::vector<std::string> servers;
    bool all = server_folders(servers);
    for (const std::string& server : servers) all = remove_folder(server, goesOn) && all;
    return all;
}

size_t SavedCovers::index_bytes() {
    const std::lock_guard<Lock> guard(lock_);
    size_t bytes = 0;
    for (const auto& [name, shelf] : shelves_) bytes += shelf.covers.capacity() * sizeof(Entry) + shelf.parts.capacity() * sizeof(Part);
    return bytes;
}

}  // namespace rb
#endif

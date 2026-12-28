#include "parts.hpp"

#include "place_names.hpp"
#include "rb/console.hpp"
#include "rb/sha1.hpp"

#include <zlib.h>

#include <algorithm>
#include <bit>
#include <cstring>
#include <iterator>
#include <ranges>
#include <tuple>
#include <utility>

namespace rb {
namespace {

constexpr size_t sectorBytes = Parts::sectorBytes, headBytes = 32, listEntryBytes = 10;
constexpr size_t usualRead = 16 << 10;    // more than nearly every record takes, so that it comes with one read
constexpr size_t searchBytes = 16 << 10;  // read at once while looking for the next good head
constexpr size_t magicBytes = 4;
constexpr int readsInStep = 16;           // of a part without a list, so that somebody who waits for one record can have it
constexpr size_t atOnce = 64 << 10;       // read or written with one call, for many small records
enum Kind : uint8_t { Start = 1, Full = 2, Empty = 3, List = 4 };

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
size_t padded(size_t bytes) { return (bytes + sectorBytes - 1) / sectorBytes * sectorBytes; }
void fill_sector(std::string& data) { data.resize(padded(data.size())); }

}  // namespace

// ---- The format

Parts::Parts(Files& files, std::string folder, std::function<uint64_t()> seconds, Format format)
    : files_(files), folder_(std::move(folder)), seconds_(std::move(seconds)), format_(format),
      sectorBits_(static_cast<uint32_t>(std::countr_zero(format.partBytes / sectorBytes))),
      listSectors_((headBytes + format.mostRecords * listEntryBytes + sectorBytes - 1) / sectorBytes) {}

// Four letters, the kind, three zeros, the key, the length and the sum of what follows, and the sum of all that.
std::string Parts::head_of(const Head& record) const {
    std::string head(format_.magic, magicBytes);
    put_number(head, record.kind, 4);
    put_number(head, record.key.name, 8);
    put_number(head, record.key.version, 4);
    put_number(head, record.length, 4);
    put_number(head, record.sum, 4);
    put_number(head, sum_of(head.data(), head.size()), 4);
    return head;
}
std::optional<Parts::Head> Parts::read_head(const char* sector) const {
    if (std::memcmp(sector, format_.magic, magicBytes) != 0 || number_at(sector + 28, 4) != sum_of(sector, 28)) return {};
    const Head record{static_cast<uint8_t>(number_at(sector + 4, 4)),
                    {number_at(sector + 8, 8), static_cast<uint32_t>(number_at(sector + 16, 4))},
                    static_cast<uint32_t>(number_at(sector + 20, 4)), static_cast<uint32_t>(number_at(sector + 24, 4))};
    if (record.length > (record.kind == List ? listSectors_ * sectorBytes : format_.longest)) return {};
    return record;
}
uint32_t Parts::sectors(const Head& record) {
    return static_cast<uint32_t>((headBytes + record.length + sectorBytes - 1) / sectorBytes);
}

// ---- What is known of a shelf

std::string Parts::server_folder(const std::string& origin) const {
    std::string name;
    const uint64_t hash = hash_of(origin);
    for (int shift = 60; shift >= 0; shift -= 4) name += "0123456789abcdef"[hash >> shift & 15];
    return folder_ + "/" + name;
}

Parts::Shelf& Parts::shelf_of(const std::string& origin, const std::string& shelf) {
    if (origin != origin_) {
        shelves_.clear();
        origin_ = origin;
    }
    // Two with one name here share their parts, which does no harm: the records' names are different.
    std::string name = lower(clean_name(shelf)).substr(0, 60);
    const auto [at, added] = shelves_.try_emplace(name);
    if (added) at->second.start = server_folder(origin) + "/" + name + "-";
    return at->second;
}

// Always false.
bool Parts::failed() {
    awayUntil_ = seconds_() + pauseSeconds;
    return false;
}

// After one file has failed: whether it is only that file.
bool Parts::drive_answers() {
    uint64_t free = 0;
    return files_.free_bytes(folder_, free) == FileResult::Ok;
}
// Tries it once more, for a drive that was only out for a moment. After Failed, away() says whether it is the drive or only this
// file: nobody asks the drive a second time, because it can have come back in between.
template <typename Call>
FileResult Parts::twice(const Call& call) {
    for (int tries = 0; tries < 2; ++tries) {
        const FileResult result = call();
        if (result != FileResult::Failed) return result;
        if (!drive_answers()) {
            failed();
            break;
        }
    }
    return FileResult::Failed;
}
FileResult Parts::size_of(const std::string& path, uint64_t& bytes) {
    return twice([&] { return files_.size(path, bytes); });
}
FileResult Parts::read_file(const std::string& path, uint64_t at, char* buffer, size_t length, size_t& got) {
    return twice([&] { return files_.read(path, at, buffer, length, got); });
}

Parts::Entry* Parts::find(Shelf& shelf, const Key& key) {
    if (!shelf.known) {  // not sorted yet
        const auto same = [&](const Entry& one) { return one.name == key.index() && one.version == key.version; };
        const auto found = std::ranges::find_if(shelf.records, same);
        return found == shelf.records.end() ? nullptr : &*found;
    }
    const auto at = std::ranges::lower_bound(shelf.records, key.index(), {}, &Entry::name);
    return at != shelf.records.end() && at->name == key.index() ? &*at : nullptr;
}
// Grows in small steps, where a vector alone would double.
void Parts::make_room(Shelf& shelf, size_t more) {
    const size_t size = shelf.records.size();
    if (size + more > shelf.records.capacity()) shelf.records.reserve(size + more + size / 8 + 32);
}
// Takes the place of an older one.
void Parts::put(Shelf& shelf, const Entry& entry) {
    const auto at = std::ranges::lower_bound(shelf.records, entry.name, {}, &Entry::name);
    if (at != shelf.records.end() && at->name == entry.name) *at = entry;
    else shelf.records.insert(at, entry);
}
Parts::Part* Parts::part_of(Shelf& shelf, uint32_t number) {
    const auto at = std::ranges::find(shelf.parts, number, &Part::number);
    return at == shelf.parts.end() ? nullptr : &*at;
}
uint32_t Parts::live(const Shelf& shelf, uint32_t number) const {
    return static_cast<uint32_t>(
        std::ranges::count(shelf.records, number, [&](const Entry& entry) { return part_at(entry); }));
}
void Parts::forget_part(Shelf& shelf, uint32_t number) {
    std::erase_if(shelf.records, [&](const Entry& entry) { return part_at(entry) == number; });
    if (const Part* part = part_of(shelf, number)) used_ -= std::min(used_, part->size);
    std::erase_if(shelf.parts, [&](const Part& part) { return part.number == number; });
}

// ---- Reading a shelf's parts

bool Parts::read_on(const std::string& origin, const std::string& name) {
    return !away() && read_next(shelf_of(origin, name));
}

bool Parts::read_next(Shelf& shelf) {
    if (shelf.known) return false;
    if (!shelf.listed) return list_parts(shelf);
    if (shelf.next < shelf.parts.size()) return read_part(shelf, shelf.parts[shelf.next]);
    finish(shelf);
    return true;
}

bool Parts::list_parts(Shelf& shelf) {
    const size_t slash = shelf.start.rfind('/');
    const std::string folder = shelf.start.substr(0, slash), start = shelf.start.substr(slash + 1);
    std::vector<std::string> names;
    if (files_.list(folder, names) == FileResult::Failed) return failed();
    std::vector<Part> parts;
    for (const std::string& name : names) {
        const std::string lowered = lower(name);  // as FAT gives it back
        if (!lowered.starts_with(start) || !lowered.ends_with(format_.ending) || lowered.size() <= start.size() + format_.ending.size()) continue;
        const std::string_view digits = std::string_view(lowered).substr(start.size(), lowered.size() - start.size() - format_.ending.size());
        const auto found = number<uint32_t>(digits);
        if (found && *found < 1u << (32 - sectorBits_) && std::to_string(*found) == digits) parts.push_back({.number = *found});
    }
    std::ranges::sort(parts, {}, &Part::number);
    shelf.records.reserve(parts.size() * std::min<size_t>(format_.mostRecords, 200));  // so that it seldom has to move
    shelf.parts = std::move(parts);
    shelf.next = 0;
    return shelf.listed = true;
}

bool Parts::read_part(Shelf& shelf, Part& part) {
    if (shelf.scan) return read_scanned(shelf, part);
    const std::string path = path_of(shelf, part.number);
    char sector[sectorBytes];
    size_t got = 0;
    FileResult result = size_of(path, part.size);
    if (result == FileResult::Ok) result = read_file(path, 0, sector, sizeof sector, got);
    if (result == FileResult::Failed) return skip_part(shelf);
    const auto start = got == sectorBytes ? read_head(sector) : std::nullopt;
    const bool later = shelf.next + 1 < shelf.parts.size();
    if (!start || start->kind != Start) {
        shelf.gaps = shelf.gaps || later;
        if (later && format_.mends) {
            part.broken = true;
            ++shelf.next;
            return true;
        }
        // It was begun and never finished, or it is damaged. Without its start nobody can say what it holds.
        files_.remove(path);
        shelf.parts.erase(shelf.parts.begin() + static_cast<std::ptrdiff_t>(shelf.next));
        return true;
    }
    if (start->key.version != format_.version) {  // another version of the app made it. An older one goes with remove_old
        ++shelf.next;
        return true;
    }
    const size_t before = shelf.records.size();
    if (!read_list(shelf, part)) {
        shelf.records.resize(before);
        if (away()) return false;
        part.records = part.empty = 0;
        shelf.scan = Scan{.row = start->key.name == 0 ? 0 : 1, .good = part.size % sectorBytes == 0 && part.size <= format_.partBytes,
                          .recordsBefore = before, .gapsBefore = shelf.gaps};
        return read_scanned(shelf, part);
    }
    ++shelf.next;
    return true;
}
// Some more of a part without a list.
bool Parts::read_scanned(Shelf& shelf, Part& part) {
    if (!scan(shelf, part)) {
        shelf.records.resize(shelf.scan->recordsBefore);
        shelf.gaps = shelf.scan->gapsBefore;
        shelf.scan.reset();
        return skip_part(shelf);
    }
    if (shelf.scan->at + sectorBytes <= std::min(part.size, format_.partBytes)) return true;
    const Scan done = *std::exchange(shelf.scan, std::nullopt);
    part.broken = done.skipped || part.size % sectorBytes != 0;
    shelf.gaps = shelf.gaps || (part.broken && shelf.next + 1 < shelf.parts.size());
    // Only the newest one of each kind goes on.
    if (done.good) {
        part.open = done.row;
        for (Part& other : shelf.parts)
            if (&other != &part && other.open == part.open) other.open.reset();
    }
    ++shelf.next;
    return true;
}

// The next part can't be read. When only that one can't, its records are missing until the next start of the app, and new ones go
// into a later part, so that they count when it can be read again. False when the drive is away.
bool Parts::skip_part(Shelf& shelf) {
    if (away()) return false;
    Part& part = shelf.parts[shelf.next++];
    part.records = part.empty = 0;
    part.unread = true;
    for (Part& one : shelf.parts) one.open.reset();
    return true;
}

// The list at the end of a full part. False when there is none.
bool Parts::read_list(Shelf& shelf, Part& part) {
    if (part.size % sectorBytes != 0 || part.size > format_.partBytes) return false;
    const size_t wanted = static_cast<size_t>(std::min<uint64_t>(listSectors_ * sectorBytes, part.size));
    std::string end(wanted, '\0');
    size_t got = 0;
    if (read_file(path_of(shelf, part.number), part.size - wanted, end.data(), wanted, got) != FileResult::Ok || got != wanted) return false;
    for (size_t from = sectorBytes; from <= wanted; from += sectorBytes) {
        const char* const at = end.data() + wanted - from;
        const auto head = read_head(at);
        if (!head || head->kind != List || sectors(*head) * sectorBytes != from) continue;
        const char* const list = at + headBytes;
        const uint32_t entries = head->length / listEntryBytes, all = head->key.version;
        if (head->length % listEntryBytes != 0 || sum_of(list, head->length) != head->sum) return false;
        // Each record takes a sector or more.
        if (all > format_.mostRecords || all < entries || all > part.size / sectorBytes || head->key.name > all) return false;
        make_room(shelf, entries);
        for (size_t i = 0; i < head->length; i += listEntryBytes) {
            const auto sector = static_cast<uint32_t>(number_at(list + i + 8, 2));
            if (sector >= part.size / sectorBytes) return false;
            shelf.records.push_back({static_cast<uint32_t>(number_at(list + i, 4)), static_cast<uint32_t>(number_at(list + i + 4, 4)),
                                     part.number << sectorBits_ | sector});
        }
        part.records = all;
        part.empty = static_cast<uint32_t>(head->key.name);
        return true;
    }
    return false;
}

// Goes on from head to head, and ends after some reads. Past anything else to the next good one. False when it can't be read.
bool Parts::scan(Shelf& shelf, Part& part) {
    const std::string path = path_of(shelf, part.number);
    const uint64_t size = std::min(part.size, format_.partBytes);
    auto& [at, row, good, skipped, recordsBefore, gapsBefore] = *shelf.scan;
    int reads = 0;
    std::string window(std::max(searchBytes, format_.readBytes), '\0');
    uint64_t from = 0;
    size_t held = 0;
    while (at + sectorBytes <= size) {
        if (at < from || at + sectorBytes > from + held) {
            if (reads++ == readsInStep) return true;
            from = at;
            if (read_file(path, at, window.data(), good ? format_.readBytes : window.size(), held) != FileResult::Ok) return false;
            if (held < sectorBytes) {  // it became shorter
                at = size;
                break;
            }
        }
        const auto record = read_head(window.data() + (at - from));
        if (!record || at + uint64_t{sectors(*record)} * sectorBytes > size) {
            good = false;
            skipped = true;
            at += sectorBytes;
            continue;
        }
        shelf.gaps = shelf.gaps || skipped;
        if (record->kind == Full || record->kind == Empty) {
            make_room(shelf, 1);
            shelf.records.push_back({record->key.index(), record->key.version, part.number << sectorBits_ | static_cast<uint32_t>(at / sectorBytes)});
            ++part.records;
            if (record->kind == Empty) ++part.empty;
        } else {
            good = false;  // its list is damaged
        }
        at += uint64_t{sectors(*record)} * sectorBytes;
    }
    return true;
}

// The later one of two with the same name is the newer one.
void Parts::finish(Shelf& shelf) {
    std::vector<Entry>& records = shelf.records;
    std::ranges::sort(records, {}, [](const Entry& entry) { return std::pair(entry.name, entry.place); });
    const auto older = [&](size_t i) { return i + 1 < records.size() && records[i + 1].name == records[i].name; };
    size_t kept = 0;
    for (size_t i = 0; i < records.size(); ++i)
        if (!older(i)) records[kept++] = records[i];
    records.resize(kept);
    if (records.capacity() > kept + kept / 8 + 32) records.shrink_to_fit();
    shelf.known = true;
}

// ---- Records

size_t Parts::saved(const std::string& origin, const std::string& name) {
    return static_cast<size_t>(std::ranges::count_if(shelf_of(origin, name).records, [](const Entry& one) { return one.version != damaged; }));
}

Parts::Known Parts::look(const std::string& origin, const std::string& name, const Key& key) {
    return away() ? Known::Away : last_known(origin, name, key);
}
Parts::Known Parts::last_known(const std::string& origin, const std::string& name, const Key& key) {
    Shelf& shelf = shelf_of(origin, name);
    const Entry* const entry = find(shelf, key);
    if (entry && entry->version == key.version) return Known::Here;
    return shelf.known ? Known::Missing : Known::Unread;
}

Parts::Read Parts::read(const std::string& origin, const std::string& name, const Key& key, std::string& data) {
    data.clear();
    Shelf& shelf = shelf_of(origin, name);
    Entry* const entry = away() ? nullptr : find(shelf, key);
    if (!entry || entry->version != key.version) return Read::Failed;
    const uint32_t number = part_at(*entry);
    const std::string path = path_of(shelf, number);
    const uint64_t at = uint64_t{sector_at(*entry)} * sectorBytes;

    size_t got = 0;
    data.resize(usualRead);
    FileResult result = read_file(path, at, data.data(), data.size(), got);
    const auto record = result == FileResult::Ok && got >= headBytes ? read_head(data.data()) : std::nullopt;
    bool good = record && record->key == key && (record->kind == Full || record->kind == Empty);
    if (good) {
        const size_t whole = headBytes + record->length;
        const Part* const part = part_of(shelf, number);
        good = part && at + uint64_t{sectors(*record)} * sectorBytes <= part->size;
        if (good && whole > got) {
            data.resize(whole);
            size_t more = 0;
            result = read_file(path, at + got, data.data() + got, whole - got, more);
            got += more;
        }
        good = good && got >= whole && sum_of(data.data() + headBytes, record->length) == record->sum;
        if (good) {
            data.resize(whole);
            data.erase(0, headBytes);
            return record->kind == Full ? Read::Ok : Read::None;
        }
    }
    data.clear();
    if (result == FileResult::Failed && away()) return Read::Failed;
    if (result == FileResult::Missing && shelf.known) forget_part(shelf, number);  // the player deleted it
    else entry->version = damaged;
    return Read::Failed;
}

Parts::Read Parts::read_near(const std::string& origin, const std::string& name, const Key& key, std::string& data, const std::vector<Key>& others,
                             std::vector<std::optional<std::string>>& more) {
    more.assign(others.size(), std::nullopt);
    data.clear();
    Shelf& shelf = shelf_of(origin, name);
    const auto here = [&](const Key& one) {
        const Entry* const entry = find(shelf, one);
        return entry && entry->version == one.version ? entry : nullptr;
    };
    const Entry* const entry = away() ? nullptr : here(key);
    if (!entry) return Read::Failed;
    const uint32_t number = part_at(*entry);
    const auto at_of = [&](const Entry& one) { return uint64_t{sector_at(one)} * sectorBytes; };
    uint64_t from = at_of(*entry), to = from + usualRead;
    for (const Key& other : others) {
        const Entry* const one = here(other);
        if (!one || part_at(*one) != number) continue;
        const uint64_t first = std::min(from, at_of(*one)), last = std::max(to, at_of(*one) + usualRead);
        if (last - first <= atOnce) from = first, to = last;
    }
    if (to - from <= usualRead) return read(origin, name, key, data);

    std::string window;
    size_t got = 0;
    try {
        window.resize(static_cast<size_t>(to - from));
    } catch (const std::bad_alloc&) {
        return read(origin, name, key, data);  // which needs less
    }
    if (read_file(path_of(shelf, number), from, window.data(), window.size(), got) != FileResult::Ok) return read(origin, name, key, data);
    const auto take = [&](const Entry* one, const Key& wanted, std::string& to_) {
        if (!one || part_at(*one) != number || at_of(*one) < from || at_of(*one) + headBytes > from + got) return false;
        const char* const at = window.data() + (at_of(*one) - from);
        const auto head = read_head(at);
        if (!head || head->kind != Full || head->key != wanted || at + headBytes + head->length > window.data() + got ||
            sum_of(at + headBytes, head->length) != head->sum)
            return false;
        to_.assign(at + headBytes, head->length);
        return true;
    };
    if (!take(entry, key, data)) return read(origin, name, key, data);  // a long one, an empty one, or it is damaged and this notes it
    for (size_t i = 0; i < others.size(); ++i)
        if (std::string one; take(here(others[i]), others[i], one)) more[i] = std::move(one);
    return Read::Ok;
}

void Parts::spoiled(const std::string& origin, const std::string& name, const Key& key) {
    if (Entry* const entry = find(shelf_of(origin, name), key); entry && entry->version == key.version) entry->version = damaged;
}

uint32_t Parts::version_of(const std::string& origin, const std::string& name, uint32_t record) {
    const Entry* const entry = find(shelf_of(origin, name), {record, 0});
    return entry ? entry->version : damaged;
}

std::vector<std::optional<std::string>> Parts::read_all(const std::string& origin, const std::string& name,
                                                        const std::vector<uint32_t>& records) {
    std::vector<std::optional<std::string>> all(records.size());
    Shelf& shelf = shelf_of(origin, name);
    if (away() || !shelf.known) return all;
    std::vector<std::pair<uint32_t, size_t>> places;  // and which one of `records` it is
    for (size_t i = 0; i < records.size(); ++i)
        if (const Entry* const entry = find(shelf, {records[i], 0}); entry && entry->version != damaged) places.emplace_back(entry->place, i);
    std::ranges::sort(places);
    std::string window;
    uint32_t number = 0;
    uint64_t from = 0;
    size_t held = 0;
    for (const auto& [place, i] : places) {
        const Key key{records[i], version_of(origin, name, records[i])};
        if (key.version == damaged) continue;  // its part has gone just now
        const uint64_t at = uint64_t{sector_at({.place = place})} * sectorBytes;
        const auto whole = [&]() -> std::optional<Head> {
            if (number != part_at({.place = place}) || at < from || at + headBytes > from + held) return {};
            auto head = read_head(window.data() + (at - from));
            return head && at + headBytes + head->length <= from + held ? head : std::nullopt;
        };
        std::optional<Head> head = whole();
        if (!head) {
            // From here to the last one that is near.
            const auto last = std::ranges::find_if(places | std::views::reverse, [&](const auto& other) {
                return part_at({.place = other.first}) == part_at({.place = place}) &&
                       (other.first - place) * sectorBytes + usualRead <= atOnce;
            });
            const size_t wanted = last == places.rend() || last->first < place ? usualRead : (last->first - place) * sectorBytes + usualRead;
            window.resize(std::max(window.size(), wanted));
            number = part_at({.place = place});
            from = at;
            if (read_file(path_of(shelf, number), at, window.data(), wanted, held) != FileResult::Ok) held = 0;
            if (away()) return all;
            head = whole();
        }
        const char* const data = window.data() + (at - from) + headBytes;
        if (head && head->key.index() == key.index() && head->key.version == key.version && head->kind == Full && sum_of(data, head->length) == head->sum) {
            all[i].emplace(data, head->length);
        } else if (std::string one; read(origin, name, key, one) == Read::Ok) {  // a long one. When it is damaged, this notes it
            all[i] = std::move(one);
        }
    }
    return all;
}

std::vector<uint32_t> Parts::unread(const std::string& origin, const std::string& name) {
    std::vector<uint32_t> numbers;
    for (const Part& part : shelf_of(origin, name).parts)
        if (part.unread) numbers.push_back(part.number);
    return numbers;
}

bool Parts::is_broken(const std::string& origin, const std::string& name) {
    return std::ranges::any_of(shelf_of(origin, name).parts, &Part::broken);
}

bool Parts::mend(const std::string& origin, const std::string& name) {
    Shelf& shelf = shelf_of(origin, name);
    if (away() || !shelf.known) return false;
    std::vector<uint32_t> broken;
    for (const Part& part : shelf.parts)
        if (part.broken) broken.push_back(part.number);
    for (const uint32_t part : broken) {
        if (!move_last(shelf, part, 0, true) || !shelf.known || !files_.remove(path_of(shelf, part))) return false;
        forget_part(shelf, part);
    }
    shelf.gaps = false;
    return true;
}

void Parts::keep_only(const std::string& origin, const std::string& name, const std::function<bool(uint32_t record)>& keeps) {
    Shelf& shelf = shelf_of(origin, name);
    if (shelf.known) std::erase_if(shelf.records, [&](const Entry& entry) { return !keeps(entry.name); });
}

Parts::Saved Parts::save(const std::string& origin, const std::string& name, const Key& key, std::string_view data, int row) {
    if (data.size() > format_.longest) return Saved::TooLong;
    return save_all(origin, name, {{key, std::string(data)}}, row);
}

Parts::Saved Parts::save_all(const std::string& origin, const std::string& name, const std::vector<Record>& records, int row) {
    if (std::ranges::any_of(records, [&](const Record& record) { return record.data.size() > format_.longest; })) return Saved::TooLong;
    const uint64_t now = seconds_();
    if (away() || (now < fullUntil_ && fullUntil_ - now <= pauseSeconds)) return Saved::Failed;
    Shelf& shelf = shelf_of(origin, name);
    const auto is_here = [&](const Record& record) {
        const Entry* const old = shelf.known ? find(shelf, record.key) : nullptr;
        return old && old->version == record.key.version;
    };
    if (std::ranges::all_of(records, is_here)) return Saved::Ok;
    uint64_t bytes = sectorBytes, free = 0;
    for (const Record& record : records)
        if (!is_here(record)) bytes += padded(headBytes + record.data.size());
    if (files_.free_bytes(folder_, free) != FileResult::Ok) return failed(), Saved::Failed;
    if (free < spareBytes + bytes) return Saved::NoRoom;
    if (!shelf.known) return Saved::Failed;

    std::vector<uint32_t> oldParts;
    for (const Record& record : records)
        if (const Entry* const old = find(shelf, record.key); old && old->version != record.key.version && !std::ranges::contains(oldParts, part_at(*old)))
            oldParts.push_back(part_at(*old));
    const Saved result = add_records(shelf, records, row);
    if (result == Saved::Ok)
        for (const uint32_t part : oldParts) remove_worn(shelf, part, row);
    return result;
}

// The one that this row goes on in, when it is as it was left. Null without one. When it isn't, the shelf is Unread again.
Parts::Part* Parts::open_part(Shelf& shelf, int row) {
    const auto open = std::ranges::find(shelf.parts, std::optional(row), &Part::open);
    if (open == shelf.parts.end()) return nullptr;
    uint64_t size = 0;
    const FileResult result = size_of(path_of(shelf, open->number), size);
    if (away()) return nullptr;
    if (result == FileResult::Ok && size == open->size && size > 0) return &*open;
    shelf = Shelf{.start = shelf.start};  // another program has changed or deleted it, or it was only begun when the memory ran out
    return nullptr;
}

// Those that aren't here. There is room for them.
Parts::Saved Parts::add_records(Shelf& shelf, const std::vector<Record>& records, int row) {
    Part* part = open_part(shelf, row);
    if (away() || !shelf.known) return Saved::Failed;
    make_room(shelf, records.size());  // so that nothing can throw once they are saved
    std::vector<Entry> added;
    added.reserve(records.size());
    for (size_t next = 0; next < records.size();) {
        std::string data;
        uint32_t number = part ? part->number : 0, empty = 0;
        uint64_t size = part ? part->size : 0;
        added.clear();
        const size_t first = next;
        for (; next < records.size() && data.size() < atOnce; ++next) {
            const auto& [key, content] = records[next];
            const Entry* const old = find(shelf, key);
            if (old && old->version == key.version) continue;
            const size_t bytes = padded(headBytes + content.size());
            // The newer one of two records has to be in the later part.
            const bool fits = size + bytes + listSectors_ * sectorBytes <= format_.partBytes &&
                              (part ? part->records : 0) + added.size() < format_.mostRecords && (!old || part_at(*old) <= number);
            if (part && !fits) break;
            if (!part) {
                number = shelf.parts.empty() ? 1 : shelf.parts.back().number + 1;
                if (number >= 1u << (32 - sectorBits_)) return Saved::NoRoom;
                shelf.parts.push_back({.number = number, .open = row});
                part = &shelf.parts.back();
                data = head_of({Start, {static_cast<uint64_t>(row), format_.version}, 0, sum_of("", 0)});
                fill_sector(data);
                size = data.size();
            }
            if (data.empty()) data.reserve(sectorBytes + bytes);
            added.push_back({key.index(), key.version, number << sectorBits_ | static_cast<uint32_t>(size / sectorBytes)});
            data += head_of({content.empty() ? Empty : Full, key, static_cast<uint32_t>(content.size()), sum_of(content.data(), content.size())});
            data += content;
            fill_sector(data);
            size += bytes;
            empty += content.empty();
        }
        if (added.empty()) {
            if (next < records.size() && next == first) {  // full
                close_part(shelf, *part);
                part = nullptr;
            }
            continue;
        }
        if (!add(shelf, *part, data)) {
            fullUntil_ = seconds_() + pauseSeconds;
            if (part->size == 0) shelf.parts.pop_back();
            return Saved::Failed;
        }
        part->records += static_cast<uint32_t>(added.size());
        part->empty += empty;
        for (const Entry& entry : added) put(shelf, entry);
    }
    return Saved::Ok;
}

// False when it isn't surely on the drive. Then nothing more is added to this part, unless it is as it was.
bool Parts::add(Shelf& shelf, Part& part, const std::string& data) {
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

// With the list of its records, and in its head how many were added and how many of those are empty. Without it, when that fails,
// it is only slower to read.
void Parts::close_part(Shelf& shelf, Part& part) {
    std::string list;
    for (const Entry& entry : shelf.records) {
        if (part_at(entry) != part.number) continue;
        put_number(list, entry.name, 4);
        put_number(list, entry.version, 4);
        put_number(list, sector_at(entry), 2);
    }
    std::string data = head_of({List, {part.empty, part.records}, static_cast<uint32_t>(list.size()), sum_of(list.data(), list.size())}) + list;
    fill_sector(data);
    add(shelf, part, data);
    part.open.reset();
}

// Deletes a part of which hardly anything is left. Without movesLast those few records are loaded again.
void Parts::remove_worn(Shelf& shelf, uint32_t number, int row) {
    const Part* const part = part_of(shelf, number);
    if (!part || part->open || live(shelf, number) * 4 >= part->records) return;
    if (format_.movesLast && !move_last(shelf, number, row, false)) return;
    if (files_.remove(path_of(shelf, number))) forget_part(shelf, number);
}

// Saves what is left in this part once more, in the open one, and an empty record for what is damaged. False when it has to stay.
// unreadToo: what can't be read counts as damaged.
bool Parts::move_last(Shelf& shelf, uint32_t number, int row, bool unreadToo) {
    uint64_t free = 0;
    if (files_.free_bytes(folder_, free) != FileResult::Ok || free < spareBytes + format_.partBytes) return false;
    std::vector<Entry> left;
    std::ranges::copy_if(shelf.records, std::back_inserter(left), [&](const Entry& entry) { return part_at(entry) == number; });
    std::ranges::sort(left, {}, &Entry::place);
    // Those that aren't in the open part yet, when it ends early.
    struct Undo {
        Shelf& shelf;
        const std::vector<Entry>& left;
        ~Undo() {
            for (const Entry& entry : left)
                if (Entry* const now = find(shelf, {entry.name, 0}); now && now->place == entry.place) now->version = entry.version;
        }
    } const undo{shelf, left};
    const std::string path = path_of(shelf, number);
    std::string data;
    for (size_t next = 0; next < left.size();) {
        std::vector<Record> records;
        for (size_t bytes = 0; next < left.size() && bytes < atOnce; ++next) {
            const Entry& entry = left[next];
            size_t got = 0, whole = 0;
            std::optional<Head> head;
            if (entry.version != damaged) {
                const uint64_t at = uint64_t{sector_at(entry)} * sectorBytes;
                data.resize(headBytes + format_.longest);
                FileResult result = read_file(path, at, data.data(), usualRead, got);
                if (result == FileResult::Ok && got >= headBytes) head = read_head(data.data());
                whole = head ? headBytes + head->length : 0;
                if (whole > got) {
                    size_t more = 0;
                    result = read_file(path, at + got, data.data() + got, whole - got, more);
                    got += more;
                }
                if (away() || (result != FileResult::Ok && !unreadToo)) return false;
            }
            Entry* const now = find(shelf, {entry.name, 0});
            if (!now) continue;
            const bool good = head && got >= whole && head->key.index() == entry.name && head->key.version == entry.version &&
                              sum_of(data.data() + headBytes, head->length) == head->sum;
            if (good) records.push_back({head->key, data.substr(headBytes, head->length)});
            else records.push_back({{entry.name, 1}, ""});
            now->version = damaged;  // so that it is saved again
            bytes += whole;
        }
        if (add_records(shelf, records, row) != Saved::Ok) return false;
    }
    return true;
}

// ---- All of them

Parts::Taken Parts::taken() const {
    Taken all;
    for (const auto& [name, shelf] : shelves_)
        for (const Part& part : shelf.parts) {
            if (part.records == 0) continue;  // another version's
            const uint64_t empty = uint64_t{part.empty} * sectorBytes;  // they say nothing about what the others take
            all.bytes += part.size - std::min(part.size, empty);
            all.records += part.records - part.empty;
        }
    return all;
}

// Of the app's own. False when they can't be read.
bool Parts::server_folders(std::vector<std::string>& folders) {
    std::vector<std::string> names;
    if (files_.list(folder_, names) == FileResult::Failed) return false;
    for (const std::string& name : names)
        if (name.size() == 16 && lower(name).find_first_not_of("0123456789abcdef") == name.npos) folders.push_back(folder_ + "/" + name);
    return true;
}

// The parts in a server's folder. False when it can't be read.
// others: and what Format::others names.
bool Parts::files_below(const std::string& folder, std::vector<std::string>& paths, bool others) {
    std::vector<std::string> names;
    if (files_.list(folder, names) == FileResult::Failed) return false;
    for (const std::string& name : names)
        if (lower(name).ends_with(format_.ending) || (others && format_.others && format_.others(lower(name)))) paths.push_back(folder + "/" + name);
    return true;
}

// All servers' parts. False when they can't be read.
bool Parts::list_all(std::vector<std::string>& paths) {
    std::vector<std::string> servers;
    return server_folders(servers) && std::ranges::all_of(servers, [&](const std::string& server) { return files_below(server, paths, true); });
}

bool Parts::remove_old() {
    if (away()) return false;
    if (!toLookAt_) {
        std::vector<std::string> servers, paths;
        if (!server_folders(servers)) return failed();
        for (const std::string& server : servers)
            if (!files_below(server, paths, false) && !drive_answers()) return failed();
        toLookAt_ = std::move(paths);
    }
    if (toLookAt_->empty()) return false;
    const std::string& path = toLookAt_->back();
    char sector[sectorBytes];
    size_t got = 0;
    uint64_t size = 0;
    FileResult result = read_file(path, 0, sector, sizeof sector, got);
    if (result == FileResult::Ok) result = size_of(path, size);
    if (away()) return false;
    if (result == FileResult::Ok) {
        const auto start = got == sectorBytes ? read_head(sector) : std::nullopt;
        const bool old = start && start->kind == Start ? start->key.version < format_.version : !format_.mends;
        // A shelf that is being read finds out by itself that it is gone.
        if (old && files_.remove(path)) used_ -= std::min(used_, size);
    }
    toLookAt_->pop_back();
    return true;
}

bool Parts::count() {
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

bool Parts::remove_folder(const std::string& folder, const std::function<bool()>& goesOn) {
    std::vector<std::string> paths;
    bool all = files_below(folder, paths, true);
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

bool Parts::remove_server(const std::string& origin, const std::function<bool()>& goesOn) {
    if (origin == origin_) shelves_.clear();
    return remove_folder(server_folder(origin), goesOn);
}

bool Parts::remove_all(const std::function<bool()>& goesOn) {
    shelves_.clear();
    std::vector<std::string> servers;
    bool all = server_folders(servers);
    for (const std::string& server : servers) all = remove_folder(server, goesOn) && all;
    return all;
}

#ifdef RB_PSP
bool Parts::remove_shelf(const std::string& origin, const std::string& name) {
    Shelf now{.start = shelf_of(origin, name).start};
    // Whatever is left is read again.
    std::erase_if(shelves_, [&](const auto& one) { return one.second.start == now.start; });
    if (away() || !list_parts(now)) return false;
    bool all = true;
    for (const Part& part : now.parts) {
        const std::string path = path_of(now, part.number);
        uint64_t size = 0;
        files_.size(path, size);
        if (files_.remove(path)) used_ -= std::min(used_, size);
        else all = false;
    }
    return all;
}
#endif

size_t Parts::index_bytes() const {
    size_t bytes = 0;
    for (const auto& [name, shelf] : shelves_) bytes += shelf.records.capacity() * sizeof(Entry) + shelf.parts.capacity() * sizeof(Part);
    return bytes;
}

}  // namespace rb

#include "../core/source/zip.hpp"
#include "check.hpp"
#include "memory_files.hpp"
#include "short_memory.hpp"

#include <zlib.h>

#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

using rb::Zip;
using rb::ZipEntry;

namespace {

const std::string path = "/dev_hdd0/ROMS/gb/game.zip";
constexpr uint32_t full32 = 0xffffffff;

std::string little(uint64_t value, int bytes) {
    std::string result;
    for (int i = 0; i < bytes; ++i) result += static_cast<char>(i < 8 ? value >> (8 * i) : 0);
    return result;
}

std::string deflated(const std::string& data) {
    z_stream stream{};
    if (deflateInit2(&stream, 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) throw std::runtime_error("deflateInit2");
    std::string result(deflateBound(&stream, static_cast<uLong>(data.size())), '\0');
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.data()));
    stream.avail_in = static_cast<uInt>(data.size());
    stream.next_out = reinterpret_cast<Bytef*>(result.data());
    stream.avail_out = static_cast<uInt>(result.size());
    const int code = deflate(&stream, Z_FINISH);
    result.resize(stream.total_out);
    deflateEnd(&stream);
    if (code != Z_STREAM_END) throw std::runtime_error("deflate");
    return result;
}

// Bytes that deflate can't make much smaller, the same on each run.
std::string noise(size_t size) {
    std::string result;
    uint32_t state = 1;
    while (result.size() < size) {
        state = state * 1664525 + 1013904223;
        result += static_cast<char>(state >> 24);
    }
    return result;
}

struct Item {
    std::string name, data;
    int method = 8;
    int flags = 0;
    bool descriptor = false;  // the header in front has no sizes and no CRC
    bool zip64 = false;
    std::string extra = {};       // of the header in front
    std::string listExtra = {};   // of the list, before the zip64 field
    std::string entryComment = {};
    // What the zip says instead of the truth.
    std::optional<uint64_t> size = {}, packed = {}, at = {};
    std::optional<uint32_t> crc = {};
    std::optional<int> frontMethod = {}, frontFlags = {};  // only in the header in front
    int disk = 0;
    std::string rest = {};  // after the packed data, and counted with it
};
struct Shape {
    std::string comment = {};
    bool zip64 = false;
    std::optional<uint64_t> count = {}, listSize = {}, listAt = {};
    int disk = 0, disks = 1;
    std::string gap = {};  // between the list and the end
};

std::string make(const std::vector<Item>& items, const Shape& shape = {}) {
    std::string zip, list;
    for (const Item& item : items) {
        const std::string packed = (item.method == 8 ? deflated(item.data) : item.data) + item.rest;
        const uint64_t size = item.size.value_or(item.data.size()), packedSize = item.packed.value_or(packed.size());
        const uint64_t at = item.at.value_or(zip.size());
        const auto crc = item.crc.value_or(static_cast<uint32_t>(
            crc32(0, reinterpret_cast<const Bytef*>(item.data.data()), static_cast<uInt>(item.data.size()))));
        const int flags = item.flags | (item.descriptor ? 8 : 0);
        const std::string big = item.zip64 ? little(1, 2) + little(16, 2) + little(size, 8) + little(packedSize, 8) : "";
        const auto sizes = [&](bool known) {
            if (!known) return little(0, 12);
            return little(crc, 4) + (item.zip64 ? little(full32, 4) + little(full32, 4) : little(packedSize, 4) + little(size, 4));
        };
        zip += "PK\x03\x04" + little(20, 2) + little(static_cast<uint64_t>(item.frontFlags.value_or(flags)), 2) +
               little(static_cast<uint64_t>(item.frontMethod.value_or(item.method)), 2) + little(0, 4) + sizes(!item.descriptor) +
               little(item.name.size(), 2) + little(big.size() + item.extra.size(), 2) + item.name + big + item.extra + packed;
        if (item.descriptor) zip += "PK\x07\x08" + little(crc, 4) + little(packedSize, 4) + little(size, 4);

        const std::string listBig =
            item.zip64 ? little(1, 2) + little(24, 2) + little(size, 8) + little(packedSize, 8) + little(at, 8) : "";
        list += "PK\x01\x02" + little(20, 2) + little(20, 2) + little(static_cast<uint64_t>(flags), 2) +
                little(static_cast<uint64_t>(item.method), 2) + little(0, 4) + sizes(true) + little(item.name.size(), 2) +
                little(item.listExtra.size() + listBig.size(), 2) + little(item.entryComment.size(), 2) +
                little(static_cast<uint64_t>(item.disk), 2) + little(0, 6) +
                little(item.zip64 ? full32 : at, 4) + item.name + item.listExtra + listBig + item.entryComment;
    }
    const uint64_t count = shape.count.value_or(items.size()), listSize = shape.listSize.value_or(list.size());
    const uint64_t listAt = shape.listAt.value_or(zip.size());
    const auto disk = static_cast<uint64_t>(shape.disk);
    zip += list + shape.gap;
    if (shape.zip64) {
        const uint64_t record = zip.size();
        zip += "PK\x06\x06" + little(44, 8) + little(45, 2) + little(45, 2) + little(disk, 4) + little(0, 4) + little(count, 8) +
               little(count, 8) + little(listSize, 8) + little(listAt, 8);
        zip += "PK\x06\x07" + little(0, 4) + little(record, 8) + little(static_cast<uint64_t>(shape.disks), 4);
        zip += "PK\x05\x06" + little(~0ull, 8) + little(~0ull, 8);
    } else {
        zip += "PK\x05\x06" + little(disk, 2) + little(0, 2) + little(count, 2) + little(count, 2) + little(listSize, 4) + little(listAt, 4);
    }
    return zip + little(shape.comment.size(), 2) + shape.comment;
}

MemoryFiles with(const std::string& zip) {
    MemoryFiles files;
    files.files[path].data = zip;
    return files;
}

struct Listed {
    Zip result;
    std::vector<ZipEntry> entries;
};
Listed list(const std::string& zip) {
    MemoryFiles files = with(zip);
    Listed listed{Zip::Ok, {{"old", 1, 1, 1, 1, 1}}};
    listed.result = rb::list_zip(files, path, listed.entries);
    CHECK(listed.result == Zip::Ok || listed.entries.empty());
    return listed;
}
struct Unpacked {
    Zip result;
    std::string data;
};
Unpacked unpack(rb::Files& files, const ZipEntry& entry) {
    Unpacked unpacked{Zip::Ok, ""};
    unpacked.result = rb::unpack(
        files, path, entry,
        [&](std::string_view part) {
            CHECK(!part.empty() && part.size() <= 65536);
            unpacked.data += part;
            return true;
        },
        [&](uint64_t bytes) {
            CHECK(bytes == unpacked.data.size());
            return true;
        });
    CHECK(unpacked.data.size() <= entry.size);
    return unpacked;
}
// The first file of the zip.
Unpacked first(const std::string& zip) {
    const Listed listed = list(zip);
    if (listed.result != Zip::Ok || listed.entries.empty()) return {listed.result, "not listed"};
    MemoryFiles files = with(zip);
    return unpack(files, listed.entries[0]);
}
// All files are there with their names and content.
bool holds(const std::string& zip, const std::vector<Item>& items) {
    const Listed listed = list(zip);
    if (listed.result != Zip::Ok || listed.entries.size() != items.size()) return false;
    MemoryFiles files = with(zip);
    for (size_t i = 0; i < items.size(); ++i) {
        const ZipEntry& entry = listed.entries[i];
        if (entry.name != items[i].name || entry.size != items[i].data.size() || entry.method != items[i].method) return false;
        const Unpacked unpacked = unpack(files, entry);
        if (unpacked.result != Zip::Ok || unpacked.data != items[i].data) return false;
    }
    return true;
}

const Item stored{.name = "stored.gb", .data = "a stored game", .method = 0};
const Item packed{.name = "packed.gb", .data = "a packed game, a packed game, a packed game"};
const Item folder{.name = "folder/", .data = "", .method = 0};

// Small zips with every kind of field.
std::vector<std::string> small_zips() {
    Item late = packed, big = packed;
    late.descriptor = true;
    big.zip64 = true;
    return {make({stored, folder, late}, {.comment = "hi"}), make({big, stored}, {.zip64 = true})};
}

}  // namespace

TEST(stored_and_deflated) {
    CHECK(holds(make({stored}), {stored}));
    CHECK(holds(make({packed}), {packed}));
    CHECK(list(make({})).result == Zip::Ok);
    CHECK(list(make({})).entries.empty());
}

TEST(large_files_come_in_blocks) {
    // Sizes around the edges of the blocks, with data that shrinks well and data that doesn't.
    for (const size_t size : {65535u, 65536u, 65537u, 131072u, 1000000u}) {
        for (const int method : {0, 8}) {
            const Item loud{.name = "loud.gba", .data = noise(size), .method = method};
            const Item quiet{.name = "quiet.gba", .data = std::string(size, 'q'), .method = method};
            CHECK(holds(make({loud, quiet}), {loud, quiet}));
        }
    }
}

TEST(files_and_folders) {
    const Item inside{.name = "folder/inside.gb", .data = "inside"}, windows{.name = "other\\", .data = "", .method = 0};
    CHECK(holds(make({folder, stored, inside, windows, packed}), {stored, inside, packed}));
}

TEST(a_long_list) {
    std::vector<Item> items;
    for (int i = 0; i < 3000; ++i)
        items.push_back({.name = std::to_string(i) + ".gb", .data = std::to_string(i), .method = i % 2 * 8,
                         .listExtra = little(0x7777, 2) + little(20, 2) + std::string(20, 'x'), .entryComment = std::string(i % 50, 'c')});
    CHECK(holds(make(items), items));
    // Each part of an entry may have 65535 bytes.
    Item wide{.name = std::string(65532, 'n') + ".gb", .data = "wide", .extra = little(0x7777, 2) + little(65531, 2) + std::string(65531, 'x'),
              .entryComment = std::string(65535, 'c')};
    wide.listExtra = wide.extra;
    CHECK(holds(make({wide, stored, wide}), {wide, stored, wide}));
    // Names that end just before, at and after the end of the 64 KB that are read at once.
    for (size_t size = 65536 - 46 - 1; size <= 65536 - 46 + 1; ++size) {
        const Item edge{.name = std::string(size, 'e'), .data = "edge"};
        CHECK(holds(make({edge, wide}), {edge, wide}));
    }
}

TEST(comment_at_the_end) {
    for (const size_t size : {1u, 21u, 22u, 59978u, 59979u, 60000u, 65514u, 65535u})
        CHECK(holds(make({stored, packed}, {.comment = std::string(size, 'c')}), {stored, packed}));
    CHECK(holds(make({stored}, {.comment = std::string(65535, 'P')}), {stored}));
    // The mark of the end again, inside the comment.
    CHECK(holds(make({stored}, {.comment = "PK\x05\x06" + std::string(100, 'c')}), {stored}));
}

TEST(sizes_only_in_the_list) {
    Item late = packed, lateStored = stored;
    late.descriptor = lateStored.descriptor = true;
    CHECK(holds(make({late, lateStored, late}), {late, lateStored, late}));
}

TEST(zip64) {
    Item big = packed, bigStored = stored;
    big.zip64 = bigStored.zip64 = true;
    bigStored.listExtra = little(0x5455, 2) + little(5, 2) + "times";  // another field first
    CHECK(holds(make({big, bigStored}, {.zip64 = true}), {big, bigStored}));
    CHECK(holds(make({big, stored}), {big, stored}));
    CHECK(holds(make({stored, packed}, {.comment = "hi", .zip64 = true}), {stored, packed}));
    // More than 4 GB. It isn't in this file.
    big.size = big.packed = 5ull << 30;
    CHECK(list(make({big})).result == Zip::Damaged);
    big.packed.reset();
    const Listed listed = list(make({big}));
    CHECK(listed.result == Zip::Ok && listed.entries[0].size == 5ull << 30);
    CHECK(first(make({big})).result == Zip::Damaged);
    // The number that means "look in the zip64 field", without that field.
    Item lost = packed;
    lost.size = full32;
    CHECK(list(make({lost})).result == Zip::Damaged);
    lost.listExtra = little(1, 2) + little(4, 2) + little(1, 4);
    CHECK(list(make({lost})).result == Zip::Damaged);
}

// The field has only the numbers that are missing in the entry itself.
TEST(zip64_for_some_numbers) {
    const std::string plain = make({stored, packed});
    const ZipEntry real = list(plain).entries.at(1);
    for (int missing = 1; missing < 16; ++missing) {
        Item item = packed;
        std::string numbers;
        if (missing & 1) item.size = full32, numbers += little(real.size, 8);
        if (missing & 2) item.packed = full32, numbers += little(real.packed, 8);
        if (missing & 4) item.at = full32, numbers += little(real.at, 8);
        if (missing & 8) item.disk = 0xffff, numbers += little(0, 4);
        const auto zip_with = [&](const std::string& field) {
            item.listExtra = little(1, 2) + little(field.size(), 2) + field;
            return make({stored, item});
        };
        CHECK(holds(zip_with(numbers), {stored, packed}));
        CHECK(list(zip_with(numbers.substr(0, numbers.size() - 1))).result == Zip::Damaged);
        CHECK(list(zip_with("")).result == Zip::Damaged);
    }
    Item part = packed;
    part.disk = 0xffff;
    part.listExtra = little(1, 2) + little(4, 2) + little(1, 4);
    CHECK(list(make({part})).result == Zip::Unsupported);
    part.disk = 1;
    CHECK(list(make({part})).result == Zip::Unsupported);
}

TEST(empty_file) {
    for (const int method : {0, 8}) {
        const Item empty{.name = "empty.gb", .data = "", .method = method};
        CHECK(holds(make({empty, stored}), {empty, stored}));
    }
}

TEST(names) {
    const auto name = [](const std::string& raw, int flags) {
        const Listed listed = list(make({{.name = raw, .data = "x", .flags = flags}}));
        return listed.entries.empty() ? "not listed" : listed.entries[0].name;
    };
    CHECK(name("Pok\xc3\xa9.gb", 0x800) == "Pok\xc3\xa9.gb");
    CHECK(name("Pok\xc3\xa9.gb", 0) == "Pok\xc3\xa9.gb");  // some programs don't set the mark for UTF-8
    CHECK(name("Pok\x82.gb", 0) == "Pok\xc3\xa9.gb");
    CHECK(name("Pok\x82.gb", 0x800) == "Pok\xc3\xa9.gb");  // and some set it wrongly
    CHECK(name("\x80\x9b\x9e\xb0\xdb\xe0\xe3\xfe\xff", 0) == "Ç¢₧░█απ■\u00a0");
    // Not UTF-8: too long a form, half of a pair, beyond the last character, cut off.
    CHECK(name("\xc0\xaf", 0x800) == "└»");
    CHECK(name("\xe0\x80\xaf", 0x800) == "αÇ»");
    CHECK(name("\xf0\x80\x80\xaf", 0x800) == "≡ÇÇ»");
    CHECK(name("\xf5\x80\x80\x80", 0x800) == "⌡ÇÇÇ");
    CHECK(name("\xed\xa0\x80", 0x800) == "φáÇ");
    CHECK(name("\xf4\x90\x80\x80", 0x800) == "⌠ÉÇÇ");
    CHECK(name("a\xe2\x82", 0x800) == "aΓé");
    CHECK(name("\xf0\x9f\x8e\xae.gb", 0x800) == "\xf0\x9f\x8e\xae.gb");
    CHECK(name("../../up.gb", 0) == "../../up.gb");  // only a name: the caller never makes a path from it
    CHECK(list(make({{.name = std::string("a\0.gb", 5), .data = "x"}})).result == Zip::Damaged);
    CHECK(list(make({{.name = "", .data = "x"}})).result == Zip::Damaged);
}

TEST(cut_off_anywhere) {
    for (const std::string& zip : small_zips()) {
        CHECK(list(zip).result == Zip::Ok);
        for (size_t size = 0; size < zip.size(); ++size) CHECK(list(zip.substr(0, size)).result == Zip::Damaged);
        // Cut between listing and unpacking.
        const Listed listed = list(zip);
        for (size_t size = 0; size < zip.size(); ++size) {
            MemoryFiles files = with(zip.substr(0, size));
            for (const ZipEntry& entry : listed.entries) {
                const Unpacked unpacked = unpack(files, entry);
                const bool cut = size < entry.at + 30 + entry.name.size() + entry.packed;
                CHECK(unpacked.result == Zip::Damaged || (!cut && unpacked.result == Zip::Ok));
            }
        }
    }
}

TEST(any_byte_changed) {
    const std::vector<std::string> contents{stored.data, packed.data, ""};
    for (const std::string& zip : small_zips()) {
        int fine = 0, refused = 0;
        std::string changed = zip;
        for (size_t at = 0; at < zip.size(); ++at) {
            for (const int change : {1, 2, 4, 8, 16, 32, 64, 128, 255}) {
                changed[at] = static_cast<char>(zip[at] ^ change);
                MemoryFiles files = with(changed);
                std::vector<ZipEntry> entries;
                const Zip result = rb::list_zip(files, path, entries);
                CHECK(result == Zip::Ok || result == Zip::Damaged || result == Zip::Unsupported);
                for (const ZipEntry& entry : entries) {
                    const Unpacked unpacked = unpack(files, entry);
                    ++(unpacked.result == Zip::Ok ? fine : refused);
                    if (unpacked.result == Zip::Ok) CHECK(std::ranges::find(contents, unpacked.data) != contents.end());
                    else CHECK(unpacked.result == Zip::Damaged || unpacked.result == Zip::Unsupported);
                }
            }
            changed[at] = zip[at];
        }
        CHECK(fine > 0 && refused > 0);
    }
}

TEST(wrong_numbers) {
    for (Item item : {stored, packed}) {
        const Item good = item;
        const uint64_t size = good.data.size();
        item.crc = 12345;
        CHECK(first(make({item})).result == Zip::Damaged);
        for (const uint64_t wrong : {uint64_t{0}, size - 1, size + 1, uint64_t{full32 - 1}}) {
            item = good;
            item.size = wrong;
            CHECK(first(make({item})).result == Zip::Damaged);  // unpack() above also checks that no byte too many came out
        }
        item = good;
        item.packed = 5;
        CHECK(first(make({item})).result == Zip::Damaged);
        item = good;
        item.frontMethod = 8 - item.method;
        CHECK(first(make({item})).result == Zip::Damaged);
    }
    // A bomb: much more than stated.
    Item bomb{.name = "bomb.gb", .data = std::string(5000000, 'b')};
    bomb.size = 1000;
    const Unpacked unpacked = first(make({bomb}));
    CHECK(unpacked.result == Zip::Damaged && unpacked.data.empty());
}

TEST(places_outside_or_overlapping) {
    const uint64_t second = 30 + stored.name.size() + stored.data.size();
    Item item = packed;
    CHECK(holds(make({stored, item}), {stored, item}));
    for (const uint64_t at : {uint64_t{0}, second - 1, second + 1, uint64_t{1000}, uint64_t{full32 - 1}}) {
        item.at = at;
        CHECK(list(make({stored, item})).result == Zip::Damaged);
    }
    // Inside the file, but no entry starts there.
    Item wrong = stored;
    wrong.at = 1;
    wrong.packed = wrong.size = 5;
    CHECK(first(make({wrong})).result == Zip::Damaged);
    // A header takes its fixed part and the name also when there is no data: no other entry may start in it.
    const Item bare{.name = "a", .data = "", .method = 0};
    for (uint64_t at = 0; at <= 31; ++at) {
        Item inside = bare;
        inside.at = at;
        CHECK(list(make({bare, inside, stored})).result == (at < 31 ? Zip::Damaged : Zip::Ok));
    }
    // The same file many times.
    std::vector<Item> same(100, stored);
    for (Item& one : same) one.at = 0;
    CHECK(list(make(same)).result == Zip::Damaged);
    // Numbers that are too large to add.
    for (const uint64_t large : {~0ull, ~0ull - 29, 1ull << 63}) {
        Item far = packed;
        far.zip64 = true;
        far.at = large;
        CHECK(list(make({far})).result == Zip::Damaged);
        far.at.reset();
        far.packed = large;
        CHECK(list(make({far})).result == Zip::Damaged);
        CHECK(list(make({stored}, {.zip64 = true, .listAt = large})).result == Zip::Damaged);
        CHECK(list(make({stored}, {.zip64 = true, .listSize = large})).result == Zip::Damaged);
        MemoryFiles files = with(make({stored}));
        CHECK(unpack(files, {"far", 13, 13, large, 0, 0}).result == Zip::Damaged);
        CHECK(unpack(files, {"far", large, large, 0, 0, 0}).result == Zip::Damaged);
    }
    CHECK(list(make({stored}, {.gap = "gap"})).result == Zip::Damaged);
}

TEST(wrong_count) {
    for (const bool zip64 : {false, true}) {
        CHECK(list(make({stored, packed}, {.zip64 = zip64, .count = 1})).result == Zip::Damaged);
        CHECK(list(make({stored, packed}, {.zip64 = zip64, .count = 3})).result == Zip::Damaged);
    }
    CHECK(list(make({stored}, {.count = 65535})).result == Zip::Damaged);
    CHECK(list(make({stored}, {.zip64 = true, .count = 1000000})).result == Zip::Damaged);
    CHECK(list(make({stored}, {.zip64 = true, .count = ~0ull})).result == Zip::Damaged);
}

TEST(too_large_a_list) {
    std::vector<Item> items(10000, {.name = "a", .data = "", .method = 0});
    CHECK(list(make(items)).entries.size() == 10000);
    items.push_back(items[0]);
    CHECK(list(make(items)).result == Zip::Unsupported);
    // One entry has up to 46 + 1 + 65535 bytes in the list.
    items.assign(63, {.name = "a", .data = "", .method = 0, .entryComment = std::string(65535, 'c')});
    CHECK(list(make(items)).entries.size() == 63);
    items.push_back(items[0]);
    CHECK(list(make(items)).result == Zip::Unsupported);
}

TEST(unsupported) {
    // The first file can't be unpacked, but the second one can.
    Item locked = packed, other = packed;
    locked.flags = 1;
    for (const int method : {1, 6, 9, 12, 14, 93, 99}) {
        other.method = method;
        CHECK(first(make({other, stored})).result == Zip::Unsupported);
    }
    CHECK(first(make({locked, stored})).result == Zip::Unsupported);
    const std::string zip = make({locked, stored});
    MemoryFiles files = with(zip);
    CHECK(unpack(files, list(zip).entries.at(1)).data == stored.data);
    // Encrypted stored files are longer than they were.
    Item lockedStored = stored;
    lockedStored.flags = 1;
    lockedStored.size = 1;
    CHECK(first(make({lockedStored})).result == Zip::Unsupported);
    // What counts is the header in front of the data: 1 is encrypted, 64 strongly encrypted, 32 a patch.
    for (Item item : {stored, packed}) {
        for (const int flags : {1, 64, 32}) {
            item.frontFlags = flags;
            CHECK(first(make({item})).result == Zip::Unsupported);
        }
        item.flags = 1;
        item.frontFlags = 0;
        CHECK(first(make({item})).data == item.data);
    }
    // Several parts.
    CHECK(list(make({stored}, {.disk = 1})).result == Zip::Unsupported);
    CHECK(list(make({stored}, {.zip64 = true, .disk = 1})).result == Zip::Unsupported);
    CHECK(list(make({stored}, {.zip64 = true, .disks = 2})).result == Zip::Unsupported);
}

TEST(failed_reads) {
    const std::string zip = make({{.name = "loud.gba", .data = noise(200000)}, stored}, {.comment = std::string(65535, 'c'), .zip64 = true});
    const ZipEntry entry = list(zip).entries.at(0);
    int listing = 0, unpacking = 0;
    for (int at = 1;; ++at) {
        MemoryFiles files = with(zip);
        files.failAt = at;
        std::vector<ZipEntry> entries;
        const Zip result = rb::list_zip(files, path, entries);
        if (files.calls < at) break;
        CHECK(result == Zip::Unreadable && entries.empty());
        listing = at;
    }
    for (int at = 1;; ++at) {
        MemoryFiles files = with(zip);
        files.failAt = at;
        const Zip result = unpack(files, entry).result;
        if (files.calls < at) break;
        CHECK(result == Zip::Unreadable);
        unpacking = at;
    }
    CHECK(listing >= 3 && unpacking >= 5);
    MemoryFiles none;
    std::vector<ZipEntry> entries;
    CHECK(rb::list_zip(none, path, entries) == Zip::Unreadable);
    CHECK(unpack(none, entry).result == Zip::Unreadable);
}

TEST(failed_or_short_reads_anywhere) {
    // Names and extra fields so long that each needs a read of its own.
    const std::string field = little(0x7777, 2) + little(65000, 2) + std::string(65000, 'x');
    Item wide{.name = std::string(65535, 'n'), .data = noise(200000), .entryComment = std::string(65000, 'c')};
    wide.zip64 = true;
    wide.listExtra = field;
    for (const int method : {0, 8}) {
        wide.method = method;
        const std::string zip = make({wide, wide});
        const ZipEntry entry = list(zip).entries.at(1);
        // What happens at one read, the others work. Returns the result, or nothing when there are fewer reads.
        const auto result_with = [&](int at, bool listing, const std::function<void(MemoryFiles&)>& change) -> std::optional<Zip> {
            MemoryFiles files = with(zip);
            int reads = 0;
            files.before = [&](std::string_view call, const std::string&) {
                if (call == "read" && ++reads == at) change(files);
            };
            std::vector<ZipEntry> entries;
            const Zip result = listing ? rb::list_zip(files, path, entries) : unpack(files, entry).result;
            CHECK(entries.empty() || reads < at);
            return reads < at ? std::nullopt : std::optional(result);
        };
        for (const bool listing : {true, false}) {
            int at = 1;
            while (const auto result = result_with(at, listing, [](MemoryFiles& files) { files.failAt = files.calls + 1; })) {
                CHECK(*result == Zip::Unreadable);
                // The file became shorter since its size was asked: nothing is left at this place, or a part.
                CHECK(result_with(at, listing, [](MemoryFiles& files) { files.files[path].data.clear(); }) == Zip::Damaged);
                ++at;
            }
            CHECK(at > (listing ? 6 : 4));
        }
        // Only the last byte of a read is missing.
        const uint64_t data = entry.at + 30 + entry.name.size() + 20;
        for (const auto& [at, end] : {std::pair<int, uint64_t>{1, entry.at + 30}, {2, data + 65536}, {3, data + 131072}, {5, data + entry.packed}})
            CHECK(result_with(at, false, [&](MemoryFiles& files) { files.files[path].data.resize(end - 1); }) == Zip::Damaged);
        CHECK(result_with(1, true, [](MemoryFiles& files) { files.files[path].data.pop_back(); }) == Zip::Damaged);
    }
}

// Bytes that belong to the file's packed data but come after the end of its deflate stream are ignored.
TEST(bytes_after_the_stream) {
    for (const size_t size : {1u, 100000u}) {
        Item item = packed;
        item.rest = noise(size);
        CHECK(holds(make({item, stored}), {packed, stored}));
        item.crc = 12345;
        CHECK(first(make({item})).result == Zip::Damaged);
    }
    Item item = stored;
    item.rest = "x";
    CHECK(first(make({item})).result == Zip::Damaged);
}

TEST(stopped_or_not_saved) {
    for (const int method : {0, 8}) {
        const std::string data = noise(200000), zip = make({{.name = "loud.gba", .data = data, .method = method}});
        const ZipEntry entry = list(zip).entries.at(0);
        MemoryFiles files = with(zip);
        for (const size_t limit : {0u, 1u, 100000u}) {
            std::string got;
            const auto save = [&](std::string_view part) {
                got += part;
                return true;
            };
            CHECK(rb::unpack(files, path, entry, save, [&](uint64_t bytes) { return bytes < limit; }) == Zip::Stopped);
            CHECK(got.size() >= limit && got.size() < limit + 65536 && data.starts_with(got));
            got.clear();
            const auto full = [&](std::string_view part) {
                got += part;
                return got.size() <= limit;
            };
            CHECK(rb::unpack(files, path, entry, full, [](uint64_t) { return true; }) == Zip::NotSaved);
            CHECK(got.size() > limit && got.size() <= limit + 65536);
        }
        bool thrown = false;
        try {
            rb::unpack(files, path, entry, [](std::string_view) -> bool { throw std::runtime_error("full"); }, [](uint64_t) { return true; });
        } catch (const std::runtime_error&) {
            thrown = true;
        }
        CHECK(thrown);
    }
}

// The address sanitizer reports at the end what was not given back.
TEST(short_memory) {
    const std::vector<Item> items{{.name = std::string(100, 'n') + "\x82.gb", .data = noise(100000)}, stored, packed};
    const std::string zip = make(items);
    MemoryFiles files = with(zip);
    int listing = 0, unpacking = 0;
    const auto runs_out = [](int good, const auto& act) {
        const ShortMemory memory(good);
        try {
            act();
        } catch (const std::bad_alloc&) {
            return true;
        }
        CHECK(!ShortMemory::failed());
        return false;
    };
    std::vector<ZipEntry> entries;
    Zip result = Zip::Damaged;
    while (runs_out(listing, [&] { result = rb::list_zip(files, path, entries); })) {
        CHECK(entries.empty());
        ++listing;
    }
    CHECK(result == Zip::Ok && entries.size() == 3 && listing >= 4);
    if (entries.empty()) return;
    uint64_t bytes = 0;
    const std::function<bool(std::string_view)> sink = [&](std::string_view part) {
        bytes += part.size();
        return true;
    };
    const std::function<bool(uint64_t)> on = [](uint64_t) { return true; };
    while (runs_out(unpacking, [&] { result = rb::unpack(files, path, entries[0], sink, on); })) {
        CHECK(bytes == 0);
        ++unpacking;
    }
    CHECK(result == Zip::Ok && bytes == 100000 && unpacking >= 1);
}

TEST_MAIN

#include "zip.hpp"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <utility>

// Written from the public description of the format, PKWARE's APPNOTE.TXT. All numbers are little-endian and may be lies.
namespace rb {
namespace {

constexpr size_t blockBytes = 64 * 1024;
constexpr uint64_t mostEntries = 10000;
constexpr uint64_t mostListBytes = 4 * 1024 * 1024;

// The fixed parts of the headers, and their marks.
constexpr size_t fileBytes = 30, listBytes = 46, endBytes = 22, end64Bytes = 56, locatorBytes = 20;
constexpr uint32_t fileMark = 0x04034b50, listMark = 0x02014b50, endMark = 0x06054b50, end64Mark = 0x06064b50,
                   locatorMark = 0x07064b50;

// These mean that the number is in a zip64 field.
constexpr uint32_t in64 = 0xffffffff;
constexpr uint16_t in64Short = 0xffff;

uint64_t number(const char* from, int bytes) {
    uint64_t value = 0;
    while (bytes-- > 0) value = value << 8 | static_cast<uint8_t>(from[bytes]);
    return value;
}
uint16_t two(const char* from) { return static_cast<uint16_t>(number(from, 2)); }
uint32_t four(const char* from) { return static_cast<uint32_t>(number(from, 4)); }
uint64_t eight(const char* from) { return number(from, 8); }

Zip read_all(Files& files, const std::string& path, uint64_t offset, char* buffer, size_t length) {
    size_t got = 0;
    if (files.read(path, offset, buffer, length, got) != FileResult::Ok) return Zip::Unreadable;
    return got == length ? Zip::Ok : Zip::Damaged;
}

// Shows parts of the file. Parts near each other need only one read.
class Window {
public:
    Window(Files& files, const std::string& path)
        : files_(files), path_(path), buffer_(std::make_unique_for_overwrite<char[]>(blockBytes)) {
        if (files_.size(path_, size_) != FileResult::Ok) problem_ = Zip::Unreadable;
    }

    uint64_t size() const { return size_; }
    // Why show() returned null.
    Zip problem() const { return problem_; }

    // At most 64 KB. They stay until the next call. Null when they can't be read or aren't all inside the file.
    const char* show(uint64_t offset, size_t length) {
        if (problem_ != Zip::Ok) return nullptr;
        if (offset > size_ || length > size_ - offset) {
            problem_ = Zip::Damaged;
            return nullptr;
        }
        if (offset < from_ || offset + length > from_ + held_) {
            from_ = offset;
            held_ = static_cast<size_t>(std::min<uint64_t>(blockBytes, size_ - offset));
            problem_ = read_all(files_, path_, offset, buffer_.get(), held_);
            if (problem_ != Zip::Ok) return nullptr;
        }
        return buffer_.get() + (offset - from_);
    }

private:
    Files& files_;
    const std::string& path_;
    const std::unique_ptr<char[]> buffer_;
    uint64_t size_ = 0, from_ = 0;
    size_t held_ = 0;
    Zip problem_ = Zip::Ok;
};

// ---- Names

bool is_utf8(std::string_view text) {
    for (size_t i = 0; i < text.size();) {
        const auto first = static_cast<uint8_t>(text[i++]);
        if (first < 0x80) continue;
        const int more = first >= 0xf0 ? 3 : first >= 0xe0 ? 2 : 1;
        if (first < 0xc2 || first > 0xf4 || text.size() - i < static_cast<size_t>(more)) return false;
        uint32_t code = first & (0x3f >> more);
        for (int k = 0; k < more; ++k) {
            const auto next = static_cast<uint8_t>(text[i++]);
            if ((next & 0xc0) != 0x80) return false;
            code = code << 6 | (next & 0x3f);
        }
        if (code < (more == 3 ? 0x10000u : more == 2 ? 0x800u : 0x80u) || code > 0x10ffff || (code >= 0xd800 && code < 0xe000)) return false;
    }
    return true;
}

// The characters 0x80 to 0xff of the old DOS code page 437.
constexpr char16_t dosCharacters[] =
    u"ÇüéâäàåçêëèïîìÄÅÉæÆôöòûùÿÖÜ¢£¥₧ƒáíóúñÑªº¿⌐¬½¼¡«»░▒▓│┤╡╢╖╕╣║╗╝╜╛┐└┴┬├─┼╞╟╚╔╩╦╠═╬╧╨╤╥╙╘╒╓╫╪┘┌█▄▌▐▀αßΓπΣσµτΦΘΩδ∞φε∩≡±≥≤⌠⌡÷≈°∙·√ⁿ²■\u00a0";
static_assert(std::size(dosCharacters) == 128 + 1);

// Programs set the mark for UTF-8 wrongly in both directions, so the bytes decide.
std::string readable(std::string name) {
    if (is_utf8(name)) return name;
    std::string text;
    for (const char c : name) {
        const auto byte = static_cast<uint8_t>(c);
        const uint32_t code = byte < 0x80 ? byte : dosCharacters[byte - 0x80];
        if (code < 0x80) {
            text += c;
        } else if (code < 0x800) {
            text += static_cast<char>(0xc0 | code >> 6);
            text += static_cast<char>(0x80 | (code & 0x3f));
        } else {
            text += static_cast<char>(0xe0 | code >> 12);
            text += static_cast<char>(0x80 | (code >> 6 & 0x3f));
            text += static_cast<char>(0x80 | (code & 0x3f));
        }
    }
    return text;
}

// ---- The list of files, which stands at the zip's end

struct List {
    uint64_t at = 0, end = 0, count = 0;
};

// The end header is the last thing in the file, except for a comment of up to 65535 bytes. So search backwards for a mark whose
// comment ends with the file.
Zip find_end(Window& file, uint64_t& at) {
    if (file.size() < endBytes) return Zip::Damaged;
    const uint64_t last = file.size() - endBytes, first = last - std::min<uint64_t>(last, 0xffff);
    for (uint64_t high = last + 1; high > first;) {
        const uint64_t low = high - std::min<uint64_t>(high - first, blockBytes - endBytes);
        const char* const bytes = file.show(low, static_cast<size_t>(high - low) + endBytes - 1);
        if (!bytes) return file.problem();
        for (at = high; at-- > low;) {
            const char* const header = bytes + (at - low);
            if (four(header) == endMark && two(header + 20) == last - at) return Zip::Ok;
        }
        high = low;
    }
    return Zip::Damaged;
}

Zip find_list(Window& file, List& list) {
    uint64_t end = 0;
    if (const Zip found = find_end(file, end); found != Zip::Ok) return found;
    const char* bytes = file.show(end, endBytes);
    if (!bytes) return file.problem();
    uint32_t disk = two(bytes + 4), listDisk = two(bytes + 6);
    uint64_t here = two(bytes + 8), size = four(bytes + 12);
    list = {four(bytes + 16), end, two(bytes + 10)};

    // A zip64 has a second end header with larger numbers, and between the two its locator.
    if (end >= locatorBytes) {
        bytes = file.show(end - locatorBytes, locatorBytes);
        if (!bytes) return file.problem();
        if (four(bytes) == locatorMark) {
            const uint64_t at = eight(bytes + 8), room = end - locatorBytes;
            if (four(bytes + 4) != 0 || four(bytes + 16) > 1) return Zip::Unsupported;
            if (at > room || room - at < end64Bytes) return Zip::Damaged;
            bytes = file.show(at, end64Bytes);
            if (!bytes) return file.problem();
            if (four(bytes) != end64Mark) return Zip::Damaged;
            if (disk == in64Short) disk = four(bytes + 16);
            if (listDisk == in64Short) listDisk = four(bytes + 20);
            if (here == in64Short) here = eight(bytes + 24);
            if (list.count == in64Short) list.count = eight(bytes + 32);
            if (size == in64) size = eight(bytes + 40);
            if (list.at == in64) list.at = eight(bytes + 48);
            list.end = at;
        }
    }
    if (disk != 0 || listDisk != 0 || here != list.count) return Zip::Unsupported;
    if (size > list.end || list.end - size != list.at || list.count > size / listBytes) return Zip::Damaged;
    return size > mostListBytes || list.count > mostEntries ? Zip::Unsupported : Zip::Ok;
}

// The zip64 field among an entry's extra fields.
std::string_view field64(std::string_view extra) {
    while (extra.size() >= 4) {
        const uint16_t id = two(extra.data()), size = two(extra.data() + 2);
        extra.remove_prefix(4);
        if (id == 1) return extra.substr(0, size);
        extra.remove_prefix(std::min<size_t>(size, extra.size()));
    }
    return {};
}

// Reads the entry at `at` and moves `at` behind it. rawName gets the length of the name in the zip.
Zip read_entry(Window& file, uint64_t& at, uint64_t end, ZipEntry& entry, size_t& rawName) {
    if (end - at < listBytes) return Zip::Damaged;
    const char* bytes = file.show(at, listBytes);
    if (!bytes) return file.problem();
    if (four(bytes) != listMark) return Zip::Damaged;
    entry.method = two(bytes + 10);
    entry.crc = four(bytes + 16);
    entry.packed = four(bytes + 20);
    entry.size = four(bytes + 24);
    rawName = two(bytes + 28);
    const size_t extra = two(bytes + 30), comment = two(bytes + 32);
    uint32_t disk = two(bytes + 34);
    entry.at = four(bytes + 42);
    if (end - at - listBytes < rawName + extra + comment) return Zip::Damaged;
    at += listBytes;

    bytes = file.show(at, rawName);
    if (!bytes) return file.problem();
    std::string name(bytes, rawName);
    if (name.empty() || name.contains('\0')) return Zip::Damaged;
    entry.name = readable(std::move(name));
    at += rawName;

    if (entry.size == in64 || entry.packed == in64 || entry.at == in64 || disk == in64Short) {
        bytes = file.show(at, extra);
        if (!bytes) return file.problem();
        // It holds only the numbers that are missing, in this order.
        std::string_view field = field64({bytes, extra});
        for (uint64_t* const value : {&entry.size, &entry.packed, &entry.at}) {
            if (*value != in64) continue;
            if (field.size() < 8) return Zip::Damaged;
            *value = eight(field.data());
            field.remove_prefix(8);
        }
        if (disk == in64Short) {
            if (field.size() < 4) return Zip::Damaged;
            disk = four(field.data());
        }
    }
    at += extra + comment;
    return disk == 0 ? Zip::Ok : Zip::Unsupported;
}

// ---- Unpacking

// All the memory that unpacking takes. zlib's part has a fixed size too: it takes about 7 KB (10 KB on a 64-bit PC) and a
// window of 32 KB. So all of it comes at once and goes at once, whatever happens.
struct Memory {
    char in[blockBytes], out[blockBytes];
    alignas(std::max_align_t) char zlib[48 * 1024];
    size_t used;
};
voidpf take(voidpf from, uInt items, uInt size) {
    Memory& memory = *static_cast<Memory*>(from);
    constexpr size_t step = alignof(std::max_align_t);
    static_assert(sizeof memory.zlib % step == 0);
    const uint64_t bytes = (uint64_t{items} * size + step - 1) / step * step;
    if (bytes > sizeof memory.zlib - memory.used) return nullptr;
    char* const result = memory.zlib + memory.used;
    memory.used += static_cast<size_t>(bytes);
    return result;
}
void give_back(voidpf, voidpf) {}

}  // namespace

Zip list_zip(Files& files, const std::string& path, std::vector<ZipEntry>& entries) {
    entries.clear();
    Window file(files, path);
    if (file.problem() != Zip::Ok) return file.problem();
    List list;
    if (const Zip found = find_list(file, list); found != Zip::Ok) return found;

    std::vector<ZipEntry> result;
    std::vector<std::pair<uint64_t, uint64_t>> places;  // start and end of each entry, also of folders
    uint64_t at = list.at;
    for (uint64_t i = 0; i < list.count; ++i) {
        ZipEntry entry{};
        size_t rawName = 0;
        if (const Zip read = read_entry(file, at, list.end, entry, rawName); read != Zip::Ok) return read;
        // The header in front of the data can be longer than this. unpack looks there.
        const uint64_t header = fileBytes + rawName;
        if (entry.at > list.at || list.at - entry.at < header || list.at - entry.at - header < entry.packed) return Zip::Damaged;
        places.emplace_back(entry.at, entry.at + header + entry.packed);
        if (!entry.name.ends_with('/') && !entry.name.ends_with('\\')) result.push_back(std::move(entry));
    }
    if (at != list.end) return Zip::Damaged;
    std::ranges::sort(places);
    for (size_t i = 1; i < places.size(); ++i)
        if (places[i].first < places[i - 1].second) return Zip::Damaged;
    entries = std::move(result);
    return Zip::Ok;
}

Zip unpack(Files& files, const std::string& path, const ZipEntry& entry, const std::function<bool(std::string_view)>& sink,
           const std::function<bool(uint64_t)>& keepGoing) {
    if (entry.method != 0 && entry.method != Z_DEFLATED) return Zip::Unsupported;
    uint64_t fileSize = 0;
    if (files.size(path, fileSize) != FileResult::Ok) return Zip::Unreadable;
    std::array<char, fileBytes> header;
    if (entry.at > fileSize || fileSize - entry.at < fileBytes) return Zip::Damaged;
    if (const Zip read = read_all(files, path, entry.at, header.data(), header.size()); read != Zip::Ok) return read;
    if (four(&header[0]) != fileMark) return Zip::Damaged;
    constexpr uint16_t encrypted = 1 << 0 | 1 << 6, patch = 1 << 5;
    if (two(&header[6]) & (encrypted | patch)) return Zip::Unsupported;
    // The list's sizes and CRC count: here they can be missing.
    const uint64_t start = entry.at + fileBytes + two(&header[26]) + two(&header[28]);
    if (two(&header[8]) != entry.method || start > fileSize || fileSize - start < entry.packed) return Zip::Damaged;
    if (entry.method == 0 && entry.packed != entry.size) return Zip::Damaged;

    const auto memory = std::make_unique_for_overwrite<Memory>();
    memory->used = 0;
    uint64_t taken = 0, done = 0;
    uLong crc = crc32(0, nullptr, 0);
    const auto next_block = [&](size_t& length) {
        length = static_cast<size_t>(std::min<uint64_t>(blockBytes, entry.packed - taken));
        const Zip read = read_all(files, path, start + taken, memory->in, length);
        taken += length;
        return read;
    };
    const auto pass_on = [&](const char* data, size_t length) {
        if (length > entry.size - done) return Zip::Damaged;
        if (length == 0) return Zip::Ok;
        crc = crc32(crc, reinterpret_cast<const Bytef*>(data), static_cast<uInt>(length));
        done += length;
        return sink({data, length}) ? Zip::Ok : Zip::NotSaved;
    };

    if (entry.method == 0) {
        while (taken < entry.packed) {
            if (!keepGoing(done)) return Zip::Stopped;
            size_t length = 0;
            if (const Zip read = next_block(length); read != Zip::Ok) return read;
            if (const Zip passed = pass_on(memory->in, length); passed != Zip::Ok) return passed;
        }
    } else {
        // No inflateEnd: it would only give back what is in `memory`.
        z_stream stream{};
        stream.zalloc = take;
        stream.zfree = give_back;
        stream.opaque = memory.get();
        // Not Ok, here or as Z_MEM_ERROR below, only with another zlib that needs more of `memory`.
        if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) return Zip::Unreadable;
        for (int code = Z_OK; code != Z_STREAM_END;) {
            if (!keepGoing(done)) return Zip::Stopped;
            if (stream.avail_in == 0 && taken < entry.packed) {
                size_t length = 0;
                if (const Zip read = next_block(length); read != Zip::Ok) return read;
                stream.next_in = reinterpret_cast<Bytef*>(memory->in);
                stream.avail_in = static_cast<uInt>(length);
            }
            stream.next_out = reinterpret_cast<Bytef*>(memory->out);
            stream.avail_out = blockBytes;
            // Without more input or output this is Z_BUF_ERROR, so a cut stream ends the loop.
            code = inflate(&stream, Z_NO_FLUSH);
            if (code == Z_MEM_ERROR) return Zip::Unreadable;
            if (code != Z_OK && code != Z_STREAM_END) return Zip::Damaged;
            if (const Zip passed = pass_on(memory->out, blockBytes - stream.avail_out); passed != Zip::Ok) return passed;
        }
    }
    return done == entry.size && static_cast<uint32_t>(crc) == entry.crc ? Zip::Ok : Zip::Damaged;
}

}  // namespace rb

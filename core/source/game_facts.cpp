#include "game_facts.hpp"

#ifdef RB_PSP
#include "place_names.hpp"
#include "sfo.hpp"
#include "text.hpp"

#include <zlib.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <new>
#include <string_view>
#include <utility>

namespace rb {
namespace {

constexpr size_t sector = 2048, largestSfo = 64 << 10, largestFolder = 32 * sector;

uint32_t little(std::string_view data, size_t at) {
    uint32_t value = 0;
    for (size_t i = 4; i-- > 0;) value = value << 8 | static_cast<uint8_t>(data[at + i]);
    return value;
}

// A file, or the disc in it. After Failed nothing is known; what isn't there or is damaged is simply not read.
class Source {
public:
    explicit Source(Files& files, const std::string& path) : files_(files), path_(path) {}
    virtual ~Source() = default;
    bool failed = false;

    // Up to so many bytes, fewer at the end or where it is damaged.
    virtual std::string read(uint64_t from, size_t bytes) { return raw(from, bytes); }

protected:
    std::string raw(uint64_t from, size_t bytes) {
        std::string data(bytes, '\0');
        size_t got = 0;
        const FileResult result = failed ? FileResult::Failed : files_.read(path_, from, data.data(), bytes, got);
        failed = failed || result == FileResult::Failed;
        data.resize(result == FileResult::Ok ? got : 0);
        return data;
    }

private:
    Files& files_;
    const std::string& path_;
};

// A .cso: blocks that are packed one by one, and before them where each one is. A set highest bit: that block isn't packed.
class Cso final : public Source {
public:
    static constexpr size_t headBytes = 24;
    Cso(Files& files, const std::string& path, std::string_view head)
        : Source(files, path), bytes_(little(head, 8) | uint64_t{little(head, 12)} << 32), block_(little(head, 16)), shift_(static_cast<uint8_t>(head[21])) {
        good_ = block_ >= sector && block_ <= largestBlock && std::has_single_bit(block_) && shift_ < 16 && static_cast<uint8_t>(head[20]) < 2;
    }
    std::string read(uint64_t from, size_t bytes) override {
        std::string data;
        while (good_ && data.size() < bytes && from < bytes_) {
            const auto number = from / block_;
            if (number != number_) {
                now_ = block(number);
                number_ = number;
            }
            const size_t skip = static_cast<size_t>(from % block_);
            if (now_.size() <= skip) break;
            const std::string_view part = std::string_view(now_).substr(skip, bytes - data.size());
            data += part;
            from += part.size();
            if (skip + part.size() < now_.size()) break;
        }
        return data;
    }

private:
    static constexpr uint32_t largestBlock = 64 << 10, plain = 0x80000000;

    std::string block(uint64_t number) {
        const std::string places = raw(headBytes + number * 4, 8);
        if (places.size() < 8) return {};
        const uint32_t first = little(places, 0);
        const uint64_t at = uint64_t{first & ~plain} << shift_, end = uint64_t{little(places, 4) & ~plain} << shift_;
        const auto size = static_cast<size_t>(std::min<uint64_t>(block_, bytes_ - number * block_));
        // A packed one can be a little larger than what is in it, and ends with up to 1 << shift_ bytes that don't count.
        if (end <= at || end - at > uint64_t{block_} + block_ / 8 + (1u << shift_)) return {};
        std::string packed = raw(at, static_cast<size_t>(end - at));
        if (first & plain) {
            packed.resize(std::min(packed.size(), size));
            return packed;
        }
        std::string data(size, '\0');
        z_stream stream = {};
        if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) throw std::bad_alloc();
        stream.next_in = reinterpret_cast<Bytef*>(packed.data());
        stream.avail_in = static_cast<uInt>(packed.size());
        stream.next_out = reinterpret_cast<Bytef*>(data.data());
        stream.avail_out = static_cast<uInt>(data.size());
        const int result = inflate(&stream, Z_FINISH);
        const size_t left = stream.avail_out;
        inflateEnd(&stream);
        if (result != Z_STREAM_END && result != Z_BUF_ERROR && result != Z_OK) return {};
        data.resize(size - left);
        return data;
    }

    const uint64_t bytes_;
    const uint32_t block_;
    const uint8_t shift_;
    bool good_ = false;
    uint64_t number_ = UINT64_MAX;
    std::string now_;
};

struct Part {
    uint64_t at = 0;
    size_t bytes = 0;  // 0: there is none
};

// ISO 9660. The entry with this name in a folder of the disc.
Part find_on_disc(Source& disc, const Part& folder, std::string_view name, bool isFolder) {
    const size_t bytes = std::min(folder.bytes, largestFolder);
    for (size_t done = 0; done < bytes; done += sector) {
        const std::string data = disc.read(folder.at + done, sector);
        // An entry never goes over the end of its sector. After the last one there are zeros.
        for (size_t at = 0; at + 33 < data.size();) {
            const size_t length = static_cast<uint8_t>(data[at]), letters = static_cast<uint8_t>(data[at + 32]);
            if (length < 34 || at + length > data.size() || 33 + letters > length) break;
            std::string_view found = std::string_view(data).substr(at + 33, letters);
            found = found.substr(0, found.find(';'));  // a file's has its version
            if (same_text(found, name) && ((data[at + 25] & 2) != 0) == isFolder)
                return {uint64_t{little(data, at + 2)} * sector, little(data, at + 10)};
            at += length;
        }
        if (data.size() < sector) break;
    }
    return {};
}
Part on_disc(Source& disc, std::string_view name) {
    const std::string head = disc.read(16 * sector, sector);
    if (head.size() < 190 || head.compare(0, 6, "\1CD001") != 0) return {};
    const Part game = find_on_disc(disc, {uint64_t{little(head, 158)} * sector, little(head, 166)}, "PSP_GAME", true);
    return game.bytes == 0 ? Part{} : find_on_disc(disc, game, name, false);
}
// The first two parts of an EBOOT.PBP.
Part in_eboot(Source& file, bool picture) {
    const std::string head = file.read(0, 20);
    if (head.size() < 20 || !head.starts_with(std::string_view("\0PBP", 4))) return {};
    const uint32_t first = little(head, picture ? 12 : 8), end = little(head, picture ? 16 : 12);
    return end > first ? Part{first, end - first} : Part{};
}

// Only what is wholly there, and not too large.
std::optional<std::string> read_part(Files& files, const std::string& path, bool picture) {
    const auto read = [&](Source& source, const Part& part) -> std::optional<std::string> {
        std::string data;
        if (part.bytes > 0 && part.bytes <= (picture ? largestPicture : largestSfo)) data = source.read(part.at, part.bytes);
        if (source.failed) return {};
        if (data.size() != part.bytes) data.clear();
        return data;
    };
    const std::string_view name = picture ? "ICON0.PNG" : "PARAM.SFO";
    Source file(files, path);
    if (!has_word(discEndings, lower(ending_of(path)))) return read(file, in_eboot(file, picture));
    const std::string head = file.read(0, Cso::headBytes);
    if (head.size() == Cso::headBytes && head.starts_with("CISO")) {
        Cso disc(files, path, head);
        return read(disc, on_disc(disc, name));
    }
    return read(file, on_disc(file, name));
}

}  // namespace

std::optional<GameFacts> facts_of(Files& files, const std::string& file) {
    const std::optional<std::string> data = read_part(files, file, false);
    if (!data) return {};
    std::optional<Sfo> sfo = read_psp_sfo(*data);
    if (!sfo) return GameFacts();
    return GameFacts{std::move(sfo->title), std::move(sfo->category), std::move(sfo->discId)};
}

std::optional<std::string> picture_of(Files& files, const std::string& file) { return read_part(files, file, true); }

}  // namespace rb
#endif

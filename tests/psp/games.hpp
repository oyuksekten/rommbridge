// Made-up games as they are on a memory stick.
#pragma once
#include <zlib.h>

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

inline std::string little(uint32_t value, int bytes) {
    std::string text;
    for (int i = 0; i < bytes; ++i) text += static_cast<char>(value >> (8 * i) & 255);
    return text;
}

inline std::string an_sfo(const std::vector<std::pair<std::string, std::string>>& values) {
    std::string entries, keys, data;
    for (const auto& [key, value] : values) {
        entries += little(static_cast<uint32_t>(keys.size()), 2) + little(0x0204, 2) + little(static_cast<uint32_t>(value.size()) + 1, 4) +
                   little(static_cast<uint32_t>(value.size()) + 1, 4) + little(static_cast<uint32_t>(data.size()), 4);
        keys += key + '\0';
        data += value + '\0';
    }
    const uint32_t keysAt = 20 + static_cast<uint32_t>(entries.size()), dataAt = keysAt + static_cast<uint32_t>(keys.size());
    return std::string("\0PSF", 4) + little(0x101, 4) + little(keysAt, 4) + little(dataAt, 4) + little(static_cast<uint32_t>(values.size()), 4) +
           entries + keys + data;
}
// An EBOOT.PBP with these values in its PARAM.SFO, and nothing after it but the start of a picture.
inline std::string a_pbp(const std::vector<std::pair<std::string, std::string>>& values) {
    const std::string sfo = an_sfo(values);
    std::string pbp = std::string("\0PBP", 4) + little(0x10000, 4) + little(40, 4);
    for (int i = 0; i < 7; ++i) pbp += little(40 + static_cast<uint32_t>(sfo.size()), 4);
    return pbp + sfo;
}
inline std::string an_eboot(const std::string& category, const std::string& id = "", const std::string& title = "Alpha") {
    return a_pbp({{"CATEGORY", category}, {"DISC_ID", id}, {"TITLE", title}}) + "picture";
}
inline std::string an_iso(const std::string& id, size_t size = 0x9000) {
    std::string iso(size, '\0');
    iso.replace(0x8373, id.size(), id);
    return iso;
}
// The same with a whole picture.
inline std::string an_eboot_with(const std::string& category, const std::string& title, const std::string& picture) {
    const std::string sfo = an_sfo({{"CATEGORY", category}, {"TITLE", title}});
    std::string pbp = std::string("\0PBP", 4) + little(0x10000, 4) + little(40, 4) + little(40 + static_cast<uint32_t>(sfo.size()), 4);
    for (int i = 0; i < 6; ++i) pbp += little(static_cast<uint32_t>(40 + sfo.size() + picture.size()), 4);
    return pbp + sfo + picture + "the rest";
}

// A disc image as a PSP's is: its folder PSP_GAME has PARAM.SFO and ICON0.PNG. An empty one isn't there.
struct ADisc {
    std::string sfo = {}, picture = {}, id = {};
    size_t gameFolderAt = 23, filesAt = 24;  // sectors
};
inline std::string an_entry(const std::string& name, size_t sector, size_t bytes, bool folder) {
    std::string entry(33, '\0');
    entry += name;
    if (entry.size() % 2 == 1) entry += '\0';
    entry[0] = static_cast<char>(entry.size());
    entry.replace(2, 4, little(static_cast<uint32_t>(sector), 4));
    entry.replace(10, 4, little(static_cast<uint32_t>(bytes), 4));
    entry[25] = folder ? 2 : 0;
    entry[32] = static_cast<char>(name.size());
    return entry;
}
inline std::string a_disc(const ADisc& disc) {
    constexpr size_t sector = 2048, rootAt = 22;
    const size_t pictureAt = disc.filesAt + (disc.sfo.size() + sector - 1) / sector;
    std::string iso((pictureAt + (disc.picture.size() + sector - 1) / sector + 1) * sector, '\0');
    const auto put = [&](size_t at, const std::string& data) { iso.replace(at, data.size(), data); };
    put(16 * sector, "\1CD001\1");
    put(16 * sector + 156, an_entry(std::string(1, '\0'), rootAt, sector, true));
    put(0x8373, disc.id);
    const std::string dots = an_entry(std::string(1, '\0'), rootAt, sector, true) + an_entry("\1", rootAt, sector, true);
    put(rootAt * sector, dots + an_entry("PSP_GAME", disc.gameFolderAt, sector, true) + an_entry("UMD_DATA.BIN;1", 5, 48, false));
    put(disc.gameFolderAt * sector, dots + (disc.picture.empty() ? "" : an_entry("ICON0.PNG", pictureAt, disc.picture.size(), false)) +
                                        (disc.sfo.empty() ? "" : an_entry("PARAM.SFO", disc.filesAt, disc.sfo.size(), false)) +
                                        an_entry("SYSDIR", 5, sector, true));
    put(disc.filesAt * sector, disc.sfo);
    put(pictureAt * sector, disc.picture);
    return iso;
}
inline std::string a_named_disc(const std::string& title, const std::string& id = "", const std::string& picture = "") {
    return a_disc({.sfo = an_sfo({{"CATEGORY", "UG"}, {"TITLE", title}}), .picture = picture, .id = id});
}
// Packed as a .cso: each second block stays as it is.
inline std::string a_cso(const std::string& iso, uint32_t block = 2048, int shift = 0) {
    const size_t blocks = (iso.size() + block - 1) / block;
    std::string data, places;
    const size_t start = 24 + (blocks + 1) * 4;
    const auto fill = [&] { data.resize(((start + data.size() + (size_t{1} << shift) - 1) >> shift << shift) - start); };
    fill();
    for (size_t i = 0; i < blocks; ++i) {
        const std::string part = iso.substr(i * block, block);
        const auto at = static_cast<uint32_t>((start + data.size()) >> shift);
        if (i % 2 == 1) {
            places += little(at | 0x80000000u, 4);
            data += part;
        } else {
            places += little(at, 4);
            z_stream stream = {};
            deflateInit2(&stream, 9, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY);
            std::string packed(deflateBound(&stream, part.size()), '\0');
            stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(part.data()));
            stream.avail_in = static_cast<uInt>(part.size());
            stream.next_out = reinterpret_cast<Bytef*>(packed.data());
            stream.avail_out = static_cast<uInt>(packed.size());
            deflate(&stream, Z_FINISH);
            packed.resize(stream.total_out);
            deflateEnd(&stream);
            data += packed;
        }
        fill();
    }
    places += little(static_cast<uint32_t>((start + data.size()) >> shift), 4);
    return "CISO" + little(24, 4) + little(static_cast<uint32_t>(iso.size()), 4) + little(0, 4) + little(block, 4) + '\1' + static_cast<char>(shift) +
           std::string(2, '\0') + places + data;
}

// Made-up games as they are on a memory stick.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

inline std::string little(uint32_t value, int bytes) {
    std::string text;
    for (int i = 0; i < bytes; ++i) text += static_cast<char>(value >> (8 * i) & 255);
    return text;
}

// An EBOOT.PBP with these values in its PARAM.SFO, and nothing after it but the start of a picture.
inline std::string a_pbp(const std::vector<std::pair<std::string, std::string>>& values) {
    std::string entries, keys, data;
    for (const auto& [key, value] : values) {
        entries += little(static_cast<uint32_t>(keys.size()), 2) + little(0x0204, 2) + little(static_cast<uint32_t>(value.size()) + 1, 4) +
                   little(static_cast<uint32_t>(value.size()) + 1, 4) + little(static_cast<uint32_t>(data.size()), 4);
        keys += key + '\0';
        data += value + '\0';
    }
    const uint32_t keysAt = 20 + static_cast<uint32_t>(entries.size()), dataAt = keysAt + static_cast<uint32_t>(keys.size());
    const std::string sfo = std::string("\0PSF", 4) + little(0x101, 4) + little(keysAt, 4) + little(dataAt, 4) +
                            little(static_cast<uint32_t>(values.size()), 4) + entries + keys + data;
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

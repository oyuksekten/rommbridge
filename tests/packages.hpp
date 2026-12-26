// Made-up PS4 and PS5 packages: only the parts that say what one is.
#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

#include "psp/games.hpp"  // little()

inline std::string big(uint64_t value, int bytes = 4) {
    std::string text;
    for (int i = bytes; i-- > 0;) text += static_cast<char>(value >> (8 * i) & 255);
    return text;
}

// A bare PARAM.SFO with these texts and numbers.
inline std::string an_sfo(const std::vector<std::pair<std::string, std::string>>& texts,
                          const std::vector<std::pair<std::string, uint32_t>>& numbers = {}) {
    std::string entries, keys, data;
    const auto add = [&](const std::string& key, uint32_t format, const std::string& value) {
        entries += little(static_cast<uint32_t>(keys.size()), 2) + little(format, 2) + little(static_cast<uint32_t>(value.size()), 4) +
                   little(static_cast<uint32_t>(value.size()), 4) + little(static_cast<uint32_t>(data.size()), 4);
        keys += key + '\0';
        data += value;
    };
    for (const auto& [key, value] : texts) add(key, 0x0204, value + '\0');
    for (const auto& [key, value] : numbers) add(key, 0x0404, little(value, 4));
    const uint32_t keysAt = 20 + static_cast<uint32_t>(entries.size()), dataAt = keysAt + static_cast<uint32_t>(keys.size());
    return std::string("\0PSF", 4) + little(0x101, 4) + little(keysAt, 4) + little(dataAt, 4) +
           little(static_cast<uint32_t>(texts.size() + numbers.size()), 4) + entries + keys + data;
}

inline const std::string aContentId = "EP0000-CUSA00000_00-ALPHA00000000000";

struct Package {
    std::vector<std::pair<uint32_t, std::string>> entries;  // id and content
    uint32_t type = 0, flags = 0;
    std::string contentId = aContentId;

    // As it starts with \x7fCNT: the header, the table at 0x100, then the contents.
    std::string bytes() const {
        std::string head = "\x7f" "CNT" + big(type);
        head.resize(0x100, '\0');
        head.replace(0x10, 4, big(entries.size()));
        head.replace(0x18, 4, big(0x100));
        head.replace(0x40, contentId.size(), contentId);
        head.replace(0x78, 4, big(flags));
        std::string table, data;
        for (const auto& [id, content] : entries) {
            table += big(id) + big(0) + big(0) + big(0) + big(0x100 + 32 * entries.size() + data.size()) + big(content.size()) + big(0, 8);
            data += content;
        }
        return head + table + data;
    }
};

// A PS5's outer form: the CNT header comes later.
inline std::string in_fih(const std::string& cnt, uint32_t at = 0x2000) {
    std::string fih = "\x7f" "FIH";
    fih.resize(at, '\0');
    fih.replace(0x58, 8, little(at, 4) + little(0, 4));
    return fih + cnt;
}

// A PS5's patch made of differences: its format number at 6, the CNT header's offset at 0x30.
inline std::string in_lih(const std::string& cnt, uint32_t at = 0x2000) {
    std::string lih = "\x7f" "LIH";
    lih.resize(at, '\0');
    lih.replace(6, 2, little(1, 2));
    lih.replace(0x30, 8, little(at, 4) + little(0, 4));
    return lih + cnt;
}

inline Package a_ps4(const std::string& category, const std::vector<std::pair<std::string, std::string>>& more = {},
                     const std::vector<std::pair<std::string, uint32_t>>& numbers = {}) {
    std::vector<std::pair<std::string, std::string>> texts = {{"CATEGORY", category}, {"TITLE", "Alpha"}, {"TITLE_ID", "CUSA00000"}};
    texts.insert(texts.end(), more.begin(), more.end());
    return {{{0x1000, an_sfo(texts, numbers)}}};
}

inline const std::string aParamJson = R"({
  "applicationCategoryType": 0,
  "contentVersion": "01.000.002",
  "titleId": "PPSA00000",
  "requiredSystemSoftwareVersion": "0x0900004000000000",
  "localizedParameters": {
    "defaultLanguage": "de-DE",
    "en-US": {"titleName": "Alpha"},
    "de-DE": {"titleName": "Älpha"}
  }
})";
inline Package a_ps5(const std::string& json = aParamJson) { return {{{0x2000, json}}}; }

#include "sfo.hpp"

#include "text.hpp"

namespace rb {
namespace {

constexpr size_t pbpHeader = 40, sfoHeader = 20, entryBytes = 16;
// Real ones have some dozens of entries at most. A longer one isn't from a game.
constexpr size_t mostEntries = 128, longestKey = 16;

// The caller makes sure that the bytes are there. Both formats are little-endian.
uint32_t little(std::string_view data, size_t at, size_t bytes) {
    uint32_t value = 0;
    for (size_t i = bytes; i-- > 0;) value = value << 8 | static_cast<uint8_t>(data[at + i]);
    return value;
}

}  // namespace

std::optional<SfoTable> read_sfo_table(std::string_view sfo) {
    if (sfo.size() < sfoHeader || !sfo.starts_with(std::string_view("\0PSF", 4))) return {};
    const size_t keys = little(sfo, 8, 4), values = little(sfo, 12, 4), count = little(sfo, 16, 4);
    if (keys > sfo.size() || values > sfo.size() || count > mostEntries || count > (sfo.size() - sfoHeader) / entryBytes) return {};

    SfoTable table;
    for (size_t i = 0; i < count; ++i) {
        const size_t entry = sfoHeader + i * entryBytes;
        const size_t key = little(sfo, entry, 2), length = little(sfo, entry + 4, 4), value = little(sfo, entry + 12, 4);
        const uint32_t format = little(sfo, entry + 2, 2);
        if (key >= sfo.size() - keys || value > sfo.size() - values || length > sfo.size() - values - value) return {};
        const std::string_view name = sfo.substr(keys + key, longestKey);
        SfoValue& found = table[std::string(name.substr(0, name.find('\0')))];
        if (format == 0x0204 || format == 0x0004)
            found.text = cut_text(sfo.substr(values + value, length));
        else if (format == 0x0404 && length >= 4)
            found.number = little(sfo, values + value, 4);
    }
    return table;
}

std::optional<Sfo> read_sfo(std::string_view pbp) {
    if (pbp.size() < pbpHeader || !pbp.starts_with(std::string_view("\0PBP", 4))) return {};
    const size_t start = little(pbp, 8, 4), end = little(pbp, 12, 4);
    if (start > end || end > pbp.size()) return {};
    auto table = read_sfo_table(pbp.substr(start, end - start));
    if (!table) return {};
    return Sfo{(*table)["DISC_ID"].text, (*table)["TITLE"].text, (*table)["CATEGORY"].text};
}

}  // namespace rb

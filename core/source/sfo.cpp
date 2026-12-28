#include "sfo.hpp"

#include "text.hpp"

namespace rb {
namespace {

constexpr size_t pbpHeader = 40, sfoHeader = 20, entryBytes = 16;
// Real ones have about ten entries. A longer one isn't from a game.
constexpr size_t mostEntries = 128, longestKey = 16, longestText = 128;

// The caller makes sure that the bytes are there. Both formats are little-endian.
uint32_t little(std::string_view data, size_t at, size_t bytes) {
    uint32_t value = 0;
    for (size_t i = bytes; i-- > 0;) value = value << 8 | static_cast<uint8_t>(data[at + i]);
    return value;
}

// The text at the start of data, up to its zero byte or the end.
std::string_view text_at(std::string_view data) { return data.substr(0, data.find('\0')); }

// Clean, and cut to longestText without splitting a UTF-8 letter.
std::string value_of(std::string_view data) {
    // Of what is looked at, clean leaves at least half: more than is kept.
    std::string text = clean(text_at(data.substr(0, 4 * longestText)));
    if (text.size() <= longestText) return text;
    size_t length = longestText;
    while (length > 0 && (static_cast<unsigned char>(text[length]) & 0xc0) == 0x80) --length;
    text.resize(length);
    return text;
}

std::optional<Sfo> read_values(std::string_view sfo, std::string_view idName) {
    if (sfo.size() < sfoHeader || !sfo.starts_with(std::string_view("\0PSF", 4))) return {};
    const size_t keys = little(sfo, 8, 4), values = little(sfo, 12, 4), count = little(sfo, 16, 4);
    if (keys > sfo.size() || values > sfo.size() || count > mostEntries || count > (sfo.size() - sfoHeader) / entryBytes) return {};

    Sfo result;
    for (size_t i = 0; i < count; ++i) {
        const size_t entry = sfoHeader + i * entryBytes;
        const size_t key = little(sfo, entry, 2), length = little(sfo, entry + 4, 4), value = little(sfo, entry + 12, 4);
        const uint32_t format = little(sfo, entry + 2, 2);
        if (key >= sfo.size() - keys || value > sfo.size() - values || length > sfo.size() - values - value) return {};
        if (format != 0x0204 && format != 0x0004) continue;  // a number
        const std::string_view name = text_at(sfo.substr(keys + key, longestKey));
        std::string* wanted = name == idName ? &result.discId : name == "TITLE" ? &result.title
                              : name == "CATEGORY" ? &result.category : nullptr;
        if (wanted) *wanted = value_of(sfo.substr(values + value, length));
    }
    return result;
}

}  // namespace

std::optional<Sfo> read_sfo(std::string_view pbp) {
    if (pbp.size() < pbpHeader || !pbp.starts_with(std::string_view("\0PBP", 4))) return {};
    const size_t start = little(pbp, 8, 4), end = little(pbp, 12, 4);
    if (start > end || end > pbp.size()) return {};
    return read_values(pbp.substr(start, end - start), "DISC_ID");
}

#ifdef RB_PSP
std::optional<Sfo> read_psp_sfo(std::string_view sfo) { return read_values(sfo, "DISC_ID"); }
#endif
std::optional<Sfo> read_param_sfo(std::string_view sfo) { return read_values(sfo, "TITLE_ID"); }

}  // namespace rb

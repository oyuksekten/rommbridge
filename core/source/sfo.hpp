// PARAM.SFO: which game it is. The PSP has one in its EBOOT.PBP, a PS4 package one of its own.
#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace rb {

struct SfoValue {
    std::string text;     // as cut_text gives it
    uint32_t number = 0;  // 0 when it isn't a number
};
using SfoTable = std::map<std::string, SfoValue, std::less<>>;
// From a whole PARAM.SFO: each value by its key. Nothing when it is damaged.
std::optional<SfoTable> read_sfo_table(std::string_view sfo);

struct Sfo {
    std::string discId, title, category;  // empty when it doesn't say. Valid UTF-8 without control characters,
                                        // each at most 128 bytes
};
// So many bytes of an EBOOT.PBP are enough for its PARAM.SFO.
inline constexpr size_t pbpStartBytes = 65536;
// From the first bytes of an EBOOT.PBP. Nothing when its PARAM.SFO is damaged or not wholly in them.
std::optional<Sfo> read_sfo(std::string_view pbpStart);

}  // namespace rb

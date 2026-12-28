// A PARAM.SFO, also the one in an EBOOT.PBP: which game it is.
#pragma once
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace rb {

struct Sfo {
    std::string discId, title, category;  // empty when it doesn't say. Valid UTF-8 without control characters,
                                        // each at most 128 bytes
};
// So many bytes of an EBOOT.PBP are enough for its PARAM.SFO.
inline constexpr size_t pbpStartBytes = 65536;
// From the first bytes of an EBOOT.PBP. Nothing when its PARAM.SFO is damaged or not wholly in them.
std::optional<Sfo> read_sfo(std::string_view pbpStart);
#ifdef RB_PSP
// From a whole PARAM.SFO of a PSP.
std::optional<Sfo> read_psp_sfo(std::string_view sfo);
#endif
// From a whole PARAM.SFO of a PS3: its TITLE_ID is the discId.
std::optional<Sfo> read_param_sfo(std::string_view sfo);

}  // namespace rb

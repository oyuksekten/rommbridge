// What a PS4 or PS5 package is, from its header and its param.sfo or param.json, before the console installs it.
#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace rb {

enum class PackageKind { Game, Update, AddOn, Other };
enum class PackageFor { Ps4, Ps5 };
struct PackageInfo {
    PackageFor console;
    PackageKind kind;
    std::string contentId;  // from read_package always 36 letters, digits, '-' and '_'. A game's updates have the same one
    std::string titleId;    // from read_package always four capital letters and five digits, such as "CUSA00000"
    std::string title, version;  // version such as "01.04"; empty for add-ons without one
    uint32_t firmware = 0;  // needed at least, 0x11500000 for 11.50; 0 when it isn't said
};
// Whether an id has the form that PackageInfo says.
bool is_content_id(std::string_view);
bool is_title_id(std::string_view);
// Reads length bytes of the package from offset. False when it can't.
using ReadAt = std::function<bool(uint64_t offset, char* buffer, size_t length)>;
// why: the reason to show when the answer is empty. Reads at most 1 MB in all, and nothing past size.
std::optional<PackageInfo> read_package(uint64_t size, const ReadAt&, std::string& why);

}  // namespace rb

// A package: a "\x7fCNT" header with a table of entries, all big-endian. A PS5's can have a "\x7fFIH" header before it,
// or, for a patch that is made of differences, a "\x7fLIH" header.
// The rules for a PS5's updates and add-ons are those of PKG Manager (its pkg_parser.c).
#include "rb/package.hpp"

#include <json-c/json.h>

#include <algorithm>
#include <charconv>
#include <memory>
#include <new>
#include <string_view>

#include "../source/sfo.hpp"
#include "../source/text.hpp"

namespace rb {
namespace {

constexpr size_t headerBytes = 0x80, entryBytes = 32, contentIdChars = 36;
// Real ones have some dozens of entries, and a param.sfo or param.json of a few KB.
constexpr uint32_t mostEntries = 2048;
constexpr size_t mostParamBytes = 256 << 10;
constexpr uint32_t paramSfo = 0x1000, paramJson = 0x2000;

uint64_t number_at(std::string_view data, size_t at, size_t bytes, bool bigEndian) {
    uint64_t value = 0;
    for (size_t i = 0; i < bytes; ++i) value = value << 8 | static_cast<uint8_t>(data[at + (bigEndian ? i : bytes - 1 - i)]);
    return value;
}
uint32_t be32(std::string_view data, size_t at) { return static_cast<uint32_t>(number_at(data, at, 4, true)); }

struct FreeJson {
    void operator()(json_object* value) const { json_object_put(value); }
    void operator()(json_tokener* tokener) const { json_tokener_free(tokener); }
};
using Json = std::unique_ptr<json_object, FreeJson>;

// Nothing unless the text is one JSON object. Zeros behind it don't count.
Json parse(std::string_view text) {
    text = text.substr(0, text.find_last_not_of('\0') + 1);
    const std::unique_ptr<json_tokener, FreeJson> tokener(json_tokener_new_ex(32));
    if (!tokener) throw std::bad_alloc();
    Json value(json_tokener_parse_ex(tokener.get(), text.data(), static_cast<int>(text.size())));
    const json_tokener_error error = json_tokener_get_error(tokener.get());
    if (error == json_tokener_error_memory) throw std::bad_alloc();
    if (error != json_tokener_success || !json_object_is_type(value.get(), json_type_object)) return {};
    const size_t end = json_tokener_get_parse_end(tokener.get());
    return text.find_first_not_of(" \t\r\n", end) == text.npos ? std::move(value) : nullptr;
}

json_object* member(json_object* object, const char* name) {
    json_object* value = nullptr;
    if (json_object_is_type(object, json_type_object)) json_object_object_get_ex(object, name, &value);
    return value;
}

// Also when its value is null, which member() gives as nothing.
bool has(json_object* object, const char* name) { return json_object_object_get_ex(object, name, nullptr); }

// Empty when it isn't there or isn't a text.
std::string text_of(json_object* object, const char* name) {
    json_object* value = member(object, name);
    if (!json_object_is_type(value, json_type_string)) return {};
    return cut_text({json_object_get_string(value), static_cast<size_t>(json_object_get_string_len(value))});
}

// The default language's, then English, then the first there is.
std::string title_of(json_object* localized) {
    if (!json_object_is_type(localized, json_type_object)) return {};
    for (const std::string& language : {text_of(localized, "defaultLanguage"), std::string("en-US")}) {
        const std::string title = text_of(member(localized, language.c_str()), "titleName");
        if (!title.empty()) return title;
    }
    json_object_object_foreach(localized, key, value) {
        static_cast<void>(key);
        const std::string title = text_of(value, "titleName");
        if (!title.empty()) return title;
    }
    return {};
}

bool digit(char c) { return c >= '0' && c <= '9'; }

// "0x0900004000000000": the first 32 bits are as a PS4's SYSTEM_VER.
uint32_t firmware_of(std::string_view text) {
    if (text.size() != 18 || !text.starts_with("0x")) return 0;
    uint64_t value = 0;
    const auto [end, error] = std::from_chars(text.data() + 2, text.data() + text.size(), value, 16);
    return error == std::errc() && end == text.data() + text.size() ? static_cast<uint32_t>(value >> 32) : 0;
}

bool read_ps4(std::string_view data, PackageInfo& info) {
    auto sfo = read_sfo_table(data);
    if (!sfo) return false;
    const std::string category = (*sfo)["CATEGORY"].text;
    info.console = PackageFor::Ps4;
    info.kind = category == "gd"                       ? PackageKind::Game
                : category.starts_with("gp")           ? PackageKind::Update
                : category == "ac" || category == "al" ? PackageKind::AddOn
                                                       : PackageKind::Other;
    info.titleId = (*sfo)["TITLE_ID"].text;
    info.title = (*sfo)["TITLE"].text;
    info.version = (*sfo)["APP_VER"].text;  // VERSION is the package's own
    info.firmware = (*sfo)["SYSTEM_VER"].number;
    return true;
}

// type and flags: from the CNT header. patch: its outer header or one of its entries says that it is one.
bool read_ps5(std::string_view data, uint32_t type, uint32_t flags, bool patch, PackageInfo& info) {
    const Json json = parse(data);
    if (!json) return false;
    const std::string category = text_of(json.get(), "category");
    // What only a game or an application has.
    const bool application = has(json.get(), "applicationDrmType") || has(json.get(), "applicationCategoryType") ||
                             has(json.get(), "contentBadgeType");
    const bool update = (flags & 0x40100000) || patch || (type & 0xff) == 0x1e || type >> 24 == 0x41 || category.starts_with("gp");
    const bool addOn = category.starts_with("ac") || category.starts_with("al") || category == "addcont" ||
                       ((type & 0xff) == 1 && !application);
    info.console = PackageFor::Ps5;
    info.kind = update ? PackageKind::Update : addOn ? PackageKind::AddOn : PackageKind::Game;
    info.titleId = text_of(json.get(), "titleId");
    info.title = title_of(member(json.get(), "localizedParameters"));
    info.version = text_of(json.get(), "contentVersion");
    info.firmware = firmware_of(text_of(json.get(), "requiredSystemSoftwareVersion"));
    return true;
}

// Looks at the length and the letters only, not whether it is made up as "EP0000-CUSA00000_00-ALPHA00000000000" is. That is enough
// for what it is used in: paths and calls of the console's installer.
bool content_id(std::string_view id) {
    return id.size() == contentIdChars && std::all_of(id.begin(), id.end(), [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || digit(c) || c == '-' || c == '_';
    });
}

// Such as "CUSA00000".
bool title_id(std::string_view id) {
    return id.size() == 9 && std::all_of(id.begin(), id.begin() + 4, [](char c) { return c >= 'A' && c <= 'Z'; }) &&
           std::all_of(id.begin() + 4, id.end(), digit);
}

}  // namespace

std::optional<PackageInfo> read_package(uint64_t size, const ReadAt& readAt, std::string& why) {
    why = "This isn't a package the console can install";
    bool failed = false;
    // Empty when it isn't wholly in the file, or can't be read.
    const auto read = [&](uint64_t offset, uint64_t length) {
        std::string data;
        if (offset > size || length > size - offset) return data;
        data.resize(length);
        if (!readAt(offset, data.data(), data.size())) {
            why = "Couldn't read the package";
            failed = true;
            data.clear();
        }
        return data;
    };

    std::string header = read(0, headerBytes);
    uint64_t start = 0;  // of the CNT header: what it says is from there
    const bool differences = header.starts_with("\x7f" "LIH") && number_at(header, 6, 2, false) == 1;
    if (differences || header.starts_with("\x7f" "FIH")) {
        start = number_at(header, differences ? 0x30 : 0x58, 8, false);
        header = read(start, headerBytes);
    }
    if (failed || !header.starts_with("\x7f" "CNT")) return {};
    const uint64_t rest = size - start;

    PackageInfo info{};
    // Up to its zero; one that has none within its 36 characters and one more is too long.
    info.contentId = header.substr(0x40, contentIdChars + 1);
    info.contentId.resize(std::min(info.contentId.find('\0'), info.contentId.size()));
    if (!content_id(info.contentId)) return {};

    const uint32_t count = be32(header, 0x10), tableAt = be32(header, 0x18);
    if (count == 0 || count > mostEntries || tableAt > rest || count * entryBytes > rest - tableAt) return {};
    const std::string table = read(start + tableAt, count * entryBytes);
    if (failed) return {};

    uint32_t id = 0, at = 0, length = 0;  // of the param.json, or else the param.sfo
    bool patchEntry = false;
    for (size_t entry = 0; entry < table.size(); entry += entryBytes) {
        const uint32_t found = be32(table, entry);
        // playgo-chunk.dat of an update, and its two deltainfo files.
        if (found == 0x1008 || found == 0x0407 || found == 0x0408) patchEntry = true;
        if (found != paramJson && (found != paramSfo || id == paramJson)) continue;
        id = found;
        at = be32(table, entry + 0x10);
        length = be32(table, entry + 0x14);
    }
    if (id == 0 || length == 0 || length > mostParamBytes || at > rest || length > rest - at) return {};
    const std::string param = read(start + at, length);
    if (failed) return {};

    const bool patch = differences || patchEntry;
    if (!(id == paramJson ? read_ps5(param, be32(header, 4), be32(header, 0x78), patch, info) : read_ps4(param, info))) return {};
    if (!title_id(info.titleId)) return {};
    why.clear();
    return info;
}

}  // namespace rb

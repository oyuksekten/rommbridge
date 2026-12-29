#include "rb/romm.hpp"

#include "about.hpp"
#include "ico.hpp"
#include "json.hpp"
#include "lock.hpp"
#include "md5.hpp"
#include "rb/console.hpp"
#include "rb/name.hpp"
#include "rb/sha1.hpp"
#include "rb/url.hpp"
#include "text.hpp"

#include <algorithm>
#include <charconv>
#include <climits>
#include <memory>
#include <new>
#include <optional>
#include <tuple>
#include <type_traits>
#include <utility>

namespace rb {
namespace {

constexpr size_t maxPictureBytes = 1 << 20, maxIconBytes = 256 << 10;
// A game without its files is a few KB, but each file adds about 1 KB and a PS3 game folder can hold thousands.
// More would not fit in the PS3's memory together with the parsed copy.
constexpr size_t maxRomsBytes = 16 << 20;
#ifdef RB_PSP
constexpr size_t maxAboutBytes = 512 << 10;  // most games have 5 KB. The parsed copy is there beside it
constexpr size_t maxCollectionsBytes = 2 << 20;  // about 7 bytes for each game of each collection
#endif
constexpr size_t maxValuesBytes = 1 << 20;  // the names of all companies and series of a console come with them

std::string optional_text(json_object* object, const char* name) { return clean(raw_text(object, name)); }
bool text(json_object* object, const char* name, std::string& result) {
    result = optional_text(object, name);
    return !result.empty();
}
// For text that is sent back in a request.
bool secret(json_object* object, const char* name, std::string& result) {
    return text(object, name, result) && std::ranges::all_of(result, [](unsigned char c) { return c > ' ' && c < 0x7f; });
}

bool number(json_object* object, const char* name, uint64_t least, uint64_t most, uint64_t& result) {
    json_object* value = member(object, name, json_type_int);
    if (!value || json_object_get_int64(value) < 0) return false;
    result = json_object_get_uint64(value);
    return result >= least && result <= most;
}
bool number(json_object* object, const char* name, uint64_t least, int& result) {
    uint64_t value = 0;
    if (!number(object, name, least, INT_MAX, value)) return false;
    result = static_cast<int>(value);
    return true;
}

bool boolean(json_object* object, const char* name, bool& result) {
    json_object* value = member(object, name, json_type_boolean);
    result = value && json_object_get_boolean(value);
    return value != nullptr;
}

std::string hash(json_object* object, const char* name, size_t digits) {
    std::string result = optional_text(object, name);
    for (char& c : result)
        if (c >= 'A' && c <= 'F') c = static_cast<char>(c - 'A' + 'a');
    const bool valid = result.size() == digits && result.find_first_not_of("0123456789abcdef") == result.npos;
    return valid ? result : "";
}

template <typename Item, typename Read>
bool items(json_object* array, std::vector<Item>& result, Read read) {
    if (!json_object_is_type(array, json_type_array)) return false;
    for (size_t i = 0; i < json_object_array_length(array); ++i) {
        Item item{};
        if (!read(json_object_array_get_idx(array, i), item)) return false;
        result.push_back(std::move(item));
    }
    return true;
}

bool read_platform(json_object* from, Platform& platform) {
    platform.name = optional_text(from, "display_name");  // the player's own name for it, if there is one
    platform.folder = optional_text(from, "fs_slug");
    return number(from, "id", 1, platform.id) && text(from, "slug", platform.slug) &&
           (!platform.name.empty() || text(from, "name", platform.name)) &&
           number(from, "rom_count", 0, platform.romCount);
}

// RomM gives the file's folder from the library's root. `gamePath` is the path of the game's own file or folder there.
std::string folder_in_game(std::string_view gamePath, std::string_view folder, std::string_view name) {
    const bool gameKnown = !gamePath.empty();
    if (gameKnown && (folder == gamePath || std::string(folder) + "/" + std::string(name) == gamePath)) return {};
    if (gameKnown && folder.size() > gamePath.size() + 1 && folder.starts_with(gamePath) && folder[gamePath.size()] == '/')
        return clean(folder.substr(gamePath.size() + 1));
    return folder.empty() ? "?" : clean(folder);
}

bool read_file(json_object* from, std::string_view gamePath, RomFile& file) {
    file.folder = folder_in_game(gamePath, raw_text(from, "file_path"), raw_text(from, "file_name"));
    file.category = optional_text(from, "category");
    file.sha1 = hash(from, "sha1_hash", 40);
    file.md5 = hash(from, "md5_hash", 32);
    return number(from, "id", 1, file.id) && text(from, "file_name", file.name) &&
           number(from, "file_size_bytes", 0, INT64_MAX, file.size) && text(from, "updated_at", file.updatedAt) &&
           boolean(from, "missing_from_fs", file.missing);
}

bool read_rom(json_object* from, Rom& rom) {
    std::string fileName;
    bool missing = false;
    const auto readFile = [&](json_object* file, RomFile& result) {
        return read_file(file, raw_text(from, "full_path"), result);
    };
    if (!number(from, "id", 1, rom.id) || !text(from, "platform_slug", rom.platformSlug) ||
        !text(from, "fs_name", fileName) || !boolean(from, "missing_from_fs", missing) ||
        !items(member(from, "files", json_type_array), rom.files, readFile))
        return false;
    // When the whole game is gone, RomM leaves its files unmarked.
    for (RomFile& file : rom.files) file.missing = file.missing || missing;
    for (const char* name : {"name", "fs_name_no_ext"})
        if (rom.name.empty()) rom.name = optional_text(from, name);
    if (rom.name.empty()) rom.name = fileName;
    rom.cover = optional_text(from, "path_cover_small");
    rom.console = optional_text(from, "platform_display_name");
    rom.fsName = std::move(fileName);
    rom.consoleFolder = optional_text(from, "platform_fs_slug");
    rom.updatedAt = optional_text(from, "updated_at");
    rom.titleId = optional_text(from, "title_id");
    return true;
}

#ifdef RB_PSP
std::string names(json_object* from, const char* name) {
    std::vector<std::string_view> all;
    json_object* const array = member(from, name, json_type_array);
    for (size_t i = 0; array && i < std::min<size_t>(json_object_array_length(array), 30); ++i)
        if (json_object* const one = json_object_array_get_idx(array, i); json_object_is_type(one, json_type_string))
            all.emplace_back(json_object_get_string(one), static_cast<size_t>(json_object_get_string_len(one)));
    return names_text(all);
}
RomAbout read_about(json_object* from) {
    RomAbout about;
    json_object* const facts = member(from, "metadatum", json_type_object);
    if (json_object* const time = member(facts, "first_release_date", json_type_int)) about.year = year_text(json_object_get_int64(time));
    about.genres = names(facts, "genres");
    about.players = names_text({raw_text(facts, "player_count")});
    about.companies = names(facts, "companies");
    about.text = plain_text(raw_text(from, "summary"));
    return about;
}
#endif

// RomM gives the place of the first game for each first character of the names, in lower case and in no certain order.
// Nothing when one of the places can't be right. fromZ: the list goes from Z to A.
std::vector<Letter> read_letters(json_object* index, int total, bool fromZ) {
    std::vector<std::pair<int, std::string>> starts;
    if (!index) return {};
    const json_object_iterator end = json_object_iter_end(index);
    for (auto at = json_object_iter_begin(index); !json_object_iter_equal(&at, &end); json_object_iter_next(&at)) {
        const std::string character = json_object_iter_peek_name(&at);
        int first = 0;
        if (!number(index, character.c_str(), 0, first) || first >= total) return {};
        starts.emplace_back(first, character);
    }
    std::ranges::sort(starts);

    std::vector<Letter> letters;
    int others = -1;  // from Z: where the other signs since the last letter begin
    for (const auto& [first, character] : starts) {
        const char c = character.size() == 1 ? lower(character[0]) : '\0';
        const bool latin = c >= 'a' && c <= 'z';
        const char name = latin ? static_cast<char>(c - 'a' + 'A') : '#';
        if (fromZ && !latin) {
            if (others < 0) others = first;
            continue;
        }
        // Another sign after a letter, such as "é", belongs to that letter.
        const bool known = latin ? std::ranges::contains(letters, name, &Letter::name) : !letters.empty();
        // From Z, signs before the first letter are those that come after Z otherwise, so they belong to that letter.
        if (!known) letters.push_back({name, letters.empty() && others >= 0 ? others : first});
        others = -1;
    }
    if (others >= 0) letters.push_back({'#', others});
    return letters;
}

constexpr std::string_view blanks = " \t\r\n";

// Where the list with this name is in the outermost object, from its "[" to behind its "]". json-c would need 60 bytes for each of the
// numbers in it, so it doesn't get to see them. The list has no strings and no lists in it, or read_ids refuses it.
std::optional<std::pair<size_t, size_t>> find_list(std::string_view json, std::string_view name) {
    int depth = 0;
    for (size_t at = 0; at < json.size(); ++at) {
        const char c = json[at];
        if (c == '{' || c == '[') ++depth;
        if (c == '}' || c == ']') --depth;
        if (c != '"') continue;
        const size_t start = ++at;
        while (at < json.size() && json[at] != '"') at += json[at] == '\\' ? 2 : 1;
        if (depth != 1 || at >= json.size() || json.substr(start, at - start) != name) continue;
        const size_t colon = json.find_first_not_of(blanks, at + 1);
        if (colon == json.npos || json[colon] != ':') continue;  // it is a value
        const size_t list = json.find_first_not_of(blanks, colon + 1);
        const size_t end = json.find(']', colon);
        if (list == json.npos || json[list] != '[' || end == json.npos) return {};
        return std::pair(list, end + 1);
    }
    return {};
}
#ifdef RB_PSP
// Empties the lists of numbers with this name in the objects of the outermost list, for the same reason. Any other list with that name
// stays as it is.
void empty_lists(std::string& json, std::string_view name) {
    size_t kept = 0;
    const auto keep = [&](size_t from, size_t end) {
        if (from != kept)
            std::copy(json.begin() + static_cast<std::ptrdiff_t>(from), json.begin() + static_cast<std::ptrdiff_t>(end), json.begin() + static_cast<std::ptrdiff_t>(kept));
        kept += end - from;
    };
    int depth = 0;
    size_t begun = 0;  // of what is kept next
    for (size_t at = 0; at < json.size(); ++at) {
        const char c = json[at];
        if (c == '{' || c == '[') ++depth;
        if (c == '}' || c == ']') --depth;
        if (c != '"') continue;
        const size_t start = ++at;
        while (at < json.size() && json[at] != '"') at += json[at] == '\\' ? 2 : 1;
        if (depth != 2 || at >= json.size() || std::string_view(json).substr(start, at - start) != name) continue;
        const size_t colon = json.find_first_not_of(blanks, at + 1);
        if (colon == json.npos || json[colon] != ':') continue;  // it is a value
        const size_t list = json.find_first_not_of(blanks, colon + 1);
        if (list == json.npos || json[list] != '[') continue;
        const size_t end = json.find_first_not_of(" \t\r\n,0123456789", list + 1);
        if (end == json.npos || json[end] != ']') continue;
        keep(begun, list + 1);
        begun = end;
        at = end - 1;
        ++depth;  // the "]" comes next
    }
    keep(begun, json.size());
    json.resize(kept);
}
// No longer than this, and not in the middle of a letter.
void shorten(std::string& text, size_t most) {
    if (text.size() <= most) return;
    while (most > 0 && (static_cast<uint8_t>(text[most]) & 0xC0) == 0x80) --most;
    text.resize(most);
}
#endif
// Of "[1, 2]". False for anything else than whole numbers from 1 on.
bool read_ids(std::string_view list, std::vector<int>& ids) {
    const auto skip_blanks = [&] { list.remove_prefix(std::min(list.find_first_not_of(blanks), list.size())); };
    list.remove_prefix(1);
    skip_blanks();
    if (list == "]") return true;
    ids.reserve(std::min<size_t>(static_cast<size_t>(std::ranges::count(list, ',')) + 1, Romm::mostIds));
    for (;;) {
        int id = 0;
        const auto [end, error] = std::from_chars(list.data(), list.data() + list.size(), id);
        if (error != std::errc() || id < 1 || list[0] == '0' || ids.size() == Romm::mostIds) return false;
        ids.push_back(id);
        list.remove_prefix(static_cast<size_t>(end - list.data()));
        skip_blanks();
        if (list == "]") return true;
        if (!list.starts_with(',')) return false;
        list.remove_prefix(1);
        skip_blanks();
    }
}
bool each_once(const std::vector<int>& ids) {
    std::vector<int> sorted = ids;
    std::ranges::sort(sorted);
    return std::ranges::adjacent_find(sorted) == sorted.end();
}

// "2026-01-02T03:04:05", with any fraction of a second and time zone behind it. Those of the zone stay and the fraction goes. Empty
// when it is something else.
std::string earlier_second(std::string_view time) {
    constexpr std::string_view form = "0000-00-00T00:00:00";
    if (time.size() < form.size()) return {};
    for (size_t i = 0; i < form.size(); ++i)
        if (form[i] == '0' ? time[i] < '0' || time[i] > '9' : time[i] != form[i] && !(form[i] == 'T' && time[i] == ' ')) return {};
    std::string_view zone = time.substr(form.size());
    if (zone.starts_with('.')) zone.remove_prefix(std::min(zone.find_first_not_of("0123456789", 1), zone.size()));
    if (zone.find_first_not_of("+-:Z0123456789") != zone.npos) return {};

    std::string result(time.substr(0, form.size()));
    result[10] = 'T';
    const auto part = [&](size_t at, size_t length) {
        int value = 0;
        std::from_chars(result.data() + at, result.data() + at + length, value);
        return value;
    };
    const auto put = [&](size_t at, size_t length, int value) {
        for (size_t i = length; i-- > 0; value /= 10) result[at + i] = static_cast<char>('0' + value % 10);
    };
    // Takes one, and one of the next larger ones when there is none left.
    for (const auto& [at, last] : {std::pair(17, 59), std::pair(14, 59), std::pair(11, 23)}) {
        const int value = part(static_cast<size_t>(at), 2);
        put(static_cast<size_t>(at), 2, value > 0 ? value - 1 : last);
        if (value > 0) return result + std::string(zone);
    }
    int year = part(0, 4), month = part(5, 2), day = part(8, 2) - 1;
    if (day < 1) {
        if (--month < 1) {
            month = 12;
            --year;
        }
        constexpr int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        if (month > 12 || year < 0) return {};
        day = days[month - 1] + (month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
    }
    put(0, 4, year);
    put(5, 2, month);
    put(8, 2, day);
    return result + std::string(zone);
}

// How RomM is asked for this order.
std::string_view order_of(Sort sort) {
    switch (sort) {
        case Sort::NameUp: break;
        case Sort::NameDown: return "name&order_dir=desc";
        case Sort::Added: return "created_at&order_dir=desc";
        case Sort::Largest: return "fs_size_bytes&order_dir=desc";
        case Sort::Released: return "first_release_date&order_dir=desc";
        case Sort::Rated: return "average_rating&order_dir=desc";
    }
    return "name&order_dir=asc";
}

// "5.5.2", with an optional "v" in front, last part left out, "-beta.1" or "+build" behind.
std::optional<bool> is_supported(std::string_view version) {
    if (version.starts_with('v')) version.remove_prefix(1);
    unsigned parts[3] = {};
    int count = 0;
    do {
        if (count > 0) version.remove_prefix(1);
        const auto [end, error] = std::from_chars(version.data(), version.data() + version.size(), parts[count]);
        if (error != std::errc()) return {};
        version.remove_prefix(end - version.data());
        ++count;
    } while (count < 3 && version.starts_with('.'));

    const bool preRelease = version.starts_with('-');
    if (count < 2 || (!version.empty() && (version.size() == 1 || (!preRelease && version[0] != '+')))) return {};
    const auto found = std::tie(parts[0], parts[1], parts[2]);
    const auto least = std::tuple(5u, 5u, 2u);
    return found > least || (found == least && !preRelease);
}

// A RomM that converts its covers to WebP names that file, and leaves the PNG from which it made it beside it. The consoles open
// only PNG. Any other path stays as it is.
std::string png_cover(std::string cover) {
    constexpr std::string_view webp = ".webp";
    const std::string_view path = std::string_view(cover).substr(0, cover.find('?'));
    const std::string_view folder = path.substr(0, path.rfind('/') + 1);
    if (!folder.starts_with("/assets/romm/resources/roms/") || !folder.ends_with("/cover/") || !path.ends_with(webp)) return cover;
    return cover.replace(path.size() - webp.size(), webp.size(), ".png");
}

// A sign-in or error page where data was expected.
bool is_html(std::string_view body) {
    const size_t start = body.find_first_not_of(" \t\r\n");
    return start != body.npos && body[start] == '<';
}

template <typename Result, typename Function>
Result guarded(Result ifThrown, Function function) {
    try {
        return function();
    } catch (const std::bad_alloc&) {
        if constexpr (std::is_same_v<Result, Api>) return Api::NoMemory;
        else return ifThrown;
    } catch (...) {
        return ifThrown;
    }
}

}  // namespace

Romm::Romm(Http& http, Account account) : http_(http), account_(std::move(account)) {
    account_.origin = origin_of(account_.origin);
}

// Everything is sent from here, except what start_of asks for.
Api Romm::send(Request request, Reply& reply) {
    reply = {};
    nameMissing_ = false;
    if (account_.origin.empty() || origin_of(request.url) != account_.origin) return Api::BadReply;
    const Net net = http_.send(request, reply);
    nameMissing_ = net == Net::Offline && reply.nameMissing;
    switch (net) {
        case Net::Ok: break;
        case Net::Offline:
        case Net::Stopped: return Api::Offline;
        case Net::BadCertificate: return Api::BadCertificate;
        case Net::TooLarge:
        case Net::Redirected: return Api::BadReply;
        case Net::NoMemory: return Api::NoMemory;
    }
    const long status = reply.status;
    if (status == 401 || status == 403) return Api::SignedOut;
    if (status == 408 || status == 429 || status >= 500) return Api::Busy;
    return status >= 200 && status < 300 && !is_html(reply.body) ? Api::Ok : Api::BadReply;
}

Api Romm::version(std::string& found) {
    found.clear();
    return guarded(Api::BadReply, [&] {
        Reply reply;
        const Api api = send({"GET", account_.origin + "/api/heartbeat", "", ""}, reply);
        if (api != Api::Ok) return api;
        const Json root = parse_json(reply.body);
        found = optional_text(member(root.get(), "SYSTEM", json_type_object), "VERSION");
        const std::optional<bool> supported = is_supported(found);
        if (!supported) return Api::BadReply;
        return *supported ? Api::Ok : Api::TooOld;
    });
}

Api Romm::pair_start(PairCode& code) {
    code = {};
    return guarded(Api::BadReply, [&] {
        const Json body(json_object_new_object());
        const auto add = [&](const char* name, const std::string& value) {
            json_object_object_add(body.get(), name, json_object_new_string_len(value.data(), static_cast<int>(value.size())));
        };
        add("client_device_identifier", account_.installId);
        add("name", std::string(appName) + " on " RB_DEVICE);
        add("client", "rommbridge");
        add("platform", pairPlatform);
        add("client_version", appVersion);
        const auto ask = [&](std::initializer_list<const char*> rights, Reply& reply) {
            json_object* scopes = json_object_new_array();
            for (const char* scope : rights) json_object_array_add(scopes, json_object_new_string(scope));
            json_object_object_add(body.get(), "requested_scopes", scopes);
            return send({"POST", account_.origin + "/api/auth/device/init", json_object_to_json_string(body.get()), ""}, reply);
        };

        Reply reply;
        // The PSP doesn't use the last one yet. It asks for it all the same, so that it needn't be paired again once it does.
        Api api = ask({"platforms.read", "roms.read", "collections.read", "firmware.read"}, reply);
#ifdef RB_PSP
        // A server that doesn't know one of them refuses them all. Without the last two only the collections aren't there.
        if (api == Api::BadReply && (reply.status == 400 || reply.status == 422)) api = ask({"platforms.read", "roms.read"}, reply);
#endif
        if (api != Api::Ok) return api;
        const Json root = parse_json(reply.body);
        PairCode read;
        read.page = address_on(account_.origin, optional_text(root.get(), "verification_path"));
        read.pageWithCode = address_on(account_.origin, optional_text(root.get(), "verification_path_complete"));
        if (!secret(root.get(), "device_code", read.deviceCode) || !text(root.get(), "user_code", read.userCode) ||
            !number(root.get(), "interval", 1, read.interval) || !number(root.get(), "expires_in", 1, read.expiresIn) ||
            read.page.empty() || read.pageWithCode.empty())
            return Api::BadReply;
        code = std::move(read);
        return Api::Ok;
    });
}

PairState Romm::pair_poll(const PairCode& code, Account& account) {
    account = {};
    return guarded(PairState::Offline, [&] {
        const Json body(json_object_new_object());
        json_object_object_add(body.get(), "device_code", json_object_new_string(code.deviceCode.c_str()));
        Reply reply;
        const Api api =
            send({"POST", account_.origin + "/api/auth/device/token", json_object_to_json_string(body.get()), ""}, reply);
        if (reply.status == 429) return PairState::SlowDown;
        const Json root = parse_json(reply.body);
        if (reply.status == 400) {
            const std::string detail = optional_text(root.get(), "detail");
            if (detail == "authorization_pending") return PairState::Waiting;
            if (detail == "slow_down") return PairState::SlowDown;
            if (detail == "access_denied") return PairState::Denied;
            if (detail == "expired_token") return PairState::Expired;
        }
        Account read{account_.origin, "", "", account_.installId, 0};
        if (api != Api::Ok || !number(root.get(), "id", 1, read.tokenId) ||
            !secret(root.get(), "access_token", read.token) || !text(root.get(), "device_id", read.deviceId))
            return PairState::Offline;
        account = std::move(read);
        return PairState::Approved;
    });
}

Api Romm::platforms(std::vector<Platform>& result) {
    result.clear();
    return guarded(Api::BadReply, [&] {
        Reply reply;
        const Api api = send({"GET", account_.origin + "/api/platforms", "", account_.token}, reply);
        if (api != Api::Ok) return api;
        std::vector<Platform> read;
        if (!items(parse_json(reply.body).get(), read, read_platform)) return Api::BadReply;
        result = std::move(read);
        return Api::Ok;
    });
}

// query: the rest of it.
Api Romm::read_page(const std::string& query, RomPage& page) {
    Reply reply;
    const Api api = send({"GET", account_.origin + "/api/roms?" + query, "", account_.token, maxRomsBytes}, reply);
    if (api != Api::Ok) return api;
    const Json root = parse_json(reply.body);
    if (!number(root.get(), "total", 0, page.total) || !items(member(root.get(), "items", json_type_array), page.items, read_rom))
        return Api::BadReply;
    page.letters = read_letters(member(root.get(), "char_index", json_type_object), page.total, query.find("&order_by=name&order_dir=desc") != query.npos);
    return Api::Ok;
}

// The games that it is about, for the address.
static std::string which(const RomQuery& query) {
    std::string url;
    for (const int id : query.platformIds) url += "&platform_ids=" + std::to_string(id);
    const auto add = [&](const char* name, const std::string& value) {
        if (!value.empty()) url += name + percent_encode(value);
    };
    add("&search_term=", query.search);
    add("&genres=", query.filter.genre);
    add("&player_counts=", query.filter.players);
    add("&regions=", query.filter.region);
    if (query.filter.favourites) url += "&favorite=true";
    if (query.collection) url += (query.collection->smart ? "&smart_collection_id=" : "&collection_id=") + std::to_string(query.collection->id);
    return url;
}

Api Romm::roms(const RomQuery& query, int offset, int limit, RomPage& page) {
    page = {};
    return guarded(Api::BadReply, [&] {
        std::string url = std::string("with_files=") + (query.files ? "true" : "false") + "&with_char_index=" + (query.letters ? "true" : "false") +
                          "&with_rom_id_index=false&with_provider_metadata=false&order_by=" + std::string(order_of(query.sort)) +
                          "&offset=" + std::to_string(offset) + "&limit=" + std::to_string(limit);
        url += which(query);
        RomPage read{};
        const Api api = read_page(url, read);
        if (api != Api::Ok) return api;
        if (!query.letters) read.letters.clear();
        page = std::move(read);
        return Api::Ok;
    });
}

Api Romm::order(int platform, Sort sort, std::optional<RomOrder>& order) {
    return this->order({.platformIds = {platform}, .sort = sort}, order);
}
Api Romm::order(const RomQuery& query, std::optional<RomOrder>& order) {
    order.reset();
    return guarded(Api::BadReply, [&] {
        const bool letters = query.sort == Sort::NameUp || query.sort == Sort::NameDown;
        return read_order(std::string("with_files=false&with_char_index=") + (letters ? "true" : "false") +
                              "&with_rom_id_index=true&with_provider_metadata=false&order_by=" + std::string(order_of(query.sort)) +
                              "&offset=0&limit=1" + which(query),
                          letters, query.sort == Sort::NameDown, order);
    });
}

Api Romm::values(int platform, RomValues& values) {
    values = {};
    return guarded(Api::BadReply, [&] {
        Reply reply;
        const std::string url = account_.origin + "/api/roms/filter-values?platform_ids=" + std::to_string(platform);
        const Api api = send({"GET", url, "", account_.token, maxValuesBytes}, reply);
        if (api != Api::Ok) return api;
        const Json root = parse_json(reply.body);
        if (!json_object_is_type(root.get(), json_type_object)) return Api::BadReply;
        RomValues read;
        for (const auto& [name, all] : {std::pair("genres", &read.genres), std::pair("player_counts", &read.players), std::pair("regions", &read.regions)}) {
            json_object* const list = member(root.get(), name, json_type_array);
            for (size_t i = 0; list && i < json_object_array_length(list); ++i) {
                json_object* const one = json_object_array_get_idx(list, i);
                if (!json_object_is_type(one, json_type_string)) continue;
                std::string value(json_object_get_string(one), static_cast<size_t>(json_object_get_string_len(one)));
                // The server is asked with the same text.
                if (!value.empty() && value == clean(value) && !std::ranges::contains(*all, value)) all->push_back(std::move(value));
            }
        }
        values = std::move(read);
        return Api::Ok;
    });
}

// query: the rest of it.
Api Romm::read_order(const std::string& query, bool letters, bool down, std::optional<RomOrder>& order) {
    order.reset();
    return guarded(Api::BadReply, [&] {
        Reply reply;
        const std::string url = account_.origin + "/api/roms?" + query;
        const Api api = send({"GET", url, "", account_.token, maxRomsBytes}, reply);
        if (api != Api::Ok) return api;
        RomOrder read;
        const auto list = find_list(reply.body, "rom_id_index");
        if (list) {
            if (!read_ids(std::string_view(reply.body).substr(list->first, list->second - list->first), read.ids)) return Api::BadReply;
            reply.body.erase(list->first + 1, list->second - list->first - 2);
        }
        const Json root = parse_json(reply.body);  // so that all else of the reply has to be right too
        int total = 0;
        if (!number(root.get(), "total", 0, total)) return Api::BadReply;
        if (!list || (read.ids.empty() && total > 0)) return Api::Ok;
        if (read.ids.size() != static_cast<size_t>(total) || !each_once(read.ids)) return Api::BadReply;
        if (letters) read.letters = read_letters(member(root.get(), "char_index", json_type_object), total, down);
        order = std::move(read);
        return Api::Ok;
    });
}

Api Romm::newest_change(int platform, std::string& time) {
    time.clear();
    return guarded(Api::BadReply, [&] {
        RomPage page{};
        const Api api = read_page("with_files=false&with_char_index=false&with_rom_id_index=false&with_provider_metadata=false&order_by=updated_at"
                                  "&order_dir=desc&offset=0&limit=1&platform_ids=" + std::to_string(platform), page);
        if (api != Api::Ok || page.total == 0) return api;
        if (page.items.empty() || earlier_second(page.items[0].updatedAt).empty()) return Api::BadReply;
        time = std::move(page.items[0].updatedAt);
        return Api::Ok;
    });
}

Api Romm::changed(int platform, const std::string& since, int offset, int limit, RomPage& page) {
    page = {};
    return guarded(Api::BadReply, [&] {
        const std::string from = earlier_second(since);
        if (from.empty() && !since.empty()) return Api::BadReply;
        RomPage read{};
        const Api api = read_page("with_files=true&with_char_index=false&with_rom_id_index=false&with_provider_metadata=false&order_by=updated_at"
                                  "&order_dir=asc&offset=" + std::to_string(offset) + "&limit=" + std::to_string(limit) + "&platform_ids=" +
                                  std::to_string(platform) + (from.empty() ? "" : "&updated_after=" + percent_encode(from)), read);
        if (api != Api::Ok) return api;
        if (std::ranges::any_of(read.items, [](const Rom& rom) { return earlier_second(rom.updatedAt).empty(); })) return Api::BadReply;
        read.letters.clear();
        page = std::move(read);
        return Api::Ok;
    });
}

Api Romm::changed_ids(int platform, const std::string& since, std::vector<int>& ids) {
    ids.clear();
    const std::string from = earlier_second(since);
    if (from.empty() && !since.empty()) return Api::BadReply;
    std::optional<RomOrder> order;
    const Api api = read_order("with_files=false&with_char_index=false&with_rom_id_index=true&with_provider_metadata=false&order_by=updated_at"
                               "&order_dir=asc&offset=0&limit=1&platform_ids=" + std::to_string(platform) +
                                   (from.empty() ? "" : "&updated_after=" + percent_encode(from)),
                               false, false, order);
    if (api != Api::Ok || !order) return api == Api::Ok ? Api::BadReply : api;
    ids = std::move(order->ids);
    return Api::Ok;
}

std::string Romm::second_before(std::string_view time) { return earlier_second(time); }

Api Romm::games(const std::vector<int>& ids, std::vector<Rom>& roms) {
    roms.clear();
    if (ids.empty()) return Api::Ok;
    return guarded(Api::BadReply, [&] {
        std::string url = account_.origin + "/api/roms?with_files=true&with_char_index=false&with_rom_id_index=false&with_provider_metadata=false"
                                            "&offset=0&limit=" + std::to_string(ids.size());
        for (const int id : ids) url += "&rom_ids=" + std::to_string(id);
        Reply reply;
        const Api api = send({"GET", url, "", account_.token, maxRomsBytes}, reply);
        if (api != Api::Ok) return api;
        std::vector<Rom> read;  // without a total
        if (!items(member(parse_json(reply.body).get(), "items", json_type_array), read, read_rom)) return Api::BadReply;
        // A server that doesn't know rom_ids gives any others.
        std::vector<int> found;
        for (const Rom& rom : read) {
            if (!std::ranges::contains(ids, rom.id) || std::ranges::contains(found, rom.id)) return Api::BadReply;
            found.push_back(rom.id);
        }
        roms = std::move(read);
        return Api::Ok;
    });
}

#ifdef RB_PSP
Api Romm::about(const Rom& rom, RomAbout& about, bool& gone) {
    about = {};
    gone = false;
    return guarded(Api::BadReply, [&] {
        const std::string url = account_.origin + "/api/roms?with_files=false&with_char_index=false&with_rom_id_index=false&with_provider_metadata=false"
                                                  "&offset=0&limit=1&rom_ids=" + std::to_string(rom.id);
        Reply reply;
        const Api api = send({"GET", url, "", account_.token, maxAboutBytes}, reply);
        if (api != Api::Ok) return api;
        const auto root = parse_json(reply.body);
        std::string().swap(reply.body);
        json_object* const items = member(root.get(), "items", json_type_array);
        if (!items) return Api::BadReply;
        gone = json_object_array_length(items) == 0;
        if (gone) return Api::Ok;
        json_object* const one = json_object_array_get_idx(items, 0);
        int found = 0;
        // A server that doesn't know rom_ids gives any other, and the number can be another game's by now. Its file can have a new name.
        if (json_object_array_length(items) != 1 || !number(one, "id", 1, found) || found != rom.id ||
            optional_text(one, "platform_slug") != rom.platformSlug)
            return Api::BadReply;
        about = read_about(one);
        return Api::Ok;
    });
}
#endif

Api Romm::rom(int id, Rom& rom, bool* gone) {
    rom = {};
    if (gone) *gone = false;
    return guarded(Api::BadReply, [&] {
        Reply reply;
        const std::string url = account_.origin + "/api/roms/" + std::to_string(id);
        const Api api = send({"GET", url, "", account_.token, maxRomsBytes}, reply);
        if (gone) *gone = reply.status == 404 && !is_html(reply.body);  // a page is from something before RomM
        if (api != Api::Ok) return api;
        Rom read{};
        if (!read_rom(parse_json(reply.body).get(), read)) return Api::BadReply;
        rom = std::move(read);
        return Api::Ok;
    });
}

Api Romm::cover(const Rom& rom, std::string& png) {
    png.clear();
    return guarded(Api::BadReply, [&] {
        Reply reply;
        const Api api = send({"GET", address_on(account_.origin, png_cover(rom.cover)), "", account_.token, maxPictureBytes}, reply);
        if (api != Api::Ok) return api;
        png = std::move(reply.body);
        return png.empty() ? Api::BadReply : Api::Ok;
    });
}

Api Romm::icon(const Platform& platform, std::string& png) {
    png.clear();
    return guarded(Api::BadReply, [&] {
        // RomM's pictures are named by slug. When there is none, the folder's name can be another word for the console.
        std::vector<std::string> names{platform.slug};
        if (platform.folder != platform.slug) names.push_back(platform.folder);
        for (const std::string& name : names) {
            if (name.empty() || name == "." || name == "..") continue;
            Reply reply;
            const std::string url = account_.origin + "/assets/platforms/" + percent_encode(name) + ".ico";
            const Api api = send({"GET", url, "", "", maxIconBytes}, reply);
            if (api == Api::Offline || api == Api::BadCertificate || api == Api::Busy || api == Api::NoMemory)
                return api;
            if (api != Api::Ok) continue;  // also SignedOut: without a token that says nothing about the account
            png = png_in_ico(reply.body);
            if (!png.empty()) return Api::Ok;
        }
        return Api::BadReply;
    });
}

Api Romm::start_of(const Rom& rom, const RomFile& file, size_t bytes, std::string& data, const std::atomic<bool>* stop) {
    data.clear();
    return guarded(Api::BadReply, [&] {
        const std::string url = file_url(rom, file);
        if (account_.origin.empty() || origin_of(url) != account_.origin) return Api::BadReply;
        const size_t wanted = static_cast<size_t>(std::min<uint64_t>(bytes, file.size));
        if (wanted == 0) return Api::Ok;
        std::string start;
        start.reserve(wanted);
        const FetchEnd end = http_.fetch({.url = url, .bearer = account_.token, .expectedSize = file.size, .stop = stop},
                                         [&](const char* part, size_t size) {
            start.append(part, std::min(size, wanted - start.size()));
            return start.size() < wanted;
        });
        if (start.size() == wanted) {  // also when the sink ended it
            data = std::move(start);
            return Api::Ok;
        }
        switch (end) {
            case FetchEnd::Offline:
            case FetchEnd::Stopped: return Api::Offline;
            case FetchEnd::BadCertificate: return Api::BadCertificate;
            case FetchEnd::Unauthorized: return Api::SignedOut;
            case FetchEnd::ServerBusy: return Api::Busy;
            default: return Api::BadReply;
        }
    });
}

Api Romm::collections(std::vector<Collection>& result, bool* notAllowed, [[maybe_unused]] bool* cut) {
    result.clear();
    if (notAllowed) *notAllowed = false;
    return guarded(Api::BadReply, [&] {
#ifdef RB_PSP
        constexpr size_t most = maxCollectionsBytes;
#else
        constexpr size_t most = maxRomsBytes;
#endif
        std::vector<Collection> read;
        for (const bool smart : {false, true}) {
            Reply reply;
            // The numbers of all their games come with them.
            const Api api = send({"GET", account_.origin + "/api/collections" + (smart ? "/smart" : ""), "", account_.token, most}, reply);
            if (notAllowed) *notAllowed = reply.status == 403 && !is_html(reply.body);  // a page is from something before RomM
            if (api != Api::Ok) return api;
#ifdef RB_PSP
            empty_lists(reply.body, "rom_ids");
#endif
            const auto one = [&](json_object* from, Collection& collection) {
                collection.id.smart = smart;
                json_object* const favourites = member(from, "is_favorite", json_type_boolean);
                collection.favourites = favourites && json_object_get_boolean(favourites);
#ifdef RB_PSP
                collection.made = optional_text(from, "created_at");
                shorten(collection.made, longestMade);
#endif
                if (!member(from, "name", json_type_string)) return false;
                // RomM can have made the favourites without a name.
                if (!text(from, "name", collection.name)) collection.name = collection.favourites ? "RomM favourites" : "Unnamed";
                return number(from, "id", 1, collection.id.id) && number(from, "rom_count", 0, collection.games);
            };
            if (!items(parse_json(reply.body).get(), read, one)) return Api::BadReply;
        }
#ifdef RB_PSP
        for (Collection& one : read) shorten(one.name, longestCollectionName);
        if (cut) *cut = read.size() > mostCollections;
        if (read.size() > mostCollections) read.resize(mostCollections);
#endif
        result = std::move(read);
        return Api::Ok;
    });
}

Api Romm::firmware(std::vector<Firmware>& result) {
    result.clear();
    return guarded(Api::BadReply, [&] {
        Reply reply;
        const Api api = send({"GET", account_.origin + "/api/firmware", "", account_.token}, reply);
        if (api != Api::Ok) return api;
        std::vector<Firmware> read;
        const auto one = [](json_object* from, Firmware& file) {
            file.sha1 = hash(from, "sha1_hash", 40);
            file.md5 = hash(from, "md5_hash", 32);
            return number(from, "id", 1, file.id) && number(from, "platform_id", 1, file.platform) && text(from, "file_name", file.name) &&
                   number(from, "file_size_bytes", 0, INT64_MAX, file.size) && boolean(from, "missing_from_fs", file.missing);
        };
        if (!items(parse_json(reply.body).get(), read, one)) return Api::BadReply;
        result = std::move(read);
        return Api::Ok;
    });
}

Api Romm::firmware_file(const Firmware& file, std::string& data, const std::atomic<bool>* stop) {
    data.clear();
    return guarded(Api::BadReply, [&] {
        if (account_.origin.empty() || file.size == 0 || file.size > mostFirmware) return Api::BadReply;
        const std::string url = account_.origin + "/api/firmware/" + std::to_string(file.id) + "/content/" + percent_encode(file.name);
        std::string whole;
        whole.reserve(static_cast<size_t>(file.size));
        const FetchEnd end = http_.fetch({.url = url, .bearer = account_.token, .expectedSize = file.size, .stop = stop},
                                         [&](const char* part, size_t size) {
            if (size > file.size - whole.size()) return false;
            whole.append(part, size);
            return true;
        });
        switch (end) {
            case FetchEnd::Complete: break;
            case FetchEnd::Offline:
            case FetchEnd::Stopped: return Api::Offline;
            case FetchEnd::BadCertificate: return Api::BadCertificate;
            case FetchEnd::Unauthorized: return Api::SignedOut;
            case FetchEnd::ServerBusy: return Api::Busy;
            default: return Api::BadReply;
        }
        const auto matches = [&](auto hash, const std::string& wanted) {
            hash.add(whole.data(), whole.size());
            const auto digest = hash.done();
            return hex(digest.data(), digest.size()) == wanted;
        };
        const bool good = whole.size() == file.size && (!file.sha1.empty() ? matches(Sha1(), file.sha1) : file.md5.empty() || matches(Md5(), file.md5));
        if (!good) return Api::BadReply;
        data = std::move(whole);
        return Api::Ok;
    });
}

Api Romm::disconnect() {
    const std::string token = std::exchange(account_.token, "");
    if (token.empty()) return disconnected_;
    disconnected_ = guarded(Api::BadReply, [&] {
        Reply reply;
        const std::string url = account_.origin + "/api/client-tokens/" + std::to_string(account_.tokenId);
        const Api api = send({"DELETE", url, "", token}, reply);
        return reply.status == 401 ? Api::Ok : api;
    });
    return disconnected_;
}

std::string Romm::file_url(const Rom& rom, const RomFile& file) const {
    return file_address(account_.origin, rom.id, file.id, file.name);
}

}  // namespace rb

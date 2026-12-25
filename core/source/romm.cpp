#include "rb/romm.hpp"

#include "ico.hpp"
#include "lock.hpp"
#include "rb/console.hpp"
#include "rb/name.hpp"
#include "rb/url.hpp"
#include "text.hpp"

#include <json-c/json.h>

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

// RomM's own replies nest about 8 levels.
constexpr int maxJsonDepth = 32;
constexpr size_t maxPictureBytes = 1 << 20, maxIconBytes = 256 << 10;
// A game without its files is a few KB, but each file adds about 1 KB and a PS3 game folder can hold thousands.
// More would not fit in the PS3's memory together with the parsed copy.
constexpr size_t maxRomsBytes = 16 << 20;

struct FreeJson {
    void operator()(json_object* value) const { json_object_put(value); }
    void operator()(json_tokener* tokener) const { json_tokener_free(tokener); }
};
using Json = std::unique_ptr<json_object, FreeJson>;

#ifdef RB_PSP
// json-c changes the locale while it reads, and there all threads have the same one.
Lock parsing;
#endif

// Nothing for invalid JSON, and also for a lone null.
Json parse(const std::string& text) {
#ifdef RB_PSP
    if (!parsing.ready()) throw std::bad_alloc();  // the PSP had no room for it
    const std::lock_guard<Lock> guard(parsing);
#endif
    const std::unique_ptr<json_tokener, FreeJson> tokener(json_tokener_new_ex(maxJsonDepth));
    if (!tokener) throw std::bad_alloc();
    if (text.size() > INT_MAX) return {};
    Json value(json_tokener_parse_ex(tokener.get(), text.data(), static_cast<int>(text.size())));
    const json_tokener_error error = json_tokener_get_error(tokener.get());
    if (error == json_tokener_error_memory) throw std::bad_alloc();
    if (error != json_tokener_success) return {};
    // Not JSON_TOKENER_STRICT, which would check this too: in json-c 0.18 it also refuses all non-ASCII text.
    const size_t end = json_tokener_get_parse_end(tokener.get());
    return text.find_first_not_of(" \t\r\n", end) == text.npos ? std::move(value) : nullptr;
}

json_object* member(json_object* object, const char* name, json_type type) {
    json_object* value = nullptr;
    if (!json_object_is_type(object, json_type_object) || !json_object_object_get_ex(object, name, &value)) return nullptr;
    return json_object_is_type(value, type) ? value : nullptr;
}

// Empty also when the field is missing, null or not text. The view is into the object.
std::string_view raw_text(json_object* object, const char* name) {
    json_object* value = member(object, name, json_type_string);
    if (!value) return {};
    return {json_object_get_string(value), static_cast<size_t>(json_object_get_string_len(value))};
}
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
    return true;
}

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
        const Json root = parse(reply.body);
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
        json_object* scopes = json_object_new_array();
        json_object_array_add(scopes, json_object_new_string("platforms.read"));
        json_object_array_add(scopes, json_object_new_string("roms.read"));
        json_object_object_add(body.get(), "requested_scopes", scopes);

        Reply reply;
        const Api api =
            send({"POST", account_.origin + "/api/auth/device/init", json_object_to_json_string(body.get()), ""}, reply);
        if (api != Api::Ok) return api;
        const Json root = parse(reply.body);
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
        const Json root = parse(reply.body);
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
        if (!items(parse(reply.body).get(), read, read_platform)) return Api::BadReply;
        result = std::move(read);
        return Api::Ok;
    });
}

Api Romm::roms(const RomQuery& query, int offset, int limit, RomPage& page) {
    page = {};
    return guarded(Api::BadReply, [&] {
        std::string url = account_.origin + "/api/roms?with_files=" + (query.files ? "true" : "false") + "&with_char_index=" + (query.letters ? "true" : "false") +
                          "&with_rom_id_index=false&with_provider_metadata=false&order_by=" + std::string(order_of(query.sort)) +
                          "&offset=" + std::to_string(offset) + "&limit=" + std::to_string(limit);
        for (const int id : query.platformIds) url += "&platform_ids=" + std::to_string(id);
        if (!query.search.empty()) url += "&search_term=" + percent_encode(query.search);
        Reply reply;
        const Api api = send({"GET", url, "", account_.token, maxRomsBytes}, reply);
        if (api != Api::Ok) return api;
        const Json root = parse(reply.body);
        RomPage read{};
        if (!number(root.get(), "total", 0, read.total) ||
            !items(member(root.get(), "items", json_type_array), read.items, read_rom))
            return Api::BadReply;
        if (query.letters)
            read.letters = read_letters(member(root.get(), "char_index", json_type_object), read.total, query.sort == Sort::NameDown);
        page = std::move(read);
        return Api::Ok;
    });
}

Api Romm::rom(int id, Rom& rom) {
    rom = {};
    return guarded(Api::BadReply, [&] {
        Reply reply;
        const std::string url = account_.origin + "/api/roms/" + std::to_string(id);
        const Api api = send({"GET", url, "", account_.token, maxRomsBytes}, reply);
        if (api != Api::Ok) return api;
        Rom read{};
        if (!read_rom(parse(reply.body).get(), read)) return Api::BadReply;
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

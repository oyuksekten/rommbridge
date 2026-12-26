#include "session.hpp"
#include "core/include/rb/tv_files.hpp"
#include "heartbeat.hpp"

#include <json-c/json.h>
#include <algorithm>
#include <climits>
#include <cstdlib>

#ifndef RB_PS_LIBRARY
extern "C" int sceRandomGetRandomNumber(void*, size_t);
#endif

namespace rb::tv {
namespace {
using namespace std::literals;
struct Response {
    int status = 0;
    json_object* root = nullptr;
    ~Response() { json_object_put(root); }
    void send(const preview::ServerAddress& server, const char* method, const char* path, const char* body,
              const char* token, size_t limit = 16384) {
        auto* data = static_cast<char*>(std::malloc(limit + 1));
        if (!data) return;
        size_t length = 0;
        const auto result = preview::send_https(server, method, path, body, token, data, limit + 1, length);
        status = result.status;
        if (result.state == preview::CheckState::Ready && length) {
            if (auto* decoder = json_tokener_new_ex(32)) {
                // json-c 0.18 rejects non-ASCII display names in strict mode. Validate UTF-8 and
                // require full consumption for library replies, as in the desktop client.
                const int flags = token ? 0 : JSON_TOKENER_STRICT;
                json_tokener_set_flags(decoder, flags | JSON_TOKENER_VALIDATE_UTF8);
                auto* parsed = json_tokener_parse_ex(decoder, data, static_cast<int>(length));
                if (json_tokener_get_error(decoder) == json_tokener_success && json_tokener_get_parse_end(decoder) == length)
                    root = parsed;
                else json_object_put(parsed);
                json_tokener_free(decoder);
            }
        }
        std::free(data);
    }
};

json_object* field(json_object* parent, const char* name, json_type type) {
    json_object* value = nullptr;
    if (!json_object_is_type(parent, json_type_object) || !json_object_object_get_ex(parent, name, &value)) return nullptr;
    return json_object_is_type(value, type) ? value : nullptr;
}

std::string_view string_value(json_object* value) {
    if (!json_object_is_type(value, json_type_string)) return {};
    const std::string_view text(json_object_get_string(value), json_object_get_string_len(value));
    for (unsigned char ch : text) if (ch < 32 || ch == 127) return {};
    return text;
}

std::string_view text(json_object* parent, const char* name) {
    return string_value(field(parent, name, json_type_string));
}

int number(json_object* parent, const char* name) {
    auto* value = field(parent, name, json_type_int);
    if (!value) return -1;
    const auto n = json_object_get_int64(value);
    return n >= 0 && n <= INT_MAX ? int(n) : -1;
}

bool safe_code(std::string_view value, size_t max) {
    return value.size() > 0 && value.size() <= max &&
        value.find_first_not_of("0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_-") == value.npos;
}

bool read_scopes(json_object* root) {
    auto* scopes = field(root, "scopes", json_type_array);
    if (!scopes || json_object_array_length(scopes) != 2) return false;
    const auto one = string_value(json_object_array_get_idx(scopes, 0));
    const auto two = string_value(json_object_array_get_idx(scopes, 1));
    return (one == "platforms.read" && two == "roms.read") || (two == "platforms.read" && one == "roms.read");
}

void count_text(Label<40>& label, int count) {
    label.format("%d game%s", count, count == 1 ? "" : "s");
}

bool shelves(json_object* array, bool ps5, Panel& panel) {
    if (!json_object_is_type(array, json_type_array)) return false;
    panel.kind = Kind::Home;
    panel.title = "Your consoles";
    int total = 0;
    for (size_t i = 0; i < json_object_array_length(array); ++i) {
        auto* item = json_object_array_get_idx(array, i);
        const auto slug = text(item, "slug");
        if (slug != "ps4" && (!ps5 || slug != "ps5")) continue;
        Shelf shelf;
        shelf.ps5 = slug == "ps5";
        shelf.icon = shelf.ps5 ? "ps5"sv : "ps4"sv;
        shelf.id = number(item, "id");
        const auto count = number(item, "rom_count");
        auto name = text(item, "display_name");
        if (name.empty()) name = text(item, "name");
        if (shelf.id < 1 || count < 0 || count > INT_MAX - total || name.empty()) return false;
        for (const auto& other : panel.tiles)
            if (shelf.id == other.id || shelf.ps5 == other.ps5) return false;
        shelf.name = name.data();
        count_text(shelf.detail, count);
        total += count;
        panel.tiles.add(shelf);
    }
    if (panel.tiles.size() == 2 && panel.tiles[0].ps5) std::swap(panel.tiles[0], panel.tiles[1]);
    panel.detail.format("%d game%s", total, total == 1 ? "" : "s");
    if (panel.tiles.empty()) panel.message = "No PS4 or PS5 games found. Refresh to check again.";
    else panel.cursor = 0;
    return true;
}

bool game(json_object* item, const Query& query, Entry& entry, Panel* files = nullptr) {
    entry.id = number(item, "id");
    const auto slug = text(item, "platform_slug");
    const int platform = number(item, "platform_id");
    if (entry.id < 1 || platform < 1) return false;
    if (slug == "ps4" && platform == query.ps4) entry.console = "PS4";
    else if (slug == "ps5" && platform == query.ps5) entry.console = "PS5";
    else return false;
    auto name = text(item, "name");
    if (name.empty()) name = text(item, "fs_name_no_ext");
    if (name.empty()) name = text(item, "fs_name");
    if (name.empty()) return false;
    entry.name = name.data();
    // Recognize only this game's RomM thumbnail. Never send a server-supplied URL.
    char prefix[128];
    std::snprintf(prefix, sizeof prefix, "/assets/romm/resources/roms/%d/%d/cover/", platform, entry.id);
    auto cover = text(item, "path_cover_small");
    cover = cover.substr(0, cover.find('?'));
    if (cover.starts_with(prefix)) {
        cover.remove_prefix(std::strlen(prefix));
        if (cover == "small.png" || cover == "small.webp") entry.artPlatform = platform;
    }
    auto* missing = field(item, "missing_from_fs", json_type_boolean);
    auto* array = field(item, "files", json_type_array);
    if (!missing || !array) return false;
    const int total = static_cast<int>(json_object_array_length(array));
    if (files) {
        if (files->first && files->first >= total) return false;
        files->total = total;
        files->cursor = total ? 0 : -1;
    }
    PackageSummary summary;
    for (int i = 0; i < total; ++i) {
        auto* file = json_object_array_get_idx(array, i);
        const auto title = text(file, "file_name");
        auto* size = field(file, "file_size_bytes", json_type_int);
        auto* absent = field(file, "missing_from_fs", json_type_boolean);
        if (title.empty() || !size || !absent || json_object_get_int64(size) < 0) return false;
        const auto bytes = json_object_get_uint64(size);
        Label<40> description;
        const bool unavailable = json_object_get_boolean(missing) || json_object_get_boolean(absent);
        const bool package = package_name(title);
        if (bytes > INT64_MAX || !summary.add(package, unavailable, bytes)) return false;
        if (unavailable) description = "Missing";
        else if (!package) description = "Other file";
        else if (!bytes) description = "Empty package";
        else size_text(description, bytes);
        Package pkg;
        if (package && !unavailable && bytes) {
            const int id = number(file, "id");
            if (id > 0) pkg = {entry.id, id, bytes};
            if (id < 1) description = "Missing file ID";
            if (id < 1 || entry.packages.size() == 8) entry.individual = true;
            else {
                for (const auto& other : entry.packages) if (other.file == id) return false;
                entry.packages.add(pkg);
            }
        }
        if (files && i >= files->first && files->rows.size() < 8)
            files->rows.add({title.data(), description.c_str(), pkg});
    }
    if (summary.bytes) size_text(entry.size, summary.bytes);
    else entry.size = json_object_get_boolean(missing) ? "Game missing" : summary.reason();
    return true;
}

bool library(json_object* root, const Query& q, Panel& panel) {
    auto* items = field(root, "items", json_type_array);
    panel.kind = Kind::Library;
    panel.first = q.offset;
    if (q.favoriteTotal) {
        if (!items || json_object_array_length(items) > size_t(q.ids.size())) return false;
        panel.favoritesPage = true;
        panel.total = q.favoriteTotal;
        panel.title = "Favorites";
        panel.detail.format("%d saved", panel.total);
        for (int id : q.ids) {
            Entry placeholder;
            placeholder.id = id;
            placeholder.name.format("Unavailable game %d", id);
            placeholder.size = "Unavailable";
            panel.cells.add(placeholder);
        }
        for (size_t i = 0; i < json_object_array_length(items); ++i) {
            Entry entry;
            if (!game(json_object_array_get_idx(items, i), q, entry)) return false;
            int pos = 0;
            while (pos < q.ids.size() && q.ids[pos] != entry.id) ++pos;
            if (pos == q.ids.size() || !panel.cells[pos].console.empty()) return false;
            panel.cells[pos] = entry;
        }
        panel.cursor = 0;
        return true;
    }
    panel.total = number(root, "total");
    if (!items || panel.total < q.offset || (q.offset && panel.total == q.offset) ||
        json_object_array_length(items) != size_t(std::min(8, panel.total - q.offset))) return false;
    auto* index = field(root, "char_index", json_type_object);
    if (index && q.order < 2 && json_object_object_length(index) <= 64) {
        json_object_object_foreach(index, key, value) {
            (void)value;
            const int offset = number(index, key);
            if (offset < 0 || offset >= panel.total) { panel.starts.count = 0; break; }
            // The console runtime does not export libc++'s integer sort.
            int pos = panel.starts.size();
            while (pos && panel.starts[pos - 1] > offset) --pos;
            if (pos && panel.starts[pos - 1] == offset) continue;
            panel.starts.add(offset);
            for (int i = panel.starts.size() - 1; i > pos; --i) panel.starts[i] = panel.starts[i - 1];
            panel.starts[pos] = offset;
        }
    }
    panel.detail.format("%d game%s", panel.total, panel.total == 1 ? "" : "s");
    if (*q.search) panel.title.format("Search results for %s", q.search);
    for (size_t i = 0; i < json_object_array_length(items); ++i) {
        Entry entry;
        if (!game(json_object_array_get_idx(items, i), q, entry)) return false;
        for (const auto& other : panel.cells) if (entry.id == other.id) return false;
        panel.cells.add(entry);
    }
    if (panel.cells.empty()) panel.message = "No games found.";
    else panel.cursor = 0;
    return true;
}
}  // namespace

bool Session::prepare_device() {
    if (*installation_) return true;
    unsigned char random[16]{};
#ifdef RB_PS_LIBRARY
    // Avoid the random module in this diagnostic and require a complete OS read.
    auto* source = std::fopen("/dev/urandom", "rb");
    if (!source) return false;
    const auto count = std::fread(random, 1, sizeof random, source);
    const bool complete = count == sizeof random && !std::ferror(source);
    if (std::fclose(source) != 0 || !complete) return false;
#else
    if (sceRandomGetRandomNumber(random, sizeof random) != 0) return false;
#endif
    constexpr char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < sizeof random; ++i) {
        installation_[2 * i] = hex[random[i] >> 4];
        installation_[2 * i + 1] = hex[random[i] & 15];
    }
    return true;
}

Result Session::start(const Request& request, Answer& answer) {
    if (*token_ || !std::memchr(request.server.host, 0, sizeof request.server.host) ||
        !preview::ServerAddress::valid(request.server.host)) return Result::Invalid;
    server_ = request.server;
    ps5_ = request.ps5;
    if (!prepare_device()) return Result::DeviceUnavailable;
    char body[360];
    std::snprintf(body, sizeof body, R"({"client_device_identifier":"%s","client":"rommbridge","client_version":"0.1",)"
        R"("name":"RomMBridge on %s","platform":"%s","requested_scopes":["platforms.read","roms.read"]})",
        installation_, ps5_ ? "PS5" : "PS4", ps5_ ? "ps5" : "ps4");
    Response response;
    response.send(server_, "POST", "/api/auth/device/init", body, nullptr);
    if (!response.status) return Result::Offline;
    if (response.status != 201 && response.status != 200) return Result::Invalid;
    auto* root = response.root;
    const auto user = text(root, "user_code"), device = text(root, "device_code");
    answer.interval = number(root, "interval");
    answer.expires = number(root, "expires_in");
    if (!safe_code(user, 32) || !safe_code(device, 128) || device.size() < 32 || user == device ||
        answer.interval < 1 || answer.expires < 1 || answer.expires > 86400) return Result::Invalid;
    char complete[96];
    std::snprintf(complete, sizeof complete, "/pair/device?user_code=%s", user.data());
    if (text(root, "verification_path") != "/pair/device" || text(root, "verification_path_complete") != complete)
        return Result::Invalid;
    std::memcpy(device_, device.data(), device.size() + 1);

    auto& panel = answer.panel;
    panel.kind = Kind::Pairing;
    panel.qr.format("https://%s%s", server_.host, complete);
    FileRow page{"Open this page on a phone or computer", {}};
    page.detail.format("https://%s/pair/device", server_.host);
    panel.rows.add(page);
    panel.rows.add({"Code", user.data()});
    panel.message = "Waiting for approval";
    panel.hint(Key::Back, "Cancel");
    return Result::Ok;
}

Result Session::poll() {
    if (!*device_ || *token_) return Result::Invalid;
    char body[160];
    std::snprintf(body, sizeof body, R"({"device_code":"%s"})", device_);
    Response response;
    response.send(server_, "POST", "/api/auth/device/token", body, nullptr);
    if (response.status == 429) return Result::Slow;
    if (!response.status || response.status >= 500) return Result::Offline;
    auto* root = response.root;
    if (response.status == 400) {
        const auto message = text(root, "detail");
        if (message == "authorization_pending") return Result::Pending;
        if (message == "slow_down") return Result::Slow;
        if (message == "access_denied") return Result::Denied;
        if (message == "expired_token") return Result::Expired;
    }
    if (response.status != 200) return Result::Invalid;
    const auto token = text(root, "access_token");
    const int id = number(root, "id");
    if (id < 1 || !token.starts_with("rmm_") || !safe_code(token, 512) || text(root, "device_id").empty()) return Result::Invalid;
    std::memcpy(token_, token.data(), token.size() + 1);
    tokenId_ = id;
    if (!read_scopes(root)) {
        if (disconnect() != Result::Ok) return Result::RevokeFailed;
        return Result::Invalid;
    }
    return Result::Ok;
}

Result Session::disconnect() {
    bool revoked = true;
    if (*token_) {
        char path[64];
        std::snprintf(path, sizeof path, "/api/client-tokens/%d", tokenId_);
        Response response;
        response.send(server_, "DELETE", path, nullptr, token_);
        revoked = response.status == 200 || response.status == 204 || response.status == 401;
    }
    tokenId_ = 0;
    std::memset(token_, 0, sizeof token_);
    std::memset(device_, 0, sizeof device_);
    server_ = {};
    return revoked ? Result::Ok : Result::RevokeFailed;
}

int Session::cover(int platform, int id, unsigned char* bytes, size_t capacity) {
    if (!*token_ || platform < 1 || id < 1) return 0;
    char path[128];
    std::snprintf(path, sizeof path, "/assets/romm/resources/roms/%d/%d/cover/small.png", platform, id);
    size_t size = 0;
    const auto result = preview::send_https(server_, "GET", path, nullptr, token_,
                                            reinterpret_cast<char*>(bytes), capacity, size);
    return result.state == preview::CheckState::Ready && result.status == 200 ? int(size) : 0;
}

Result Session::load(const Request& request, Answer& answer) {
    if (!*token_) return Result::SignedOut;
    const auto& q = request.query;
    char path[512]{};
    if (request.action == Action::Shelves) std::snprintf(path, sizeof path, "/api/platforms");
    else {
        if (q.ps4 < 0 || q.ps5 < 0 || (!q.ps4 && !q.ps5) || (!ps5_ && q.ps5)) return Result::Invalid;
        if (request.action == Action::Details || request.action == Action::CheckFile) {
            if (request.game < 1 || request.firstFile < 0) return Result::Invalid;
            std::snprintf(path, sizeof path, "/api/roms/%d", request.game);
        } else if (q.favoriteTotal) {
            if (q.favoriteTotal < 1 || q.favoriteTotal > 64 || q.offset < 0 || q.offset >= q.favoriteTotal ||
                q.ids.size() != std::min(8, q.favoriteTotal - q.offset)) return Result::Invalid;
            std::strcpy(path, "/api/roms?with_files=true&with_provider_metadata=false&with_char_index=false&with_rom_id_index=false");
            for (int id : q.ids) {
                if (id <= 0) return Result::Invalid;
                const auto used = std::strlen(path);
                std::snprintf(path + used, sizeof path - used, "&rom_ids=%d", id);
            }
        } else {
            if (q.offset < 0 || !std::memchr(q.search, 0, sizeof q.search)) return Result::Invalid;
            char search[80]{};
            int n = 0;
            for (const char c : std::string_view(q.search)) {
                if (c < 32 || c > 126) return Result::Invalid;
                if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
                    search[n++] = c;
                else {
                    constexpr char hex[] = "0123456789ABCDEF";
                    search[n++] = '%';
                    search[n++] = hex[c >> 4];
                    search[n++] = hex[c & 15];
                }
            }
            char extra[48]{};
            if (q.ps4 && q.ps5) std::snprintf(extra, sizeof extra, "&platform_ids=%d", q.ps5);
            if (q.order < 0 || q.order >= int(std::size(orders))) return Result::Invalid;
            std::snprintf(path, sizeof path, "/api/roms?with_files=true&with_char_index=%s&with_rom_id_index=false"
                "&with_provider_metadata=false&order_by=%s&order_dir=%s&offset=%d&limit=8&platform_ids=%d%s%s%s",
                q.order < 2 ? "true" : "false", orders[q.order].field, q.order ? "desc" : "asc", q.offset, q.ps4 ? q.ps4 : q.ps5, extra, *search ? "&search_term=" : "", search);
        }
    }
    Response response;
    response.send(server_, "GET", path, nullptr, token_, 2 * 1024 * 1024);
    if (response.status == 401) {
        std::memset(token_, 0, sizeof token_);
        tokenId_ = 0;
        return Result::SignedOut;
    }
    if (!response.status || response.status >= 500 || response.status == 429) return Result::Retry;
    if (response.status != 200) return Result::Invalid;
    auto& panel = answer.panel;
    panel.bar = "Read-only library";
    panel.who = server_.host;
    if (request.action == Action::Shelves) {
        if (!shelves(response.root, ps5_, panel)) return Result::Invalid;
    } else if (request.action == Action::List) {
        if (!library(response.root, q, panel)) return Result::Invalid;
    } else {
        Entry entry;
        panel.kind = Kind::Game;
        panel.first = request.firstFile;
        if (!game(response.root, q, entry, &panel) || entry.id != request.game) return Result::Invalid;
        if (request.action == Action::CheckFile) {
            const auto expected = request.expected;
            if (expected.game != entry.id || expected.file < 1 || !expected.bytes) return Result::Invalid;
            auto* files = field(response.root, "files", json_type_array);
            if (json_object_get_boolean(field(response.root, "missing_from_fs", json_type_boolean))) return Result::Invalid;
            for (size_t i = 0; i < json_object_array_length(files); ++i) {
                auto* file = json_object_array_get_idx(files, i);
                if (number(file, "id") != expected.file) continue;
                const auto name = text(file, "file_name");
                if (!panel.title.empty() || !package_name(name) ||
                    json_object_get_boolean(field(file, "missing_from_fs", json_type_boolean)) ||
                    json_object_get_uint64(field(file, "file_size_bytes", json_type_int)) != expected.bytes) return Result::Invalid;
                panel.title = name.data();
            }
            if (panel.title.empty()) return Result::Invalid;

            return Result::Ok;
        }
        panel.gameId = entry.id;
        panel.artPlatform = entry.artPlatform;
        panel.console = entry.console;
        auto summary = text(response.root, "summary");
        if (summary.empty()) summary = text(response.root, "description");
        if (!summary.empty()) panel.summary = summary.data();
        panel.title = entry.name.c_str();
        panel.detail = entry.size.c_str();
        if (!panel.total) panel.message = "RomM listed no files for this game.";
        panel.hint(Key::Back, "Back");
        if (panel.total > 8) panel.hint(Key::Next, "Page");
    }

    return Result::Ok;
}

void Session::perform(const Request& request, Answer& answer) {
    // The render loop supplies a reusable response slot. Keep panels off the worker stack.
    static constexpr Answer empty{};
    answer = empty;
    Result result = Result::Invalid;
    switch (request.action) {
        case Action::Start: result = start(request, answer); break;
        case Action::Poll:
            result = poll();
            if (result != Result::Pending && result != Result::Slow && result != Result::Offline)
                std::memset(device_, 0, sizeof device_);
            break;
        case Action::Disconnect: result = disconnect(); break;
        case Action::Shelves:
        case Action::List:
        case Action::CheckFile:
        case Action::Details: result = load(request, answer); break;
        default: break;
    }
    if (result != Result::Ok) answer = empty;
    answer.result = result;
}

Answer Session::perform(const Request& request) {
    Answer answer;
    perform(request, answer);
    return answer;
}
}  // namespace rb::tv

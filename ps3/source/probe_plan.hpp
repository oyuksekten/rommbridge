// The parts of the download test that also run on a PC (tests/probe_test.cpp).
#pragma once
#include "rb/http.hpp"

#include <json-c/json.h>

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <expected>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace probe {

enum class Kind { Download, Idle, Covers, Lookup };

struct Run {
    std::string name;
    Kind kind = Kind::Download;
    std::string url, sha1, bearer;
    uint64_t size = 0;
    std::vector<std::string> urls;
};
struct Plan {
    std::vector<Run> runs;
    bool automatic = false;
    // Only for the PSP. The PS3 test leaves them alone.
    int screenMinutes = 0;  // 0: not asked for
    bool cover = false, announce = false;
};

constexpr size_t maxPlanBytes = 64 * 1024;
constexpr size_t maxRuns = 12;
constexpr size_t maxCovers = 12;
constexpr int maxScreenMinutes = 600;

// Without the query and any login, which may hold secrets.
inline std::string shown_url(std::string_view url) {
    const size_t host = url.find("://") + 3;
    const size_t path = std::min(url.find_first_of("/?#", host), url.size());
    return rb::origin_of(url) + std::string(url.substr(path, url.find_first_of("?#", path) - path));
}

inline bool valid_sha1(std::string_view text) {
    return text.size() == 40 && text.find_first_not_of("0123456789abcdef") == text.npos;
}

// The error says what is wrong without repeating any value from the file, except a run's checked name.
inline std::expected<Plan, std::string> parse_plan(const std::string& text) {
    const auto wrong = [](std::string why) { return std::unexpected("probe.json: " + std::move(why)); };
    if (text.size() > maxPlanBytes) return wrong("larger than 64 KB");

    const std::unique_ptr<json_tokener, void (*)(json_tokener*)> tokener(json_tokener_new_ex(8), json_tokener_free);
    if (!tokener) return wrong("out of memory");
    const std::unique_ptr<json_object, int (*)(json_object*)> root(
        json_tokener_parse_ex(tokener.get(), text.c_str(), static_cast<int>(text.size())), json_object_put);
    if (!root || json_tokener_get_error(tokener.get()) != json_tokener_success) return wrong("not complete JSON");
    if (text.find_first_not_of(" \t\r\n", json_tokener_get_parse_end(tokener.get())) != text.npos)
        return wrong("text after the end");

    const auto string_of = [](json_object* value) {
        return std::string(json_object_get_string(value), static_cast<size_t>(json_object_get_string_len(value)));
    };
    const auto text_at = [&](json_object* object, const char* key) {
        json_object* value = nullptr;
        const bool found = json_object_object_get_ex(object, key, &value) && json_object_is_type(value, json_type_string);
        return found ? string_of(value) : std::string();
    };

    json_object *runs = nullptr, *automatic = nullptr;
    if (!json_object_is_type(root.get(), json_type_object) || !json_object_object_get_ex(root.get(), "runs", &runs) ||
        !json_object_is_type(runs, json_type_array))
        return wrong("no \"runs\" list");
    const size_t count = json_object_array_length(runs);
    if (count == 0 || count > maxRuns) return wrong("needs 1 to 12 runs");

    Plan plan;
    plan.automatic = json_object_object_get_ex(root.get(), "auto", &automatic) && json_object_get_boolean(automatic);
    if (json_object* screen = nullptr; json_object_object_get_ex(root.get(), "screen", &screen)) {
        const int64_t minutes = json_object_is_type(screen, json_type_int) ? json_object_get_int64(screen) : 0;
        if (minutes < 1 || minutes > maxScreenMinutes) return wrong("\"screen\" needs 1 to 600 minutes");
        plan.screenMinutes = static_cast<int>(minutes);
    }
    for (const auto& [key, value] : {std::pair("cover", &plan.cover), std::pair("announce", &plan.announce)}) {
        json_object* given = nullptr;
        if (!json_object_object_get_ex(root.get(), key, &given)) continue;
        if (!json_object_is_type(given, json_type_boolean)) return wrong("\"" + std::string(key) + "\" needs true or false");
        *value = json_object_get_boolean(given);
    }
    for (size_t i = 0; i < count; ++i) {
        json_object* entry = json_object_array_get_idx(runs, i);
        const std::string number = "run " + std::to_string(i + 1);
        if (!json_object_is_type(entry, json_type_object)) return wrong(number + " is not an object");
        Run run;
        run.name = text_at(entry, "name");
        // The name becomes part of a file name.
        if (run.name.empty() || run.name.size() > 16 ||
            !std::ranges::all_of(run.name, [](char c) {
                return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
            }))
            return wrong(number + " needs a name of 1 to 16 letters or digits");
        const auto same = [&](const Run& other) {
            return std::ranges::equal(other.name, run.name, [](char a, char b) { return (a | 0x20) == (b | 0x20); });
        };
        if (std::ranges::any_of(plan.runs, same)) return wrong(number + " repeats a name");

        const std::string where = "run " + run.name;
        const std::string kind = text_at(entry, "kind");
        if (kind == "idle")
            run.kind = Kind::Idle;
        else if (kind == "covers")
            run.kind = Kind::Covers;
        else if (kind == "lookup")
            run.kind = Kind::Lookup;
        else if (!kind.empty() && kind != "download")
            return wrong(where + " has an unknown kind");

        run.bearer = text_at(entry, "bearer");
        if (std::ranges::any_of(run.bearer, [](unsigned char c) { return c <= 0x20 || c >= 0x7f; }))
            return wrong(where + " has a bearer with spaces or control characters");

        if (run.kind == Kind::Covers) {
            json_object* urls = nullptr;
            if (!json_object_object_get_ex(entry, "urls", &urls) || !json_object_is_type(urls, json_type_array))
                return wrong(where + " has no \"urls\" list");
            const size_t covers = json_object_array_length(urls);
            if (covers == 0 || covers > maxCovers) return wrong(where + " needs 1 to 12 urls");
            for (size_t j = 0; j < covers; ++j) {
                json_object* url = json_object_array_get_idx(urls, j);
                run.urls.push_back(json_object_is_type(url, json_type_string) ? string_of(url) : "");
                if (rb::origin_of(run.urls.back()).empty()) return wrong(where + " has a wrong address");
            }
        } else {
            run.url = text_at(entry, "url");
            if (rb::origin_of(run.url).empty()) return wrong(where + " has a wrong address");
        }

        if (run.kind == Kind::Download || run.kind == Kind::Idle) {
            json_object* size = nullptr;
            if (!json_object_object_get_ex(entry, "size", &size) || !json_object_is_type(size, json_type_int) ||
                json_object_get_int64(size) <= 0)
                return wrong(where + " needs a size in bytes");
            run.size = static_cast<uint64_t>(json_object_get_int64(size));
            run.sha1 = text_at(entry, "sha1");
            for (char& c : run.sha1)
                if (c >= 'A' && c <= 'F') c = static_cast<char>(c + 0x20);
            if (!valid_sha1(run.sha1)) return wrong(where + " needs a sha1 of 40 hex digits");
        }
        plan.runs.push_back(std::move(run));
    }
    return plan;
}

// Seconds to wait before trying again, after this many earlier failures in a row.
inline int retry_seconds(int failures) {
    constexpr int waits[] = {5, 10, 20, 40, 60};
    return waits[std::clamp(failures, 0, 4)];
}

inline std::string to_hex(const void* data, size_t size) {
    std::string text;
    for (size_t i = 0; i < size; ++i) {
        const unsigned char byte = static_cast<const unsigned char*>(data)[i];
        text += "0123456789abcdef"[byte >> 4];
        text += "0123456789abcdef"[byte & 15];
    }
    return text;
}
inline bool from_hex(std::string_view text, void* data, size_t size) {
    if (text.size() != size * 2 || text.find_first_not_of("0123456789abcdef") != text.npos) return false;
    for (size_t i = 0; i < size; ++i)
        std::from_chars(text.data() + i * 2, text.data() + i * 2 + 2, static_cast<unsigned char*>(data)[i], 16);
    return true;
}

// How far the part file is known to be on the disk, and what is needed to go on from there.
struct Position {
    uint64_t sequence = 0, offset = 0, size = 0;
    std::string sha1, validator, hash;
};

inline std::string position_check(std::string_view body) {
    uint64_t sum = 0xcbf29ce484222325;  // FNV-1a
    for (const unsigned char c : body) sum = (sum ^ c) * 0x100000001b3;
    return to_hex(&sum, sizeof sum) + "\n";
}

inline std::string to_text(const Position& position) {
    const std::string body = std::to_string(position.sequence) + "\n" + std::to_string(position.offset) + "\n" +
                             std::to_string(position.size) + "\n" + position.sha1 + "\n" + position.validator + "\n" +
                             position.hash + "\n";
    return body + position_check(body);
}

inline std::optional<Position> position_from(std::string_view text) {
    constexpr size_t checkSize = 17;
    if (text.size() < checkSize) return {};
    std::string_view body = text.substr(0, text.size() - checkSize);
    if (text.substr(body.size()) != position_check(body)) return {};

    bool ok = true;
    const auto line = [&] {
        const size_t end = body.find('\n');
        ok = ok && end != body.npos;
        if (!ok) return std::string_view();
        const std::string_view result = body.substr(0, end);
        body.remove_prefix(end + 1);
        return result;
    };
    const auto number = [&] {
        const std::string_view digits = line();
        uint64_t value = 0;
        const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), value);
        ok = ok && error == std::errc() && end == digits.data() + digits.size();
        return value;
    };
    Position position;
    position.sequence = number();
    position.offset = number();
    position.size = number();
    position.sha1 = line();
    position.validator = line();
    position.hash = line();
    if (!ok || !body.empty()) return {};
    return position;
}

// Records go to two files in turn, so one is always whole. This picks the later one.
inline std::optional<Position> newest(std::optional<Position> a, std::optional<Position> b) {
    if (!a || (b && b->sequence > a->sequence)) return b;
    return a;
}

// Where to go on. The part file is cut back to this, as later bytes may not have reached the disk.
inline uint64_t resume_at(const std::optional<Position>& position, const Run& run, uint64_t partSize) {
    if (!position || position->size != run.size || position->sha1 != run.sha1) return 0;
    if (position->offset > run.size || position->offset > partSize) return 0;
    return position->offset;
}

// A file over 4 GiB is only a full test if a download went on from beyond what 32 bits can hold.
inline bool resume_proven(uint64_t size, uint64_t highestResume) {
    constexpr uint64_t limit = uint64_t{1} << 32;
    return size <= limit || highestResume > limit;
}

// Average speeds in bytes a second. Times are in microseconds.
class Meter {
public:
    void begin(int64_t now) { start_ = last_ = now; }
    void add(uint64_t bytes, int64_t now) {
        count_to(now);
        waiting_ = false;
        bytes_ += bytes;
    }
    void failed(int64_t now) {
        count_to(now);
        waiting_ = true;
    }
    // Leaves out only the time from a failed connection to the next received byte.
    uint64_t receiving() const { return rate(active_); }
    uint64_t overall(int64_t now) const { return rate(now - start_); }

private:
    void count_to(int64_t now) {
        if (!waiting_) active_ += now - last_;
        last_ = now;
    }
    uint64_t rate(int64_t time) const { return time > 0 ? bytes_ * 1000000 / static_cast<uint64_t>(time) : 0; }
    int64_t start_ = 0, last_ = 0, active_ = 0;
    uint64_t bytes_ = 0;
    bool waiting_ = false;
};

}  // namespace probe

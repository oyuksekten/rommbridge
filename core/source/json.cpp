#include "json.hpp"

#include "lock.hpp"

#include <climits>
#include <new>
#include <utility>

namespace rb {
namespace {

// RomM's own replies nest about 8 levels.
constexpr int maxJsonDepth = 32;

struct FreeTokener {
    void operator()(json_tokener* tokener) const { json_tokener_free(tokener); }
};

#ifdef RB_PSP
// json-c changes the locale while it reads, and there all threads have the same one.
Lock parsing;
#endif

}  // namespace

Json parse_json(const std::string& text) {
#ifdef RB_PSP
    if (!parsing.ready()) throw std::bad_alloc();  // the PSP had no room for it
    const std::lock_guard<Lock> guard(parsing);
#endif
    const std::unique_ptr<json_tokener, FreeTokener> tokener(json_tokener_new_ex(maxJsonDepth));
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

std::string_view raw_text(json_object* object, const char* name) {
    json_object* value = member(object, name, json_type_string);
    if (!value) return {};
    return {json_object_get_string(value), static_cast<size_t>(json_object_get_string_len(value))};
}

}  // namespace rb

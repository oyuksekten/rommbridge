// Reading JSON with json-c, for the sources in this folder and for shared/updates.
#pragma once
#include <json-c/json.h>

#include <memory>
#include <string>
#include <string_view>

namespace rb {

struct FreeJson {
    void operator()(json_object* value) const { json_object_put(value); }
};
using Json = std::unique_ptr<json_object, FreeJson>;

// Nothing for invalid JSON, and also for a lone null. Throws std::bad_alloc.
Json parse_json(const std::string& text);
// Nothing when it is missing or of another type.
json_object* member(json_object* object, const char* name, json_type type);
// Empty also when the field is missing, null or not text. The view is into the object.
std::string_view raw_text(json_object* object, const char* name);

}  // namespace rb

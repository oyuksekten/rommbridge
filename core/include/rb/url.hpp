#pragma once
#include <string>
#include <string_view>

namespace rb {

// Keeps letters, digits and "-._~", so the result is safe as one path part or query value.
std::string percent_encode(std::string_view text);

// The full address of something the server named, by path or by full address. Spaces and non-ASCII letters are encoded.
// Empty when it is not certainly on `origin`, which is in origin_of's form.
std::string address_on(std::string_view origin, std::string_view address);

// Where RomM serves one file of a game. Empty when the origin is not valid.
std::string file_address(std::string_view origin, int romId, int fileId, std::string_view fileName);

}  // namespace rb

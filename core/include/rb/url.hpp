#pragma once
#include <string>
#include <string_view>

namespace rb {

// "https://host:port", default port included. Empty when the URL is not a valid http(s) one.
std::string origin_of(std::string_view url);

// Keeps letters, digits and "-._~", so the result can't end a path part or query value.
// "." and ".." stay as they are: as a whole path part they still mean this folder and the one above.
std::string percent_encode(std::string_view text);

// The full address of something the server named, by path or by full address. Spaces and non-ASCII letters are encoded.
// Empty when it is not certainly on `origin`, which is in origin_of's form.
std::string address_on(std::string_view origin, std::string_view address);

// Whether the name in this origin can be one that only the player's own network knows: it has no dot, or an ending for such names.
// Then a name server outside of it says that the name doesn't exist.
bool may_be_a_home_name(std::string_view origin);

// Where RomM serves one file of a game. Empty when the origin is not valid.
std::string file_address(std::string_view origin, int romId, int fileId, std::string_view fileName);

}  // namespace rb

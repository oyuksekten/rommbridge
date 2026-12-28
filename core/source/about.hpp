// "About" of a game: what RomM knows of it, as the player reads it and as the app keeps it. All of it is the server's, or that of whoever wrote
// it there, so nothing here trusts a length or a letter.
#pragma once
#ifdef RB_PSP
#include "rb/romm.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

inline constexpr size_t mostAboutRead = 64 << 10;  // bytes of a description that are looked at, with all of its markup
inline constexpr size_t mostAboutText = 16 << 10;  // of what is shown and kept of it. That is about 20 screens
inline constexpr size_t mostAboutFact = 200;       // of one of the others

// The start of a text, at most so many bytes, without a part of a character at its end.
std::string_view cut(std::string_view text, size_t most);
// Markdown and HTML as plain text, in lines, with at most one empty line between two others. A mark that belongs to no pair stays, because
// then it isn't one. A text that is longer than the limits ends with an ellipsis.
std::string plain_text(std::string_view text);
// "Puzzle, Racing": each once, and only whole names, as far as there is room.
std::string names_text(const std::vector<std::string_view>& names);
// Of a Unix time in milliseconds. Empty when no game can be from then.
std::string year_text(int64_t milliseconds);

// The form in which it is kept. Nothing for anything else, and for another game: a server can give a number again, so the console and the
// name of the file there count too.
std::string pack_about(const Rom&, const RomAbout&);
std::optional<RomAbout> unpack_about(const Rom&, std::string_view);

}  // namespace rb
#endif

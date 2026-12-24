#include "rb/identity.hpp"

#include "text.hpp"

#include <algorithm>

namespace rb {
namespace {

constexpr size_t idLetters = 4, idDigits = 5, mostEnding = 4;

bool letter(char c) { return lower(c) >= 'a' && lower(c) <= 'z'; }
bool digit(char c) { return c >= '0' && c <= '9'; }
bool alphanumeric(char c) { return letter(c) || digit(c); }

// The first id in the name, such as "ULUS10025" for "Name [ulus-10025].iso"; empty without one.
std::string id_in(std::string_view name) {
    for (size_t at = 0; at + idLetters + idDigits <= name.size(); ++at) {
        if (at > 0 && alphanumeric(name[at - 1])) continue;
        size_t digits = at + idLetters;
        if (name[digits] == '-' || name[digits] == '_') ++digits;
        const size_t end = digits + idDigits;
        if (end > name.size() || (end < name.size() && alphanumeric(name[end]))) continue;
        std::string id = std::string(name.substr(at, idLetters)) + std::string(name.substr(digits, idDigits));
        for (char& c : id)
            if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (is_disc_id(id)) return id;
    }
    return {};
}

// Without its ending. A folder's name can have dots too, so only something like ".iso" counts as one.
std::string_view without_ending(std::string_view name) {
    const size_t dot = name.rfind('.');
    if (dot == name.npos) return name;
    const std::string_view ending = name.substr(dot + 1);
    const bool known = !ending.empty() && ending.size() <= mostEnding && std::ranges::all_of(ending, alphanumeric) &&
                       std::ranges::any_of(ending, letter);
    return known ? name.substr(0, dot) : name;
}

}  // namespace

bool is_disc_id(std::string_view text) {
    const auto capital = [](char c) { return c >= 'A' && c <= 'Z'; };
    return text.size() == idLetters + idDigits && std::ranges::all_of(text.substr(0, idLetters), capital) &&
           std::ranges::all_of(text.substr(idLetters), digit);
}

GameKey key_of_name(std::string_view name) { return {id_in(name), lower(without_ending(name))}; }

GameKey key_of(const Rom& rom) {
    if (!rom.fsName.empty() || rom.files.empty()) return key_of_name(rom.fsName);
    return key_of_name(rom.files.front().name);
}

bool same_game(const GameKey& a, const GameKey& b) {
    if (!a.id.empty() && !b.id.empty()) return a.id == b.id;
    return !a.stem.empty() && a.stem == b.stem;
}

}  // namespace rb

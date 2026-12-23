// The system keyboards' text conversions and request kinds, shared by the PS4 (IME dialog) and the PS3 (OSK). Pure: no console type here,
// so the host tests compile this. The definitions are in common/source/keyboard_text.cpp.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace ps
{
    /// UTF-8 to the keyboard's UTF-16. A bad byte becomes U+FFFD. Cut to at most maxUnits units, never inside a surrogate pair.
    std::u16string utf16_of(std::string_view utf8, size_t maxUnits);

    /// The keyboard's UTF-16 to UTF-8, up to the first 0 or maxUnits units. A lone surrogate becomes U+FFFD.
    std::string utf8_of(const char16_t *text, size_t maxUnits);

    /// What a keyboard poll found.
    enum class Typed { Open, Entered, Cancelled, Failed };

    /// What the open keyboard was asked for (the app remembers it until the keyboard closes).
    enum class Typing { Rename, Search };
} // namespace ps

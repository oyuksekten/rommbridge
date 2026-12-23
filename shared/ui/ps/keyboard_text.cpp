#include "ps/keyboard_text.hpp"

namespace ps
{
    namespace
    {
        constexpr char32_t REPLACEMENT = 0xFFFD;

        // The next code point of s from i (advancing i). A bad, overlong, surrogate or too-large sequence is one U+FFFD per bad byte.
        char32_t next_point(std::string_view s, size_t &i)
        {
            const auto byte = [&](size_t at) { return static_cast<unsigned char>(s[at]); };
            const unsigned char lead = byte(i);
            if (lead < 0x80)
            {
                ++i;
                return lead;
            }
            size_t extra  = 0;
            char32_t cp   = 0;
            char32_t least = 0;
            if (lead >= 0xC2 && lead <= 0xDF) { extra = 1; cp = lead & 0x1F; least = 0x80; }
            else if (lead >= 0xE0 && lead <= 0xEF) { extra = 2; cp = lead & 0x0F; least = 0x800; }
            else if (lead >= 0xF0 && lead <= 0xF4) { extra = 3; cp = lead & 0x07; least = 0x10000; }
            else
            {
                ++i;
                return REPLACEMENT;
            }
            if (i + extra >= s.size())
            {
                ++i;
                return REPLACEMENT;
            }
            for (size_t k = 1; k <= extra; ++k)
            {
                if ((byte(i + k) & 0xC0) != 0x80)
                {
                    ++i;
                    return REPLACEMENT;
                }
                cp = (cp << 6) | (byte(i + k) & 0x3F);
            }
            if (cp < least || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
            {
                ++i;
                return REPLACEMENT;
            }
            i += extra + 1;
            return cp;
        }

        void append_utf8(std::string &out, char32_t cp)
        {
            if (cp < 0x80) { out += static_cast<char>(cp); }
            else if (cp < 0x800)
            {
                out += static_cast<char>(0xC0 | (cp >> 6));
                out += static_cast<char>(0x80 | (cp & 0x3F));
            }
            else if (cp < 0x10000)
            {
                out += static_cast<char>(0xE0 | (cp >> 12));
                out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (cp & 0x3F));
            }
            else
            {
                out += static_cast<char>(0xF0 | (cp >> 18));
                out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
                out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                out += static_cast<char>(0x80 | (cp & 0x3F));
            }
        }
    } // namespace

    std::u16string utf16_of(std::string_view utf8, size_t maxUnits)
    {
        std::u16string out{};
        size_t i = 0;
        while (i < utf8.size())
        {
            const char32_t cp  = next_point(utf8, i);
            const size_t units = cp >= 0x10000 ? 2 : 1;
            if (out.size() + units > maxUnits) { break; }
            if (units == 2)
            {
                out += static_cast<char16_t>(0xD800 + ((cp - 0x10000) >> 10));
                out += static_cast<char16_t>(0xDC00 + ((cp - 0x10000) & 0x3FF));
            }
            else { out += static_cast<char16_t>(cp); }
        }
        return out;
    }

    std::string utf8_of(const char16_t *text, size_t maxUnits)
    {
        std::string out{};
        size_t n = 0;
        while (n < maxUnits && text[n] != 0) { ++n; }
        for (size_t i = 0; i < n; ++i)
        {
            const char16_t u = text[i];
            if (u >= 0xD800 && u <= 0xDBFF && i + 1 < n && text[i + 1] >= 0xDC00 && text[i + 1] <= 0xDFFF)
            {
                const char32_t cp = 0x10000 + ((static_cast<char32_t>(u) - 0xD800) << 10) + (text[i + 1] - 0xDC00);
                append_utf8(out, cp);
                ++i;
            }
            else if (u >= 0xD800 && u <= 0xDFFF) { append_utf8(out, REPLACEMENT); }
            else { append_utf8(out, u); }
        }
        return out;
    }
} // namespace ps

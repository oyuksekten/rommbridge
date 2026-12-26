#include "text.hpp"

namespace rb {
namespace {

// The length of the UTF-8 character at the start of the text, and its number. 0 when it is not valid.
size_t character(std::string_view text, char32_t& number) {
    const auto byte = [&](size_t i) { return static_cast<unsigned char>(text[i]); };
    const unsigned char first = byte(0);
    if (first < 0x80) {
        number = first;
        return 1;
    }
    const size_t length = first >= 0xf0 ? 4 : first >= 0xe0 ? 3 : 2;
    if (first < 0xc2 || first > 0xf4 || text.size() < length) return 0;
    number = first & (0x7f >> length);
    for (size_t i = 1; i < length; ++i) {
        if ((byte(i) & 0xc0) != 0x80) return 0;
        number = number << 6 | (byte(i) & 0x3f);
    }
    const bool tooLong = (length == 3 && number < 0x800) || (length == 4 && number < 0x10000);
    const bool surrogate = number >= 0xd800 && number < 0xe000;
    return tooLong || surrogate || number > 0x10ffff ? 0 : length;
}

}  // namespace

std::string clean(std::string_view text) {
    std::string result;
    while (!text.empty()) {
        char32_t number = 0;
        const size_t length = character(text, number);
        if (length == 0)
            result += "\xEF\xBF\xBD";
        else if (number < 0x20 || (number >= 0x7f && number < 0xa0))
            result += ' ';
        else
            result += text.substr(0, length);
        text.remove_prefix(std::max<size_t>(length, 1));
    }
    return result;
}

std::string cut_text(std::string_view data) {
    data = data.substr(0, data.find('\0'));
    // Of what is looked at, clean leaves at least half: more than is kept.
    std::string text = clean(data.substr(0, 4 * longestText));
    if (text.size() <= longestText) return text;
    size_t length = longestText;
    while (length > 0 && (static_cast<unsigned char>(text[length]) & 0xc0) == 0x80) --length;
    text.resize(length);
    return text;
}

}  // namespace rb

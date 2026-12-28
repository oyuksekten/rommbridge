#include "about.hpp"

#ifdef RB_PSP
#include "packing.hpp"
#include "text.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

namespace rb {
namespace {

constexpr uint64_t formatVersion = 2;
constexpr std::string_view ellipsis = "\u2026";
// How far the end of something is looked for. So a text that only has beginnings takes no longer than another one.
constexpr size_t longestTag = 2000, longestMarked = 500;

constexpr bool is_digit(char c) { return c >= '0' && c <= '9'; }
constexpr bool is_letter(char c) { return lower(c) >= 'a' && lower(c) <= 'z'; }
constexpr bool is_word(char c) { return is_digit(c) || is_letter(c) || static_cast<unsigned char>(c) >= 0x80; }
constexpr bool is_sign(char c) { return c > ' ' && c < 0x7f && !is_word(c); }

void add_character(std::string& to, uint32_t number) {
    if (number < 0x80) {
        to += static_cast<char>(number);
        return;
    }
    const int more = number < 0x800 ? 1 : number < 0x10000 ? 2 : 3;
    constexpr uint8_t starts[] = {0, 0xc0, 0xe0, 0xf0};
    to += static_cast<char>(starts[more] | number >> (6 * more));
    for (int i = more; i-- > 0;) to += static_cast<char>(0x80 | (number >> (6 * i) & 0x3f));
}

// ---- HTML

// What takes the place of a tag, or nothing when it isn't one of HTML's: such as "<3" or "<Name>".
std::optional<std::string_view> in_place_of(std::string_view name, bool ends) {
    using namespace std::string_view_literals;
    static constexpr std::string_view paragraphs[] = {"p"sv, "h1"sv, "h2"sv, "h3"sv, "h4"sv, "h5"sv, "h6"sv, "ul"sv, "ol"sv, "dl"sv, "table"sv, "blockquote"sv, "pre"sv, "hr"sv};
    static constexpr std::string_view lines[] = {"br"sv, "div"sv, "tr"sv, "dt"sv, "dd"sv, "section"sv, "article"sv, "header"sv, "footer"sv, "figure"sv, "figcaption"sv, "details"sv,
                            "summary"sv, "body"sv, "html"sv, "head"sv, "title"sv, "nav"sv, "main"sv};
    static constexpr std::string_view others[] = {"a"sv, "abbr"sv, "audio"sv, "b"sv, "big"sv, "button"sv, "caption"sv, "center"sv, "cite"sv, "code"sv, "col"sv, "del"sv, "em"sv,
                             "embed"sv, "font"sv, "form"sv, "i"sv, "iframe"sv, "img"sv, "input"sv, "ins"sv, "kbd"sv, "label"sv, "link"sv, "mark"sv, "meta"sv,
                             "object"sv, "picture"sv, "q"sv, "s"sv, "script"sv, "small"sv, "source"sv, "span"sv, "strike"sv, "strong"sv, "style"sv, "sub"sv,
                             "sup"sv, "svg"sv, "tbody"sv, "thead"sv, "tfoot"sv, "tt"sv, "u"sv, "video"sv, "wbr"sv};
    if (name == "li") return ends ? "" : "\n- ";
    if (name == "td" || name == "th") return " ";
    if (std::ranges::contains(paragraphs, name)) return "\n\n";
    if (std::ranges::contains(lines, name)) return "\n";
    if (std::ranges::contains(others, name)) return "";
    return {};
}
// Of a reference such as "&amp;" at the start of the text. Its length, 0 when it is none.
size_t read_reference(std::string_view text, std::string& to) {
    static constexpr std::pair<std::string_view, uint32_t> names[] = {
        {"amp", '&'}, {"lt", '<'}, {"gt", '>'}, {"quot", '"'}, {"apos", '\''}, {"nbsp", ' '}, {"ndash", 0x2013}, {"mdash", 0x2014}, {"hellip", 0x2026},
        {"lsquo", 0x2018}, {"rsquo", 0x2019}, {"ldquo", 0x201c}, {"rdquo", 0x201d}, {"laquo", 0xab}, {"raquo", 0xbb}, {"bull", 0x2022}, {"middot", 0xb7},
        {"copy", 0xa9}, {"reg", 0xae}, {"trade", 0x2122}, {"eacute", 0xe9}, {"times", 0xd7}, {"deg", 0xb0}};
    const size_t end = text.substr(0, 12).find(';');
    if (end == text.npos || end < 2) return 0;
    std::string_view name = text.substr(1, end - 1);
    uint32_t number = 0;
    if (name.starts_with('#')) {
        name.remove_prefix(1);
        const bool hex = name.starts_with('x') || name.starts_with('X');
        if (hex) name.remove_prefix(1);
        const auto [stop, error] = std::from_chars(name.data(), name.data() + name.size(), number, hex ? 16 : 10);
        if (name.empty() || error != std::errc() || stop != name.data() + name.size()) return 0;
        if (number == 0 || number > 0x10ffff || (number >= 0xd800 && number < 0xe000)) return 0;
    } else {
        const auto found = std::ranges::find(names, name, &std::pair<std::string_view, uint32_t>::first);
        if (found == std::end(names)) return 0;
        number = found->second;
    }
    add_character(to, number);
    return end + 1;
}
// Behind the tag at the start of the text, whose name ends at `at`. A ">" within quotes doesn't end it, unless the quotes have no end.
// npos when it isn't closed.
size_t end_of_tag(std::string_view text, size_t at) {
    text = text.substr(0, longestTag);
    const size_t first = text.find('>', at);
    for (size_t i = at; first != text.npos && i < text.size(); ++i) {
        if (text[i] == '>') return i;
        if (text[i] != '=') continue;
        i = text.find_first_not_of(' ', i + 1);
        if (i != text.npos && (text[i] == '"' || text[i] == '\'')) i = text.find(text[i], i + 1);
        else if (i != text.npos) --i;
        if (i == text.npos) break;
    }
    return first;
}
std::string without_html(std::string_view text) {
    std::string result;
    result.reserve(text.size());
    bool commentsEnd = true;  // else none is looked for again
    while (!text.empty()) {
        const size_t plain = std::min(text.find_first_of("<&"), text.size());
        result += text.substr(0, plain);
        text.remove_prefix(plain);
        if (text.empty()) break;
        if (text[0] == '&') {
            const size_t length = read_reference(text, result);
            if (length == 0) result += '&';
            text.remove_prefix(std::max<size_t>(length, 1));
            continue;
        }
        if (text.starts_with("<!--") && commentsEnd) {
            const size_t end = text.find("-->", 4);
            commentsEnd = end != text.npos;
            if (commentsEnd) {
                text.remove_prefix(end + 3);
                continue;
            }
        }
        const bool ends = text.starts_with("</");
        const size_t start = ends ? 2 : 1;
        size_t at = start;
        while (at < text.size() && at < start + 12 && (is_letter(text[at]) || is_digit(text[at]))) ++at;
        const std::string name = lower(text.substr(start, at - start));
        const auto instead = in_place_of(name, ends);
        const size_t end = instead ? end_of_tag(text, at) : text.npos;
        if (!instead || end == text.npos || (text[at] != '>' && text[at] != '/' && static_cast<unsigned char>(text[at]) > ' ')) {
            result += '<';
            text.remove_prefix(1);
            continue;
        }
        result += *instead;
        text.remove_prefix(end + 1);
        // What is in these isn't for reading.
        if (!ends && (name == "script" || name == "style"))
            text.remove_prefix(std::min(text.find("</"), text.size()));
    }
    return result;
}

// ---- Markdown. All of this gets one line, which is valid UTF-8.

// Without what can't be seen and changes how the rest is shown, and with a usual space for each kind of space.
std::string without_hidden(std::string_view line) {
    std::string result;
    result.reserve(line.size());
    const auto is_in = [](uint32_t number, uint32_t first, uint32_t last) { return number >= first && number <= last; };
    for (size_t at = 0; at < line.size();) {
        const auto first = static_cast<unsigned char>(line[at]);
        const size_t length = first < 0x80 ? 1 : first < 0xe0 ? 2 : first < 0xf0 ? 3 : 4;
        uint32_t number = length == 1 ? first : first & (0x7f >> length);
        for (size_t i = 1; i < length; ++i) number = number << 6 | (static_cast<unsigned char>(line[at + i]) & 0x3f);
        const bool space = number == 0xa0 || is_in(number, 0x2000, 0x200a) || number == 0x2028 || number == 0x2029 || number == 0x202f || number == 0x3000;
        const bool hidden = number == 0xad || is_in(number, 0x200b, 0x200f) || is_in(number, 0x202a, 0x202e) || is_in(number, 0x2060, 0x206f) ||
                            is_in(number, 0xfe00, 0xfe0f) || number == 0xfeff;
        if (space) result += ' ';
        else if (!hidden) result += line.substr(at, length);
        at += length;
    }
    return result;
}
void skip_spaces(std::string_view& line) { line.remove_prefix(std::min(line.find_first_not_of(' '), line.size())); }
// Such as "---" and "* * *", and the line around a piece of code.
bool is_ruler(std::string_view line) {
    if (line.starts_with("```") || line.starts_with("~~~")) return true;
    if (line.empty() || !std::string_view("-*_=").contains(line[0])) return false;
    return std::ranges::all_of(line, [&](char c) { return c == line[0] || c == ' '; }) && std::ranges::count(line, line[0]) >= 3;
}
// Where each bracket of the line is closed, 0 when it isn't. Nothing in a line that can't have a link.
std::vector<uint16_t> closed_brackets(std::string_view line) {
    if (!line.contains("](")) return {};
    constexpr uint16_t none = UINT16_MAX;
    static_assert(mostAboutRead <= none + 1);
    std::vector<uint16_t> closed(line.size());  // of one that is still open: the open one around it
    uint16_t open[2] = {none, none};            // the last one of each kind
    for (size_t i = 0; i < std::min<size_t>(line.size(), none); ++i) {
        const char c = line[i];
        uint16_t& last = open[c == '(' || c == ')'];
        if (c == '\\') {
            ++i;
        } else if (c == '[' || c == '(') {
            closed[i] = std::exchange(last, static_cast<uint16_t>(i));
        } else if ((c == ']' || c == ')') && last != none) {
            const uint16_t around = closed[last];
            closed[last] = static_cast<uint16_t>(i);
            last = around;
        }
    }
    for (uint16_t last : open)
        while (last != none) last = std::exchange(closed[last], 0);
    return closed;
}
std::string without_marks(std::string_view line) {
    std::string gone(line.size(), '\0');  // one for each byte that is only markup
    const auto drop = [&](size_t from, size_t count) { std::fill_n(gone.begin() + static_cast<std::ptrdiff_t>(from), count, '\1'); };
    const std::vector<uint16_t> closed = closed_brackets(line);
    const auto length_at = [&](size_t at) { return std::min(line.find_first_not_of(line[at], at), line.size()) - at; };
    for (size_t at = 0; at < line.size();) {
        const char c = line[at];
        if (gone[at]) {
            ++at;
        } else if (c == '\\' && at + 1 < line.size() && is_sign(line[at + 1])) {
            drop(at, 1);
            at += 2;
        } else if (c == '[') {
            const size_t end = closed.empty() ? 0 : closed[at];
            if (end != 0 && end + 1 < line.size() && line[end + 1] == '(')
                if (const size_t address = closed[end + 1]; address != 0) {
                    drop(at, 1);
                    if (at > 0 && line[at - 1] == '!') drop(at - 1, 1);
                    drop(end, address - end + 1);
                }
            ++at;
        } else if (c == '*' || c == '_' || c == '~' || c == '`') {
            const size_t count = length_at(at), next = at + count;
            const bool opens = count <= 3 && (c != '~' || count == 2) && next < line.size() && line[next] != ' ' && (at == 0 || !is_word(line[at - 1]));
            for (size_t i = next; opens && i < std::min(line.size(), next + longestMarked);) {
                if (line[i] != c || gone[i]) {
                    i += line[i] == '\\' && c != '`' ? 2 : 1;
                    continue;
                }
                const size_t same = length_at(i);
                if (same == count && line[i - 1] != ' ' && (i + same == line.size() || !is_word(line[i + same]) || (c == '*' && count > 1))) {
                    drop(at, count);
                    drop(i, count);
                    break;
                }
                i += same;
            }
            at = next;
        } else {
            ++at;
        }
    }
    std::string result;
    for (size_t i = 0; i < line.size(); ++i)
        if (!gone[i] && (line[i] != ' ' || (!result.empty() && result.back() != ' '))) result += line[i];
    while (result.ends_with(' ')) result.pop_back();
    return result;
}
std::string plain_line(std::string_view raw) {
    const std::string whole = without_hidden(clean(raw));
    std::string_view line = whole;
    while (line.ends_with(' ')) line.remove_suffix(1);
    skip_spaces(line);
    while (line.starts_with("> ") || line == ">") {
        line.remove_prefix(1);
        skip_spaces(line);
    }
    if (is_ruler(line)) return {};
    const size_t level = std::min(line.find_first_not_of('#'), line.size());
    if (level > 0 && level <= 6 && (level == line.size() || line[level] == ' ')) {
        line.remove_prefix(level);
        const size_t end = line.find_last_not_of('#');
        if (end != line.npos && line[end] == ' ') line = line.substr(0, end);
    }
    const bool item = line.starts_with("* ") || line.starts_with("+ ") || line.starts_with("- ");
    if (item) line.remove_prefix(2);
    std::string text = without_marks(line);
    return item && !text.empty() ? "- " + text : text;
}

}  // namespace

std::string_view cut(std::string_view text, size_t most) {
    if (text.size() <= most) return text;
    while (most > 0 && (static_cast<unsigned char>(text[most]) & 0xc0) == 0x80) --most;
    return text.substr(0, most);
}

std::string plain_text(std::string_view text) {
    bool more = text.size() > mostAboutRead;
    std::string whole = without_html(cut(text, mostAboutRead));
    std::string result;
    bool gap = false;
    for (std::string_view rest = whole; !rest.empty() && result.size() <= mostAboutText;) {
        const size_t end = std::min(rest.find_first_of("\r\n"), rest.size());
        const std::string line = plain_line(rest.substr(0, end));
        rest.remove_prefix(end);
        rest.remove_prefix(rest.starts_with("\r\n") ? 2 : rest.empty() ? 0 : 1);
        if (line.empty()) {
            gap = !result.empty();
            continue;
        }
        if (!result.empty()) result += gap ? "\n\n" : "\n";
        gap = false;
        result += line;
        more = more || (result.size() > mostAboutText && !rest.empty());
    }
    if (result.size() <= mostAboutText && !more) return result;
    if (result.size() > mostAboutText) {
        result.resize(cut(result, mostAboutText).size());
        // Between two words, when there is a gap near.
        if (const size_t gapAt = result.find_last_of(" \n"); gapAt != result.npos && gapAt + 40 > result.size()) result.resize(gapAt);
    }
    while (result.ends_with(' ') || result.ends_with('\n')) result.pop_back();
    if (!result.empty()) result += ellipsis;
    result.shrink_to_fit();
    return result;
}

std::string names_text(const std::vector<std::string_view>& names) {
    std::string result;
    std::vector<std::string> known;
    for (const std::string_view raw : names) {
        if (raw.size() > mostAboutFact) continue;
        std::string name = plain_line(without_html(raw));
        if (name.empty() || std::ranges::contains(known, name)) continue;
        if (result.size() + 2 + name.size() > mostAboutFact) break;
        result += (result.empty() ? "" : ", ") + name;
        known.push_back(std::move(name));
    }
    return result;
}

std::string year_text(int64_t milliseconds) {
    using namespace std::chrono;
    constexpr int64_t day = 24 * 60 * 60 * 1000, most = 50000 * day;
    // RomM's own rule for a time of 0 is that there is none.
    if (milliseconds == 0 || milliseconds < -most || milliseconds > most) return {};
    const auto days = static_cast<int>(milliseconds / day) - (milliseconds % day < 0);
    const int year = static_cast<int>(year_month_day(sys_days(std::chrono::days(days))).year());
    return year < 1950 || year > 2099 ? "" : std::to_string(year);
}

std::string pack_about(const Rom& rom, const RomAbout& about) {
    Writer to;
    to.number(formatVersion, 1);
    for (const std::string* text : {&rom.platformSlug, &rom.fsName}) to.text(*text);
    for (const std::string* text : {&about.year, &about.genres, &about.players, &about.companies, &about.text}) to.text(*text);
    return std::move(to.data);
}
std::optional<RomAbout> unpack_about(const Rom& rom, std::string_view data) {
    Reader from(data);
    if (from.number(1) != formatVersion) return {};
    const std::string console = from.text(), file = from.text();
    if (console != rom.platformSlug || file != rom.fsName) return {};
    RomAbout about;
    for (std::string* text : {&about.year, &about.genres, &about.players, &about.companies, &about.text}) *text = from.text();
    if (!from.done()) return {};
    return about;
}

}  // namespace rb
#endif

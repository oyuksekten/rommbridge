#include "glyphs.hpp"

#include <cmath>
#include <cstdlib>
#include <new>

// The PSP calculates only floats itself, not doubles.
#define STBTT_ifloor(x) static_cast<int>(std::floor(static_cast<float>(x)))
#define STBTT_iceil(x) static_cast<int>(std::ceil(static_cast<float>(x)))
#define STBTT_sqrt(x) std::sqrt(static_cast<float>(x))
#define STBTT_pow(x, y) std::pow(static_cast<float>(x), static_cast<float>(y))
#define STBTT_fmod(x, y) std::fmod(static_cast<float>(x), static_cast<float>(y))
#define STBTT_cos(x) std::cos(static_cast<float>(x))
#define STBTT_acos(x) std::acos(static_cast<float>(x))
#define STBTT_fabs(x) std::fabs(static_cast<float>(x))
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>

namespace {

// Takes the first character off. 0xFFFD stands for bytes that are none.
char32_t next_character(std::string_view& text) {
    const auto byte = [&](size_t at) { return at < text.size() ? static_cast<uint8_t>(text[at]) : 0u; };
    const uint32_t first = byte(0);
    size_t length = 1;
    char32_t character = first;
    if (first >= 0xF0 && first < 0xF8) {
        length = 4;
        character = first & 7;
    } else if (first >= 0xE0) {
        length = 3;
        character = first & 15;
    } else if (first >= 0xC0) {
        length = 2;
        character = first & 31;
    }
    bool good = first < 0x80 || (first >= 0xC0 && first < 0xF8);
    for (size_t i = 1; good && i < length; ++i) {
        good = (byte(i) & 0xC0) == 0x80;
        character = character << 6 | (byte(i) & 63);
    }
    text.remove_prefix(good ? length : 1);
    return good ? character : 0xFFFD;
}

constexpr char32_t lacking = 0x110000;  // no character, stands for all that a font lacks

}  // namespace

struct Fonts::Face {
    std::string file;
    stbtt_fontinfo info;
    bool holds(char32_t character) const { return stbtt_FindGlyphIndex(&info, static_cast<int>(character)) != 0; }
};

Fonts::Fonts() = default;
Fonts::~Fonts() = default;

bool Fonts::start(std::string regular, std::string bold) {
    std::string* files[] = {&regular, &bold};
    for (size_t i = 0; i < 2; ++i) {
        auto face = std::make_unique<Face>();
        face->file = std::move(*files[i]);
        const auto* data = reinterpret_cast<const unsigned char*>(face->file.data());
        // stb_truetype trusts the file, so at least it has to be one.
        if (face->file.size() < 1000 || !stbtt_InitFont(&face->info, data, stbtt_GetFontOffsetForIndex(data, 0))) return false;
        faces_[i] = std::move(face);
    }
    for (auto& glyphs : usual_) glyphs.assign(direct, {});
    for (auto& glyphs : others_) glyphs.clear();
    blocks_.clear();
    used_ = 0;
    return true;
}

void Fonts::prepare() {
    for (const Style style : {Style::Small, Style::Bold})
        for (char32_t letter = ' ' + 1; letter < 127; ++letter)
            for (int place = 0; place < places; ++place) shape(style, letter, place);
}

Fonts::Glyph& Fonts::glyph(Style style, char32_t character) const {
    const auto at = static_cast<size_t>(style);
    const Face& face = *faces_[is_bold(style)];
    // Letters that the font lacks have one entry together, or a long text of them would take much memory.
    if (character >= direct && !others_[at].contains(character) && !face.holds(character)) character = lacking;
    Glyph& found = character < direct ? usual_[at][character] : others_[at][character];
    if (found.advance >= 0) return found;
    int advance = 0, side = 0;
    if (character >= ' ') {
        found.index = static_cast<int16_t>(stbtt_FindGlyphIndex(&face.info, static_cast<int>(character)));
        stbtt_GetGlyphHMetrics(&face.info, found.index, &advance, &side);
    }
    const float scale = stbtt_ScaleForMappingEmToPixels(&face.info, static_cast<float>(size_of(style)));
    found.advance = static_cast<int16_t>(static_cast<float>(advance) * scale * 64 + 0.5f);
    return found;
}

uint8_t* Fonts::room_for(size_t bytes) const {
    if (blocks_.empty() || used_ + bytes > block) {
        if (blocks_.size() == mostBlocks) {  // names in many scripts: begin again
            for (auto& glyphs : usual_)
                for (Glyph& one : glyphs) one.drawn = 0;
            for (auto& glyphs : others_) glyphs.clear();
            blocks_.clear();
        }
        blocks_.push_back(std::make_unique<uint8_t[]>(block));
        used_ = 0;
    }
    uint8_t* room = blocks_.back().get() + used_;
    used_ += bytes;
    return room;
}

const Fonts::Shape& Fonts::shape(Style style, char32_t character, int place) const {
    const Glyph& known = glyph(style, character);
    if (known.drawn & 1 << place) return known.shapes[place];
    const int index = known.index;  // room_for can forget the letter
    Shape drawn;
    if (character > ' ') {
        const stbtt_fontinfo& font = faces_[is_bold(style)]->info;
        const float scale = stbtt_ScaleForMappingEmToPixels(&font, static_cast<float>(size_of(style)));
        const float shift = static_cast<float>(place) / places;
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetGlyphBitmapBoxSubpixel(&font, index, scale, scale, shift, 0, &x0, &y0, &x1, &y1);
        const int w = std::min(x1 - x0, 64), h = std::min(y1 - y0, 64);
        if (w > 0 && h > 0) {
            uint8_t* parts = room_for(static_cast<size_t>(w * h));
            stbtt_MakeGlyphBitmapSubpixel(&font, parts, w, h, w, scale, scale, shift, 0, index);
            // Out of memory, stb_truetype leaves it empty. The next picture tries again.
            if (std::none_of(parts, parts + w * h, [](uint8_t part) { return part != 0; })) throw std::bad_alloc();
            drawn = {parts, static_cast<uint8_t>(w), static_cast<uint8_t>(h), static_cast<int8_t>(x0), static_cast<int8_t>(y0)};
        }
    }
    Glyph& kept = glyph(style, character);  // not `known`, which can be gone
    kept.shapes[place] = drawn;
    kept.drawn |= static_cast<uint8_t>(1 << place);
    return kept.shapes[place];
}

int Fonts::width(Style style, std::string_view text) const {
    int pen = 0;
    while (!text.empty()) pen += glyph(style, next_character(text)).advance;
    return (pen + 63) / 64;
}

size_t Fonts::longest(Style style, int width, std::string_view text) const {
    std::string_view rest = text;
    int pen = 0;
    while (!rest.empty()) {
        const size_t before = rest.size();
        pen += glyph(style, next_character(rest)).advance;
        if (pen > width * 64) return text.size() - before;
    }
    return text.size();
}

int Fonts::baseline(Style style, int height) const {
    // The font's own line goes from 1.025 above the baseline to 0.275 below it, and stands in the middle.
    const float size = static_cast<float>(size_of(style));
    return static_cast<int>(std::floor((static_cast<float>(height) - 1.3f * size) / 2 + 1.025f * size + 0.5f));
}

void Fonts::draw(Canvas& canvas, const Rect& box, Style style, Pixel color, std::string_view text, const Rect& clip) const {
    const Rect area = both(grown(box, 1), clip);
    if (area.empty()) return;
    canvas.clip(area);
    const int base = box.y + baseline(style, box.h);
    int pen = 0;
    while (!text.empty()) {
        const char32_t character = next_character(text);
        const int at = pen + 64 / places / 2;  // to the nearest place
        const Shape& drawn = shape(style, character, at % 64 * places / 64);
        if (drawn.parts) canvas.mask(box.x + at / 64 + drawn.x, base + drawn.y, drawn.w, drawn.h, drawn.parts, color);
        pen += glyph(style, character).advance;
        if (box.x + pen / 64 > area.right()) break;
    }
    canvas.clip(clip);
}

bool Fonts::holds(char32_t character) const { return glyph(Style::Small, character).index != 0 && glyph(Style::Bold, character).index != 0; }

std::pair<int, int> Fonts::ink(Style style, int height, std::string_view text) const {
    int top = height, bottom = 0;
    while (!text.empty()) {
        const Shape& drawn = shape(style, next_character(text), 0);
        if (!drawn.parts) continue;
        top = std::min(top, baseline(style, height) + drawn.y);
        bottom = std::max(bottom, baseline(style, height) + drawn.y + drawn.h);
    }
    return {top, bottom};
}

size_t Fonts::bytes() const {
    size_t bytes = blocks_.size() * block;
    for (const auto& glyphs : usual_) bytes += glyphs.size() * sizeof(Glyph);
    for (const auto& glyphs : others_) bytes += glyphs.size() * (sizeof(Glyph) + 16);
    return bytes;
}

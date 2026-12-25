// Text in IBM Plex Sans. Each letter is drawn once and kept, because that takes long on a PSP. Only for the main thread.
#pragma once
#include "canvas.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

enum class Style : uint8_t { Small, SmallBold, Body, Bold, Title, Cover, Code };
inline constexpr int styles = 7;
// Pixels, as font-size in the approved pictures.
constexpr int size_of(Style style) {
    constexpr int sizes[styles] = {12, 12, 14, 14, 15, 16, 30};
    return sizes[static_cast<size_t>(style)];
}
constexpr bool is_bold(Style style) { return style != Style::Small && style != Style::Body; }

class Fonts {
public:
    Fonts();
    ~Fonts();
    // The two font files. False when one of them can't be used.
    bool start(std::string regular, std::string bold);
    // Draws the usual letters into the cache, so that the first pages don't have to. It can be left out.
    void prepare();

    // Of one line, in whole pixels.
    int width(Style, std::string_view text) const;
    // The length of the longest start that is at most this wide, in whole characters.
    size_t longest(Style, int width, std::string_view text) const;
    // One line in the middle of the height of `box`. Letters with marks can stand out of `box` by a pixel.
    void draw(Canvas&, const Rect& box, Style, Pixel color, std::string_view text, const Rect& clip) const;

    bool holds(char32_t character) const;  // or an empty box is drawn for it
    // From the top of a line of this height to the first and below the last row of pixels.
    std::pair<int, int> ink(Style, int height, std::string_view text) const;
    // What the kept letters take, without the font files.
    size_t bytes() const;

private:
    // At two places within a pixel, or the letters would stand unevenly.
    static constexpr int places = 2;
    struct Shape {
        const uint8_t* parts = nullptr;
        uint8_t w = 0, h = 0;
        int8_t x = 0, y = 0;  // from the pen on the baseline
    };
    struct Glyph {
        int16_t advance = -1;  // in 64ths; -1: not looked up yet
        int16_t index = 0;     // in the font
        uint8_t drawn = 0;     // a bit for each place
        Shape shapes[places];
    };
    struct Face;

    Glyph& glyph(Style, char32_t) const;
    const Shape& shape(Style, char32_t, int place) const;
    uint8_t* room_for(size_t bytes) const;
    int baseline(Style, int height) const;

    std::unique_ptr<Face> faces_[2];
    static constexpr char32_t direct = 0x180;  // up to here, so with all of Turkish, they are found without a search
    mutable std::vector<Glyph> usual_[styles];
    mutable std::unordered_map<uint32_t, Glyph> others_[styles];
    // What the shapes point into.
    static constexpr size_t block = 16 << 10, mostBlocks = 16;
    mutable std::vector<std::unique_ptr<uint8_t[]>> blocks_;
    mutable size_t used_ = 0;  // of the last block
};

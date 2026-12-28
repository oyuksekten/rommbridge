// Where everything of a page goes on the PSP's screen. Nothing is drawn here: the result is a list of pieces, which the PC
// tests look at and the shell draws.
#pragma once
#include "canvas.hpp"
#include "glyphs.hpp"
#include "pictures.hpp"
#include "rb/app.hpp"

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace layout {

// The colours of the approved pictures.
inline constexpr Pixel ground = solid(0x11151B), side = solid(0x171C24), panel = solid(0x1B212A), raised = solid(0x232B36), line = solid(0x2A3340),
                       edge = solid(0x3A4553), text = solid(0xE8ECF1), quiet = solid(0xAEB7C2), accent = solid(0x7FE3D4), onAccent = solid(0x0E2522), onAccentQuiet = solid(0x1E504A),
                       info = solid(0x8FC1FF), warning = solid(0xF2B84B), tile = solid(0x3B4656), tileChosen = solid(0x50607A),
                       tileFaint = solid(0x222933), white = solid(0xFFFFFF);

inline constexpr int headerHeight = 30, barTop = 246;

struct Piece {
    // Cover, SmallCover and TileCover: the picture with the name `text`. Mark: a Symbol. Dim: over all pieces before it.
    enum class Kind : uint8_t { Fill, Round, Text, Mark, Cover, SmallCover, TileCover, Icon, Logo, Qr, Dim };
    Kind kind = Kind::Fill;
    Rect box;  // of text: as wide as the text, and as high as its line
    Pixel color = 0;
    int radius = 0;
    Style style = Style::Small;
    Symbol symbol = Symbol::Cross;
    bool faint = false;  // of an icon
    std::string text = {};
    bool operator==(const Piece&) const = default;
};

enum class Wifi { Off, Joining, On };
// What App doesn't know.
struct Around {
    Wifi wifi = Wifi::On;
    int battery = -1;      // percent; -1 when the PSP doesn't say
    bool charger = false;  // it is plugged in
    bool circleIsOk = false;
    std::string notice = {};  // something the shell itself has to say, in place of the line at the bottom
    bool covered = false;     // the PSP's keyboard or Wi-Fi window is open. They let the page through, so only its ground is drawn
    int dots = 3;             // from 1 to 3, after the message of a page that waits
};
// The decoded pictures; null or empty when there is none.
struct Shown {
    std::function<const Pictures*(const std::string& name)> cover, icon;
    bool logo = false;
    std::function<const Picture*(const std::string& name)> tile = {};  // the cover of a tile of Home
};

// The text, or its start with an ellipsis.
std::string fit(const Fonts&, Style, int width, std::string_view text);
// At most `most` lines, broken between words where that is possible. The last one is cut as fit does.
std::vector<std::string> wrap(const Fonts&, Style, int width, size_t most, std::string_view text);

// For rb::Outside::textLines.
std::vector<std::string> text_lines(const Fonts&, std::string_view text, bool fact, size_t most);

// In the order in which they are drawn. A piece's box holds all that is drawn of it, but for a pixel beside a text.
std::vector<Piece> pieces(const rb::View&, const Around&, const Fonts&, const Shown&);

}  // namespace layout

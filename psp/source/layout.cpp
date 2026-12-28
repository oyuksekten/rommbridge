#include "layout.hpp"

#include "rb/name.hpp"

#include <array>
#include <numeric>
#include <optional>
#include <utility>

namespace layout {
namespace {

using rb::Key;
using rb::Kind;
using rb::Row;
using rb::RowIcon;
using rb::RowKind;
using rb::Tick;
using rb::Tone;
using rb::View;

constexpr int left = 14, listLeft = 10, listWidth = 460;  // text without a box stands a little further in
constexpr int textLine = 18, textWidth = 448, factStart = 72;  // of a page to read
constexpr int listBottom = 244;                          // the bar begins at 246, and a frame is 2 pixels wide
constexpr int rowGap = 3, frame = 2;
constexpr int oneLine = 29, leastLine = 25, twoLines = 40;  // the rows' heights, with the gap below

Pixel color_of(Tone tone, Pixel plain) { return tone == Tone::Good ? accent : tone == Tone::Warning ? warning : plain; }

constexpr size_t noRow = static_cast<size_t>(-1);
// Some of a View's rows, the ones that are drawn.
struct Range {
    size_t first, end;
};
// A part of a column. It gets `wish` pixels, or fewer when all of them don't fit, but at least `least`.
struct Block {
    int wish, least;
    std::function<void(int y, int height)> draw;
    size_t row = noRow;  // the first of its rows, in the View; a message has none
};
int sum(const std::vector<Block>& blocks, int Block::*what) {
    return std::accumulate(blocks.begin(), blocks.end(), 0, [&](int all, const Block& one) { return all + one.*what; });
}
void stack(int top, int bottom, const std::vector<Block>& blocks) {
    const int wish = sum(blocks, &Block::wish), least = sum(blocks, &Block::least), room = bottom - top;
    int wished = 0, needed = 0, y = top;
    for (const Block& block : blocks) {
        wished += block.wish;
        needed += block.least;
        const int end = top + (wish <= room ? wished : needed + (wished - needed) * std::max(room - least, 0) / std::max(wish - least, 1));
        if (end > bottom) return;  // never over the bar
        block.draw(y, end - y);
        y = end;
    }
}

class Page {
public:
    Page(const View& view, const Around& around, const Fonts& fonts, const Shown& shown) : view_(view), around_(around), fonts_(fonts), shown_(shown) {}

    std::vector<Piece> all() {
        if (around_.covered) {
            fill({0, 0, screenWidth, screenHeight}, ground);
            return std::move(out_);
        }
        if (view_.kind != Kind::Card || view_.under.empty()) {
            draw_page(view_);
            draw_bar(view_);
            return std::move(out_);
        }
        draw_page(view_.under.front());
        out_.push_back({.kind = Piece::Kind::Dim, .box = {0, 0, screenWidth, barTop}, .color = solid(0)});
        draw_card(view_);
        draw_bar(view_);
        return std::move(out_);
    }

private:
    // ---- Pieces

    void fill(Rect box, Pixel color) { out_.push_back({.box = box, .color = color}); }
    void round(Rect box, int radius, Pixel color) { out_.push_back({.kind = Piece::Kind::Round, .box = box, .color = color, .radius = radius}); }
    void mark(Rect box, Symbol symbol, Pixel color) { out_.push_back({.kind = Piece::Kind::Mark, .box = box, .color = color, .symbol = symbol}); }
    int width(Style style, std::string_view text) const { return fonts_.width(style, text); }
    std::string fit(Style style, int width, std::string_view text) const { return layout::fit(fonts_, style, width, text); }
    std::vector<std::string> wrap(Style style, int width, size_t most, std::string_view text) const {
        return layout::wrap(fonts_, style, width, most, text);
    }

    // Shortened to `widest`. Returns where it ends.
    int write(int x, int y, int height, Style style, Pixel color, int widest, std::string_view what) {
        std::string line = fit(style, widest, what);
        if (line.empty()) return x;
        const Rect box = {x, y, width(style, line), height};
        out_.push_back({.kind = Piece::Kind::Text, .box = box, .color = color, .style = style, .text = std::move(line)});
        return box.right();
    }
    // Ends at `right`. Returns where it begins.
    int write_to(int right, int y, int height, Style style, Pixel color, int widest, std::string_view what) {
        const std::string line = fit(style, widest, what);
        const int x = right - width(style, line);
        write(x, y, height, style, color, widest, line);
        return x;
    }
    // Of a game. The mark of a favourite is right behind it.
    void write_name(Rect box, Style style, Pixel color, std::string_view what, bool favourite) {
        constexpr int gap = 5, side = 16;
        const int end = write(box.x, box.y, box.h, style, color, box.w - (favourite ? gap + side : 0), what);
        if (favourite) mark({end + gap, box.y + (box.h - side) / 2, side, side}, Symbol::Star, accent);
    }
    void write_centred(Rect box, Style style, Pixel color, std::string_view what) {
        const std::string line = fit(style, box.w, what);
        write(box.x + (box.w - width(style, line)) / 2, box.y, box.h, style, color, box.w, line);
    }
    void write_lines(int x, int y, int step, Style style, Pixel color, const std::vector<std::string>& lines, std::string_view dots = "") {
        for (const std::string& line : lines) {
            const int end = write(x, y, step, style, color, screenWidth, line);
            if (&line == &lines.back()) write(end, y, step, style, color, screenWidth, dots);
            y += step;
        }
    }

    void box(Rect at, bool chosen) {
        if (chosen) round(grown(at, frame), 6, accent);
        round(at, 4, chosen ? raised : panel);
    }
    void check(int x, int y, bool on, bool chosen) {
        const Rect at = {x, y, 14, 14};
        round(at, 3, on ? accent : edge);
        if (on) mark(at, Symbol::Tick, onAccent);
        else round(grown(at, -1), 2, chosen ? raised : panel);
    }
    std::string_view dots(const View& view) const { return std::string_view("...").substr(0, view.waiting ? static_cast<size_t>(around_.dots) : 0); }

    // ---- The frame of all pages

    void draw_header(const View& view) {
        fill({0, 0, screenWidth, headerHeight}, side);
        int right = 468;
        if (view.kind == Kind::Home || view.kind == Kind::Pairing || is_address(view)) right = draw_wifi(right) - 12;
        // On Downloads and in a library the page's own words, elsewhere such as "640 MB free".
        const bool loads = loads_in_header(view);
        const std::string detail = loads ? view.message + std::string(dots(view)) : view.detail;
        const size_t chosen = view.kind == Kind::Room ? detail.find(", chosen ") : detail.npos;
        if (!detail.empty() && chosen != detail.npos) {
            const size_t number = chosen + 9;
            right = write_to(right, 0, headerHeight, Style::SmallBold, accent, 100, std::string_view(detail).substr(number));
            right = write_to(right - 4, 0, headerHeight, Style::Small, quiet, 60, "chosen");
            right = write_to(right - 10, 0, headerHeight, Style::Small, quiet, 160, std::string_view(detail).substr(0, chosen));
        } else if (const size_t games = detail.rfind(": "); view.kind == Kind::Library && !loads && games != detail.npos) {
            // Of a filtered list. How many games there are stays whole.
            const std::string_view all = detail;
            const int end = right;
            right = write_to(right, 0, headerHeight, Style::Small, quiet, 260, all.substr(games));
            right = write_to(right, 0, headerHeight, Style::Small, quiet, 260 - (end - right), all.substr(0, games));
        } else if (!detail.empty()) {
            right = write_to(right, 0, headerHeight, Style::Small, quiet, view.kind == Kind::Game ? 180 : 260, detail);
        }
        int x = 12;
        if (shown_.logo && view.title == rb::appName) {
            out_.push_back({.kind = Piece::Kind::Logo, .box = {x, 5, 20, 20}});
            x += 26;
        }
        const bool favourite = view.kind == Kind::Game && !view.cells.empty() && view.cells.front().favourite;
        write_name({x, 0, right - 16 - x, headerHeight}, Style::Title, text, view.title, favourite);
    }
    // While parts of a long list still come. The rows stay where they are.
    static bool loads_in_header(const View& view) {
        return view.kind == Kind::Library && !view.cells.empty() && view.waiting && !view.message.empty();
    }
    // The only page that asks for something to be typed in a row.
    static bool is_address(const View& view) {
        return view.kind == Kind::Rows && std::ranges::contains(view.keys, std::pair(Key::Ok, std::string("Type the address")));
    }
    int draw_wifi(int right) {
        const bool off = around_.wifi == Wifi::Off;
        const int x = write_to(right, 0, headerHeight, Style::Small, off ? warning : quiet, 100,
                               off ? "No Wi-Fi" : around_.wifi == Wifi::Joining ? "Joining Wi-Fi" : "Wi-Fi");
        if (around_.wifi != Wifi::On) return x;
        round({x - 11, 13, 6, 6}, 3, quiet);
        return x - 11;
    }

    struct Hint {
        std::string_view button;  // or a symbol
        std::optional<Symbol> symbol;
        std::string_view what;
    };
    Hint hint(Key key, std::string_view what) const {
        const Symbol ok = around_.circleIsOk ? Symbol::Circle : Symbol::Cross, back = around_.circleIsOk ? Symbol::Cross : Symbol::Circle;
        switch (key) {
            case Key::Ok: return {"", ok, what};
            case Key::Back: return {"", back, what};
            case Key::Select: return {"", Symbol::Square, what};
            case Key::Search: return {"", Symbol::Triangle, what};
            case Key::NextLetter: return {"", Symbol::Arrows, what};
            case Key::Downloads: return {"START", {}, what};
            case Key::ChangeView: return {"SELECT", {}, what};
            case Key::Sort:
                return {"SELECT", {}, what == "Sort"          ? "hold: Sort"
                                      : what == "Select all"  ? "hold: Select all"
                                      : what == "Select none" ? "hold: Select none"
                                                              : "hold: Filter"};
            default: return {"L R", {}, what};
        }
    }
    int button_width(const Hint& hint) const {
        if (!hint.symbol) return width(Style::SmallBold, hint.button) + 10;
        return *hint.symbol == Symbol::Arrows ? 24 : 18;
    }
    int width_of(const Hint& hint) const { return button_width(hint) + 5 + width(Style::Small, hint.what); }
    void draw_hint(int x, int y, const Hint& hint) {
        const Rect button = {x, y, button_width(hint), 16};
        round(button, 8, text);
        if (hint.symbol) mark(button, *hint.symbol, ground);
        else write_centred(button, Style::SmallBold, ground, hint.button);
        write(button.right() + 5, y, 16, Style::Small, text, screenWidth, hint.what);
    }

    std::vector<Hint> hints(const View& view) const {
        std::vector<Hint> all;
        for (const auto& [key, what] : view.keys) {
            if (key == Key::Next && view.kind == Kind::Game && !scrolls_) continue;
            // Beside the cover there is room for this one. Without games there is nothing to sort, and the message tells of the filter.
            if (key == Key::Sort && (!view.asList || view.cells.empty())) continue;
            all.push_back(hint(key, what));
        }
        if (view.kind != Kind::Downloads) return all;
        // START belongs to the shell there. After what the buttons do with the chosen game, and last when that one is finished: Square
        // doesn't pause it then.
        const auto of_game = [](const auto& one) { return one.first == Key::Ok || one.first == Key::Select || one.first == Key::Search; };
        const auto square = std::ranges::find(view.keys, Key::Select, &std::pair<Key, std::string>::first);
        auto at = square != view.keys.end() && square->second != "Options"
                      ? all.begin() + std::ranges::count_if(view.keys, of_game)
                      : all.end();
        all.insert(at, {"START", {}, "Screen off"});
        return all;
    }
    std::string bar_text(const View& view) const {
        if (!around_.notice.empty()) return around_.notice;
        if (view.kind != Kind::Downloads) return view.bar;
        if (around_.charger) return around_.battery == 100 ? "Charged" : "Charging";
        return around_.battery < 0 ? "" : "Battery " + std::to_string(around_.battery) + "%";
    }
    void draw_bar(const View& view) {
        constexpr int start = 12, end = 468, gap = 11, y = barTop + 5;
        fill({0, barTop, screenWidth, screenHeight - barTop}, ground);
        fill({0, barTop, screenWidth, 1}, line);
        std::vector<Hint> all = hints(view);
        // The first hint is always there, but not beside a notice that is only whole without it: that one goes after a few seconds. The
        // others, whole and in their order, as far as the text on the left leaves room.
        const std::string left = bar_text(view);
        if (const int wide = width(Style::Small, left); !around_.notice.empty() && !all.empty() && wide <= end - start && wide > end - start - gap - width_of(all[0]))
            all.clear();
        int room = end - start;
        if (!all.empty()) room -= width_of(all[0]);
        const int widest = room - gap;
        if (!left.empty()) room -= std::min(width(Style::Small, left), widest) + gap;
        size_t count = std::min<size_t>(all.size(), 1);
        for (; count < all.size(); ++count) {
            room -= gap + width_of(all[count]);
            if (room < 0) break;
        }
        int x = end + gap;
        for (size_t i = 0; i < count; ++i) x -= gap + width_of(all[i]);
        for (size_t i = 0; i < count; ++i) {
            draw_hint(x, y, all[i]);
            x += width_of(all[i]) + gap;
        }
        write(start, y, 16, Style::Small, quiet, widest, left);
    }

    void draw_scroll_bar(int first, int shown, int total) {
        if (shown <= 0 || shown >= total) return;
        constexpr int top = 38, height = 200, x = 475;
        const int thumb = std::max(16, height * shown / total);
        round({x, top, 3, height}, 1, panel);
        round({x, top + (height - thumb) * std::min(first, total - shown) / (total - shown), 3, thumb}, 1, edge);
    }

    void draw_page(const View& view) {
        fill({0, headerHeight, screenWidth, barTop - headerHeight}, ground);
        draw_header(view);
        if (!view.qr.empty()) return draw_pairing(view);
        if (!view.tiles.empty()) return draw_home(view);
        if (view.kind == Kind::Game && !view.cells.empty()) return draw_game(view);
        if (!view.cells.empty()) return draw_library(view);
        if (view.rows.empty()) return draw_message_only(view);
        if (view.kind == Kind::Text) draw_text(view);
        else draw_list(view);
        draw_scroll_bar(view.first, static_cast<int>(view.rows.size()), view.total);
    }

    void draw_text(const View& view) {
        int y = 41;
        for (const Row& row : view.rows) {
            if (row.detail.empty()) write(left, y, textLine, Style::Body, text, textWidth, row.text);
            else {
                write(left, y, textLine, Style::Small, quiet, factStart - 8, row.text);
                write(left + factStart, y, textLine, Style::Body, text, textWidth - factStart, row.detail);
            }
            y += textLine;
        }
    }

    void draw_message_only(const View& view) {
        constexpr int step = 20, widest = 400;
        const std::vector<std::string> lines = wrap(Style::Body, widest, 9, view.message);
        int y = headerHeight + (barTop - headerHeight - static_cast<int>(lines.size()) * step) / 2;
        for (const std::string& line : lines) {
            const int end = write(240 - width(Style::Body, line) / 2, y, step, Style::Body, view.warns ? warning : text, widest, line);
            if (&line == &lines.back()) write(end, y, step, Style::Body, text, 40, dots(view));
            y += step;
        }
    }

    // ---- Home

    void draw_home(const View& view) {
        constexpr int across = 116, high = 86, messageLine = 15;
        // Without consoles there is room below the app's own tiles, and the message says why there are none.
        const bool alone = view.total <= rb::tileColumns && !view.message.empty();
        if (alone) draw_home_message(view, 46 + high + 10);
        const std::vector<std::string> message = alone ? std::vector<std::string>() : wrap(Style::Small, 450, 2, view.message);
        const int lines = static_cast<int>(message.size());
        const int top = lines == 0 ? 46 : 34 + lines * messageLine, step = std::min(97, listBottom - 1 - high - top);
        write_lines(left, 32, messageLine, Style::Small, view.warns ? warning : quiet, message, dots(view));
        for (size_t i = 0; i < std::min(view.tiles.size(), static_cast<size_t>(rb::tilesShown)); ++i) {
            const int place = static_cast<int>(i);
            draw_tile(view.tiles[i], {12 + place % rb::tileColumns * across, top + place / rb::tileColumns * step, 108, high}, place == view.cursor);
        }
        const auto rows = [](int tiles) { return (tiles + rb::tileColumns - 1) / rb::tileColumns; };
        draw_scroll_bar(view.first / rb::tileColumns, rb::tilesShown / rb::tileColumns, rows(view.total));
    }
    void draw_home_message(const View& view, int top) {
        constexpr int step = 18, widest = 440;
        const int room = barTop - 6 - top;
        std::vector<std::string> lines = wrap(Style::Body, widest, 20, view.message);
        const bool small = static_cast<int>(lines.size()) * step > room;
        const Style style = small ? Style::Small : Style::Body;
        const int height = small ? lineLeast : step;
        if (small) lines = wrap(style, widest, static_cast<size_t>(room / height), view.message);
        write_lines(left, top + (room - static_cast<int>(lines.size()) * height) / 2, height, style, view.warns ? warning : text, lines, dots(view));
    }
    void draw_tile(const rb::Tile& tile, Rect at, bool chosen) {
        constexpr int padding = 8, step = 14;
        if (chosen) round(grown(at, frame), 8, accent);
        round(at, 6, chosen ? tileChosen : tile.usable ? layout::tile : tileFaint);
        const Pictures* icon = tile.icon.empty() || !shown_.icon ? nullptr : shown_.icon(tile.icon);
        if (icon && icon->small) {
            const Picture& picture = icon->small;
            out_.push_back({.kind = Piece::Kind::Icon,
                            .box = {at.x + padding, at.y + 6 + (iconBox.h - picture.height) / 2, picture.width, picture.height},
                            .faint = !tile.usable,
                            .text = tile.icon});
        }
        const Picture* const cover = tile.cover.empty() || !shown_.tile ? nullptr : shown_.tile(tile.cover);
        if (cover) {
            out_.push_back({.kind = Piece::Kind::TileCover, .box = {at.x + padding, at.y + 6, cover->width, cover->height}, .text = tile.cover});
        } else if (tile.symbol != rb::RowIcon::None) {
            const Rect box = {at.x + padding, at.y + 8, 30, 30};
            round(box, 7, accent);
            mark(box, symbol_of(tile.symbol), onAccent);
        }
        const std::vector<std::string> name = wrap(Style::SmallBold, at.w - 2 * padding + 4, cover ? 1 : 2, tile.name);
        const int y = at.bottom() - 6 - step * (static_cast<int>(name.size()) + 1);
        write_lines(at.x + padding, y, step, Style::SmallBold, tile.usable || chosen ? text : quiet, name);
        write(at.x + padding, at.bottom() - 6 - step, step, Style::Small, chosen ? text : quiet, at.w - 2 * padding, tile.detail);
    }

    // ---- Pairing

    void draw_pairing(const View& view) {
        constexpr int side = 192, x = 224, widest = 244;
        out_.push_back({.kind = Piece::Kind::Qr, .box = {left, 42, side, side}, .text = view.qr});
        std::vector<Block> blocks;
        for (int most = 5; most > 0; --most) {
            blocks.clear();
            const auto add = [&](Style style, Pixel color, std::string_view what, int step, int least, int below, std::string_view end = "") {
                std::vector<std::string> lines = wrap(style, widest, static_cast<size_t>(most), what);
                const int count = static_cast<int>(lines.size());
                if (count == 0) return;
                blocks.push_back({count * step + below, count * least, [=, this, lines = std::move(lines)](int y, int height) {
                                      write_lines(x, y, std::min(step, height / count), style, color, lines, end);
                                  }});
            };
            for (const Row& row : view.rows) {
                const bool code = &row == &view.rows.back();  // to be typed on another screen
                add(Style::Small, quiet, row.text, 18, 15, code ? 0 : 6);
                add(code ? Style::Code : Style::Body, code ? accent : text, row.detail, code ? 36 : 18, code ? 34 : 16, code ? 10 : 18);
            }
            add(Style::Small, view.warns ? warning : quiet, view.message, 18, 15, 0, dots(view));
            if (sum(blocks, &Block::least) <= listBottom - 48) break;
        }
        stack(48, listBottom, blocks);
    }

    // ---- Covers

    static Pixel cover_color(std::string_view name) {
        constexpr Pixel colors[] = {solid(0x2C4160), solid(0xB8402B), solid(0x2F7D4C), solid(0xA52A50), solid(0x3A2A80), solid(0x6B4A2A)};
        uint32_t mixed = 2166136261u;
        for (const char c : name) mixed = (mixed ^ static_cast<uint8_t>(c)) * 16777619u;
        return colors[(mixed >> 8) % std::size(colors)];
    }
    void draw_cover(const rb::Cell& cell, Rect at, bool small) {
        const Pictures* pictures = cell.cover.empty() || !shown_.cover ? nullptr : shown_.cover(cell.cover);
        if (const Picture* picture = !pictures ? nullptr : small ? &pictures->small : &pictures->large; picture && *picture) {
            round(at, 3, panel);
            out_.push_back({.kind = small ? Piece::Kind::SmallCover : Piece::Kind::Cover,
                            .box = {at.x + (at.w - picture->width) / 2, at.y + (at.h - picture->height) / 2, picture->width, picture->height},
                            .text = cell.cover});
            return;
        }
        round(at, 3, cell.loaded ? cover_color(cell.name) : panel);
        const std::vector<std::string> name = wrap(Style::Cover, at.w - 12, 5, cell.name);
        write_lines(at.x + 6, at.bottom() - 6 - 18 * static_cast<int>(name.size()), 18, Style::Cover, white, name);
    }

    // ---- A library

    void draw_library(const View& view) {
        const int count = std::min(static_cast<int>(view.cells.size()), rb::gamesShown);
        std::vector<Block> blocks;
        const bool said = !view.message.empty() && !loads_in_header(view);
        if (said) add_message(blocks, view, view.asList ? listWidth - 8 : 310, listBottom - 34 - count * leastLine, 3);
        for (int i = 0; i < count; ++i) {
            const rb::Cell& cell = view.cells[static_cast<size_t>(i)];
            blocks.push_back({oneLine, leastLine, [this, &view, &cell, chosen = i == view.cursor](int y, int height) {
                                  draw_game_row(cell, {listLeft, y, view.asList ? listWidth : 318, height - rowGap}, chosen, view.asList);
                              }});
        }
        stack(said ? 34 : 37, listBottom, blocks);
        draw_scroll_bar(view.first, count, view.total);
        if (view.asList || view.cursor < 0 || view.cursor >= count) return;
        const rb::Cell& cell = view.cells[static_cast<size_t>(view.cursor)];
        constexpr int x = 342, widest = 128;
        draw_cover(cell, {x, 38, smallCover.w, smallCover.h}, true);
        const bool downloadable = !cell.time.empty();
        std::string what = cell.size + (downloadable && !cell.size.empty() ? ", " : "") + cell.time;
        if (!downloadable && !cell.state.empty()) what += (what.empty() ? "" : "\n") + cell.state;
        const std::vector<std::string> lines = wrap(Style::Small, widest, 2, what);
        write_lines(x, 192, 16, Style::Small, quiet, lines);
        const auto sort = std::ranges::find(view.keys, Key::Sort, &std::pair<Key, std::string>::first);
        if (sort != view.keys.end()) {
            Hint hold = hint(Key::Sort, sort->second);
            if (width_of(hold) > widest) hold.what = sort->second == "Select none" ? "hold: None" : "hold: All";
            draw_hint(x, lines.size() > 1 ? 227 : 218, hold);
        }
    }
    void draw_game_row(const rb::Cell& cell, Rect at, bool chosen, bool asList) {
        box(at, chosen);
        const int tickAt = at.right() - 8 - 14, x = at.x + 8;
        if (cell.selected) check(tickAt, at.y + (at.h - 14) / 2, true, chosen);
        int right = tickAt - 8;
        const auto add = [&](std::string_view what, Pixel color, int widest) {
            if (!what.empty()) right = write_to(right, at.y, at.h, Style::Small, color, widest, what) - 8;
        };
        const bool downloadable = !cell.time.empty();
        if (asList) {
            add(cell.size, quiet, 130);
            if (!cell.size.empty()) right = std::min(right, tickAt - 8 - 52);  // the consoles stand below each other
            add(cell.console, quiet, 120);
        } else if (cell.console.empty()) {
            if (downloadable) add(cell.size, quiet, 70);
        } else {
            add(cell.console, quiet, 96);  // its size is beside the cover
        }
        if (cell.onThisPs3 && !cell.inDownloads && !asList) {
            round({right - 6, at.y + at.h / 2 - 3, 6, 6}, 3, accent);
            right -= 14;
        } else if (asList || downloadable) {
            add(cell.state, cell.inDownloads ? info : cell.onThisPs3 && cell.state != rb::notInRommText ? accent : quiet, 120);
        }
        write_name({x, at.y, right - x, at.h}, Style::Bold, downloadable || cell.onThisPs3 || !cell.loaded || cell.id == rb::surpriseId ? text : quiet, cell.name, cell.favourite);
    }

    // ---- Lists

    static constexpr int lineWish = 18, lineLeast = 15;

    // Above a list. room: for all its lines.
    void add_message(std::vector<Block>& blocks, const View& view, int widest, int room, size_t most) {
        const size_t fits = static_cast<size_t>(std::max(1, (room - 4) / lineLeast));
        std::vector<std::string> lines = wrap(Style::Small, widest, std::min(fits, most), view.message);
        const int count = static_cast<int>(lines.size());
        if (count == 0) return;
        blocks.push_back({count * lineWish + 6, count * lineLeast + 4, [=, this, &view, lines = std::move(lines)](int y, int height) {
                              write_lines(left, y, std::min(lineWish, (height - 4) / count), Style::Small, view.warns ? warning : quiet, lines, dots(view));
                          }});
    }

    static constexpr std::string_view arrow = "\u203a";  // of a row that opens a page

    // One line, or two when there is height for them.
    void draw_item(const Row& row, Rect at, bool chosen, bool room) {
        box(at, chosen);
        if (row.percent >= 0) {
            draw_progress(at, row.percent);
            at.h -= 4;
        }
        int x = at.x + 8, right = at.right() - 8;
        if (row.tick != Tick::None) {
            check(x, at.y + (at.h - 14) / 2, row.tick == Tick::On, chosen);
            x += 22;
        }
        if (row.opens) right = write_to(right, at.y, at.h, Style::Small, quiet, 20, arrow) - 6;
        if (view_.kind == Kind::Room && !row.detail.empty()) {
            write_to(right, at.y, at.h, Style::Small, quiet, 60, row.detail);
            right = write_to(right - 60, at.y, at.h, Style::Small, color_of(row.tone, quiet), 180, row.before) - 8;
            write(x, at.y, at.h, Style::Bold, text, right - x, row.text);
            return;
        }
        if (room) {
            const int y = at.y + (at.h - 32) / 2;
            write(x, y, 17, Style::Bold, text, right - x, row.text);
            write(x, y + 17, 15, Style::Small, color_of(row.tone, quiet), right - x, row.detail);
            return;
        }
        // Both are shortened when they have to be, but neither to less than 2 of 5 parts.
        const int share = (right - x - 12) * 2 / 5, name = width(Style::Bold, row.text);
        const int detail = std::max(right - x - 12 - name, share * 3 / 2);
        if (!row.detail.empty()) right = write_to(right, at.y, at.h, Style::Small, quiet, detail, row.detail) - 12;
        write(x, at.y, at.h, Style::Bold, row.kind == RowKind::Plain || !row.detail.empty() ? text : quiet, right - x, row.text);
    }
    // Along the lower edge of a box.
    void draw_progress(Rect at, int percent) {
        const Rect track = {at.x + 8, at.bottom() - 3, at.w - 16, 3};
        round(track, 1, line);
        if (percent > 0) round({track.x, track.y, std::max(3, track.w * std::min(percent, 100) / 100), 3}, 1, accent);
    }
    bool wants_two_lines(const Row& row, int widest) const {
        const int more = (row.tick != Tick::None ? 22 : 0) + (row.opens ? width(Style::Small, arrow) + 6 : 0);
        return !row.detail.empty() && width(Style::Bold, row.text) + width(Style::Small, row.detail) + 12 + 16 + more > widest;
    }

    void draw_download(const Row& row, Rect at, bool chosen) {
        box(at, chosen);
        const bool progress = row.percent >= 0;
        const int x = at.x + 8, right = at.right() - 8, y = at.y + std::max(0, (at.h - 30 - (progress ? 3 : 0)) / 2);
        const int end = write_to(right, at.y, at.h - (progress ? 3 : 0), Style::Small, quiet, 150, row.detail) - 12;
        write(x, y, 16, Style::Bold, text, end - x, row.text);
        write(x, y + 16, 14, Style::Small, color_of(row.tone, quiet), end - x, row.note);
        if (progress) draw_progress(at, row.percent);
    }

    // ---- Buttons. The frame of the chosen one is around its box.

    static constexpr int buttonFrame = 4, iconSide = 16;

    static Symbol symbol_of(RowIcon icon) {
        switch (icon) {
            case RowIcon::None:
            case RowIcon::Play: break;
            case RowIcon::Download: return Symbol::Download;
            case RowIcon::Delete: return Symbol::Delete;
            case RowIcon::List: return Symbol::List;
            case RowIcon::Star: return Symbol::Star;
            case RowIcon::Info: return Symbol::Info;
            case RowIcon::Stack: return Symbol::Stack;
        }
        return Symbol::Play;
    }
    void button_box(Rect at, bool chosen, bool main) {
        if (chosen) {
            round(grown(at, buttonFrame), 10, text);
            round(grown(at, 2), 8, ground);
        }
        round(at, 7, main ? accent : raised);
    }
    // One with an icon has its text beside that and its detail at the right end, else the text is in the middle.
    void draw_button(const Row& row, Rect at, bool chosen, bool main) {
        button_box(at, chosen, main);
        const Pixel strong = main ? onAccent : text;
        if (row.icon == RowIcon::None)
            return write_centred({at.x + 8, at.y, at.w - 16, at.h}, Style::Bold, strong, row.text + (row.detail.empty() ? "" : ", " + row.detail));
        const int x = at.x + noteInset, right = at.right() - noteEnd;
        mark({at.x + 16, at.y + (at.h - iconSide) / 2, iconSide, iconSide}, symbol_of(row.icon), strong);
        // The text is shortened last.
        const int widest = std::max(right - x - 12 - width(Style::Cover, row.text), (right - x - 12) / 3);
        const int end = row.detail.empty() ? right : write_to(right, at.y, at.h, Style::Small, main ? onAccentQuiet : quiet, widest, row.detail) - 12;
        write(x, at.y, at.h, Style::Cover, strong, end - x, row.text);
    }
    static constexpr int noteInset = 44, noteEnd = 14;
    // One that says how far something is, in lines below its text.
    void draw_noted_button(const Row& row, Rect at, bool chosen, const std::vector<std::string>& note) {
        button_box(at, chosen, false);
        const bool progress = row.percent >= 0;
        const int x = at.x + noteInset, right = at.right() - noteEnd, lines = static_cast<int>(note.size());
        const int h = at.h - (progress ? 5 : 0), step = std::min(lineWish - 2, (h - 19) / lines), top = at.y + (h - 19 - lines * step + 1) / 2;
        mark({at.x + 16, at.y + (h - iconSide) / 2, iconSide, iconSide}, symbol_of(row.icon), text);
        const int end = write_to(right, top, 19, Style::Small, quiet, 110, row.detail) - 12;
        write(x, top, 19, Style::Bold, text, end - x, row.text);
        write_lines(x, top + 19, step, Style::Small, color_of(row.tone, quiet), note);
        if (progress) draw_progress({at.x + 6, at.y, at.w - 12, at.h - 2}, row.percent);
    }
    // Beside each other, three of them over the whole width.
    void draw_tiles(const View& view, size_t from, size_t count, Rect at) {
        constexpr int across = 3, gap = 9;
        const int w = (at.w - (across - 1) * gap) / across;
        for (size_t i = 0; i < count; ++i) {
            const Row& row = view.rows[from + i];
            const Rect tile = {at.x + static_cast<int>(i) * (w + gap), at.y, w, at.h};
            button_box(tile, static_cast<int>(from + i) == view.cursor, false);
            const int top = tile.y + (tile.h - iconSide - 3 - lineLeast) / 2;
            mark({tile.x + (w - iconSide) / 2, top, iconSide, iconSide}, symbol_of(row.icon), text);
            write_centred({tile.x + 6, top + iconSide + 3, w - 12, lineLeast}, Style::Small, text, row.text);
        }
    }

    // The rows of a page, or of the right side of a game's page. most: of lines in one text.
    // firm: a game's buttons keep their size, and only what is below them gives way.
    std::vector<Block> blocks_of(const View& view, Range range, int x, int w, int room, size_t most, bool firm) {
        std::vector<Block> blocks;
        const bool game = view.kind == Kind::Game, downloads = view.kind == Kind::Downloads;
        const int inset = game ? 0 : left - listLeft;
        // A text of several lines.
        const auto add_text = [&](std::string_view what, Style style, Pixel color, int step, int least, int before, int below) {
            constexpr int gap = frame;  // to what follows, also when there is little room
            std::vector<std::string> lines = wrap(style, w - 2 * inset, most, what);
            const int count = static_cast<int>(lines.size());
            if (count == 0) return;
            blocks.push_back({before + count * step + below, count * least + gap, [=, this, lines = std::move(lines)](int y, int height) {
                                  const int one = std::min(step, (height - gap) / count), spare = std::max(0, height - count * one - gap);
                                  write_lines(x + inset, y + (before + below > 0 ? spare * before / (before + below) : 0), one, style, color, lines);
                              }});
        };

        // On a game's page below the buttons, which stay where they are when it comes and goes.
        const auto is_button = [](const Row& row) { return row.kind == RowKind::Button || row.kind == RowKind::Tile; };
        const auto say = [&] { add_text(view.message, Style::Small, view.warns ? warning : text, 18, 15, 0, 6); };
        if (view.asks) {
            add_text(view.message, Style::Body, text, 18, 16, 0, 22);
        } else if (game) {
            if (range.first == range.end || !is_button(view.rows[range.first])) say();
        } else {
            add_message(blocks, view, w - 8, room, most);
        }

        for (size_t i = range.first; i < range.end; ++i) {
            const Row& row = view.rows[i];
            const size_t place = blocks.size(), from = i;
            const bool chosen = static_cast<int>(i) == view.cursor;
            const bool itemNext = i + 1 < view.rows.size() && view.rows[i + 1].kind != RowKind::Button && !view.rows[i + 1].detail.empty();
            const bool named = row.kind == RowKind::Fact && row.detail.empty();  // only words
            const Row* const above = i > 0 ? &view.rows[i - 1] : nullptr;
            const bool head = named && game && (above ? is_button(*above) && above->note.empty() : view.first == 0);
            if (row.kind == RowKind::Heading) {
                const int before = i == 0 ? 0 : 6;
                add_text(row.text, Style::Small, quiet, 18, 15, before, 4);
            } else if (head) {
                add_text(row.text, Style::Body, color_of(row.tone, text), 20, 17, 0, 2);
            } else if (named) {
                add_text(row.text, Style::Small, color_of(row.tone, quiet), 18, 15, game && row.tone == Tone::Warning && i > 0 ? 4 : 0, game && !itemNext ? 2 : 6);
            } else if (game && is_button(row)) {
                size_t count = 1;
                if (row.kind == RowKind::Tile)
                    while (i + count < range.end && view.rows[i + count].kind == RowKind::Tile) ++count;
                const bool last = i + count == range.end || !is_button(view.rows[i + count]);
                const int below = last ? 12 : 0;
                if (row.kind == RowKind::Tile) {
                    const int top = i > range.first ? 2 : 0;  // more, to the button above
                    blocks.push_back({top + 58 + below, firm ? top + 58 : 48, [=, this, &view](int y, int height) {
                                          const int spare = std::max(0, height - 48), h = 40 + std::min(10, spare);
                                          draw_tiles(view, i, count, {x, y + buttonFrame + std::min(top, std::max(0, spare - 10)), w, h});
                                      }});
                } else if (!row.note.empty()) {
                    const std::vector<std::string> note = wrap(Style::Small, w - noteInset - noteEnd, most, row.note);
                    const int lines = static_cast<int>(note.size()), extra = row.percent >= 0 ? 5 : 0, least = 19 + lines * lineLeast + extra;
                    const int wish = std::max(44, 19 + lines * (lineWish - 2) + extra + 6);
                    blocks.push_back({wish + 2 * buttonFrame + below, (firm ? wish : least) + 2 * buttonFrame, [=, this, &row](int y, int height) {
                                          draw_noted_button(row, {x, y + buttonFrame, w, std::min(wish, height - 2 * buttonFrame)}, chosen, note);
                                      }});
                } else {
                    const bool main = row.icon == RowIcon::Play || !view.cells.front().onThisPs3;
                    blocks.push_back({44 + 2 * buttonFrame + below, firm ? 44 + 2 * buttonFrame : 44, [=, this, &row](int y, int height) {
                                          draw_button(row, {x, y + buttonFrame, w, std::min(44, height - 2 * buttonFrame)}, chosen, main);
                                      }});
                }
                if (last) say();
                i += count - 1;
            } else if (row.kind == RowKind::Button) {
                // Two answers stand beside each other. The list can end between them.
                const bool second = view.asks && i + 1 == view.rows.size() && view.first + static_cast<int>(view.rows.size()) == view.total &&
                                    (i == 0 || view.rows[i - 1].kind != RowKind::Button);
                const Row* next = view.asks && i + 1 < view.rows.size() ? &view.rows[i + 1] : nullptr;
                const bool alone = !std::ranges::any_of(view.rows, [](const Row& one) { return one.kind != RowKind::Button; });
                const int before = view.asks ? (alone ? 40 : 14) : i == 0 ? 0 : 11;
                const bool nextChosen = static_cast<int>(i) + 1 == view.cursor, wide = !view.asks && i == 0;
                const int high = wide ? 40 : 34;
                blocks.push_back({before + high + 2 * buttonFrame, 33, [=, this, &row](int y, int height) {
                                      const int h = std::min(high, height - 2 * buttonFrame);
                                      const int top = y + buttonFrame + std::min(before, height - 2 * buttonFrame - h);
                                      if (view_.asks) {
                                          draw_button(row, {second ? 248 : left, top, 218, h}, chosen, false);
                                          if (next) draw_button(*next, {248, top, 218, h}, nextChosen, false);
                                      } else {
                                          draw_button(row, {wide ? x : 140, top, wide ? w : 200, h}, chosen, true);
                                      }
                                  }});
                if (next) ++i;
            } else if (downloads || !row.note.empty()) {
                blocks.push_back({twoLines, row.percent >= 0 ? 36 : 33, [=, this, &row](int y, int height) {
                                      draw_download(row, {x, y, w, height - rowGap - (height == twoLines ? 1 : 0)}, chosen);
                                  }});
            } else if (game && chosen && wants_two_lines(row, w)) {
                // The chosen file is always whole, with why it can't be downloaded, also when that leaves fewer rows.
                std::vector<std::string> detail = wrap(Style::Small, w - 16, most, row.detail);
                const int high = tall + (static_cast<int>(detail.size()) - 1) * lineLeast;
                blocks.push_back({high, high, [=, this, &row, detail = std::move(detail)](int y, int) {
                                      const Rect at = {x, y, w, high - rowGap};
                                      box(at, true);
                                      write(x + 8, y + 2, 17, Style::Bold, text, w - 16, row.text);
                                      write_lines(x + 8, y + 19, lineLeast, Style::Small, color_of(row.tone, quiet), detail);
                                  }});
            } else {
                const int wish = view.kind == Kind::Room ? 33 : oneLine;
                blocks.push_back({wish, leastLine, [=, this, &row](int y, int height) {
                                      draw_item(row, {x, y, w, height - (wish == 33 && height == 33 ? 4 : rowGap)}, chosen, height >= tall);
                                  }});
            }
            if (place < blocks.size()) blocks[place].row = from;
        }
        // Where there is room, a long detail gets a line of its own: the chosen row's first.
        int spare = room - sum(blocks, &Block::wish);
        if (view.kind == Kind::Room || downloads || view.asks) return blocks;
        for (int pass = 0; pass < 2; ++pass)
            for (Block& block : blocks) {
                if (block.row == noRow) continue;
                const size_t i = block.row;
                const Row& row = view.rows[i];
                const bool item = row.note.empty() && (row.kind == RowKind::Plain || (row.kind == RowKind::Fact && !row.detail.empty()));
                if (!item) continue;
                if (block.wish >= tall || spare < tall - oneLine || !wants_two_lines(row, w)) continue;
                if (pass == 0 && static_cast<int>(i) != view.cursor) continue;
                spare -= tall - oneLine;
                block.wish = block.least = tall;
            }
        return blocks;
    }
    static constexpr int tall = 39;

    static constexpr size_t allLines = 9;

    void draw_column(const View& view, Range range, int x, int w, int top, int bottom) {
        const int room = bottom - top;
        std::vector<Block> blocks = blocks_of(view, range, x, w, room, allLines, true);
        for (size_t most = allLines; most > 0 && sum(blocks, &Block::least) > room; --most) blocks = blocks_of(view, range, x, w, room, most, false);
        stack(top, bottom, blocks);
    }
    // The rows of a game's page that fit together with its message, from the first on, but no fewer than it takes to have the one with the
    // cursor. The facts after the last row that can have the cursor come along with that row. Tiles are never torn apart.
    Range rows_that_fit(const View& view, int x, int w, int room) {
        std::vector<Block> lines = blocks_of(view, {0, view.rows.size()}, x, w, 0, allLines, false);
        const auto said = std::ranges::stable_partition(lines, [](const Block& block) { return block.row != noRow; });
        for (const Block& message : said) room -= message.least;
        lines.erase(said.begin(), said.end());
        if (lines.empty()) return {0, view.rows.size()};
        const size_t cursor = static_cast<size_t>(std::max(view.cursor, 0));
        size_t first = 0;
        while (first + 1 < lines.size() && lines[first + 1].row <= cursor) ++first;
        size_t end = first + 1;
        if (std::none_of(lines.begin() + static_cast<std::ptrdiff_t>(end), lines.end(), [&](const Block& line) { return takes_cursor(view.rows[line.row]); }))
            end = lines.size();
        for (size_t i = first; i < end; ++i) room -= lines[i].least;
        for (; first > 0 && lines[first - 1].least <= room; --first) room -= lines[first - 1].least;
        for (; end < lines.size() && lines[end].least <= room; ++end) room -= lines[end].least;
        return {lines[first].row, end < lines.size() ? lines[end].row : view.rows.size()};
    }
    void draw_list(const View& view) {
        const bool said = !view.message.empty();
        const int top = view.asks ? 40 : view.kind == Kind::Downloads || view.kind == Kind::Room ? (said ? 34 : 38)
                        : said || view.rows.front().kind == RowKind::Button ? 36 : 37;
        draw_column(view, {0, view.rows.size()}, listLeft, listWidth, top, listBottom);
    }
    void draw_game(const View& view) {
        draw_cover(view.cells.front(), {left, 42, largeCover.w, largeCover.h}, false);
        constexpr int x = 154, w = 312, top = 42;
        const Range range = view.rows.empty() ? Range{0, 0} : rows_that_fit(view, x, w, listBottom - top);
        const int shown = static_cast<int>(range.end - range.first);
        scrolls_ = shown < view.total;
        draw_column(view, range, x, w, top, listBottom);
        draw_scroll_bar(view.first + static_cast<int>(range.first), shown, view.total);
    }

    // ---- The order

    void draw_card(const View& card) {
        constexpr int w = 260, x = (screenWidth - w) / 2, padding = 10, title = 30;
        const int rows = static_cast<int>(card.rows.size()), room = barTop - headerHeight - 8 - title - padding;
        const int step = std::min(oneLine, rows > 0 ? room / rows : room), h = title + rows * step + padding;
        const int y = headerHeight + (barTop - headerHeight - h) / 2;
        round({x - 1, y - 1, w + 2, h + 2}, 8, edge);
        round({x, y, w, h}, 7, side);
        write(x + padding + 4, y, title - 2, Style::Title, text, w - 2 * padding - 8, card.title);
        for (int i = 0; i < rows; ++i)
            draw_item(card.rows[static_cast<size_t>(i)], {x + padding, y + title + i * step, w - 2 * padding, step - rowGap}, i == card.cursor, false);
    }

    const View& view_;
    const Around& around_;
    const Fonts& fonts_;
    const Shown& shown_;
    std::vector<Piece> out_;
    bool scrolls_ = false;  // a game's page has more rows than are drawn
};

}  // namespace

std::string fit(const Fonts& fonts, Style style, int width, std::string_view text) {
    if (width <= 0) return {};
    if (fonts.longest(style, width, text) == text.size()) return std::string(text);
    constexpr std::string_view ellipsis = "\u2026";
    const int room = width - fonts.width(style, ellipsis);
    if (room < 0) return {};
    text = text.substr(0, fonts.longest(style, room, text));
    while (text.ends_with(' ')) text.remove_suffix(1);
    return std::string(text).append(ellipsis);
}

std::vector<std::string> wrap(const Fonts& fonts, Style style, int width, size_t most, std::string_view text) {
    const auto inside_character = [](char c) { return (c & 0xC0) == 0x80; };
    std::vector<std::string> lines;
    size_t left = 0;  // of the paragraph, whose end is looked for once
    bool begins = true;
    while (!text.empty() && lines.size() < most) {
        if (std::exchange(begins, false)) left = std::min(text.find('\n'), text.size());
        const std::string_view line = text.substr(0, left);
        size_t end = fonts.longest(style, width, line);
        if (end == line.size() && (end == text.size() || lines.size() + 1 < most)) {
            lines.emplace_back(line);
            text.remove_prefix(std::min(end + 1, text.size()));
            begins = true;
            continue;
        }
        if (lines.size() + 1 == most) {
            // Something follows, also when this line would fit.
            lines.push_back(end == line.size() ? fit(fonts, style, width, std::string(line) + " \u2026") : fit(fonts, style, width, line));
            break;
        }
        if (line[end] != ' ') {
            const size_t gap = end > 0 ? line.find_last_of(" /_-", end - 1) : line.npos;
            if (gap != line.npos) end = gap + 1;
        }
        // Always goes on, even when not one character fits.
        if (end == 0)
            for (end = 1; end < line.size() && inside_character(line[end]);) ++end;
        std::string_view part = line.substr(0, end);
        while (part.ends_with(' ')) part.remove_suffix(1);
        lines.emplace_back(part);
        text.remove_prefix(end);
        left -= end;
        for (; text.starts_with(' '); --left) text.remove_prefix(1);
    }
    return lines;
}

std::vector<std::string> text_lines(const Fonts& fonts, std::string_view text, bool fact, size_t most) {
    return wrap(fonts, Style::Body, textWidth - (fact ? factStart : 0), most, text);
}

std::vector<Piece> pieces(const rb::View& view, const Around& around, const Fonts& fonts, const Shown& shown) {
    return Page(view, around, fonts, shown).all();
}

}  // namespace layout

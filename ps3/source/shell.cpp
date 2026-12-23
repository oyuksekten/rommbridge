#include "shell.hpp"

#include "layout.hpp"
#include "ps/gfx.hpp"
#include "sbui/qr.hpp"
#include "sbui/theme.hpp"
#include "sbui/widgets.hpp"

#include <algorithm>

namespace gfx = sb::gfx;
namespace theme = sbui::theme;
using layout::Rect;

namespace {

constexpr auto measure = [](int size, std::string_view text) { return gfx::text_width(size, text); };
constexpr int bodySize = 21, bodyLine = 29;

void line(int x, int y, int size, gfx::Color color, std::string_view text) {
    gfx::text(x, y, size, gfx::NO_WRAP, color, text);
}
// In the middle of a line of this height.
int text_y(int y, int height, int size) { return y + height / 2 - size * 5 / 8; }

void frame(const Rect& box, int thickness, int radius, gfx::Color edge, gfx::Color inside) {
    sbui::fill_round(box, radius, edge);
    sbui::fill_round({box.x + thickness, box.y + thickness, box.w - 2 * thickness, box.h - 2 * thickness}, radius - thickness, inside);
}

void tick(const Rect& box, bool on) {
    if (!on) return frame(box, 3, 7, theme::QUIET, theme::GROUND);
    sbui::fill_round(box, 7, theme::ACCENT);
    // Two strokes made of small squares, because the font has no tick.
    const int unit = box.w / 14, x = box.x + box.w / 2 - 4 * unit, y = box.y + box.h / 2;
    for (int i = 0; i < 3 * unit; ++i) gfx::fill(x + i, y + i - unit / 2, unit + 1, unit + 1, theme::ON_ACCENT);
    for (int i = 0; i < 5 * unit; ++i) gfx::fill(x + 3 * unit + i, y + 5 * unit / 2 - i, unit + 1, unit + 1, theme::ON_ACCENT);
}

gfx::Image image_of(const Picture& picture) {
    if (!picture) return nullptr;
    SDL_Texture* texture = SDL_CreateTexture(ps::gfx::renderer(), SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, picture.width,
                                             picture.height);
    if (!texture) return nullptr;
    SDL_UpdateTexture(texture, nullptr, picture.pixels.data(), picture.width * 4);
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_NONE);
    return ps::gfx::texture(texture, picture.width, picture.height);
}

// The box that a cell's cover is scaled for.
Cover wanted_cover(const rb::View& view, const rb::Cell& cell) {
    if (view.rows.empty()) return {cell.cover, layout::coverBoxWidth, layout::coverBoxHeight};
    return {cell.cover, layout::bigCover.w, layout::bigCover.h};
}

}  // namespace

bool Shell::update(rb::View view, const std::string& notice, int64_t milliseconds) {
    bool changed = !drawn_ || view != view_ || notice != notice_;
    if (view.title != view_.title || view.first != view_.first) firstRow_ = 0;
    view_ = std::move(view);
    notice_ = notice;

    const int count = view_.waiting ? static_cast<int>(milliseconds / 400 % 3) + 1 : 1;
    changed |= count != dotCount_;
    dotCount_ = count;

    for (auto& [cover, picture] : decoder_.take()) {
        covers_.put(cover, {image_of(picture), picture.width, picture.height});
        changed = true;
    }
    std::vector<Cover> wanted;
    for (const rb::Cell& cell : view_.cells)
        if (cell.coverReady && !covers_.find(wanted_cover(view_, cell))) wanted.push_back(wanted_cover(view_, cell));
    decoder_.want(std::move(wanted));
    drawn_ = true;
    return changed;
}

void Shell::draw() {
    gfx::fill(0, 0, gfx::SCREEN_W, gfx::SCREEN_H, theme::GROUND);
    line(layout::left, layout::titleY, layout::titleSize, theme::TEXT,
         layout::fit(measure, layout::titleSize, layout::width, view_.title));
    if (!view_.qr.empty()) {
        draw_pairing();
    } else if (view_.rows.empty() && !view_.cells.empty()) {
        draw_grid();
    } else if (!view_.cells.empty()) {
        const Rect& cover = layout::bigCover;
        const rb::Cell& cell = view_.cells.front();
        draw_cover(cell, cover.x, cover.y, cover.w, cover.h, 28);
        if (cell.onThisPs3) line(cover.x, cover.y + cover.h + 14, layout::textSize, theme::ACCENT, "On this PS3");
        draw_list(cover.x + cover.w + 40, layout::contentTop, layout::width - cover.w - 40);
    } else {
        draw_list(layout::left, layout::contentTop, layout::width);
    }
    draw_bar();
    if (notice_.empty()) return;
    const Rect box = {layout::left, layout::contentBottom - 48, layout::width, 48};
    frame(box, 2, 10, theme::INFO, theme::BANNER_INFO);
    line(box.x + 20, text_y(box.y, box.h, bodySize), bodySize, theme::TEXT, layout::fit(measure, bodySize, box.w - 40, notice_));
}

std::string Shell::dots() const { return view_.waiting ? std::string(static_cast<size_t>(dotCount_), '.') : ""; }

int Shell::draw_message(int x, int y, int width, int size, int step, size_t most) {
    std::vector<std::string> lines = layout::wrap(measure, size, width - 24, most, view_.message);
    if (!lines.empty()) lines.back() += dots();
    for (const std::string& text : lines) {
        line(x, y, size, theme::TEXT, text);
        y += step;
    }
    return y;
}

void Shell::draw_pairing() {
    const int top = layout::contentTop + 12, side = sbui::draw_qr(view_.qr, layout::left, top, 440);
    const int x = layout::left + std::max(side, 300) + 56, width = layout::right - x;
    int y = top + 8;
    for (size_t i = 0; i < view_.rows.size(); ++i) {
        const rb::Row& row = view_.rows[i];
        const bool code = i + 1 == view_.rows.size();  // the last one, to be typed on another screen
        line(x, y, bodySize, theme::QUIET, layout::fit(measure, bodySize, width, row.text));
        y += 34;
        const int size = code ? 64 : 28;
        for (const std::string& text : layout::wrap(measure, size, width, 3, row.detail)) {
            line(x, y, size, code ? theme::ACCENT : theme::TEXT, text);
            y += size * 5 / 4;
        }
        y += 32;
    }
    draw_message(x, y, width, bodySize, bodyLine, 5);
}

void Shell::draw_cover(const rb::Cell& cell, int x, int y, int width, int height, int nameSize) {
    const Rect box = {x, y, width, height};
    const Shown* shown = cell.coverReady ? covers_.find(wanted_cover(view_, cell)) : nullptr;
    if (shown && shown->image) {
        gfx::fill(x, y, width, height, theme::PANEL);
        const Rect at = layout::centred(box, shown->width, shown->height);
        shown->image->draw(at.x, at.y, at.w, at.h);
        return;
    }
    gfx::fill(x, y, width, height, sbui::cover_color(cell.name));
    const int step = nameSize * 5 / 4, edge = nameSize / 2;
    const auto name = layout::wrap(measure, nameSize, width - 2 * edge, 5, cell.name);
    int at = y + edge;
    for (const std::string& text : name) {
        line(x + edge, at, nameSize, theme::TEXT, text);
        at += step;
    }
}

void Shell::draw_grid() {
    for (size_t i = 0; i < view_.cells.size() && i < static_cast<size_t>(rb::gamesPerPage); ++i) {
        const rb::Cell& cell = view_.cells[i];
        const Rect box = layout::grid_cell(static_cast<int>(i));
        if (static_cast<int>(i) == view_.cursor) sbui::fill_round({box.x - 6, box.y - 6, box.w + 12, box.h + 12}, 8, theme::ACCENT);
        draw_cover(cell, box.x, box.y, box.w, box.h, 18);
        if (cell.onThisPs3) {
            constexpr std::string_view mark = "On this PS3";
            gfx::fill(box.x, box.y + box.h - 28, box.w, 28, theme::rgb(0x11151B, 0xE0));
            line(box.x + (box.w - measure(18, mark)) / 2, text_y(box.y + box.h - 28, 28, 18), 18, theme::ACCENT, mark);
        }
        if (cell.selected) {
            sbui::fill_round({box.x + box.w - 42, box.y + 4, 38, 38}, 9, theme::GROUND);
            tick({box.x + box.w - 39, box.y + 7, 32, 32}, true);
        }
    }
    const int y = layout::contentBottom - 38;
    if (!view_.message.empty()) {
        draw_message(layout::left, y - 2, layout::width, layout::smallSize, layout::smallLine, 2);
    } else if (view_.cursor >= 0 && view_.cursor < static_cast<int>(view_.cells.size())) {
        const rb::Cell& cell = view_.cells[static_cast<size_t>(view_.cursor)];
        const int size = measure(layout::textSize, cell.size);
        line(layout::left, y, 26, theme::TEXT, layout::fit(measure, 26, layout::width - size - 30, cell.name));
        line(layout::right - size, y + 3, layout::textSize, theme::QUIET, cell.size);
    }
}

void Shell::draw_row(const rb::Row& row, int x, int y, int width, int height, bool focused) {
    const layout::RowText text = layout::lay_out(measure, row, width);
    const int below = y + height;
    if (focused) frame({x - 16, y, width + 32, height}, 3, 10, theme::ACCENT, theme::RAISED);
    y += layout::rowPadding;
    if (row.tick != rb::Tick::None) {
        tick({x, y, 28, 28}, row.tick == rb::Tick::On);
        x += layout::tickWidth;
        width -= layout::tickWidth;
    }
    if (text.beside)
        line(x + width - measure(layout::smallSize, text.detail[0]), text_y(y, layout::textLine, layout::smallSize),
             layout::smallSize, focused ? theme::TEXT : theme::QUIET, text.detail[0]);
    for (const std::string& part : text.text) {
        line(x, text_y(y, layout::textLine, layout::textSize), layout::textSize, row.heading ? theme::ACCENT : theme::TEXT, part);
        y += layout::textLine;
    }
    const auto small = [&](const std::vector<std::string>& lines) {
        for (const std::string& part : lines) {
            line(x, text_y(y, layout::smallLine, layout::smallSize), layout::smallSize, focused ? theme::TEXT : theme::QUIET, part);
            y += layout::smallLine;
        }
    };
    if (!text.beside) small(text.detail);
    small(text.note);
    if (row.percent < 0) return;
    const Rect track = {x, below - layout::rowPadding - 9, width, 8};
    sbui::fill_round(track, 4, theme::EDGE);
    if (row.percent > 0) sbui::fill_round({track.x, track.y, std::max(8, width * std::min(row.percent, 100) / 100), 8}, 4, theme::ACCENT);
}

void Shell::draw_list(int x, int y, int width) {
    if (view_.rows.empty()) {
        // Only a message: large, in the middle.
        constexpr int size = 26, step = 36, room = 900;
        std::vector<std::string> lines = layout::wrap(measure, size, room, 8, view_.message);
        const int height = static_cast<int>(lines.size()) * step;
        int at = layout::contentTop + (layout::contentBottom - layout::contentTop - height) / 2;
        for (const std::string& text : lines) {
            const bool last = &text == &lines.back();
            line((gfx::SCREEN_W - measure(size, text)) / 2, at, size, theme::TEXT, last ? text + dots() : text);
            at += step;
        }
        return;
    }
    if (!view_.message.empty()) y = draw_message(x, y, width, bodySize, bodyLine, 6) + 14;
    const int area = layout::contentBottom - y;
    std::vector<int> heights;
    for (const rb::Row& row : view_.rows) heights.push_back(layout::lay_out(measure, row, width).height);
    firstRow_ = layout::first_row(view_.rows, heights, view_.cursor, firstRow_, area);
    const int shown = layout::rows_that_fit(heights, firstRow_, area);
    const auto thumb = layout::scroll_thumb(view_.first + firstRow_, shown, view_.total, area);
    if (thumb.height > 0) {
        const int at = layout::right + 26;
        sbui::fill_round({at, y, 6, area}, 3, theme::LINE);
        sbui::fill_round({at, y + thumb.y, 6, thumb.height}, 3, theme::QUIET);
    }
    for (int i = firstRow_; i < firstRow_ + shown; ++i) {
        const size_t row = static_cast<size_t>(i);
        draw_row(view_.rows[row], x, y, width, heights[row], i == view_.cursor);
        y += heights[row];
    }
}

void Shell::draw_bar() {
    gfx::fill(layout::left, layout::barY, layout::width, 2, theme::LINE);
    constexpr int size = layout::smallSize, height = 30;
    const int y = layout::barY + 14;
    const auto glyph = [&](rb::Key key) -> std::string_view {
        switch (key) {
            case rb::Key::Ok: return circleIsOk_ ? "circle" : "cross";
            case rb::Key::Back: return circleIsOk_ ? "cross" : "circle";
            case rb::Key::Select: return "square";
            case rb::Key::Search: return "triangle";
            default: return "menu";
        }
    };
    int x = layout::right;
    for (auto key = view_.keys.rbegin(); key != view_.keys.rend(); ++key) {
        x -= measure(size, key->second);
        line(x, text_y(y, height, size), size, theme::TEXT, key->second);
        const int width = sbui::glyph_size(glyph(key->first), ps::Size::Big);
        x -= width + 9;
        sbui::draw_glyph({x, y, width, height}, glyph(key->first), ps::Size::Big);
        x -= 24;
    }
    line(layout::left, text_y(y, height, size), size, theme::QUIET, layout::fit(measure, size, x - layout::left, view_.bar));
}

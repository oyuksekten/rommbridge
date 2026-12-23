#include "shell.hpp"

#include "layout.hpp"
#include "look.hpp"
#include "ps/gfx.hpp"
#include "rb/name.hpp"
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
    sbui::fill_round(box, 7, look::accent);
    // Two strokes made of small squares, because the font has no tick.
    const int unit = box.w / 14, x = box.x + box.w / 2 - 4 * unit, y = box.y + box.h / 2;
    for (int i = 0; i < 3 * unit; ++i) gfx::fill(x + i, y + i - unit / 2, unit + 1, unit + 1, look::onAccent);
    for (int i = 0; i < 5 * unit; ++i) gfx::fill(x + 3 * unit + i, y + 5 * unit / 2 - i, unit + 1, unit + 1, look::onAccent);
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
    for (const int i : layout::nearest_cells(view_.cursor, static_cast<int>(view_.cells.size()))) {
        const rb::Cell& cell = view_.cells[static_cast<size_t>(i)];
        if (cell.coverReady && !covers_.find(wanted_cover(view_, cell))) wanted.push_back(wanted_cover(view_, cell));
    }
    decoder_.want(std::move(wanted));
    drawn_ = true;
    return changed;
}

void Shell::draw() {
    gfx::fill(0, 0, gfx::SCREEN_W, gfx::SCREEN_H, theme::GROUND);
    const bool library = view_.rows.empty() && !view_.cells.empty();
    const int left = library ? layout::mainLeft : layout::left, detail = measure(layout::smallSize, view_.detail);
    line(left, layout::titleY, layout::titleSize, theme::TEXT,
         layout::fit(measure, layout::titleSize, layout::right - left - (detail > 0 ? detail + 30 : 0), view_.title));
    line(layout::right - detail, layout::titleY + 12, layout::smallSize, theme::QUIET, view_.detail);
    if (!view_.qr.empty()) {
        draw_pairing();
    } else if (library) {
        draw_library();
    } else if (!view_.cells.empty()) {
        const Rect& cover = layout::bigCover;
        const rb::Cell& cell = view_.cells.front();
        draw_cover(cell, cover.x, cover.y, cover.w, cover.h, 28);
        if (cell.onThisPs3) line(cover.x, cover.y + cover.h + 14, layout::textSize, look::accent, "On this PS3");
        draw_list(cover.x + cover.w + 40, layout::contentTop, layout::width - cover.w - 40);
    } else {
        draw_list(layout::left, layout::contentTop, layout::width);
    }
    draw_bar();
    if (notice_.empty()) return;
    const Rect box = {left, layout::contentBottom - 48, layout::right - left, 48};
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
            line(x, y, size, code ? look::accent : theme::TEXT, text);
            y += size * 5 / 4;
        }
        y += 32;
    }
    draw_message(x, y, width, bodySize, bodyLine, 5);
}

void Shell::draw_cover(const rb::Cell& cell, int x, int y, int width, int height, int nameSize) {
    const Rect box = {x, y, width, height};
    // Also when App has dropped the file since.
    const Shown* shown = cell.cover.empty() ? nullptr : covers_.find(wanted_cover(view_, cell));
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

void Shell::draw_library() {
    gfx::fill(0, 0, layout::sideWidth, layout::barY, theme::SIDE);
    line(48, layout::titleY, 27, theme::TEXT, rb::appName);

    const Rect& area = layout::gridArea;
    const SDL_Rect clip = {area.x, area.y, area.w, area.h};
    SDL_RenderSetClipRect(ps::gfx::renderer(), &clip);
    const int count = std::min(static_cast<int>(view_.cells.size()), rb::gamesShown);
    for (int i = 0; i < count; ++i) {
        const rb::Cell& cell = view_.cells[static_cast<size_t>(i)];
        const Rect box = layout::cover_cell(i);
        if (i == view_.cursor) sbui::fill_round({box.x - 4, box.y - 4, box.w + 8, box.h + 8}, 4, look::accent);
        if (!cell.loaded) {
            gfx::fill(box.x, box.y, box.w, box.h, theme::PANEL);
            continue;
        }
        draw_cover(cell, box.x, box.y, box.w, box.h, 20);
        if (cell.onThisPs3) {
            constexpr std::string_view mark = "On this PS3";
            constexpr int size = layout::smallSize, height = 32;
            const int y = box.y + box.h - height;
            gfx::fill(box.x, y, box.w, height, theme::rgb(0x11151B, 0xE0));
            line(box.x + (box.w - measure(size, mark)) / 2, text_y(y, height, size), size, look::accent, mark);
        }
        if (cell.selected) {
            sbui::fill_round({box.x + box.w - 42, box.y + 4, 38, 38}, 9, theme::GROUND);
            tick({box.x + box.w - 39, box.y + 7, 32, 32}, true);
        }
    }
    SDL_RenderSetClipRect(ps::gfx::renderer(), nullptr);

    draw_name();
    if (!view_.letters.empty()) return draw_letters();
    const int rows = (view_.total + layout::coverColumns - 1) / layout::coverColumns;
    if (view_.total > rb::gamesShown) draw_scroll_bar(layout::right - 16, layout::contentTop, area.y + area.h - layout::contentTop,
                                                      view_.first / layout::coverColumns, 2, rows);
}

// The chosen game, or what there is to say in its place.
void Shell::draw_name() {
    constexpr int width = 842, nameSize = 24;
    if (!view_.message.empty()) {
        if (measure(bodySize, view_.message) <= width - 24) {
            draw_message(layout::mainLeft, layout::nameY + 2, width, bodySize, bodyLine, 1);
        } else {
            draw_message(layout::mainLeft, layout::nameY - 6, width, 18, 22, 2);
        }
        return;
    }
    if (view_.cursor < 0 || view_.cursor >= static_cast<int>(view_.cells.size())) return;
    const rb::Cell& cell = view_.cells[static_cast<size_t>(view_.cursor)];
    const int size = measure(bodySize, cell.size);
    line(layout::mainLeft, layout::nameY, nameSize, theme::TEXT, layout::fit(measure, nameSize, width - size - 30, cell.name));
    line(layout::mainLeft + width - size, layout::nameY + 3, bodySize, theme::QUIET, cell.size);
}

void Shell::draw_letters() {
    for (int i = 0; i < 27; ++i) {
        const char letter = i == 0 ? '#' : static_cast<char>('A' + i - 1);
        const bool current = letter == view_.letter, any = view_.letters.contains(letter);
        const int size = current ? 22 : 16;
        gfx::Color color = current ? look::accent : theme::QUIET;
        if (!any) color.rgba = (color.rgba & 0xFFFFFF00) | 0x80;
        const Rect box = layout::letter_box(i);
        const std::string_view text(&letter, 1);
        line(box.x + (box.w - measure(size, text)) / 2, text_y(box.y, box.h, size), size, color, text);
    }
}

void Shell::draw_scroll_bar(int x, int y, int height, int first, int shown, int total) {
    const auto thumb = layout::scroll_thumb(first, shown, total, height);
    if (thumb.height == 0) return;
    sbui::fill_round({x, y, 6, height}, 3, theme::LINE);
    sbui::fill_round({x, y + thumb.y, 6, thumb.height}, 3, theme::QUIET);
}

void Shell::draw_row(const rb::Row& row, int x, int y, int width, int height, bool focused) {
    const layout::RowText text = layout::lay_out(measure, row, width);
    const int below = y + height;
    if (focused) frame({x - 16, y, width + 32, height}, 3, 10, look::accent, look::raised);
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
        line(x, text_y(y, layout::textLine, layout::textSize), layout::textSize, row.heading ? look::accent : theme::TEXT, part);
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
    if (row.percent > 0) sbui::fill_round({track.x, track.y, std::max(8, width * std::min(row.percent, 100) / 100), 8}, 4, look::accent);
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
    draw_scroll_bar(layout::right + 26, y, area, view_.first + firstRow_, shown, view_.total);
    for (int i = firstRow_; i < firstRow_ + shown; ++i) {
        const size_t row = static_cast<size_t>(i);
        draw_row(view_.rows[row], x, y, width, heights[row], i == view_.cursor);
        y += heights[row];
    }
}

void Shell::draw_bar() {
    constexpr int left = 48, height = 30, gap = 26, textSize = bodySize;
    constexpr int y = layout::barY + (gfx::SCREEN_H - layout::barY - 14 - height) / 2;  // a little above the middle
    gfx::fill(0, layout::barY, gfx::SCREEN_W, gfx::SCREEN_H - layout::barY, theme::GROUND);
    gfx::fill(0, layout::barY, gfx::SCREEN_W, 1, theme::LINE);
    const auto glyph = [&](rb::Key key) -> std::string_view {
        switch (key) {
            case rb::Key::Ok: return circleIsOk_ ? "circle" : "cross";
            case rb::Key::Back: return circleIsOk_ ? "cross" : "circle";
            case rb::Key::Select: return "square";
            case rb::Key::Search: return "triangle";
            case rb::Key::Next: return "L1 R1";
            case rb::Key::NextLetter: return "L2 R2";
            default: return "menu";
        }
    };
    const auto width = [&](const layout::Hints::value_type& hint) {
        return gap + sbui::glyph_size(glyph(hint.first), ps::Size::Big) + 9 + measure(textSize, hint.second);
    };
    const int room = layout::right - left - measure(layout::smallSize, view_.bar);
    int x = layout::right + gap;
    const layout::Hints hints = layout::hints_that_fit(view_.keys, width, room);
    for (const auto& hint : hints) x -= width(hint);
    line(left, text_y(y, height, layout::smallSize), layout::smallSize, theme::QUIET,
         layout::fit(measure, layout::smallSize, x - gap - left, view_.bar));
    for (const auto& hint : hints) {
        const int glyphWidth = sbui::glyph_size(glyph(hint.first), ps::Size::Big);
        sbui::draw_glyph({x, y, glyphWidth, height}, glyph(hint.first), ps::Size::Big);
        line(x + glyphWidth + 9, text_y(y, height, textSize), textSize, theme::TEXT, hint.second);
        x += width(hint);
    }
}

#include "shell.hpp"

#include "look.hpp"
#include "ps/gfx.hpp"
#include "rb/name.hpp"
#include "sbui/qr.hpp"
#include "sbui/theme.hpp"
#include "sbui/widgets.hpp"

#include <algorithm>
#include <utility>
#include <variant>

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

gfx::Image image_of(const Picture& picture, bool transparent) {
    if (!picture) return nullptr;
    SDL_Texture* texture = SDL_CreateTexture(ps::gfx::renderer(), SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, picture.width,
                                             picture.height);
    if (!texture) return nullptr;
    SDL_UpdateTexture(texture, nullptr, picture.pixels.data(), picture.width * 4);
    SDL_SetTextureBlendMode(texture, transparent ? SDL_BLENDMODE_BLEND : SDL_BLENDMODE_NONE);
    return ps::gfx::texture(texture, picture.width, picture.height);
}

// With the box that this page's covers are scaled for.
Cover wanted_cover(const rb::View& view, const std::string& cover) {
    const Rect small = layout::download_row(0, 0).cover;
    if (view.kind == rb::Kind::Downloads) return {cover, small.w, small.h};
    if (view.kind == rb::Kind::Game) return {cover, layout::bigCover.w, layout::bigCover.h};
    return {cover, layout::coverBoxWidth, layout::coverBoxHeight};
}
// The first row of a game's own page, when that game is in the download list. It looks like its row there.
bool is_download(const rb::View& view, size_t row) {
    return view.kind == rb::Kind::Downloads ||
           (view.kind == rb::Kind::Game && view.first + static_cast<int>(row) == 0 && view.rows[row].kind == rb::RowKind::Plain);
}
std::string first_character(const std::string& text) {
    size_t end = std::min<size_t>(1, text.size());
    while (end < text.size() && (text[end] & 0xC0) == 0x80) ++end;
    return text.substr(0, end);
}
Cover wanted_icon(const rb::Tile& tile) {
    const Rect box = layout::tile_icon({}, layout::tile_name(measure, tile.name, true).lines.size());
    return {tile.icon, box.w, box.h, true};
}

void centred_line(const Rect& box, int y, int size, gfx::Color color, std::string_view text) {
    line(box.x + (box.w - measure(size, text)) / 2, y, size, color, text);
}

}  // namespace

void Shell::set_logo(std::string_view file) {
    logo_ = image_of(decode_icon(file, layout::logo.w, layout::logo.h), true);
}

bool Shell::update(rb::View view, const std::string& notice, int64_t milliseconds) {
    std::optional<rb::View> card;
    if (view.kind == rb::Kind::Card) {
        rb::View page = std::move(view.under.front());
        view.under.clear();
        card = std::move(view);
        view = std::move(page);
    }
    bool changed = !drawn_ || view != view_ || card != card_ || notice != notice_;
    if (view.title != view_.title || view.kind != view_.kind) firstRow_ = 0;
    else firstRow_ = layout::row_after_sliding(firstRow_, view_.first, view.first);
    view_ = std::move(view);
    card_ = std::move(card);
    notice_ = notice;

    const int count = view_.waiting ? static_cast<int>(milliseconds / 400 % 3) + 1 : 1;
    changed |= count != dotCount_;
    dotCount_ = count;

    for (auto& [cover, picture] : decoder_.take()) {
        Shown shown{image_of(picture, cover.icon), picture.width, picture.height, nullptr};
        if (!cover.icon) shown.tint = tint_of(picture);
        // Once here, because drawing the large one smaller in every frame takes long. Before the list is opened, too.
        if (!cover.icon && cover.width == layout::coverBoxWidth) {
            const Rect box = layout::game_line({}).cover;
            const Picture small = smaller(picture, box.w, box.h);
            shown.small = image_of(small, false);
            shown.smallWidth = small.width;
            shown.smallHeight = small.height;
        }
        (cover.icon ? icons_ : covers_).put(cover, std::move(shown));
        changed = true;
    }
    std::vector<Cover> wanted;
    for (const int i : layout::nearest_cells(view_.cursor, static_cast<int>(view_.cells.size()), view_.asList ? 1 : layout::coverColumns)) {
        const rb::Cell& cell = view_.cells[static_cast<size_t>(i)];
        if (cell.coverReady && !covers_.find(wanted_cover(view_, cell.cover))) wanted.push_back(wanted_cover(view_, cell.cover));
    }
    for (const int i : layout::nearest_cells(view_.cursor, static_cast<int>(view_.rows.size()), 1)) {
        const rb::Row& row = view_.rows[static_cast<size_t>(i)];
        if (row.coverReady && !covers_.find(wanted_cover(view_, row.cover))) wanted.push_back(wanted_cover(view_, row.cover));
    }
    for (const int i : layout::nearest_cells(view_.cursor, static_cast<int>(view_.tiles.size()), rb::tileColumns)) {
        const rb::Tile& tile = view_.tiles[static_cast<size_t>(i)];
        if (tile.iconReady && !icons_.find(wanted_icon(tile))) wanted.push_back(wanted_icon(tile));
    }
    decoder_.want(std::move(wanted));
    const uint32_t tint = wanted_tint();
    changed |= tint != tint_;
    tint_ = tint;
    drawn_ = true;
    return changed;
}

// Of the game under the cursor. While its cover is on its way, the one before stays.
uint32_t Shell::wanted_tint() {
    std::string cover, name;
    bool ready = false;
    const auto take = [&](const auto& entry, const std::string& text) {
        cover = entry.cover;
        name = text;
        ready = true;
    };
    const auto at = static_cast<size_t>(std::max(view_.cursor, 0));
    if (view_.kind == rb::Kind::Game && !view_.cells.empty()) take(view_.cells.front(), view_.cells.front().name);
    else if (view_.kind == rb::Kind::Library && at < view_.cells.size() && view_.cells[at].loaded) take(view_.cells[at], view_.cells[at].name);
    else if (view_.kind == rb::Kind::Library && at < view_.cells.size()) return tint_;
    else if (view_.kind == rb::Kind::Downloads && at < view_.rows.size()) take(view_.rows[at], view_.rows[at].text);
    if (!ready) return 0;
    if (!cover.empty()) {
        const Shown* shown = covers_.find(wanted_cover(view_, cover));
        if (!shown) return tint_;
        if (shown->image) return shown->tint;
    }
    return sbui::cover_color(name).rgba >> 8;  // as its place on the screen has
}

void Shell::draw_ground() {
    if (tint_ == 0) return gfx::fill(0, 0, gfx::SCREEN_W, gfx::SCREEN_H, theme::GROUND);
    constexpr int band = 15;  // so many lines have one colour. The next one is so near to it that nobody sees the step
    static_assert(gfx::SCREEN_H % band == 0);
    for (int y = 0; y < gfx::SCREEN_H; y += band) gfx::fill(0, y, gfx::SCREEN_W, band, look::ground(tint_, y * 1000 / gfx::SCREEN_H));
}

int Shell::page_left() const { return view_.menu.empty() ? layout::left : layout::mainLeft; }

void Shell::draw() {
    SDL_RenderSetClipRect(ps::gfx::renderer(), nullptr);  // the last one may have ended halfway, for want of memory
    draw_ground();
    if (!view_.menu.empty()) draw_menu();
    const int left = page_left(), width = layout::right - left, detail = measure(layout::smallSize, view_.detail);
    line(left, layout::titleY, layout::titleSize, theme::TEXT,
         layout::fit(measure, layout::titleSize, width - (detail > 0 ? detail + 30 : 0), view_.title));
    line(layout::right - detail, layout::titleY + 12, layout::smallSize, theme::QUIET, view_.detail);
    if (!view_.qr.empty()) {
        draw_pairing();
    } else if (!view_.tiles.empty()) {
        draw_home();
    } else if (view_.kind == rb::Kind::Game && !view_.cells.empty()) {
        const Rect& cover = layout::bigCover;
        const rb::Cell& cell = view_.cells.front();
        draw_cover(cell.cover, cell.name, cover, 28);
        if (cell.onThisPs3) line(cover.x, cover.y + cover.h + 14, layout::textSize, look::accent, "On this PS3");
        draw_list(layout::gameTextLeft, layout::contentTop, layout::gameTextWidth);
    } else if (!view_.cells.empty()) {
        draw_library();
    } else if (view_.kind == rb::Kind::Room && !view_.rows.empty()) {
        draw_room();
    } else {
        draw_list(left, layout::contentTop, width);
    }
    if (card_) draw_card();
    draw_bar();
    if (!notice_.empty()) draw_notice(left, notice_);
    else if (!view_.tiles.empty() && !view_.message.empty()) draw_notice(left, view_.message);
}

void Shell::draw_notice(int x, const std::string& text) {
    const Rect box = layout::notice_box(x, view_.asList);
    frame(box, 2, 10, theme::INFO, theme::BANNER_INFO);
    line(box.x + 20, text_y(box.y, box.h, bodySize), bodySize, theme::TEXT, layout::fit(measure, bodySize, box.w - 40, text));
}

void Shell::draw_menu() {
    constexpr int textLeft = 48;
    gfx::fill(0, 0, layout::sideWidth, layout::barY, theme::SIDE);
    const Rect& logo = layout::logo;
    int nameLeft = textLeft;
    if (logo_) {
        logo_->draw(logo.x, logo.y, logo.w, logo.h);
        nameLeft = logo.x + logo.w + 10;
    }
    constexpr int nameSize = 27, edge = 8;
    line(nameLeft, text_y(logo.y, logo.h, nameSize), nameSize, theme::TEXT,
         layout::fit(measure, nameSize, layout::sideWidth - edge - nameLeft, rb::appName));

    for (size_t i = 0; i < view_.menu.size(); ++i) {
        const rb::MenuItem& item = view_.menu[i];
        const Rect box = layout::menu_item(static_cast<int>(i));
        if (static_cast<int>(i) == view_.place) {
            if (view_.inMenu) frame(box, 3, layout::menuRadius, look::accent, look::raised);
            else sbui::fill_round(box, layout::menuRadius, look::raised);
        }
        line(textLeft, text_y(box.y, box.h, bodySize), bodySize, theme::TEXT, item.text);
        if (item.badge <= 0) continue;
        constexpr int size = 18, height = 26;
        const std::string number = std::to_string(item.badge);
        const int width = std::max(measure(size, number) + 20, height);
        const Rect badge = {box.x + box.w - 14 - width, box.y + (box.h - height) / 2, width, height};
        sbui::fill_round(badge, height / 2, look::accent);
        centred_line(badge, text_y(badge.y, badge.h, size), size, look::onAccent, number);
    }
    // A full dot, or a ring when the server doesn't answer: not only another colour, which not everybody can tell apart.
    constexpr int dot = 12;
    const Rect place = {textLeft, text_y(layout::whoY, layout::smallSize, dot) + 3, dot, dot};
    if (view_.connection == rb::Connection::Lost) frame(place, 3, dot / 2, theme::WARN, theme::SIDE);
    else sbui::fill_round(place, dot / 2, view_.connection == rb::Connection::Good ? look::accent : theme::EDGE);
    constexpr int whoLeft = textLeft + dot + 10;
    line(whoLeft, layout::whoY, layout::smallSize, theme::QUIET,
         layout::fit(measure, layout::smallSize, layout::sideWidth - 12 - whoLeft, view_.who));
}

void Shell::draw_home() {
    for (size_t i = 0; i < view_.shelf.size(); ++i) {
        constexpr int radius = 8, border = 4, size = 21;
        const Rect box = layout::shelf_button(static_cast<int>(i));
        const bool chosen = static_cast<int>(i) == view_.shelfCursor && !view_.inMenu;
        if (chosen) sbui::fill_round({box.x - border, box.y - border, box.w + 2 * border, box.h + 2 * border}, radius + border, look::accent);
        sbui::fill_round(box, radius, chosen ? look::tileChosen : look::tile);
        centred_line(box, text_y(box.y, box.h, size), size, theme::TEXT, view_.shelf[i].name);
    }
    for (size_t i = 0; i < view_.tiles.size(); ++i)
        draw_tile(view_.tiles[i], layout::tile(static_cast<int>(i)), static_cast<int>(i) == page_cursor());
    const auto rows = [](int tiles) { return (tiles + rb::tileColumns - 1) / rb::tileColumns; };
    const Rect last = layout::tile(rb::tilesShown - 1);
    const int top = layout::tile(0).y;
    draw_scroll_bar(layout::right + 8, top, last.y + last.h - top, view_.first / rb::tileColumns,
                    rows(rb::tilesShown), rows(view_.total));
}

void Shell::draw_tile(const rb::Tile& tile, const Rect& box, bool chosen) {
    constexpr int radius = 8, border = 4, countSize = 18;
    if (chosen) sbui::fill_round({box.x - border, box.y - border, box.w + 2 * border, box.h + 2 * border}, radius + border, look::accent);
    sbui::fill_round(box, radius, chosen ? look::tileChosen : look::tile);

    const Shown* shown = tile.icon.empty() ? nullptr : icons_.find(wanted_icon(tile));
    const bool picture = !tile.icon.empty() && (!shown || shown->image);  // also one that is on its way
    const layout::TileName name = layout::tile_name(measure, tile.name, picture);
    if (shown && shown->image) {
        const Rect at = layout::centred(layout::tile_icon(box, name.lines.size()), shown->width, shown->height);
        shown->image->draw(at.x, at.y, at.w, at.h);
    }
    if (!tile.usable) {
        gfx::Color half = theme::GROUND;
        half.rgba = (half.rgba & 0xFFFFFF00) | 0x80;
        sbui::fill_round(box, radius, half);
    }
    // The text isn't dimmed as much, so that it can be read from the sofa.
    const gfx::Color nameColor = tile.usable || chosen ? theme::TEXT : theme::QUIET;
    gfx::Color detailColor = chosen ? theme::TEXT : theme::QUIET;
    if (!tile.usable && !chosen) detailColor.rgba = (detailColor.rgba & 0xFFFFFF00) | 0xC0;

    int y = box.y + name.y;
    for (const std::string& text : name.lines) {
        centred_line(box, y, name.size, nameColor, text);
        y += name.step;
    }
    // The number of games goes first, and the program only when both have room.
    const std::string both = tile.program.empty() ? tile.detail : tile.detail + ", " + tile.program;
    centred_line(box, y, countSize, detailColor, measure(countSize, both) <= box.w - 12 ? both : tile.detail);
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

void Shell::draw_cover(const std::string& cover, const std::string& name, const Rect& box, int nameSize, bool small) {
    // Also when App has dropped the file since.
    const Shown* shown = cover.empty() ? nullptr : covers_.find(wanted_cover(view_, cover));
    if (const gfx::Image image = !shown ? nullptr : small ? shown->small : shown->image) {
        gfx::fill(box.x, box.y, box.w, box.h, theme::PANEL);
        const Rect at = layout::centred(box, small ? shown->smallWidth : shown->width, small ? shown->smallHeight : shown->height);
        image->draw(at.x, at.y, at.w, at.h);
        return;
    }
    gfx::fill(box.x, box.y, box.w, box.h, sbui::cover_color(name));
    if (nameSize == 0) {
        const int size = small ? 22 : 28;
        return centred_line(box, text_y(box.y, box.h, size), size, theme::TEXT, first_character(name));
    }
    const int step = nameSize * 5 / 4, edge = nameSize / 2;
    int at = box.y + edge;
    for (const std::string& text : layout::wrap(measure, nameSize, box.w - 2 * edge, 5, name)) {
        line(box.x + edge, at, nameSize, theme::TEXT, text);
        at += step;
    }
}

void Shell::draw_library() {
    if (view_.asList) draw_game_list();
    else draw_covers();
    draw_name();
    if (!view_.letters.empty()) return draw_letters();
    const int columns = view_.asList ? 1 : layout::coverColumns, fullRows = view_.asList ? layout::listRows : 2;
    if (view_.total > (view_.asList ? layout::listRows : rb::gamesShown))
        draw_scroll_bar(layout::right - 16, layout::contentTop, layout::gridArea.y + layout::gridArea.h - layout::contentTop,
                        view_.first / columns, fullRows, (view_.total + columns - 1) / columns);
}

void Shell::draw_game_list() {
    const int count = std::min(static_cast<int>(view_.cells.size()), layout::listRows);
    for (int i = 0; i < count; ++i) draw_game_row(view_.cells[static_cast<size_t>(i)], layout::list_row(i), i == page_cursor());
}

void Shell::draw_game_row(const rb::Cell& cell, const Rect& row, bool chosen) {
    constexpr int radius = 6, border = layout::listFrame, nameSize = 22, consoleSize = 18;
    if (chosen) sbui::fill_round({row.x - border, row.y - border, row.w + 2 * border, row.h + 2 * border}, radius + border, look::accent);
    sbui::fill_round(row, radius, chosen ? look::raised : theme::PANEL);
    const layout::GameLine at = layout::game_line(row);
    if (!cell.loaded) return gfx::fill(at.cover.x, at.cover.y, at.cover.w, at.cover.h, chosen ? theme::PANEL : look::raised);
    draw_cover(cell.cover, cell.name, at.cover, 0, true);

    const int width = layout::game_name_width(!cell.state.empty());
    const std::string name = layout::fit(measure, nameSize, width, cell.name);
    if (cell.console.empty()) {
        line(at.name, text_y(row.y, row.h, nameSize), nameSize, theme::TEXT, name);
    } else {
        line(at.name, row.y + 4, nameSize, theme::TEXT, name);
        line(at.name, row.y + 31, consoleSize, theme::QUIET, layout::fit(measure, consoleSize, width, cell.console));
    }
    const int y = text_y(row.y, row.h, layout::smallSize);
    const gfx::Color color = cell.inDownloads ? theme::INFO : cell.onThisPs3 ? look::accent : theme::QUIET;
    line(at.stateEnd - measure(layout::smallSize, cell.state), y, layout::smallSize, color, cell.state);
    line(at.sizeEnd - measure(layout::smallSize, cell.size), y, layout::smallSize, theme::QUIET, cell.size);
    if (cell.selected) tick(at.tick, true);
}

void Shell::draw_covers() {
    const Rect& area = layout::gridArea;
    const SDL_Rect clip = {area.x, area.y, area.w, area.h};
    SDL_RenderSetClipRect(ps::gfx::renderer(), &clip);
    const int count = std::min(static_cast<int>(view_.cells.size()), rb::gamesShown);
    for (int i = 0; i < count; ++i) {
        const rb::Cell& cell = view_.cells[static_cast<size_t>(i)];
        const Rect box = layout::cover_cell(i);
        if (i == page_cursor()) sbui::fill_round({box.x - 4, box.y - 4, box.w + 8, box.h + 8}, 4, look::accent);
        if (!cell.loaded) {
            gfx::fill(box.x, box.y, box.w, box.h, theme::PANEL);
            continue;
        }
        draw_cover(cell.cover, cell.name, box, 20);
        // Strips at the bottom of the cover, the lowest first.
        int below = box.y + box.h;
        const auto strip = [&](int size, gfx::Color color, std::string_view text) {
            const int height = size + 12;
            below -= height;
            gfx::fill(box.x, below, box.w, height, theme::rgb(0x11151B, 0xE0));
            centred_line({box.x, below, box.w, height}, text_y(below, height, size), size, color,
                         layout::fit(measure, size, box.w - 12, text));
        };
        if (!cell.console.empty()) strip(18, theme::TEXT, cell.console);
        if (cell.onThisPs3) strip(layout::smallSize, look::accent, "On this PS3");
        if (cell.selected) {
            sbui::fill_round({box.x + box.w - 42, box.y + 4, 38, 38}, 9, theme::GROUND);
            tick({box.x + box.w - 39, box.y + 7, 32, 32}, true);
        }
    }
    SDL_RenderSetClipRect(ps::gfx::renderer(), nullptr);
}

// The line below the games: the chosen one, which a list doesn't need, or what there is to say in its place.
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
    if (view_.asList || view_.cursor < 0 || view_.cursor >= static_cast<int>(view_.cells.size())) return;
    const rb::Cell& cell = view_.cells[static_cast<size_t>(view_.cursor)];
    const int size = measure(bodySize, cell.size);
    line(layout::mainLeft, layout::nameY, nameSize, theme::TEXT, layout::fit(measure, nameSize, width - size - 30, cell.name));
    line(layout::mainLeft + width - size, layout::nameY + 3, bodySize, theme::QUIET, cell.size);
}

void Shell::draw_letters() {
    for (int i = 0; i < 27; ++i) {
        const char letter = layout::letter_in(i, view_.fromZ);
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

void Shell::draw_row(const rb::Row& row, const layout::RowText& text, int x, int y, int width, bool focused) {
    if (focused) frame({x - 16, y, width + 32, text.height}, 3, 10, look::accent, look::raised);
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
        line(x, text_y(y, layout::textLine, layout::textSize), layout::textSize,
             row.tone == rb::Tone::Warning      ? theme::WARN
             : row.kind == rb::RowKind::Heading ? look::accent
                                                : theme::TEXT,
             part);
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
}

void Shell::draw_progress(const Rect& track, int percent, gfx::Color color) {
    sbui::fill_round(track, track.h / 2, theme::EDGE);
    if (percent > 0)
        sbui::fill_round({track.x, track.y, std::max(track.h, track.w * std::min(percent, 100) / 100), track.h}, track.h / 2, color);
}

// Below the name of a download on its way.
void Shell::draw_steps(const rb::Row& row, const layout::DownloadText& text, const Rect& area, gfx::Color quiet) {
    int y = area.y;
    const auto at_the_end = [&](int height, gfx::Color color, std::string_view part) {
        line(area.x + area.w - measure(layout::smallSize, part), text_y(y, height, layout::smallSize), layout::smallSize, color, part);
    };
    const auto beside = [&](gfx::Color color, std::string_view left, std::string_view right) {
        line(area.x, text_y(y, layout::smallLine, layout::smallSize), layout::smallSize, color, left);
        at_the_end(layout::smallLine, color, right);
        y += layout::smallLine;
    };
    at_the_end(layout::textLine, theme::TEXT, row.detail);
    y += layout::textLine;
    beside(theme::TEXT, "Whole game", std::to_string(row.percent) + "%");
    draw_progress({area.x, y + 5, area.w, layout::wholeBar}, row.percent, look::accent);
    y += layout::wholeBarArea;
    beside(quiet, text.step, row.step.detail);
    draw_progress({area.x, y + 4, area.w, layout::stepBar}, row.step.percent, look::stepBar);
    y += layout::stepBarArea;
    line(area.x, text_y(y, layout::fileLine, layout::smallSize), layout::smallSize, quiet, text.file);
    y += layout::fileLine;
    line(area.x, text_y(y, layout::thenLine, layout::thenSize), layout::thenSize, quiet, text.then);
}

void Shell::draw_download(const rb::Row& row, const layout::DownloadText& text, const Rect& box, const Rect& area, bool focused) {
    if (focused) frame({box.x - 3, box.y - 3, box.w + 6, box.h + 6}, 3, 11, look::accent, look::raised);
    const gfx::Color quiet = focused ? theme::DETAIL : theme::QUIET;
    int y = area.y;
    line(area.x, text_y(y, layout::textLine, layout::downloadNameSize), layout::downloadNameSize, theme::TEXT, text.name);
    if (!row.step.text.empty()) return draw_steps(row, text, area, quiet);
    y += layout::textLine;
    for (const auto* lines : {&text.status, &text.note})
        for (const std::string& part : *lines) {
            line(area.x, text_y(y, layout::smallLine, layout::smallSize), layout::smallSize, quiet, part);
            y += layout::smallLine;
        }
    if (row.percent >= 0) {
        draw_progress({area.x, y + 5, area.w, 8}, row.percent, look::accent);
        y += 15;
    }
    y += layout::filesGap;
    for (const rb::FileLine& file : row.files) {
        const int detail = measure(layout::smallSize, file.detail), at = text_y(y, layout::fileLine, layout::smallSize);
        line(area.x, at, layout::smallSize, quiet, layout::fit(measure, layout::smallSize, area.w - detail - 24, file.name));
        line(area.x + area.w - detail, at, layout::smallSize, quiet, file.detail);
        y += layout::fileLine;
    }
}

void Shell::draw_button(const rb::Row& row, int x, int y, bool focused) {
    const std::string text = row.text + (row.detail.empty() ? "" : ", " + row.detail);
    const Rect box = {x, y + layout::buttonFrame, measure(layout::buttonSize, text) + 52, layout::buttonHeight};
    constexpr int radius = 8;
    if (focused) frame({box.x - 6, box.y - 6, box.w + 12, box.h + 12}, 3, radius + 6, theme::TEXT, theme::GROUND);
    sbui::fill_round(box, radius, look::accent);
    centred_line(box, text_y(box.y, box.h, layout::buttonSize), layout::buttonSize, look::onAccent, text);
}

void Shell::draw_fact(const rb::Row& row, const layout::FactText& text, int x, int y) {
    y += 4;
    line(x, text_y(y, layout::textLine, layout::factSize), layout::factSize, theme::QUIET, row.text);
    x += layout::factName;
    for (const std::string& part : text.value) {
        line(x, text_y(y, layout::textLine, layout::factSize), layout::factSize, theme::TEXT, part);
        y += layout::textLine;
    }
    for (const std::string& part : text.note) {
        line(x, text_y(y, layout::smallLine, layout::smallSize), layout::smallSize, theme::QUIET, part);
        y += layout::smallLine;
    }
}

void Shell::draw_message_in_the_middle(int x, int width) {
    constexpr int size = 26, step = 36;
    const std::vector<std::string> lines = layout::wrap(measure, size, std::min(width, 900) - 24, 8, view_.message);
    const int height = static_cast<int>(lines.size()) * step;
    int y = layout::contentTop + (layout::contentBottom - layout::contentTop - height) / 2;
    for (const std::string& text : lines) {
        const bool last = &text == &lines.back();
        line(x + (width - measure(size, text)) / 2, y, size, theme::TEXT, last ? text + dots() : text);
        y += step;
    }
}

void Shell::draw_list(int x, int y, int width) {
    if (view_.rows.empty()) return draw_message_in_the_middle(x, width);
    if (!view_.message.empty()) y = draw_message(x, y, width, bodySize, bodyLine, 6) + 14;
    const int area = layout::contentBottom - y;
    const bool downloads = view_.kind == rb::Kind::Downloads;
    // Nothing for a button.
    std::vector<std::variant<std::monostate, layout::RowText, layout::FactText, layout::DownloadText>> texts;
    std::vector<int> heights;
    for (size_t i = 0; i < view_.rows.size(); ++i) {
        const rb::Row& row = view_.rows[i];
        const auto keep = [&](auto text, int below = 0) {
            heights.push_back(text.height + below);
            texts.emplace_back(std::move(text));
        };
        if (is_download(view_, i)) {
            keep(layout::lay_out_download(measure, row, downloads ? layout::downloadWidth : width), layout::downloadGap);
        } else if (row.kind == rb::RowKind::Button) {
            heights.push_back(layout::buttonRow);
            texts.emplace_back();
        } else if (row.kind == rb::RowKind::Fact) {
            const bool last = i + 1 < view_.rows.size() && view_.rows[i + 1].kind != rb::RowKind::Fact;
            keep(layout::lay_out_fact(measure, row, width), last ? 10 : 0);  // the frame of the row below stays off the text
        } else {
            keep(layout::lay_out(measure, row, width));
        }
    }
    firstRow_ = layout::first_row(view_.rows, heights, view_.cursor, firstRow_, area, view_.answers);
    const int shown = layout::rows_that_fit(heights, firstRow_, area);
    draw_scroll_bar(layout::right + (downloads ? 8 : 26), y, area, view_.first + firstRow_, shown, view_.total);
    for (int i = firstRow_; i < firstRow_ + shown; ++i) {
        const size_t at = static_cast<size_t>(i);
        const rb::Row& row = view_.rows[at];
        const int height = heights[at];
        const bool focused = i == page_cursor();
        if (const auto* download = std::get_if<layout::DownloadText>(&texts[at])) {
            if (downloads) {
                const layout::DownloadRow place = layout::download_row(y, download->height);
                draw_download(row, *download, place.box, place.text, focused);
                draw_cover(row.cover, row.text, place.cover, 0);
            } else {
                const Rect box = {x - 13, y + 3, width + 26, download->height};
                draw_download(row, *download, box, {x, box.y + 10, width, box.h - 20}, focused);
            }
        } else if (const auto* fact = std::get_if<layout::FactText>(&texts[at])) {
            draw_fact(row, *fact, x, y);
        } else if (const auto* text = std::get_if<layout::RowText>(&texts[at])) {
            draw_row(row, *text, x, y, width, focused);
        } else {
            draw_button(row, x, y, focused);
        }
        y += height;
    }
}

// The files that may be deleted to make room.
void Shell::draw_room() {
    int y = layout::contentTop;
    for (const std::string& text : layout::wrap(measure, layout::smallSize, layout::mainWidth, 3, view_.message)) {
        line(layout::mainLeft, text_y(y, layout::smallLine, layout::smallSize), layout::smallSize, theme::QUIET, text);
        y += layout::smallLine;
    }
    y += 10;
    const int area = layout::roomRowsBottom - y;
    std::vector<layout::RoomText> texts;
    std::vector<int> heights;
    for (const rb::Row& row : view_.rows) heights.push_back(texts.emplace_back(layout::lay_out_room(measure, row)).height + layout::roomGap);
    firstRow_ = layout::first_row(view_.rows, heights, view_.cursor, firstRow_, area);
    const int shown = layout::rows_that_fit(heights, firstRow_, area);
    draw_scroll_bar(layout::right + 8, y, area, view_.first + firstRow_, shown, view_.total);
    for (int i = firstRow_; i < firstRow_ + shown; ++i) {
        const size_t at = static_cast<size_t>(i);
        const rb::Row& row = view_.rows[at];
        const layout::RoomText& text = texts[at];
        const layout::RoomRow place = layout::room_row(y, text.height);
        const Rect& box = place.box;
        const bool focused = i == page_cursor();
        if (focused) frame({box.x - 3, box.y - 3, box.w + 6, box.h + 6}, 3, 11, look::accent, look::raised);
        const gfx::Color quiet = focused ? theme::DETAIL : theme::QUIET;
        tick(place.tick, row.tick == rb::Tick::On);
        line(place.sizeEnd - measure(layout::smallSize, row.detail), text_y(box.y, box.h, layout::smallSize), layout::smallSize,
             focused ? theme::TEXT : quiet, row.detail);
        int textY = box.y + (box.h - layout::textLine - static_cast<int>(text.note.size()) * layout::smallLine) / 2;
        line(place.text, text_y(textY, layout::textLine, layout::downloadNameSize), layout::downloadNameSize, theme::TEXT, text.name);
        textY += layout::textLine;
        for (const std::string& part : text.note) {
            line(place.text, text_y(textY, layout::smallLine, layout::smallSize), layout::smallSize,
                 row.tone == rb::Tone::Warning ? theme::WARN : quiet, part);
            textY += layout::smallLine;
        }
        y += heights[at];
    }
    if (!view_.space) return;
    const rb::SpaceBar& space = *view_.space;
    line(layout::mainLeft, text_y(layout::spaceText, layout::textLine, layout::textSize), layout::textSize, theme::TEXT, space.ticked);
    line(layout::right - measure(layout::smallSize, space.state), text_y(layout::spaceText, layout::textLine, layout::smallSize),
         layout::smallSize, space.enough ? look::accent : theme::QUIET, space.state);
    const bool estimated = space.percent == 100 && !space.enough;
    draw_progress(layout::spaceBar, space.percent, estimated ? theme::QUIET : look::accent);
}

void Shell::draw_card() {
    gfx::fill(0, 0, gfx::SCREEN_W, layout::barY, theme::DIM);
    std::vector<layout::RowText> texts;
    int height = 0;
    for (const rb::Row& row : card_->rows) height += texts.emplace_back(layout::lay_out(measure, row, layout::cardTextWidth)).height;
    const Rect box = layout::card_box(height);
    frame(box, 2, 12, theme::EDGE, theme::PANEL);
    const int x = box.x + layout::cardPadding;
    int y = box.y + layout::cardPadding;
    line(x, y - 8, layout::titleSize, theme::TEXT, layout::fit(measure, layout::titleSize, layout::cardTextWidth, card_->title));
    y += layout::cardTitle;
    for (size_t i = 0; i < texts.size(); ++i) {
        draw_row(card_->rows[i], texts[i], x, y, layout::cardTextWidth, static_cast<int>(i) == card_->cursor);
        y += texts[i].height;
    }
}

void Shell::draw_bar() {
    const rb::View& view = card_ ? *card_ : view_;  // whose keys work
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
            case rb::Key::ChangeView: return "SELECT";
            case rb::Key::Sort: return "R3";
            default: return "menu";
        }
    };
    const auto width = [&](const layout::Hints::value_type& hint) {
        return gap + sbui::glyph_size(glyph(hint.first), ps::Size::Big) + 9 + measure(textSize, hint.second);
    };
    const int room = layout::right - left - measure(layout::smallSize, view.bar);
    int x = layout::right + gap;
    const layout::Hints hints = layout::hints_that_fit(view.keys, width, room);
    for (const auto& hint : hints) x -= width(hint);
    line(left, text_y(y, height, layout::smallSize), layout::smallSize, theme::QUIET,
         layout::fit(measure, layout::smallSize, x - gap - left, view.bar));
    for (const auto& hint : hints) {
        const int glyphWidth = sbui::glyph_size(glyph(hint.first), ps::Size::Big);
        sbui::draw_glyph({x, y, glyphWidth, height}, glyph(hint.first), ps::Size::Big);
        line(x + glyphWidth + 9, text_y(y, height, textSize), textSize, theme::TEXT, hint.second);
        x += width(hint);
    }
}

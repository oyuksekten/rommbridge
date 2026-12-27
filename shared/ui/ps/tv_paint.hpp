// The read-only browser uses the same 1080p controls as the standalone preview.
// Only a public View reaches the renderer. Never pass an Account or PairCode here.
#pragma once
#include "preview_draw.hpp"
#include "core/include/rb/view_keys.hpp"
#include "qrcodegen.h"

namespace rb::tv {

template<class Canvas, class View, class Controller>
void draw_library(Canvas& canvas, const View& view, const Controller& pad) {
    using preview::Font;
    preview::TvControls<Canvas> ui(canvas);
    const auto ground = ui.ground, side = ui.side, white = ui.white, quiet = ui.quiet, mint = ui.mint;
    const auto line = [&](int x, int y, int width, std::string_view value, Font font, uint32_t color, uint32_t bg) {
        // This build has printable ASCII only. Replace an unsupported character once per code point.
        char label[256]{};
        size_t length = 0;
        int used = 0;
        for (unsigned char ch : value) {
            if ((ch & 0xc0) == 0x80) continue;
            char letter = ch >= 32 && ch <= 126 ? static_cast<char>(ch) : '?';
            used += canvas.measure(font, {&letter, 1});
            if (used > width || length == sizeof label - 4) {
                while (length && canvas.measure(font, label) + canvas.measure(font, "...") > width) label[--length] = 0;
                std::memcpy(label + length, "...", 4);
                break;
            }
            label[length++] = letter;
        }
        canvas.text(x, y, font, color, bg, label);
    };
    // Fit complete words when possible. Also handle long filenames with no spaces.
    const auto wrap = [&](int x, int y, int width, std::string_view value, Font font, int rows,
                          int spacing, uint32_t bg) {
        for (int row = 0; row < rows && !value.empty(); ++row) {
            size_t count = 0, split = 0;
            int used = 0;
            while (count < value.size()) {
                const unsigned char ch = value[count];
                if ((ch & 0xc0) != 0x80) used += canvas.measure(font, value.substr(count, 1));
                if (used > width) break;
                if (ch == ' ' || ch == '-' || ch == '_') split = count + 1;
                ++count;
            }
            if (row + 1 == rows || count == value.size()) {
                line(x, y, width, value, font, white, bg);
                break;
            }
            if (split > count / 2) count = split;
            line(x, y, width, value.substr(0, count), font, white, bg);
            value.remove_prefix(count);
            while (!value.empty() && value.front() == ' ') value.remove_prefix(1);
            y += spacing;
        }
    };
    canvas.dimmed = view.keyboard.has_value();
    if constexpr (requires { view.sorting; }) canvas.dimmed |= view.sorting >= 0;
    canvas.clear(ground);
    canvas.fill(0, 960, 1920, 2, ui.line);
    if (view.kind == Kind::Pairing) {
        ui.text(90, 47, "Pair with RomM", Font::Title);
        constexpr int version = 20, box = 614;
        uint8_t temp[qrcodegen_BUFFER_LEN_FOR_VERSION(version)], qr[sizeof temp];
        const bool encoded = !view.qr.empty() && qrcodegen_encodeText(view.qr.c_str(), temp, qr, qrcodegen_Ecc_MEDIUM,
            qrcodegen_VERSION_MIN, version, qrcodegen_Mask_AUTO, true);
        if (encoded) {
            const int n = qrcodegen_getSize(qr);
            const int scale = box / (n + 8);
            const int pad = (box - scale * n) / 2;
            canvas.fill(90, 160, box, box, 0xffffff);
            for (int y = 0; y < n; ++y)
                for (int x = 0; x < n; ++x)
                    if (qrcodegen_getModule(qr, x, y)) canvas.fill(90 + pad + x * scale, 160 + pad + y * scale, scale, scale, 0);
        }
        const int left = encoded ? 785 : 90;
        if (view.rows.size() == 2) {
            if (encoded) {
                ui.text(left, 158, "Scan the QR code with your phone", Font::Brand, white);
                ui.text(left, 226, "Check the server and approve read access in RomM.", ui.normal, quiet);
                ui.text(left, 276, "The QR link already includes your code.", ui.normal, quiet);
            }
            ui.text(left, 380, encoded ? "Or enter the code manually at" : "Open this page on your phone", ui.normal, quiet);
            const std::string_view page = view.rows[0].detail;
            if (canvas.measure(ui.bold, page) <= 1820 - left)
                line(left, 435, 1820 - left, page, ui.bold, white, ground);
            else {
                for (size_t at = 0; at < page.size() && at < 144; at += 36)
                    line(left, 430 + 34 * int(at / 36), 1820 - left,
                         {page.data() + at, std::min<size_t>(36, page.size() - at)}, ui.small, white, ground);
            }
            const auto code = std::string_view(view.rows[1].detail);
            const auto font = canvas.measure(Font::Title, code) <= 1820 - left ? Font::Title : ui.normal;
            line(left, 596, 1820 - left, code, font, mint, ground);
        }
        line(left, 732, 1820 - left, view.message, ui.normal, quiet, ground);
        ui.text(90, 858, "Keep the QR and code private.", ui.small, quiet);
    } else {
        canvas.fill(0, 0, 408, 960, side);
        canvas.logo(64, 39);
        ui.text(147, 49, "RomMBridge", Font::Brand, white, side);
        ui.round(0, 126, 396, 63, 9, ui.raised);
        const char* section = view.kind == Kind::Game ? "Game details" : view.kind == Kind::Library ? "Library" :
                              view.kind == Kind::Downloads ? "Selection" : view.kind == Kind::Card ? "Settings" : "Home";
        if constexpr (requires { view.percent; })
            if (view.kind == Kind::Card && std::string_view(view.title) == "Transfers") section = "Transfers";
        ui.text(72, 136, section, ui.normal, white, ui.raised);
        line(72, 892, 315, view.who, ui.small, quiet, side);
        if constexpr (requires { view.selected; }) {
            if (view.kind == Kind::Home || view.kind == Kind::Game || view.kind == Kind::Library)
                ui.text(48, 206, ui.format("Options   /   %d selected", view.selected), ui.small, mint, side);
        }
        const int heading = ui.width - canvas.measure(ui.small, view.detail) - 42;
        if (canvas.measure(Font::Title, view.title) <= heading)
            line(ui.left, 47, heading, view.title, Font::Title, white, ground);
        else wrap(ui.left, 20, heading, view.title, ui.bold, 2, 44, ground);
        ui.end(ui.right, 66, view.detail.c_str());
        if (view.kind == Kind::Home) {
            bool consoles = true;
            if constexpr (requires { view.homeRow; }) {
                using Row = decltype(view.homeRow);
                consoles = view.homeRow == Row::Consoles;
                if (!view.tiles.empty()) {
                    const auto shortcut = [&](int y, Row row, const char* name, const char* detail) {
                        const auto bg = ui.focus(ui.left, y, ui.width, 94, view.homeRow == row);
                        ui.text(ui.left + 38, y + 23, name, ui.bold, white, bg);
                        ui.end(ui.right - 44, y + 28, detail, ui.small, mint, bg);
                    };
                    shortcut(503, Row::Recent, "Recently added", view.tiles.size() == 2 ? "PS4 and PS5" : "Newest first");
                    shortcut(619, Row::Selection, "Selected packages", ui.format("%d selected", view.selected));
                    shortcut(735, Row::Favorites, "Favorites", ui.format("%d   /   %s", view.favorites,
                             view.durable ? "Local" : "This session"));
                }
            }
            const int w = view.tiles.size() == 1 ? ui.width : (ui.width - 34) / 2;
            for (int i = 0; i < static_cast<int>(view.tiles.size()); ++i) {
                const auto& tile = view.tiles[i];
                const int x = ui.left + i * (w + 34);
                const bool on = consoles && i == view.cursor;
                const bool ps5 = tile.icon == "ps5";
                const auto bg = ps5 ? 0x26335Bu : 0x174446u;
                if (on) ui.round(x - 6, 148, w + 12, 326, 22, mint);
                ui.round(x, 154, w, 314, 16, bg);
                ui.pad(x + w - 176, 205, ps5);
                ui.text(x + 38, 206, ps5 ? "PS5" : "PS4", Font::Brand, mint, bg);
                line(x + 38, 308, w - 76, tile.name, ui.bold, white, bg);
                line(x + 38, 377, w - 76, tile.detail, ui.small, white, bg);
            }
        } else if (view.kind == Kind::Card) {
            if constexpr (requires { view.percent; }) {
                if (view.percent >= 0) {
                    ui.round(ui.left, 603, ui.width - 150, 16, 8, ui.raised);
                    const int filled = (ui.width - 150) * view.percent / 100;
                    if (filled) canvas.fill(ui.left, 603, filled, 16, mint);
                    ui.end(ui.right, 590, ui.format("%d%%", view.percent), ui.small, mint);
                }
            }
            for (int i = 0; i < int(view.rows.size()); ++i) {
                const auto& row = view.rows[i];
                const int y = 152 + i * 105;
                const auto bg = ui.focus(ui.left, y, ui.width, 88, i == view.cursor);
                line(ui.left + 32, y + 21, 820, row.text, ui.bold, white, bg);
                ui.end(1800, y + 25, row.detail.c_str(), ui.small, mint, bg);
            }
        } else if (view.kind == Kind::Library || view.kind == Kind::Game || view.kind == Kind::Downloads) {
            const bool files = view.kind != Kind::Library;
            const int rows = static_cast<int>(files ? view.rows.size() : view.cells.size());
            int top = 138;
            bool gameInfo = false;
            if constexpr (requires { view.gameId; }) {
                if (view.kind == Kind::Game && view.gameId) {
                    gameInfo = true;
                    bool painted = false;
                    if constexpr (requires { canvas.frame.artwork(0, 0, 0, 0, 0, false); })
                        painted = canvas.frame.artwork(view.gameId, 48, 290, 312, 300, canvas.dimmed);
                    if (!painted) {
                        ui.round(48, 290, 312, 300, 16, ui.raised);
                        ui.pad(141, 383, std::string_view(view.console) == "PS5");
                        ui.center(204, 476, view.console.c_str(), Font::Brand, white, ui.raised);
                    }
                    ui.text(48, 632, view.favorite ? "In favorites" : view.console.c_str(), ui.small, mint, side);
                    wrap(48, 684, 312, view.title, ui.small, 5, 39, side);
                    if (view.total <= 5) {
                        if (!view.summary.empty()) {
                            wrap(ui.left, 150, ui.width, view.summary, ui.small, 4, 40, ground);
                            top = 333;
                        }
                        ui.text(ui.left, top, ui.format("Files in RomM   /   %d", view.total), ui.bold, white);
                        top += 70;
                    }
                }
            }
            for (int i = 0; i < rows; ++i) {
                if constexpr (requires { view.grid; }) {
                    if (!files && view.grid) {
                        const auto& entry = view.cells[i];
                        const int x = ui.left + i % 4 * 354, y = 138 + i / 4 * 373;
                        const auto bg = ui.focus(x, y, 333, 350, i == view.cursor);
                        bool painted = false;
                        if constexpr (requires { canvas.frame.artwork(0, 0, 0, 0, 0, false); })
                            painted = canvas.frame.artwork(entry.id, x + 16, y + 16, 301, 186, canvas.dimmed);
                        if (!painted) ui.cover(x + 16, y + 16, 301, 186, entry.id % 997);
                        if (entry.chosen) ui.tick(x + 270, y + 26, true, bg);
                        wrap(x + 16, y + 218, 301, entry.name, ui.small, 2, 35, bg);
                        line(x + 16, y + 300, 301, entry.size, ui.small, quiet, bg);
                        if (i == view.cursor) {
                            ui.text(48, 265, entry.console.c_str(), ui.small, mint, side);
                            wrap(48, 318, 312, entry.name, ui.small, 14, 39, side);
                        }
                        continue;
                    }
                }
                const int y = top + i * 93;
                const auto bg = ui.focus(ui.left, y, ui.width, 84, i == view.cursor);
                bool checked = false;
                if constexpr (requires { view.selected; }) {
                    checked = files ? view.rows[i].chosen : view.cells[i].chosen != 0;
                    if (checked) ui.tick(ui.left + 14, y + 21, true, bg);
                }
                const auto& title = files ? view.rows[i].text : view.cells[i].name;
                const char* detail = files ? view.rows[i].detail.c_str() : view.cells[i].size.c_str();
                const int start = checked ? 530 : 484;
                if (!files) ui.text(start, y + 23, view.cells[i].console.c_str(), ui.small, mint, bg);
                const int x = files ? start : start + 106;
                const int space = 1800 - x - 40 - canvas.measure(ui.small, detail);
                if (canvas.measure(ui.bold, title) <= space)
                    line(x, y + 19, space, title, ui.bold, white, bg);
                else wrap(x, y + 4, space, title, ui.small, 2, 36, bg);
                if (!gameInfo && i == view.cursor) {
                    ui.text(48, 265, view.kind == Kind::Downloads ? "Selected package" : files ? "Selected file" : "Selected game", ui.small, mint, side);
                    wrap(48, 318, 312, title, ui.small, 14, 39, side);
                }
                ui.end(1800, y + 22, detail, ui.small, quiet, bg);
            }
            if (rows) ui.end(ui.right, 894, ui.format("%d of %d", view.first + view.cursor + 1, view.total));
        }
        if (view.kind == Kind::Card && !view.message.empty())
            wrap(ui.left, 655, ui.width, view.message, ui.small, 3, 44, ground);
        else if (!view.message.empty())
            line(ui.left, view.kind == Kind::Home ? 847 : view.kind != Kind::Game && view.cells.empty() && view.rows.empty() ? 448 : 896, 1080, view.message, ui.small, quiet, ground);
        if constexpr (requires { view.order; }) {
            if (view.kind == Kind::Library) ui.text(72, 989, view.favoritesPage ? "Favorites" : view.sortName(view.order), ui.small, mint);
            else ui.text(72, 989, view.bar.c_str(), ui.small, mint);
        } else ui.text(72, 989, view.bar.c_str(), ui.small, mint);
    }
    canvas.dimmed = false;
    if constexpr (requires { view.sorting; }) {
        if (view.sorting >= 0) {
            ui.round(550, 160, 820, 690, 26, ui.panel);
            ui.text(602, 201, "Sort by", Font::Brand, white, ui.panel);
            for (int i = 0; i < 6; ++i) {
                const int y = 291 + i * 85;
                const auto bg = ui.focus(596, y, 728, 72, i == view.sorting, ui.panel);
                ui.text(626, y + 13, view.sortName(i), ui.bold, white, bg);
                if (i == view.order) ui.tick(1244, y + 16, true, bg);
            }
            ui.hint("O", "Cancel");
            ui.hint("X", "Apply");
            return;
        }
    }
    if (view.keyboard) {
        ui.search_box(view.keyboard->title.c_str(), pad.draft(), pad.option());
        return ui.search_hints();
    }
    for (const auto& [key, label] : view.keys) {
        switch (key) {
            case Key::Select: ui.hint("S", label.c_str()); break;
            case Key::Back: ui.hint("O", label.c_str()); break;
            case Key::Ok: ui.hint("X", label.c_str()); break;
            case Key::Search:
                if constexpr (requires { view.favorite; }) {
                    if (view.kind == Kind::Game) {
                        ui.hint("T", view.favorite ? "Remove favorite" : "Add favorite");
                        break;
                    }
                }
                ui.hint("T", label.c_str());
                break;
            case Key::ChangeView: ui.hint("L3", label.c_str()); break;
            case Key::NextLetter: ui.hint("L2 R2", label.c_str()); break;
            case Key::Sort: ui.hint("R3", label.c_str()); break;
            case Key::Next: ui.hint("L1 R1", label.c_str()); break;
            default: break;
        }
    }
}

}  // namespace rb::tv

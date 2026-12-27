#include "game_page.hpp"

#ifdef RB_PSP
#include "app_text.hpp"
#include "play.hpp"
#include "rb/batch.hpp"
#include "text.hpp"

#include <algorithm>
#include <cctype>

namespace rb {

void game_page(const Game& game, const Placement& placed, const Item* queued, const Progress& progress, uint64_t bytesPerSecond, bool offered,
               bool plays, bool deleting, std::vector<Row>& rows, std::vector<GameRow>& gameRows) {
    const auto add = [&](Row row, GameRow::Kind kind, int file = 0) {
        rows.push_back(std::move(row));
        gameRows.push_back({kind, file});
    };
    const auto fact = [&](std::string text, Tone tone = Tone::Plain) {
        add({.text = std::move(text), .kind = RowKind::Fact, .tone = tone}, GameRow::Fact);
    };
    std::string folder;
    bool unpacks = false;
    if (!placed.files.empty()) {
        const Place& to = placed.files[0].second;
        unpacks = is_unpacked(to);
        folder = unpacks ? to.gameFolder : to.folder;
        if (same_text(to.name, "EBOOT.PBP")) folder.resize(folder.rfind('/'));  // without the game's own one
    }
    const auto where_it_goes = [&] { fact((unpacks ? "Unpacked into " : "Goes to ") + folder_text(folder)); };
    const auto how_to_start = [&] {
        std::optional<std::string_view> rest = placed.whenReady;
        while (rest && !rest->empty()) {
            const size_t end = rest->find(". ");
            const std::string_view one = rest->substr(0, end);
            if (plays && one.starts_with("Open")) fact(first_sentence(play_text(game.rom.platformSlug, !game.onThisPs3)));
            else if (plays && one.starts_with("Start")) fact("Or s" + first_sentence(one).substr(1));
            else if (one.starts_with("Open") || one.starts_with("Start")) fact(first_sentence(one));
            else fact(std::string(one) + (one.ends_with('.') ? "" : "."), Tone::Warning);
            rest = end == rest->npos ? std::nullopt : std::optional(rest->substr(end + 2));
        }
    };
    const bool here = game.onThisPs3, asZip = !queued && game.hereAsZip && !here;
    const bool downloads = !queued && !deleting && offered && game.downloadable && !(here && game.hereElsewhere);
    const bool deletes = !queued && !deleting && (here || asZip);

    // What can be done.
    if (plays) add({.text = "Play", .kind = RowKind::Button, .icon = RowIcon::Play}, GameRow::Play);
    if (queued) {
        Row row = download_rows({*queued}, progress)[0];
        row.text = "In your downloads";
        row.kind = RowKind::Button;
        row.icon = RowIcon::List;
        add(std::move(row), GameRow::Queued);
    }
    if (downloads && plays)
        add({.text = here ? "Get again" : "Download", .kind = RowKind::Tile, .icon = RowIcon::Download}, GameRow::Download);
    else if (downloads)
        add({.text = here ? "Download again" : "Download", .detail = size_text(game.bytes), .kind = RowKind::Button, .icon = RowIcon::Download},
            GameRow::Download);
    if (deletes) add({.text = "Delete", .kind = RowKind::Tile, .icon = RowIcon::Delete}, GameRow::Delete);

    // What there is to know.
    if (asZip) fact("Its zip is on this " RB_DEVICE, Tone::Good);
    if (asZip && game.zipDiffers) fact("It has another size than RomM's", Tone::Warning);
    if (deleting && !queued) {
        fact("Being deleted from this " RB_DEVICE);
    } else if (queued) {
        if (!folder.empty()) where_it_goes();
        how_to_start();
    } else if (here) {
        fact("On this " RB_DEVICE, Tone::Good);
        if (game.hereBytes > 0) fact(size_text(game.hereBytes) + " in " + folder_text(game.hereIn));
        else if (!folder.empty()) fact("In " + folder_text(folder));
        how_to_start();
    } else if (!offered) {
        if (asZip) how_to_start();
        else fact("Not on this " RB_DEVICE);
    } else if (!game.downloadable) {
        fact(why_not(game.rom, placed), Tone::Warning);
    } else {
        // A tile has no room for the size.
        std::string time = about_time(game.bytes, bytesPerSecond) + " to download";
        if (plays) time = size_text(game.bytes) + ", " + time;
        else time[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(time[0])));
        fact(std::move(time));
        where_it_goes();
        how_to_start();
    }
    if (placed.files.size() > 1)
        for (const auto& [file, to] : placed.files) add({to.name, size_text(file.size)}, GameRow::File, file.id);
    // One reason is said already when nothing can be downloaded.
    if (!placed.files.empty() || placed.refused.size() > 1)
        for (const auto& [file, why] : placed.refused) add({file.name, why}, GameRow::File, file.id);
}

namespace {

// The first row of the one below this one, or the end. All tiles are one line.
size_t next_line(const std::vector<Row>& rows, size_t row) {
    const bool tiles = rows[row].kind == RowKind::Tile;
    for (++row; tiles && row < rows.size() && rows[row].kind == RowKind::Tile;) ++row;
    return row;
}
size_t line_of(const std::vector<Row>& rows, size_t row) {
    while (row > 0 && rows[row].kind == RowKind::Tile && rows[row - 1].kind == RowKind::Tile) --row;
    return row;
}

// The least height of a line in pixels, and the room that there is; layout.cpp draws it. A letter is 6 pixels wide on average, and
// lines end between words.
constexpr size_t room = 202, lettersInLine = 46, lettersInNote = 38;
size_t text_height(std::string_view text, size_t letters) { return text.empty() ? 0 : (text.size() + letters - 1) / letters * 15; }
size_t height_of(const Row& row) {
    switch (row.kind) {
        case RowKind::Button: return row.note.empty() ? 44 : 31 + text_height(row.note, lettersInNote);
        case RowKind::Tile: return 48;
        case RowKind::Plain: return 25;
        case RowKind::Heading:
        case RowKind::Fact: break;
    }
    return text_height(row.text, lettersInLine) + 2;
}

}  // namespace

KeptCursor keep_cursor(const std::vector<GameRow>& before, size_t cursor, bool moved, const std::vector<GameRow>& now) {
    if (cursor >= before.size()) return {};
    const GameRow& old = before[cursor];
    const auto same = std::ranges::find_if(now, [&](const GameRow& row) { return row.kind == old.kind && row.file == old.file; });
    const bool acts = !now.empty() && now[0].kind != GameRow::Fact && now[0].kind != GameRow::File;
    KeptCursor kept;
    if (old.kind != GameRow::Fact && same != now.end() && (moved || !acts)) kept.row = static_cast<size_t>(same - now.begin());
    kept.other = acts && now[kept.row].kind != old.kind;
    return kept;
}

void move_on_game_page(Page& page, Key key) {
    const std::vector<Row>& rows = page.rows;
    if (page.cursor >= rows.size()) return;
    const auto is_tile = [&](size_t row) { return row < rows.size() && rows[row].kind == RowKind::Tile; };
    if (key == Key::Left || key == Key::Right) {
        const size_t to = key == Key::Right ? page.cursor + 1 : page.cursor - 1;  // before the first row: far too large
        if (is_tile(page.cursor) && is_tile(to)) page.cursor = to;
        return;
    }
    const bool down = key == Key::Down || key == Key::Next;
    for (int lines = key == Key::Previous || key == Key::Next ? 5 : 1; lines > 0; --lines) {
        size_t at = page.cursor;
        if (down) {
            do at = next_line(rows, at);
            while (at < rows.size() && !takes_cursor(rows[at]));
            if (at >= rows.size()) return;
        } else {
            at = line_of(rows, at);
            do {
                if (at == 0) return;
                at = line_of(rows, at - 1);
            } while (!takes_cursor(rows[at]));
        }
        page.cursor = at;
    }
}

RowRange shown_on_game_page(const std::vector<Row>& rows, size_t cursor, std::string_view message) {
    if (rows.empty()) return {};
    const size_t said = message.empty() ? 0 : text_height(message, lettersInLine) + 2;
    // From one line to before another one.
    const auto fits = [&](size_t from, size_t to) {
        size_t height = said;
        for (; from < to; from = next_line(rows, from)) height += height_of(rows[from]);
        return height <= room;
    };
    const size_t line = line_of(rows, std::min(cursor, rows.size() - 1));
    size_t end = next_line(rows, line);
    if (std::none_of(rows.begin() + static_cast<std::ptrdiff_t>(end), rows.end(), takes_cursor)) end = rows.size();
    size_t first = 0;
    while (first < line && !fits(first, end)) first = next_line(rows, first);
    while (end < rows.size() && fits(first, next_line(rows, end))) end = next_line(rows, end);
    return {first, end - first};
}

}  // namespace rb
#endif

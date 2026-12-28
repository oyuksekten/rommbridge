// Every page of the real App, and the same pages with long texts: nothing overlaps, nothing is outside, and all is there.
#include "layout.hpp"

#include "notices.hpp"
#include "pages.hpp"
#include "shell.hpp"
#include "../short_memory.hpp"
#include "../../core/source/game_page.hpp"

using layout::Around;
using layout::Piece;
using layout::Wifi;
using PieceKind = Piece::Kind;
using Strings = std::vector<std::string>;

namespace {

constexpr char turkish[] = "ĞÜŞİÖÇğüşıöç";

const Fonts& fonts() {
    static Fonts loaded;
    static const bool good = loaded.start(file_text("shared/fonts/IBMPlexSans-Regular.ttf"), file_text("shared/fonts/IBMPlexSans-SemiBold.ttf"));
    CHECK(good);
    return loaded;
}
const std::vector<Shot>& shots() {
    static const std::vector<Shot> all = all_shots();
    return all;
}
const Shot& shot(std::string_view name) {
    const auto found = std::ranges::find(shots(), name, &Shot::name);
    if (found == shots().end()) throw std::runtime_error("no page " + std::string(name));
    return *found;
}

Pictures some_cover() {
    return {{124, 186, std::vector<Pixel>(124 * 186, solid(0x808080))}, {100, 150, std::vector<Pixel>(100 * 150, solid(0x808080))}};
}
// With all pictures, or with none.
std::vector<Piece> laid_out(const View& view, const Around& around = {}, bool pictures = true) {
    static const Pictures cover = some_cover(), icon = {{}, {32, 32, std::vector<Pixel>(32 * 32, solid(0x808080))}};
    static const Picture tile = {92, 44, std::vector<Pixel>(92 * 44, solid(0x808080))};
    if (!pictures) return layout::pieces(view, around, fonts(), {});
    return layout::pieces(view, around, fonts(), {[](const std::string&) { return &cover; }, [](const std::string&) { return &icon; }, true, [](const std::string&) { return &tile; }});
}

bool apart(const Rect& a, const Rect& b) { return both(a, b).empty(); }
bool inside(const Rect& a, const Rect& b) { return a.x >= b.x && a.y >= b.y && a.right() <= b.right() && a.bottom() <= b.bottom(); }
bool is_content(const Piece& piece) {
    return piece.kind != PieceKind::Fill && piece.kind != PieceKind::Round && piece.kind != PieceKind::Dim;
}
std::string told(const Piece& piece) {
    return "[" + std::to_string(piece.box.x) + "," + std::to_string(piece.box.y) + " " + std::to_string(piece.box.w) + "x" +
           std::to_string(piece.box.h) + " kind " + std::to_string(static_cast<int>(piece.kind)) + " " + piece.text.substr(0, 40) + "]";
}

// What is wrong with it; empty when nothing is.
std::string wrong_with(const std::vector<Piece>& pieces) {
    const Rect screen = {0, 0, screenWidth, screenHeight};
    // What lies under a card is covered by it.
    const auto dim = std::ranges::find(pieces, PieceKind::Dim, &Piece::kind);
    for (auto [from, to] : {std::pair(pieces.begin(), dim), std::pair(dim, pieces.end())}) {
        for (auto a = from; a != to; ++a) {
            if (!inside(a->box, screen)) return "outside: " + told(*a);
            if (a->box.empty()) return "empty: " + told(*a);
            if (a->kind == PieceKind::Text) {
                if (size_of(a->style) < 12) return "small: " + told(*a);
                if (a->box.w != fonts().width(a->style, a->text)) return "width: " + told(*a);
                const auto [top, bottom] = fonts().ink(a->style, a->box.h, a->text);
                if (top < -1 || bottom > a->box.h + 1) return "cut: " + told(*a);
                const auto [first, last] = fonts().ink(a->style, a->box.h, turkish);
                if (first < -1 || last > a->box.h + 1) return "would cut Turkish: " + told(*a);
            }
            for (auto b = a + 1; b != to; ++b) {
                if (apart(a->box, b->box)) continue;
                if (is_content(*a) && is_content(*b)) return "overlap: " + told(*a) + told(*b);
                if (inside(b->box, a->box) || (inside(a->box, b->box) && !is_content(*a))) continue;
                return "over an edge: " + told(*a) + told(*b);
            }
        }
    }
    return "";
}
void check_page(const std::string& name, const View& view, const Around& around) {
    for (const bool pictures : {true, false}) {
        const std::string wrong = wrong_with(laid_out(view, around, pictures));
        if (!wrong.empty()) std::printf("  %s: %s\n", name.c_str(), wrong.c_str());
        CHECK(wrong.empty());
    }
}

const Piece* text_of(const std::vector<Piece>& pieces, const std::string& start) {
    for (const Piece& piece : pieces)
        if (piece.kind == PieceKind::Text && piece.text.starts_with(start)) return &piece;
    return nullptr;
}
bool shows(const std::vector<Piece>& pieces, const std::string& start) { return text_of(pieces, start) != nullptr; }
// Text ends up in several pieces when it is wrapped.
std::string all_words(const std::vector<Piece>& pieces) {
    std::string words;
    for (const Piece& piece : pieces)
        if (piece.kind == PieceKind::Text) words += piece.text + " ";
    return words;
}
// The words of the hints at the bottom.
Strings hints_of(const std::vector<Piece>& pieces) {
    Strings hints;
    for (const Piece& piece : pieces)
        if (piece.kind == PieceKind::Text && piece.box.y > layout::barTop && piece.color == layout::text) hints.push_back(piece.text);
    return hints;
}
std::string repeated(const std::string& text, size_t length) {
    std::string all;
    while (all.size() < length) all += text;
    return all;
}

}  // namespace

TEST(all_pages_are_in_order) {
    for (const Shot& one : shots()) check_page(one.name, one.view, one.around);
}

TEST(all_pages_with_other_states_around_them) {
    for (const Shot& one : shots()) {
        check_page(one.name + " without Wi-Fi", one.view, {.wifi = Wifi::Off, .battery = 100});
        check_page(one.name + " joining", one.view, {.wifi = Wifi::Joining, .circleIsOk = true});
        check_page(one.name + " with a notice", one.view, {.notice = repeated("The keyboard didn't open. ", 200)});
        check_page(one.name + " waiting", one.view, {.dots = 1});
    }
}

TEST(all_pages_with_long_texts) {
    const std::string words = repeated("Ğüzel Şarkı: İkinci Çöl ", 200), word = repeated("Wıçğ", 200);
    for (const std::string& name : {words, word})
        for (const Shot& one : shots()) {
            View view = one.view;
            const auto lengthen = [&](View& page) {
                page.title = name;
                for (Row& row : page.rows) row.text = name;
                for (Cell& cell : page.cells)
                    if (cell.loaded) cell.name = name;
                for (Tile& tile : page.tiles) tile.name = name;
            };
            lengthen(view);
            for (View& below : view.under) lengthen(below);
            check_page(one.name + " with long names", view, one.around);

            view = one.view;
            for (Row& row : view.rows)
                if (!row.detail.empty()) row.detail = name;
            view.detail = name;
            check_page(one.name + " with long details", view, one.around);
            for (Row& row : view.rows)
                if (!row.note.empty()) row.note = name;
            for (Cell& cell : view.cells) cell.console = cell.state = cell.size = cell.time = name;
            for (Tile& tile : view.tiles) tile.detail = name;
            view.message = view.bar = name;
            check_page(one.name + " with everything long", view, one.around);
        }
}

// The rows that App gives are all drawn, and so is a message, whatever its length.
TEST(no_row_is_left_out) {
    for (const Shot& one : shots())
        for (const bool longMessage : {false, true}) {
            View view = one.view;
            if (view.kind == Kind::Card || view.kind == Kind::Game || !view.qr.empty()) continue;  // a game's page scrolls, see below
            if (longMessage && !view.message.empty()) view.message = "Message " + repeated("which goes on and on ", 300);
            for (size_t i = 0; i < view.rows.size(); ++i) view.rows[i].text = "Row" + std::to_string(i) + " " + view.rows[i].text;
            for (size_t i = 0; i < view.cells.size() && view.kind == Kind::Library; ++i) view.cells[i].name = "Cell" + std::to_string(i);
            const std::vector<Piece> pieces = laid_out(view, one.around);
            for (size_t i = 0; i < view.rows.size(); ++i) {
                if (!shows(pieces, "Row" + std::to_string(i))) std::printf("  %s: row %d is missing\n", one.name.c_str(), static_cast<int>(i));
                CHECK(shows(pieces, "Row" + std::to_string(i)));
            }
            for (size_t i = 0; i < view.cells.size() && view.kind == Kind::Library; ++i)
                CHECK(!view.cells[i].loaded || shows(pieces, "Cell" + std::to_string(i)));
            CHECK(view.message.empty() || shows(pieces, view.message.substr(0, 7)));
        }
}

// At the right of a row that opens a page, after its value: on the first page of "Lists and covers" and on "Sort and filter".
TEST(arrows) {
    const auto arrows_of = [](const std::vector<Piece>& pieces) {
        std::vector<Piece> arrows;
        for (const Piece& piece : pieces)
            if (piece.kind == PieceKind::Text && piece.text == "\u203a") arrows.push_back(piece);
        return arrows;
    };
    CHECK(fonts().holds(0x203A));
    int pages = 0;
    for (const Shot& one : shots()) {
        const bool first = one.view.title == "Lists and covers";
        pages += first;
        const auto opens = static_cast<size_t>(std::ranges::count(one.view.rows, true, &Row::opens));
        CHECK(arrows_of(laid_out(one.view, one.around)).size() == opens && (opens == 2 || !first));
        CHECK(opens == 0 || first || one.view.title == "Sort and filter");
        if (!first) continue;
        for (const std::string& longer : {std::string(), std::string("Stopped, 123,456 covers left"), repeated("A long value ", 200)}) {
            View view = one.view;
            for (Row& row : view.rows)
                if (!longer.empty() && row.opens) row.detail = longer;
            check_page(one.name + " with arrows", view, one.around);
            const std::vector<Piece> pieces = laid_out(view, one.around), arrows = arrows_of(pieces);
            CHECK(arrows.size() == 2);
            for (size_t i = 0; i < arrows.size(); ++i) {
                const Rect at = arrows[i].box;
                CHECK(arrows[i].color == layout::quiet && at.right() == arrows[0].box.right());
                // The value ends before it, and is only cut when it is far too long.
                const std::string& detail = view.rows[i].detail;
                if (detail.empty()) continue;
                const auto value = std::ranges::find_if(pieces, [&](const Piece& piece) {
                    return piece.kind == PieceKind::Text && piece.box.y >= at.y && piece.box.bottom() <= at.bottom() && piece.text.starts_with(detail.substr(0, 4));
                });
                CHECK(value != pieces.end() && value->box.right() < at.x && (longer.size() > 100 || value->text == detail));
            }
        }
    }
    CHECK(pages >= 9);
}

// What one of the pages can have at most, see the notes of the core.
TEST(full_lists) {
    const auto with_rows = [](Kind kind, int count, const Row& row, const std::string& message) {
        View view;
        view.kind = kind;
        view.title = "Page";
        view.rows.assign(static_cast<size_t>(count), row);
        for (int i = 0; i < count; ++i) view.rows[static_cast<size_t>(i)].text = "Row" + std::to_string(i);
        view.total = 40;
        view.message = message;
        if (kind == Kind::Game) view.cells.push_back({.name = "Game", .size = "1 GB", .time = "about 1 h"});
        return view;
    };
    const Row download = {.text = "", .detail = "374 of 831 MB", .note = "45%, 14 min left", .percent = 45};
    const Row room = {.text = "", .detail = "1.5 GB", .before = "Can't be downloaded again yet", .tick = rb::Tick::On, .tone = rb::Tone::Warning};
    const Row fact = {.text = "", .kind = RowKind::Fact}, heading = {.text = "", .kind = RowKind::Heading};
    const std::string oneLine = "Battery is low. Connect the charger. Changes aren't saved yet.", twoLines = repeated("Long message ", 130);
    for (const std::string& message : {std::string(), oneLine, twoLines, repeated("Longer message ", 400)})
        for (const View& view :
             {with_rows(Kind::Downloads, 5, download, message), with_rows(Kind::Room, message.empty() ? 6 : 5, room, message),
              with_rows(Kind::Game, 7, {.text = "", .detail = "200 KB"}, message), with_rows(Kind::Game, 7, fact, message),
              with_rows(Kind::Rows, 7, {.text = "", .detail = "200 KB"}, message), with_rows(Kind::Rows, 7, heading, message)})
            for (int cursor = 0; cursor < static_cast<int>(view.rows.size()); ++cursor) {
                View one = view;
                one.cursor = cursor;
                check_page("a full list", one, {});
                for (size_t i = 0; i < one.rows.size(); ++i)
                    CHECK(shows(laid_out(one), "Row" + std::to_string(i)) || (view.kind == Kind::Game && static_cast<int>(i) != cursor));
            }
}

TEST(the_letters_that_turkish_needs) {
    for (const char32_t letter : U"ĞÜŞİÖÇğüşıöç") CHECK(letter == 0 || fonts().holds(letter));
    CHECK(!fonts().holds(0x3042));
    CHECK(fonts().width(Style::Bold, turkish) > 80);
    CHECK(fonts().width(Style::Bold, "") == 0 && fonts().width(Style::Bold, "\xff\xfe") > 0);  // no text at all
}

TEST(long_names_are_shortened) {
    const std::string name = repeated("Şehir ", 200);
    const std::string shortened = layout::fit(fonts(), Style::Bold, 200, name);
    CHECK(shortened.ends_with("\u2026") && fonts().width(Style::Bold, shortened) <= 200 && fonts().width(Style::Bold, shortened) > 170);
    CHECK(layout::fit(fonts(), Style::Bold, 200, "Short") == "Short" && layout::fit(fonts(), Style::Bold, 0, "Short").empty());
    for (int width = 0; width < 60; ++width) CHECK(fonts().width(Style::Bold, layout::fit(fonts(), Style::Bold, width, name)) <= width);
}

// Right behind the name, however long that is, and only on a favourite.
TEST(the_mark_of_a_favourite) {
    const auto beside = [](const View& view, const std::string& name) {
        const std::vector<Piece> pieces = laid_out(view);
        const Piece* const text = text_of(pieces, name);
        CHECK(text);
        const auto star = std::ranges::find_if(pieces, [&](const Piece& piece) {
            return piece.kind == PieceKind::Mark && piece.symbol == Symbol::Star && piece.box.x == text->box.right() + 5 && piece.box.y > text->box.y &&
                   piece.box.bottom() < text->box.bottom();
        });
        return star != pieces.end();
    };
    for (const char* page : {"favourite-library-list", "favourites-list", "favourite-game-long", "favourite-game"}) {
        View view = shot(page).view;
        const bool game = view.kind == Kind::Game;
        for (Cell& cell : view.cells) cell.favourite = !game && &cell == &view.cells[1];
        for (const std::string& name : {std::string("Short"), repeated("Long ", 300)}) {
            (game ? view.title : view.cells[1].name) = name;
            const std::string start = name.substr(0, 5);
            if (game) CHECK(!beside(view, start));
            if (game) view.cells[0].favourite = true;
            CHECK(beside(view, start));
            check_page(page, view, {});
            if (game) view.cells[0].favourite = false;
        }
    }
}

TEST(texts_are_wrapped_between_words) {
    const Strings lines = layout::wrap(fonts(), Style::Small, 100, 3, "One two three four five six seven eight nine ten eleven twelve");
    CHECK(lines.size() == 3 && lines[2].ends_with("\u2026"));
    for (const std::string& line : lines) CHECK(fonts().width(Style::Small, line) <= 100 && !line.starts_with(' ') && !line.ends_with(' '));
    CHECK((layout::wrap(fonts(), Style::Small, 100, 3, "One\ntwo") == Strings{"One", "two"}));
    CHECK((layout::wrap(fonts(), Style::Small, 100, 1, "One\ntwo") == Strings{"One \u2026"}));
    CHECK(layout::wrap(fonts(), Style::Small, 3, 2, "abc").size() == 2);
    CHECK((layout::wrap(fonts(), Style::Small, 100, 9, "One\n\n two\n") == Strings{"One", "", " two"}));
    // Each paragraph is wrapped as if it were alone.
    const std::string first = "One two three four five six seven eight    ", second = "nine ten eleven twelve thirteen fourteen", third = "fifteen";
    Strings each;
    for (const std::string& part : {first, second, third})
        for (const std::string& line : layout::wrap(fonts(), Style::Small, 100, 50, part)) each.push_back(line);
    CHECK(each.size() > 5 && layout::wrap(fonts(), Style::Small, 100, 50, first + "\n" + second + "\n" + third) == each);
}
// A long description can have thousands of them.
TEST(letters_that_the_font_lacks_take_no_memory) {
    Fonts own;
    CHECK(own.start(file_text("shared/fonts/IBMPlexSans-Regular.ttf"), file_text("shared/fonts/IBMPlexSans-SemiBold.ttf")));
    const size_t before = own.bytes();
    const int box = own.width(Style::Body, "\u4e00");
    std::string text;
    for (uint32_t letter = 0x4e00; letter < 0x5e00; ++letter)
        for (const uint32_t part : {0xe0 | letter >> 12, 0x80 | (letter >> 6 & 63), 0x80 | (letter & 63)}) text += static_cast<char>(part);
    CHECK(box > 0 && std::abs(own.width(Style::Body, text) - box * 4096) <= 4096 && !own.holds(0x4e00) && own.holds(0x203a));
    CHECK(own.bytes() < before + 1000);
}

// The hints that the approved pictures have.
TEST(hints_of_the_pages) {
    const auto hints = [](const std::string& name) { return hints_of(laid_out(shot(name).view, shot(name).around)); };
    CHECK((hints("home") == Strings{"Open", "Search all", "Menu", "Downloads"}));
    CHECK((hints("continue") == Strings{"Play", "Search all", "Menu", "Downloads"}) && hints("continue-looking") == Strings{"Back"});
    CHECK((hints("library-nothing-selected") == Strings{"Open", "Select", "Search", "Letter", "Back", "List"}));
    CHECK((hints("library-cover") == Strings{"Open", "Select", "Download", "Search"}));
    CHECK((hints("game-psp") == Strings{"Download", "Back", "Favourite", "Downloads"}) && (hints("pairing") == Strings{"Another server"}));
    CHECK((hints("room") == Strings{"Choose", "Continue", "Page", "Back"}));
    CHECK((hints("room-empty") == Strings{"Choose", "Download only what fits", "Page"}));
    CHECK((hints("settings") == Strings{"Change", "Menu", "Home", "Downloads"}));
    // START turns the screen off on Downloads, which App doesn't know.
    CHECK((hints("downloads-running") == Strings{"Options", "Pause", "Screen off", "Clear finished"}));
    CHECK((hints("downloads-battery-low") == Strings{"Options", "Pause", "Screen off"}));
    CHECK((hints("downloads-finished") == Strings{"Game page", "Options", "Clear finished", "Menu"}));
    CHECK((hints("downloads-waiting") == Strings{"Options", "Pause", "To the top", "Screen off"}));
    CHECK((hints("queue-game-downloading") == Strings{"Open Downloads", "Back", "Favourite"}));
    CHECK((hints("queue-game-ready") == Strings{"Download again", "Back", "Favourite"}));
    CHECK(hints("downloads-none").back() == "Screen off");
}

// From the first on, and none of them cut.
TEST(hints_are_whole_and_in_their_order) {
    for (const Shot& one : shots())
        for (const std::string& bar : {std::string(), std::string("2 games, 1.2 GB"), repeated("A long line ", 200)}) {
            View view = one.view;
            view.bar = bar;
            const Strings shown = hints_of(laid_out(view, {.notice = bar}));
            Strings all;
            for (const auto& [key, label] : view.keys)
                if (key != Key::Sort) all.push_back(label);
            size_t at = 0;
            for (const std::string& hint : shown) {
                if (hint == "Screen off" || hint.starts_with("hold: ")) continue;
                if (view.kind == Kind::Game && at < all.size() && all[at] == "Page" && hint != "Page") ++at;  // only when it scrolls
                CHECK(at < all.size() && hint == all[at]);
                ++at;
            }
            CHECK(!shown.empty() || (view.keys.empty() && view.kind != Kind::Downloads));
        }
}

TEST(the_order_has_its_hint) {
    for (const char* library : {"library-nothing-selected", "library-cover", "filtered-cover"})
        CHECK(shows(laid_out(shot(library).view), "hold: Filter"));
    CHECK(!shows(laid_out(shot("game-psp").view), "hold: Filter"));
    // Over all consoles there is only the order.
    View all = shot("library-cover").view;
    for (auto& [key, label] : all.keys)
        if (key == Key::Sort) label = "Sort";
    CHECK(shows(laid_out(all), "hold: Sort"));
}

// What is on is shortened, not how many games there are.
TEST(the_top_of_a_filtered_list) {
    CHECK(shows(laid_out(shot("filtered-list").view), "Puzzle, Europe"));
    View view = shot("filtered-much").view;
    CHECK(view.detail.starts_with("Not on this PSP, Fits, Hack and slash/Beat 'em up, 1-4 players, Europe: "));
    view.detail = "Not on this PSP, Fits, " + repeated("Long genre ", 200) + ": 1234 games";
    for (const std::string& title : {std::string("PSP"), std::string("Search: A very long name of a game")}) {
        view.title = title;
        const std::vector<Piece> pieces = laid_out(view);
        const Piece* const count = text_of(pieces, ": 1234 games");
        const Piece* const what = text_of(pieces, "Not on this PSP, Fits, ");
        CHECK(count && what && count->text == ": 1234 games" && what->text.ends_with("\u2026") && what->box.right() == count->box.x);
        CHECK(text_of(pieces, title.substr(0, 3)));
        check_page("the longest", view, {});
    }
}

TEST(what_the_shell_adds) {
    const View& home = shot("home").view;
    CHECK(shows(laid_out(home), "Wi-Fi") && shows(laid_out(home, {.wifi = Wifi::Off}), "No Wi-Fi") && shows(laid_out(home, {.wifi = Wifi::Joining}), "Joining"));
    CHECK(shows(laid_out(shot("address").view), "Wi-Fi") && shows(laid_out(shot("pairing").view), "Wi-Fi"));
    const std::vector<Piece> settings = laid_out(shot("settings").view);
    CHECK(text_of(settings, "Wi-Fi")->box.y > layout::headerHeight);  // only the row
    const View& downloads = shot("downloads-running").view;
    CHECK(shows(laid_out(downloads, {.battery = 14}), "Battery 14%") && shows(laid_out(downloads, {.battery = 14, .charger = true}), "Charging"));
    CHECK(shows(laid_out(downloads, {.battery = 100, .charger = true}), "Charged") && !shows(laid_out(downloads), "Battery"));
    CHECK(shows(laid_out(home, {.notice = "The keyboard didn't open."}), "The keyboard didn't open."));
}

// The first hint of a page stays when there is room for it, and it is never cut.
TEST(the_notice_about_the_drive_is_whole_on_all_pages) {
    const std::string before = rb::data_folder();
    for (const char* drive : {"ms0:", "ef0:"}) {
        rb::set_data_folder(std::string(drive) + "/PSP/GAME/ROMMBRIDGE/data");
        for (const Shot& one : shots()) {
            const bool whole = shows(laid_out(one.view, {.notice = drive_notice()}), drive_notice());
            if (!whole) std::printf("  %s: %s\n", one.name.c_str(), drive_notice().c_str());
            CHECK(whole);
            const Strings hints = hints_of(laid_out(one.view, {.notice = drive_notice()})), without = hints_of(laid_out(one.view));
            CHECK(hints.empty() || hints[0] == without.at(0));
            CHECK(!hints.empty() || label(one.view, Key::Ok) == "Delete from this PSP" || one.view.keys.empty());
        }
    }
    rb::set_data_folder(before);
}

// The PSP draws its keyboard and its Wi-Fi window over our picture, and lets it through between the keys.
TEST(nothing_shows_through_a_window_of_the_psp) {
    for (const Shot& one : shots()) {
        const std::vector<Piece> pieces = laid_out(one.view, {.battery = 14, .notice = "A notice", .covered = true});
        CHECK(pieces.size() == 1 && pieces[0].kind == PieceKind::Fill && pieces[0].color == layout::ground);
        CHECK((pieces[0].box == Rect{0, 0, screenWidth, screenHeight}));
    }
}

TEST(colours_say_what_is_good_and_what_is_not) {
    const auto color = [](const std::string& page, const std::string& start) {
        const std::vector<Piece> pieces = laid_out(shot(page).view, shot(page).around);
        const Piece* piece = text_of(pieces, start);
        if (!piece) std::printf("  %s: no \"%s\"\n", page.c_str(), start.c_str());
        return piece ? piece->color : 0;
    };
    CHECK(color("downloads-attention", "Needs attention") == layout::warning && color("downloads-finished", "Ready") == layout::accent);
    CHECK(color("downloads-battery-low", "Battery is low") == layout::warning && color("downloads-no-network", "Waiting for the network") == layout::warning);
    CHECK(color("room", "Also on RomM") == layout::accent && color("room", "Not on RomM") == layout::warning);
    CHECK(color("game-retro", "SNES games") == layout::warning && color("game-here", "On this PSP") == layout::accent);
    CHECK(color("question", "Not on RomM") == layout::warning && color("library-list", "On this PSP") == layout::accent);
}

// Whatever deletes something is never the one that shines.
TEST(only_a_download_is_the_main_button) {
    const auto behind = [](const std::string& page, const std::string& start) {
        const std::vector<Piece> pieces = laid_out(shot(page).view);
        const Piece* text = text_of(pieces, start);
        Pixel color = 0;
        for (const Piece& piece : pieces)
            if (text && piece.kind == PieceKind::Round && inside(text->box, piece.box)) color = piece.color;
        return color;
    };
    CHECK(behind("game-psp", "Download") == layout::accent && behind("ready", "Download 21") == layout::accent);
    CHECK(behind("game-here", "Download again") == layout::raised && behind("question", "Delete and") == layout::raised);
    CHECK(behind("play", "Play") == layout::accent && behind("play", "Get again") == layout::raised && behind("play", "Delete") == layout::raised);
    CHECK(behind("play-zip", "Play") == layout::accent && behind("play-zip", "Download") == layout::raised);
    CHECK(behind("queue-game-downloading", "In your downloads") == layout::raised);
    CHECK(behind("disconnect", "Disconnect") != layout::accent && behind("first-folders", "Use these") == layout::accent);
}

namespace {

bool is_button(const Row& row) { return row.kind == RowKind::Button || row.kind == RowKind::Tile; }
// The boxes of a game's buttons, without the frame of the chosen one.
std::vector<Rect> buttons_of(const std::vector<Piece>& pieces) {
    std::vector<Rect> boxes;
    for (size_t i = 0; i + 1 < pieces.size(); ++i)
        if (pieces[i].kind == PieceKind::Round && pieces[i + 1].kind == PieceKind::Mark && pieces[i].box.y < layout::barTop) boxes.push_back(pieces[i].box);
    return boxes;
}

}  // namespace

// The large one is as wide as the page, and the tiles below it are all the same size.
TEST(the_buttons_of_a_game) {
    int pages = 0, crowded = 0;
    for (const Shot& one : shots()) {
        if (one.view.kind != Kind::Game || one.view.cursor > 2) continue;
        ++pages;
        const std::vector<Rect> boxes = buttons_of(laid_out(one.view, one.around));
        CHECK(static_cast<int>(boxes.size()) == std::ranges::count_if(one.view.rows, is_button));
        if (boxes.empty()) continue;
        const bool large = one.view.rows[0].kind == RowKind::Button;
        CHECK(!large || (boxes[0].x == 154 && boxes[0].right() == 466 && boxes[0].y == 46));
        for (size_t i = large; i < boxes.size(); ++i) {
            CHECK(boxes[i].w == 98 && boxes[i].h >= 40 && boxes[i].y == boxes[large].y && boxes[i].h == boxes[large].h);
            CHECK(i == large ? boxes[i].x == 154 : boxes[i].x == boxes[i - 1].right() + 9);
        }
        crowded += boxes[0].h < 44;
    }
    std::printf("  %d pages, %d with lower buttons\n", pages, crowded);
    CHECK(pages > 25 && crowded < pages / 3);
    // Room for one more.
    View view = shot("play").view;
    Row more = view.rows[1];
    more.text = "About";
    view.rows.insert(view.rows.begin() + 3, more);
    check_page("three tiles", view, {});
    CHECK(buttons_of(laid_out(view)).size() == 4 && buttons_of(laid_out(view)).back().right() == 466);
}

// Nothing of what a game's page says is cut off. Those that scroll are looked at below.
TEST(a_game_shows_all_its_words) {
    for (const Shot& one : shots()) {
        if (one.view.kind != Kind::Game || one.name.starts_with("game-files") || one.name.starts_with("game-many")) continue;
        const std::string shown = all_words(laid_out(one.view, one.around));
        std::string wanted = one.view.message;
        for (const Row& row : one.view.rows) wanted += " " + row.text + " " + row.detail + " " + row.note;
        for (size_t at = 0; at < wanted.size();) {
            const size_t end = std::min(wanted.find(' ', at), wanted.size());
            if (!has(shown, wanted.substr(at, end - at))) std::printf("  %s: \"%s\" is missing\n", one.name.c_str(), wanted.substr(at, end - at).c_str());
            CHECK(has(shown, wanted.substr(at, end - at)));
            at = end + 1;
        }
    }
}

namespace {

// All spaces are out, because a text can be broken anywhere.
std::string joined(std::string_view text) {
    std::string all;
    for (const char c : text)
        if (c != ' ') all += c;
    return all;
}
// What is wrong on a game's page with what is drawn of its rows. seen: gets those that are there, by their places in the whole list.
std::string wrong_rows(const View& view, std::vector<bool>& seen) {
    const std::vector<Piece> pieces = laid_out(view);
    std::string column, facts;  // the facts and the message stand at the left edge, the files a little further in
    bool ring = false, bar = false;
    for (const Piece& piece : pieces) {
        const bool inPage = piece.box.y >= layout::headerHeight && piece.box.bottom() <= layout::barTop;
        if (piece.kind == PieceKind::Text && inPage && piece.box.x >= 154) (piece.box.x == 154 ? facts : column) += joined(piece.text);
        ring |= piece.kind == PieceKind::Round && inPage && piece.box.h > 20 && (piece.color == layout::text || piece.color == layout::accent) &&
                (piece.box.x == 150 || piece.box.x == 152 || (piece.box.x > 200 && piece.box.w == 106));
        bar |= piece.box.x == 475;
    }
    if (!has(facts, joined(view.message))) return "no message: " + facts;
    size_t first = view.rows.size(), last = 0, count = 0;
    for (size_t i = 0; i < view.rows.size(); ++i) {
        const Row& row = view.rows[i];
        // The words of a button are in other texts too.
        const bool there = is_button(row) ? std::ranges::any_of(pieces, [&](const Piece& piece) {
            return piece.kind == PieceKind::Text && piece.text == row.text && piece.box.x > 154 && piece.box.bottom() < layout::barTop;
        }) : row.kind == RowKind::Fact ? has(facts, joined(row.text)) : has(column, joined(row.text)) && has(column, joined(row.note)) &&
             // A long reason beside a file's name is only whole when the cursor is there.
             has(column, joined(row.detail).substr(0, row.kind == RowKind::Plain && static_cast<int>(i) != view.cursor ? 9 : std::string::npos));
        if (!there) continue;
        first = std::min(first, i);
        last = i;
        ++count;
        seen.at(static_cast<size_t>(view.first) + i) = true;
    }
    if (count == 0 || last - first + 1 != count) return "rows are missing between others";
    if (view.cursor < 0 && std::ranges::any_of(view.rows, rb::takes_cursor)) return "no cursor";
    if (view.cursor >= 0 && (static_cast<size_t>(view.cursor) < first || static_cast<size_t>(view.cursor) > last)) return "the row with the cursor is missing";
    if (view.cursor >= 0 && !ring) return "no frame around the row with the cursor";
    const bool all = static_cast<int>(count) == view.total;
    if (bar == all) return all ? "a bar beside a whole page" : "no bar beside a part of the page";
    const Strings hints = hints_of(pieces);
    if (!view.keys.empty() && std::ranges::contains(hints, "Page") == all) return "the hint for L and R";
    return wrong_with(pieces);
}

}  // namespace

// The real app, page after page: down to the end, a wait, and up again. After each press the row with the cursor is there.
TEST(a_game_with_many_files_scrolls) {
    int views = 0;
    for (const char* console : {"PSP", "Super Nintendo"})
        for (const bool here : {false, true})
            for (const int files : {0, 1, 2, 3, 4, 7, 12, 40}) {
                Psp psp;
                psp.startsGames = true;
                const bool disc = std::string(console) == "PSP";
                psp.site.games.clear();
                psp.add("Alpha", 1000, disc ? "psp" : "snes", disc ? ".iso" : ".sfc");
                for (int i = 0; i < files; ++i) psp.site.games[0].files.push_back({900 + i, "Extra " + std::to_string(i) + ".bin", 40000});
                psp.serve();
                if (here) psp.put(disc ? "ms0:/ISO/Alpha.iso" : "ms0:/ROMs/snes/Alpha.sfc", disc ? an_iso("") : "game");
                psp.start();
                psp.open_library(console).press(Key::Ok);
                CHECK(psp.view().kind == Kind::Game && psp.view().total >= files + 3);
                std::vector<bool> seen(static_cast<size_t>(psp.view().total));
                const auto look = [&](const char* when) {
                    const std::string wrong = wrong_rows(psp.view(), seen);
                    if (!wrong.empty())
                        std::printf("  %s, here %d, %d files, %s, row %d: %s\n", console, here, files, when, psp.view().first + psp.view().cursor, wrong.c_str());
                    CHECK(wrong.empty());
                    ++views;
                };
                look("open");
                for (int i = 0; i < files + 3; ++i) {
                    psp.app->key(Key::Down);
                    look("down");
                }
                psp.pass(2);
                look("listed again");
                CHECK(std::ranges::count(seen, false) == 0);
                for (int i = 0; i < files + 3; ++i) {
                    psp.app->key(Key::Up);
                    look("up");
                }
                psp.app->key(Key::Next);
                look("page down");
                psp.pass(1);
                psp.app->key(Key::Previous);
                look("page up");
            }
    std::printf("  %d views\n", views);
}

// Each state of a page with each message, for each place of the cursor.
TEST(every_row_of_a_game_can_be_seen) {
    const Strings messages = {"", "Looking at the memory stick", "The server can't be reached. This is from the saved list.",
                              "It stays, because Silver Tram translated by me.iso has another name than RomM's file. It may be your own version.",
                              "Neither GBAdhoc nor RetroArch is on this memory stick. This game needs one of them in PSP/GAME.",
                              "WWWWW MMMMM WWWWW MMMMM WWWWW MMMMM WWWWW MMMMM"};
    int views = 0;
    for (const char* slug : {"psp", "snes", "gba", "psx"})
        for (const char* ending : {".iso", ".zip", ".pbp"})
            for (const std::string state : {"away", "here", "here plays", "here plays program", "away program", "zip plays", "other zip plays", "refused", "queued", "away about", "here plays about", "here about"})
                for (const int files : {0, 1, 2, 3, 6, 30})
                    for (const std::string& message : messages) {
                        rb::Game game{};
                        game.rom.platformSlug = slug;
                        game.rom.name = "Alpha";
                        for (int i = 0; i <= files; ++i) {
                            rb::RomFile file{};
                            file.id = i + 1;
                            file.name = i == 0 ? std::string("Alpha") + ending : "Extra " + std::to_string(i) + ".bin";
                            file.size = i == 0 ? 9 * MB : 1000 + static_cast<uint64_t>(i);
                            game.rom.files.push_back(file);
                        }
                        game.bytes = 9 * MB;
                        game.downloadable = state != "refused";
                        game.onThisPs3 = state.starts_with("here");
                        game.herePath = "ms0:/ISO/CAT_PSP/Alpha.iso";
                        game.hereBytes = game.onThisPs3 ? 8 * MB : 0;
                        game.hereAsZip = has(state, "zip");
                        game.zipDiffers = has(state, "other");
                        const rb::Item item{.id = "1", .rom = game.rom, .place = {}, .state = rb::State::NeedsAttention,
                                            .reason = "another game on this PSP has a file with the name of one of this disc's tracks", .done = 4 * MB,
                                            .total = 9 * MB, .origin = ""};
                        rb::Page page{"", "", {}};
                        std::vector<rb::GameRow> kinds;
                        rb::game_page(game, rb::place(game.rom, {}), state == "queued" ? &item : nullptr, {}, MB, true, has(state, "plays"), false, has(state, "program") ? "RetroArch: genesis_plus_gx_expanded" : "", has(state, "about"),
                                      page.rows, kinds);
                        rb::Cell cell{};
                        cell.onThisPs3 = game.onThisPs3;
                        std::vector<bool> seen(page.rows.size());
                        for (size_t at = 0; at < page.rows.size(); ++at) {
                            const bool takes = takes_cursor(page.rows[at]);
                            if (!takes && (at > 0 || std::ranges::any_of(page.rows, rb::takes_cursor))) continue;
                            View view;
                            view.kind = Kind::Game;
                            view.title = "Alpha";
                            view.message = message;
                            view.cells = {cell};
                            view.rows = page.rows;
                            view.total = static_cast<int>(page.rows.size());
                            view.cursor = takes ? static_cast<int>(at) : -1;
                            view.keys = {{Key::Next, "Page"}};
                            const std::string wrong = wrong_rows(view, seen);
                            if (!wrong.empty())
                                std::printf("  %s %s %s, %d files, \"%s\", row %zu: %s\n", slug, ending, state.c_str(), files, message.c_str(), at, wrong.c_str());
                            CHECK(wrong.empty());
                            ++views;
                            // App gives only the rows around the cursor.
                            if (at <= rb::rowsAround) continue;
                            const std::vector<Piece> whole = laid_out(view);
                            view.first = static_cast<int>(at - rb::rowsAround);
                            view.rows.erase(view.rows.begin(), view.rows.begin() + view.first);
                            view.cursor = static_cast<int>(rb::rowsAround);
                            CHECK(laid_out(view) == whole);
                        }
                        CHECK(std::ranges::count(seen, false) == 0);
                    }
    std::printf("  %d views\n", views);
}

// A message comes and goes while a button is pressed.
TEST(the_buttons_of_a_game_stay_where_they_are) {
    for (const char* page : {"play", "game-psp", "game-here", "queue-game-downloading", "delete-button"}) {
        View view = shot(page).view;
        const std::vector<Rect> before = buttons_of(laid_out(view));
        view.message = "Looking at the memory stick";
        const std::vector<Piece> pieces = laid_out(view);
        CHECK(!before.empty() && buttons_of(pieces) == before && text_of(pieces, view.message)->box.y >= before.back().bottom());
    }
}

TEST(the_core_says_what_a_question_is) {
    for (const Shot& one : shots())
        CHECK(one.view.asks == (one.name.starts_with("question") || one.name == "disconnect" || one.name == "http-question"));
}

// Beside each other, and the one that deletes always at the right.
TEST(answers_of_a_question) {
    for (const char* page : {"question", "question-more", "question-long-delete", "disconnect", "http-question"}) {
        const View& view = shot(page).view;
        const std::vector<Piece> pieces = laid_out(view);
        const std::string no = view.rows[view.rows.size() - 2].text, yes = view.rows.back().text;
        const auto last = [&](const std::string& what) {
            Rect box;
            for (const Piece& piece : pieces)
                if (piece.text == what && piece.box.y > 60) box = piece.box;
            return box;
        };
        CHECK(!last(no).empty() && last(no).y == last(yes).y && last(no).right() < 240 && last(yes).x > 240);
    }
    // The list can end after "Go back", or begin after it.
    View view = shot("question-long-delete").view;
    const size_t count = view.rows.size();
    view.rows.erase(view.rows.end() - 2);
    ++view.first;
    view.cursor = static_cast<int>(count) - 2;
    CHECK(text_of(laid_out(view), "Delete and")->box.x > 240);
    view = shot("question-long-delete").view;
    view.rows.pop_back();
    CHECK(text_of(laid_out(view), "Go back")->box.right() < 240);
}

// All of what would be gone can be read.
TEST(a_question_shows_all_its_words) {
    for (const char* page : {"question", "question-more", "disconnect", "http-question"}) {
        const View& view = shot(page).view;
        const std::string shown = all_words(laid_out(view));
        for (const std::string& text : {view.message, view.rows[0].text})
            for (size_t at = 0; at < text.size();) {
                const size_t end = std::min(text.find(' ', at), text.size());
                if (!has(shown, text.substr(at, end - at))) std::printf("  %s: \"%s\" is missing\n", page, text.substr(at, end - at).c_str());
                CHECK(has(shown, text.substr(at, end - at)));
                at = end + 1;
            }
    }
}

// ---- Drawing

namespace {

struct Screen {
    std::vector<Pixel> pixels = std::vector<Pixel>(screenLine * screenHeight, 0x12345678);
    const Shot* shot = nullptr;
    Decoder decoder{[this](const std::string& name) { return file(name); }};
    Shell shell{pixels.data(), decoder, [this](const std::string& name) { return file(name); }};

    Screen() {
        CHECK(shell.start(file_text("shared/fonts/IBMPlexSans-Regular.ttf"), file_text("shared/fonts/IBMPlexSans-SemiBold.ttf")));
        shell.set_logo(file_text("ps3/assets/logo.png"));
    }
    std::string file(const std::string& name) const {
        const auto found = shot->files.find(name);
        return found == shot->files.end() ? "" : found->second;
    }
    // Until all pictures are there.
    void show(const Shot& now, int64_t& clock) {
        shot = &now;
        shell.draw(now.view, now.around, clock);
        do shell.draw(now.view, now.around, clock);
        while (decoder.work());
        shell.draw(now.view, now.around, clock);
    }
};

}  // namespace

TEST(the_page_is_whole_again_after_a_window_of_the_psp) {
    Screen screen;
    int64_t clock = 0;
    for (const Shot& one : shots()) {
        clock += 1200 - clock % 1200;  // the same dots
        screen.show(one, clock);
        const std::vector<Pixel> before = screen.pixels;
        Around covered = one.around;
        covered.covered = true;
        CHECK(screen.shell.draw(one.view, covered, clock));
        const auto shown = [&](int x, int y) { return screen.pixels[static_cast<size_t>(y * screenLine + x)]; };
        bool plain = true;
        for (int y = 0; y < screenHeight; ++y)
            for (int x = 0; x < screenWidth; ++x) plain &= shown(x, y) == layout::ground;
        CHECK(plain);
        clock += 1200 - clock % 1200;
        screen.show(one, clock);
        CHECK(screen.pixels == before);
    }
}

// Drawing only what has changed gives the same picture as drawing all of it.
TEST(a_changed_part_looks_like_the_whole) {
    Screen screen;
    int64_t clock = 0;
    size_t largest = 0;
    for (const int step : {1, 5, 11})
        for (size_t i = 0; i < shots().size(); ++i) {
            const Shot& now = shots()[i * static_cast<size_t>(step) % shots().size()];
            clock += 1200 - clock % 1200;  // the same dots
            screen.show(now, clock);
            clock += 1200 - clock % 1200;
            screen.shell.draw(now.view, now.around, clock);
            const std::vector<Pixel> parts = screen.pixels;
            CHECK(!screen.shell.draw(now.view, now.around, clock));  // nothing new
            screen.shell.forget();
            CHECK(screen.shell.draw(now.view, now.around, clock) && screen.shell.drawn() == Rect(0, 0, screenWidth, screenHeight));
            if (screen.pixels != parts) std::printf("  %s differs\n", now.name.c_str());
            CHECK(screen.pixels == parts);
            // The end of each line belongs to nobody.
            for (int y = 0; y < screenHeight; ++y) CHECK(screen.pixels[static_cast<size_t>(y * screenLine + screenWidth)] == 0x12345678);
            largest = std::max(largest, screen.shell.bytes());
        }
    std::printf("  the shell's caches take up to %d KB\n", static_cast<int>(largest / 1024));
    CHECK(largest < 1 << 20);
}

TEST(moving_the_cursor_draws_two_rows) {
    Screen screen;
    int64_t clock = 0;
    Shot now = shot("settings");
    now.view.cursor = 2;
    screen.show(now, clock);
    now.view.cursor = 3;
    CHECK(screen.shell.draw(now.view, now.around, clock) && screen.shell.drawn().h < 65 && screen.shell.drawn().w < screenWidth);
}

TEST(pictures_come_in_when_they_are_there) {
    Screen screen;
    Shot now = shot("game-psp");
    screen.shot = &now;
    const auto picture = [&] { return screen.pixels[100 * screenLine + 60]; };
    now.view.cells.at(0).coverReady = false;
    CHECK(screen.shell.draw(now.view, now.around, 0));
    const Pixel before = picture();
    now.view.cells.at(0).coverReady = true;
    CHECK(screen.shell.draw(now.view, now.around, 20) && picture() != before);  // without a wait for another thread
    CHECK(screen.shell.drawn().right() < 145 && !screen.decoder.work());
}

// Wherever the memory runs out, the next picture has everything again.
TEST(short_memory_while_drawing) {
    const Shot &from = shot("settings"), &to = shot("search-list");
    Screen good;
    good.shell.draw(to.view, to.around, 0);
    int failures = 0;
    for (int works = 0; works < 2000; ++works) {
        Screen screen;
        screen.shell.draw(from.view, from.around, 0);
        {
            const ShortMemory shortMemory(works);
            try {
                screen.shell.draw(to.view, to.around, 0);
            } catch (const std::bad_alloc&) {
                ++failures;
            }
        }
        if (!ShortMemory::failed()) break;
        screen.shell.draw(to.view, to.around, 0);
        CHECK(screen.pixels == good.pixels);
    }
    CHECK(failures > 3);
}

// Outside the area the same pieces have to lie on each other in the same order.
TEST(the_area_that_has_changed) {
    std::vector<Piece> before = laid_out(shot("settings").view);
    CHECK(changed_area(before, before).empty() && !changed_area(before, laid_out(shot("home").view)).empty());
    const Piece a = {.box = {10, 10, 50, 50}, .color = layout::accent}, b = {.box = {40, 40, 50, 50}, .color = layout::warning};
    const Piece old = {.box = {300, 200, 5, 5}, .color = layout::line}, fresh = {.box = {300, 200, 5, 5}, .color = layout::text};
    const auto holds_both = [&](const std::vector<Piece>& from, const std::vector<Piece>& to) { return inside(both(a.box, b.box), changed_area(from, to)); };
    CHECK(holds_both({a, b}, {b, a}) && holds_both({a, b, old}, {b, a, fresh}) && holds_both({old, a, b}, {fresh, b, a}) && holds_both({a, old, b}, {b, fresh, a}));
    CHECK(inside(changed_area({a, b, old}, {a, b, fresh}), grown(old.box, 1)));  // and no more than that
}

// Thousands of letters, more than the cache holds, in names of games from all over the world.
TEST(letters_after_the_cache_began_again) {
    Fonts used, fresh;
    for (Fonts* one : {&used, &fresh})
        CHECK(one->start(file_text("shared/fonts/IBMPlexSans-Regular.ttf"), file_text("shared/fonts/IBMPlexSans-SemiBold.ttf")));
    std::vector<Pixel> pixels(screenLine * screenHeight), other = pixels;
    const Rect all = {0, 0, screenWidth, screenHeight}, box = {10, 10, 200, 40};
    const auto draw = [&](const Fonts& with, std::vector<Pixel>& to, Style style, std::string_view text) {
        Canvas canvas(to.data());
        canvas.fill(all, layout::ground);
        with.draw(canvas, box, style, layout::text, text, all);
    };
    const auto letter = [](int number) {
        return std::string{static_cast<char>(0xE0 | number >> 12), static_cast<char>(0x80 | (number >> 6 & 63)), static_cast<char>(0x80 | (number & 63))};
    };
    size_t largest = 0;
    int number = 0x800;
    for (const Style style : {Style::Small, Style::Bold, Style::Cover, Style::Code, Style::Body})
        for (int i = 0; i < 4000; ++i) {
            draw(used, pixels, style, letter(number + i));
            largest = std::max(largest, used.bytes());
            if (i % 400 != 0) continue;
            // U+0394, U+03A9 and U+0416 are in the font, and not among the usual ones.
            for (const std::string_view text : {"\u0394\u03A9\u0416", "Copper \u011E\u015F"}) {
                draw(used, pixels, style, text);
                draw(fresh, other, style, text);
                CHECK(pixels == other);
            }
        }
    CHECK(largest < 1 << 20);
}

TEST(a_code_that_can_be_scanned) {
    Screen screen;
    int64_t clock = 0;
    screen.show(shot("pairing"), clock);
    const auto at = [&](int x, int y) { return screen.pixels[static_cast<size_t>(y * screenLine + x)]; };
    CHECK(at(14, 42) == solid(0xFFFFFF) && at(205, 233) == solid(0xFFFFFF));
    int dark = 0;
    for (int y = 42; y < 234; ++y)
        for (int x = 14; x < 206; ++x) dark += at(x, y) == solid(0);
    CHECK(dark > 4000 && dark < 20000);
    Shot tooLong = shot("pairing");
    tooLong.view.qr = std::string(5000, 'x');
    screen.show(tooLong, clock);  // the address and the code stay
    CHECK(screen.shell.draw(shot("pairing").view, {}, clock));
}

TEST_MAIN

// Every page of the real App, and the same pages with long texts: nothing overlaps, nothing is outside, and all is there.
#include "layout.hpp"

#include "pages.hpp"
#include "shell.hpp"
#include "../short_memory.hpp"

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
    if (!pictures) return layout::pieces(view, around, fonts(), {});
    return layout::pieces(view, around, fonts(), {[](const std::string&) { return &cover; }, [](const std::string&) { return &icon; }, true});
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
            if (view.kind == Kind::Card || !view.qr.empty()) continue;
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
                for (size_t i = 0; i < one.rows.size(); ++i) CHECK(shows(laid_out(one), "Row" + std::to_string(i)));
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

TEST(texts_are_wrapped_between_words) {
    const Strings lines = layout::wrap(fonts(), Style::Small, 100, 3, "One two three four five six seven eight nine ten eleven twelve");
    CHECK(lines.size() == 3 && lines[2].ends_with("\u2026"));
    for (const std::string& line : lines) CHECK(fonts().width(Style::Small, line) <= 100 && !line.starts_with(' ') && !line.ends_with(' '));
    CHECK((layout::wrap(fonts(), Style::Small, 100, 3, "One\ntwo") == Strings{"One", "two"}));
    CHECK((layout::wrap(fonts(), Style::Small, 100, 1, "One\ntwo") == Strings{"One \u2026"}));
    CHECK(layout::wrap(fonts(), Style::Small, 3, 2, "abc").size() == 2);
}

// The hints that the approved pictures have.
TEST(hints_of_the_pages) {
    const auto hints = [](const std::string& name) { return hints_of(laid_out(shot(name).view, shot(name).around)); };
    CHECK((hints("home") == Strings{"Open", "Search all", "Menu", "Downloads"}));
    CHECK((hints("library-nothing-selected") == Strings{"Open", "Select", "Search", "Letter", "Back", "List"}));
    const Strings selected = hints("library-cover");
    CHECK(selected.size() >= 4 && selected[0] == "Open" && selected[1] == "Select" && selected[2] == "Download" && selected[3] == "Search");
    CHECK((hints("game-psp") == Strings{"Download", "Back", "Downloads"}) && (hints("pairing") == Strings{"Another server"}));
    CHECK((hints("room") == Strings{"Choose", "Continue", "Page", "Back"}) || (hints("room") == Strings{"Choose", "Download only what fits", "Page", "Back"}));
    CHECK((hints("settings") == Strings{"Change", "Menu", "Home", "Downloads"}));
    // START turns the screen off on Downloads, which App doesn't know.
    CHECK((hints("downloads-running") == Strings{"Options", "Pause", "Screen off"}) || hints("downloads-running")[2] == "Screen off");
    CHECK((hints("downloads-battery-low") == Strings{"Options", "Pause", "Screen off"}));
    const Strings finished = hints("downloads-finished");
    CHECK(finished.size() >= 3 && finished[0] == "Options" && finished[1] == "Clear finished" && finished[2] == "Menu");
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
                if (hint == "Screen off" || hint == "hold: Sort") continue;
                CHECK(at < all.size() && hint == all[at]);
                ++at;
            }
            CHECK(!shown.empty() || (view.keys.empty() && view.kind != Kind::Downloads));
        }
}

TEST(the_order_has_its_hint) {
    CHECK(shows(laid_out(shot("library-nothing-selected").view), "hold: Sort") && shows(laid_out(shot("library-cover").view), "hold: Sort"));
    CHECK(!shows(laid_out(shot("game-psp").view), "hold: Sort"));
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
    CHECK(behind("disconnect", "Disconnect") != layout::accent && behind("first-folders", "Use these") == layout::accent);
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
    Decoder decoder{[this](const Wanted& wanted) {
        const auto found = shot->files.find(wanted.name);
        return found == shot->files.end() ? "" : found->second;
    }};
    Shell shell{pixels.data(), decoder};

    Screen() {
        CHECK(shell.start(file_text("shared/fonts/IBMPlexSans-Regular.ttf"), file_text("shared/fonts/IBMPlexSans-SemiBold.ttf")));
        shell.set_logo(file_text("ps3/assets/logo.png"));
    }
    // Until all pictures are there.
    void show(const Shot& now, int64_t& clock) {
        shot = &now;
        shell.draw(now.view, now.around, clock);
        clock += coverPause;
        do shell.draw(now.view, now.around, clock);
        while (decoder.work());
        shell.draw(now.view, now.around, clock);
    }
};

}  // namespace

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

TEST(pictures_come_in_when_they_are_decoded) {
    Screen screen;
    const Shot& now = shot("game-psp");
    screen.shot = &now;
    const auto picture = [&] { return screen.pixels[100 * screenLine + 60]; };
    CHECK(screen.shell.draw(now.view, now.around, 0));
    CHECK(!screen.shell.draw(now.view, now.around, coverPause - 1) && !screen.decoder.work());  // the cursor may go on
    screen.shell.draw(now.view, now.around, coverPause);
    const Pixel before = picture();
    CHECK(screen.decoder.work() && !screen.decoder.work() && picture() == before);
    CHECK(screen.shell.draw(now.view, now.around, coverPause) && picture() != before);
    CHECK(screen.shell.drawn().right() < 145);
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

TEST(the_area_that_has_changed) {
    std::vector<Piece> before = laid_out(shot("settings").view), now = laid_out(shot("home").view);
    CHECK(changed_area(before, before).empty() && !changed_area(before, now).empty());
    std::swap(before[1], before[2]);
    CHECK(changed_area(laid_out(shot("settings").view), before) == Rect(0, 0, screenWidth, screenHeight));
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

// ---- Pictures

TEST(covers_are_as_large_as_they_are_drawn) {
    const Pictures cover = decode_cover(png(600, 900));
    CHECK(cover.large.width == 124 && cover.large.height == 186 && cover.small.width == 100 && cover.small.height == 150);
    CHECK(cover.large.pixels.front() == solid(0xFF0000) && cover.large.pixels.back() == solid(0x0000FF));
    CHECK(decode_cover(png(1000, 1500)).large.height == 186);
    CHECK(decode_cover(png(200, 100)).large.width == 124 && decode_cover(png(200, 100)).large.height == 62);
}

TEST(pictures_that_can_not_be_decoded) {
    CHECK(!decode_cover(png(1001, 100)).large && !decode_cover(png(100, 1501)).large);  // too large
    CHECK(!decode_cover(png(600, 900), 3'000'000).large && decode_cover(png(600, 900), 3'400'000).large);  // too much memory
    CHECK(!decode_cover("").large && !decode_cover("RIFF....WEBP").large && !decode_cover(png(60, 90).substr(0, 70)).large);
}

TEST(icons_keep_what_is_clear) {
    const std::string pixels = [] {
        std::string rows;
        for (int y = 0; y < 64; ++y) {
            rows += '\0';
            for (int x = 0; x < 64; ++x) rows += x < 32 ? std::string("\xff\0\0\xff", 4) : std::string("\0\0\0\0", 4);
        }
        return rows;
    }();
    const Picture icon = decode_icon(png(64, 64, pixels, rgba));
    CHECK(icon.width == 32 && icon.pixels.front() == solid(0xFF0000) && icon.pixels.back() >> 24 == 0);
}

TEST(few_pictures_are_kept) {
    Recent covers(coversKept);
    for (const char* name : {"a", "b", "a", "c"}) covers.find(name) ? void() : covers.put(name, some_cover());
    CHECK(covers.size() == 2 && covers.find("a") && covers.find("c") && !covers.find("b"));
    CHECK(coversKept == 2 && iconsKept == 8);
}

TEST(a_picture_that_is_not_there_yet_is_asked_for_again) {
    std::string file;
    Decoder decoder([&](const Wanted&) { return file; });
    decoder.want({{"a", false}});
    CHECK(decoder.work() && decoder.take().empty() && !decoder.work());
    file = "no picture";
    decoder.want({{"a", false}});
    CHECK(decoder.work());
    decoder.want({{"a", false}});
    CHECK(!decoder.work());  // it is finished
    const auto done = decoder.take();
    CHECK(done.size() == 1 && done[0].first.name == "a" && !done[0].second.large);
}

TEST_MAIN

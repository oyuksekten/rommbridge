// A game's page: what it offers in each state, and how the cursor moves on it.
#include "../../core/source/game_page.hpp"
#include "../check.hpp"

#include <algorithm>

using rb::Game;
using rb::GameRow;
using rb::Key;
using rb::Page;
using rb::Placement;
using rb::Row;
using rb::RowIcon;
using rb::RowKind;
using Strings = std::vector<std::string>;

namespace {

constexpr uint64_t MB = 1 << 20;

rb::RomFile rom_file(int id, const std::string& name, uint64_t size) {
    rb::RomFile file{};
    file.id = id;
    file.name = name;
    file.size = size;
    return file;
}

struct Shown {
    Game game;
    Placement placed;
    std::optional<rb::Item> queued;
    bool offered = true, plays = false, deleting = false, about = false;
    std::string program;
    std::vector<Row> rows;
    std::vector<GameRow> kinds;

    explicit Shown(const std::string& slug = "psp", const std::string& ending = ".iso") {
        game.rom.platformSlug = slug;
        game.rom.name = "Alpha";
        game.rom.files = {rom_file(1, "Alpha" + ending, 9 * MB)};
        game.bytes = 9 * MB;
        game.downloadable = true;
    }
    Shown& here() {
        game.onThisPs3 = true;
        game.herePath = "ms0:/ISO/Alpha.iso";
        game.hereBytes = 8 * MB;
        return *this;
    }
    Shown& list() {
        rows.clear();
        kinds.clear();
        placed = rb::place(game.rom, {});
        rb::game_page(game, placed, queued ? &*queued : nullptr, {}, MB, offered, plays, deleting, program, about, rows, kinds);
        CHECK(rows.size() == kinds.size());
        return *this;
    }
    // Those that do something: "=" is the large one, and "#" a tile.
    std::string buttons() const {
        std::string all;
        bool facts = false;
        for (const Row& row : rows) {
            const bool button = row.kind == RowKind::Button || row.kind == RowKind::Tile;
            CHECK(!(facts && button) && (row.icon != RowIcon::None) == button);  // they come first
            facts |= !button;
            if (button) all += (row.kind == RowKind::Button ? "=" : "#") + row.text;
        }
        return all;
    }
    Strings facts() const {
        Strings all;
        for (const Row& row : rows)
            if (row.kind == RowKind::Fact) all.push_back(row.text);
        return all;
    }
};

Row button() { return {.text = "Play", .kind = RowKind::Button}; }
Row tile() { return {.text = "Get again", .kind = RowKind::Tile}; }
Row fact() { return {.text = "Goes to ISO", .kind = RowKind::Fact}; }
Row file() { return {.text = "Alpha.iso", .detail = "1 KB"}; }

}  // namespace

TEST(a_game_that_is_not_here) {
    Shown one;
    one.list();
    CHECK(one.buttons() == "=Download" && one.rows[0].detail == "9 MB");
    CHECK((one.facts() == Strings{"Less than a minute to download", "Goes to ISO", "Start it from Game > Memory Stick"}));
    one.game.bytes = 1700 * MB;
    CHECK(one.list().facts()[0] == "About 28 min to download" && one.rows[0].detail == "1.7 GB");
}

TEST(a_game_that_is_here) {
    Shown one;
    one.here().plays = true;
    CHECK(one.list().buttons() == "=Play#Get again#Delete" && one.rows[0].detail.empty());
    CHECK((one.facts() == Strings{"On this PSP", "8 MB in ISO", "Or start it from Game > Memory Stick"}));
    // Without a firmware that starts games there is still one large button.
    one.plays = false;
    CHECK(one.list().buttons() == "=Download again#Delete" && one.rows[0].detail == "9 MB");
    // What can't be done isn't there, and deleting is never the large one.
    for (const int why : {0, 1, 2}) {
        Shown other;
        other.here();
        if (why == 0) other.offered = false;
        if (why == 1) other.game.downloadable = false;
        if (why == 2) other.game.hereElsewhere = true;
        CHECK(other.list().buttons() == "#Delete");
        other.plays = true;
        CHECK(other.list().buttons() == "=Play#Delete");
        other.deleting = true;
        other.plays = false;
        CHECK(other.list().buttons().empty() && other.facts() == Strings{"Being deleted from this PSP"});
    }
}

TEST(only_its_zip_is_here) {
    Shown one("snes", ".zip");
    one.game.hereAsZip = one.game.zipDiffers = one.plays = true;
    CHECK(one.list().buttons() == "=Play#Download#Delete");
    CHECK((one.facts() == Strings{"Its zip is on this PSP", "It has another size than RomM's", "9 MB, less than a minute to download",
                                  "Unpacked into ROMs / snes", "Play opens it in RetroArch", "SNES games can run slowly on a PSP."}));
    one.plays = false;
    CHECK(one.list().buttons() == "=Download#Delete");
    one.offered = false;
    CHECK(one.list().buttons() == "#Delete" && one.facts().size() > 2);
}

TEST(nothing_to_do) {
    Shown one;
    one.offered = false;
    CHECK(one.list().buttons().empty() && one.facts() == Strings{"Not on this PSP"});
    Shown refused("psp", ".rar");
    refused.game.downloadable = false;
    CHECK(refused.list().buttons().empty() && refused.rows.size() == 1 && refused.rows[0].tone == rb::Tone::Warning);
}

// Never the first tile when something can be downloaded, and always before the one that deletes.
TEST(a_game_with_about) {
    Shown one;
    one.about = true;
    CHECK(one.list().buttons() == "=Download#About");
    one.here().plays = true;
    CHECK(one.list().buttons() == "=Play#Get again#About#Delete");
    one.plays = false;
    CHECK(one.list().buttons() == "=Download again#About#Delete");
    one.offered = false;
    CHECK(one.list().buttons() == "#About#Delete");
    Shown refused("psp", ".rar");
    refused.game.downloadable = false;
    refused.about = true;
    CHECK(refused.list().buttons() == "#About");
}

TEST(a_game_that_is_queued) {
    Shown one;
    one.queued = rb::Item{.id = "1", .rom = one.game.rom, .place = {}, .state = rb::State::Downloading, .reason = "", .done = 4 * MB, .total = 9 * MB, .origin = ""};
    CHECK(one.list().buttons() == "=In your downloads" && one.rows[0].percent == 44 && one.rows[0].detail == "4 of 9 MB");
    CHECK(one.rows[0].note.starts_with("44%") && one.facts().size() == 2);
}

// Each file of several, below the facts.
TEST(a_game_that_is_not_romms) {
    Shown shown("snes", ".sfc");
    shown.here().game.herePath = "ms0:/ROMs/snes/Alpha.sfc";
    shown.game.rom.files.clear();
    shown.game.notInRomm = true;
    const auto list = [&](bool plays) {
        shown.rows.clear();
        shown.kinds.clear();
        rb::own_game_page(shown.game, plays, shown.program, shown.rows, shown.kinds);
        CHECK(shown.rows.size() == shown.kinds.size());
    };
    list(true);
    CHECK(shown.buttons() == "=Play");
    CHECK(shown.facts() == Strings({"On this PSP", "8 MB in ROMs / snes", "Not in RomM", "Play opens it in RetroArch"}));
    shown.game.notInRomm = false;
    shown.game.herePath = "ms0:/PSP/GAME/Tool";
    shown.game.rom.platformSlug = "psp";
    list(true);
    CHECK(shown.facts() == Strings({"On this PSP", "8 MB in PSP / GAME"}));
    shown.game.onThisPs3 = false;
    list(false);
    CHECK(shown.buttons().empty() && shown.facts() == Strings({"Not on this PSP"}));
}

// It says so in place of the programs that could play it. The player can take it back also while the game can't be played.
TEST(the_program_of_one_game) {
    Shown one("snes", ".sfc");
    one.program = "RetroArch: gpSP";
    one.here().plays = true;
    one.list();
    const auto found = std::ranges::find(one.kinds, GameRow::Program, &GameRow::kind);
    CHECK(found != one.kinds.end() && one.buttons().starts_with("=Play"));
    const Row row = one.rows[static_cast<size_t>(found - one.kinds.begin())];
    CHECK(row.text == "Always with" && row.detail == "RetroArch: gpSP" && row.kind == RowKind::Plain);
    CHECK(std::ranges::none_of(one.facts(), [](const std::string& fact) { return fact.starts_with("Play opens"); }));
    const size_t rows = one.rows.size();
    one.program.clear();
    CHECK(one.list().rows.size() == rows && !std::ranges::contains(one.kinds, GameRow::Program, &GameRow::kind));
    one.program = "RetroArch: gpSP";
    const auto once = [&] { return std::ranges::count(one.kinds, GameRow::Program, &GameRow::kind) == 1; };
    one.plays = false;
    CHECK((one.list(), once()));
    one.deleting = true;
    CHECK((one.list(), once()));
    one.deleting = false;
    one.game.onThisPs3 = false;
    one.game.herePath.clear();
    CHECK((one.list(), once()) && one.buttons() == "=Download");
    one.offered = false;
    CHECK((one.list(), once()) && one.rows.back().text == "Always with");
    one.offered = true;
    one.game.rom.files.push_back(rom_file(2, "readme.txt", 5));
    CHECK((one.list(), once()) && one.kinds.back().kind == GameRow::File);
    one.here();
    std::vector<Row> rowsOfOwn;
    std::vector<GameRow> kinds;
    rb::own_game_page(one.game, true, one.program, rowsOfOwn, kinds);
    CHECK(kinds.size() == rowsOfOwn.size() && kinds.back().kind == GameRow::Program && rowsOfOwn.back().detail == "RetroArch: gpSP");
    one.game.onThisPs3 = false;
    rowsOfOwn.clear();
    kinds.clear();
    rb::own_game_page(one.game, false, one.program, rowsOfOwn, kinds);
    CHECK(kinds.size() == 2 && rowsOfOwn.size() == 2 && kinds.back().kind == GameRow::Program);
}

TEST(files_come_last) {
    Shown one("psp", ".pbp");
    one.game.rom.files.push_back(rom_file(2, "KEYS.BIN", 5));
    one.game.rom.files.push_back(rom_file(3, "readme.txt", 5));
    one.list();
    CHECK(one.buttons() == "=Download" && one.kinds.back().kind == GameRow::File && one.kinds.back().file > 0);
    CHECK(std::ranges::count(one.kinds, GameRow::File, &GameRow::kind) == 3);
}

// ---- The cursor

TEST(the_arrows_on_the_page) {
    Page page{"", "", {button(), tile(), tile(), tile(), fact(), fact(), file(), file(), file()}};
    const auto after = [&](std::initializer_list<Key> keys) {
        for (const Key key : keys) rb::move_on_game_page(page, key);
        return page.cursor;
    };
    CHECK(after({Key::Up}) == 0 && after({Key::Left}) == 0 && after({Key::Right}) == 0);
    CHECK(after({Key::Down}) == 1 && after({Key::Left}) == 1 && after({Key::Right}) == 2 && after({Key::Right, Key::Right, Key::Right}) == 3);
    CHECK(after({Key::Up}) == 0 && after({Key::Down}) == 1);  // always on the first tile
    CHECK(after({Key::Right, Key::Down}) == 6 && after({Key::Right}) == 6 && after({Key::Up}) == 1);
    CHECK(after({Key::Next}) == 8 && after({Key::Down}) == 8 && after({Key::Previous}) == 0);
    page = {"", "", {button(), tile(), tile(), fact()}};
    CHECK(after({Key::Next}) == 1 && after({Key::Right, Key::Down}) == 2 && after({Key::Previous}) == 0);
    page = {"", "", {fact()}};
    CHECK(after({Key::Down, Key::Up, Key::Right, Key::Next, Key::Previous}) == 0);
    page = {"", "", {}};
    CHECK(after({Key::Down, Key::Up, Key::Right, Key::Next, Key::Previous}) == 0);
}

TEST(the_cursor_when_the_rows_change) {
    using Rows = std::vector<GameRow>;
    const Rows none = {{GameRow::Fact}}, get = {{GameRow::Download}, {GameRow::Fact}}, waits = {{GameRow::Queued}, {GameRow::Fact}};
    const Rows here = {{GameRow::Play}, {GameRow::Download}, {GameRow::Delete}, {GameRow::Fact}}, only = {{GameRow::Delete}, {GameRow::Fact}};
    const auto kept = [](const Rows& before, size_t cursor, bool moved, const Rows& now) {
        const rb::KeptCursor to = rb::keep_cursor(before, cursor, moved, now);
        return std::to_string(to.row) + (to.other ? " other" : "");
    };
    CHECK(kept({}, 0, false, here) == "0");  // the page was just opened
    CHECK(kept(here, 1, true, here) == "1" && kept(here, 2, true, here) == "2" && kept(here, 0, true, here) == "0");
    // A download or the look at the stick ends.
    CHECK(kept(waits, 0, false, here) == "0 other" && kept(waits, 0, true, here) == "0 other" && kept(get, 0, false, here) == "0 other");
    CHECK(kept(get, 0, true, here) == "1");
    // It is gone from the stick.
    CHECK(kept(here, 2, true, get) == "0 other" && kept(here, 0, true, get) == "0 other" && kept(here, 1, true, get) == "0");
    CHECK(kept(here, 2, true, none) == "0" && kept(none, 0, true, get) == "0 other" && kept(none, 0, true, only) == "0 other");
    // Deleting stays under the cursor only when the player went there.
    CHECK(kept(only, 0, true, here) == "2" && kept(only, 0, false, here) == "0 other");
    // Files, by their numbers. One that is gone leaves the cursor on no button in its place.
    const Rows files = {{GameRow::Download}, {GameRow::Fact}, {GameRow::File, 7}, {GameRow::File, 8}};
    const Rows less = {{GameRow::Play}, {GameRow::Download}, {GameRow::Delete}, {GameRow::Fact}, {GameRow::File, 8}};
    CHECK(kept(files, 3, true, less) == "4" && kept(files, 2, true, less) == "0 other" && kept(files, 2, true, none) == "0");
}

TEST_MAIN

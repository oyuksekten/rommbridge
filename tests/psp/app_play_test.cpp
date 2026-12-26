// "Play" on a game's page: when it is there, what it asks, and what the app then wants to start.
#include "app_tools_psp.hpp"

using Strings = std::vector<std::string>;
using rb::GameStart;
using rb::StartKind;

namespace {

const std::string stopped = "Downloads stop while you play. They go on when you open RomMBridge again.";
const std::string away = "The memory stick can't be read now.";

struct Player : Psp {
    bool memoryIsOff = false;
    Player() {
        startsGames = true;
        extraMemoryOff = [this] { return memoryIsOff; };
    }
    bool plays() const {
        const std::vector<Row> rows = view().rows;
        return !rows.empty() && rows[0].text == "Play";
    }
    bool chosen() const { return plays() && view().cursor == 0 && label(view(), Key::Ok) == "Play"; }
    // Alpha was downloaded, and its page is opened from the library.
    Player& on_alpha() {
        start();
        download_one("Alpha").download();
        open_alpha();
        return *this;
    }
    void open_alpha() {
        for (int i = 0; i < 4 && view().kind != Kind::Library; ++i) press(Key::Back);
        to_game("Alpha").press(Key::Ok);
        CHECK(view().kind == Kind::Game && view().title == "Alpha");
    }
    Player& open_retro(const std::string& ending = ".sfc") {
        add("Retro", 1000, "snes", ending);
        put("ms0:/ROMs/snes/Retro" + ending, "game");
        start();
        open_retro_page();
        return *this;
    }
    void open_retro_page() { open_library("Super Nintendo").to_game("Retro").press(Key::Ok); }
    void home() {
        for (int i = 0; i < 5 && view().kind != Kind::Home; ++i) press(Key::Back);
    }
    void put_retroarch() { put("ms0:/PSP/GAME/RETROARCH/cores/snes9x2005_libretro.PBP", "core"); }
    // One more game that waits, and back to the page of Alpha.
    Player& with_a_download() {
        on_alpha();
        press(Key::Back);
        to_game("Beta").press({Key::Ok, Key::Ok});
        open_alpha();
        return *this;
    }
    std::optional<GameStart> wanted() { return app->take_start(); }
    const std::string message() const { return view().message; }
};

}  // namespace

bool holds_row(const View& view, const std::string& text) { return std::ranges::contains(view.rows, text, &Row::text); }

TEST(play_is_first_and_chosen) {
    Player psp;
    psp.on_alpha();
    CHECK(psp.chosen() && holds_row(psp.view(), "Download again") && !psp.wanted());
    CHECK(holds_row(psp.view(), "Or start it from Game > Memory Stick"));
    psp.press(Key::Ok);
    CHECK(psp.message() == "Starting Alpha");
    const auto start = psp.wanted();
    CHECK(start && start->kind == StartKind::Disc && start->file == "ms0:/ISO/Alpha.iso" && start->apitype == 0x123 && start->game == "Alpha");
    CHECK(!psp.wanted());
}

TEST(play_from_downloads) {
    Player psp;
    psp.start();
    psp.download_one("Alpha").download();
    psp.press(Key::Ok);
    CHECK(psp.view().kind == Kind::Game && psp.chosen());
    psp.press(Key::Ok);
    CHECK(psp.wanted().has_value());
}

TEST(no_play_where_the_psp_cannot_start_games) {
    Player psp;
    psp.startsGames = false;
    psp.on_alpha();
    CHECK(!psp.plays() && holds_row(psp.view(), "On this PSP") && !holds_row(psp.view(), "Play"));
}

TEST(no_play_before_the_game_is_here) {
    Player psp;
    psp.start();
    psp.open_library().to_game("Alpha").press(Key::Ok);
    CHECK(!holds_row(psp.view(), "Play"));
    psp.press(Key::Ok);
    psp.press(Key::Back);
    CHECK(psp.view().title == "Alpha" && holds_row(psp.view(), "In your downloads") && !holds_row(psp.view(), "Play"));
    // It arrives while the page is open.
    psp.download();
    CHECK(psp.chosen());
}

// The game's file is there already, but not all of it.
TEST(no_play_while_a_zip_is_unpacked) {
    Player psp;
    psp.add("Retro", 1000, "snes", ".zip");
    psp.start();
    psp.open_library("Super Nintendo").to_game("Retro").press({Key::Ok, Key::Ok});
    psp.press(Key::Back);
    psp.put("ms0:/ROMs/snes/Retro.sfc", "a part");
    psp.pass(3);
    CHECK(psp.view().title == "Retro" && !holds_row(psp.view(), "Play"));
}

TEST(no_play_for_other_consoles) {
    rb::unprovenForTest = true;
    Player psp;
    psp.site.platforms = R"([{"id":8,"slug":"n64","name":"Nintendo 64","rom_count":1}])";
    psp.add("Cube", 1000, "n64", ".z64");
    psp.put("ms0:/ROMs/n64/Cube.z64", "game");
    psp.start();
    psp.open_library("Nintendo 64").to_game("Cube").press(Key::Ok);
    CHECK(holds_row(psp.view(), "On this PSP") && !holds_row(psp.view(), "Play"));
    rb::unprovenForTest = false;
}

// Play comes when the look at the stick ends: it isn't put under the finger of a player who is already on another row.
TEST(the_cursor_stays_where_the_player_moved_it) {
    Player psp;
    psp.on_alpha();
    psp.press(Key::Down);
    CHECK(psp.row_at_cursor() == "Download again");
    psp.pass(5);
    CHECK(psp.row_at_cursor() == "Download again");
}

TEST(downloads_wait) {
    Player psp;
    psp.with_a_download();
    const std::string queue = psp.files.files.at(queueFile).data;
    psp.press(Key::Ok);
    CHECK(psp.view().asks && psp.message() == stopped && !psp.wanted());
    CHECK((psp.row_texts() == Strings{"Back", "Play"}) && psp.row_at_cursor() == "Back");
    for (const Key key : {Key::Ok, Key::Back}) {
        psp.press(key);
        CHECK(!psp.view().asks && psp.chosen() && psp.message().empty() && !psp.wanted() && psp.files.files.at(queueFile).data == queue);
        psp.press(Key::Ok);
    }
    psp.go_to("Play").press(Key::Ok);
    CHECK(psp.wanted().has_value() && psp.files.files.at(queueFile).data == queue);
}

TEST(a_paused_download_asks_nothing) {
    Player psp;
    psp.with_a_download();
    psp.to_tab("Downloads");
    psp.go_to("Beta").press(Key::Select);
    psp.pass(2);
    psp.press(Key::Back);
    CHECK(psp.chosen());
    psp.press(Key::Ok);
    CHECK(!psp.view().asks && psp.wanted().has_value());
}

TEST(the_program_is_missing) {
    Player psp;
    psp.open_retro();
    CHECK(psp.chosen() && holds_row(psp.view(), "Play opens it in RetroArch") && !holds_row(psp.view(), "Open it in RetroArch"));
    psp.press(Key::Ok);
    CHECK(psp.message() == "RetroArch isn't on this memory stick. This game needs it in PSP/GAME." && psp.chosen() && !psp.wanted());
    psp.put_retroarch();
    psp.press(Key::Ok);
    CHECK(psp.wanted()->kind == StartKind::RetroArch);
}

TEST(the_extra_memory_is_off) {
    Player psp;
    psp.put_retroarch();
    psp.open_retro();
    psp.memoryIsOff = true;
    psp.press(Key::Ok);
    CHECK(psp.view().asks && has(psp.message(), "\"Use Extra Memory\"") && (psp.row_texts() == Strings{"Back", "Play anyway"}));
    psp.press(Key::Back);
    CHECK(!psp.wanted() && psp.chosen());
    psp.press(Key::Ok).go_to("Play anyway").press(Key::Ok);
    CHECK(psp.wanted().has_value());
    // A PSP game doesn't need it.
    Player other;
    other.memoryIsOff = true;
    other.on_alpha().press(Key::Ok);
    CHECK(!other.view().asks && other.wanted().has_value());
}

TEST(downloads_wait_and_the_extra_memory_is_off) {
    Player psp;
    psp.put_retroarch();
    psp.add("Retro", 1000, "snes", ".sfc");
    psp.put("ms0:/ROMs/snes/Retro.sfc", "game");
    psp.with_a_download().home();
    psp.open_retro_page();
    psp.memoryIsOff = true;
    const std::string queue = psp.files.files.at(queueFile).data;
    const auto nothing_changed = [&] {
        return !psp.view().asks && psp.chosen() && psp.message().empty() && !psp.wanted() && psp.files.files.at(queueFile).data == queue;
    };
    psp.press(Key::Ok);
    CHECK(psp.view().asks && psp.message() == stopped);
    psp.press(Key::Back);
    CHECK(nothing_changed());
    psp.press(Key::Ok).go_to("Play").press(Key::Ok);
    CHECK(psp.view().asks && has(psp.message(), "\"Use Extra Memory\"") && psp.row_at_cursor() == "Back" && !psp.wanted());
    psp.press(Key::Back);
    CHECK(nothing_changed());
    psp.press(Key::Ok).go_to("Play").press(Key::Ok);
    psp.go_to("Play anyway").press(Key::Ok);
    CHECK(psp.wanted().has_value() && psp.files.files.at(queueFile).data == queue);
}

// The app ends then, without a lock to take.
TEST(without_locks_it_can_still_be_stopped) {
    Player psp;
    rb::Lock::failForTest = true;
    psp.start();
    rb::Lock::failForTest = false;
    CHECK(!psp.wanted());
    psp.app->stop();
    CHECK(has(psp.message(), "start it again"));
}

// For everything else the game isn't here: it can be downloaded, and has no mark.
TEST(only_a_zip_is_there) {
    Player psp;
    psp.put_retroarch();
    psp.open_retro(".zip");
    CHECK(psp.view().title == "Retro" && psp.chosen() && holds_row(psp.view(), "Its zip is on this PSP") && holds_row(psp.view(), "Download"));
    CHECK(holds_row(psp.view(), "Play opens it in RetroArch") && !holds_row(psp.view(), "On this PSP") && !psp.view().cells.at(0).onThisPs3);
    psp.press(Key::Ok);
    const auto start = psp.wanted();
    CHECK(start && start->kind == StartKind::RetroArch && start->from.path == "ms0:/ROMs/snes/Retro.zip");
    // It goes while the page is open.
    psp.files.files.erase("ms0:/ROMs/snes/Retro.zip");
    psp.press(Key::Ok);
    CHECK(psp.message() == "This game isn't on the memory stick any more." && !psp.wanted());
}

TEST(a_zip_for_gbadhoc) {
    Player psp;
    psp.site.platforms = R"([{"id":7,"slug":"gba","name":"Game Boy Advance","rom_count":1}])";
    psp.add("Pocket", 1000, "gba", ".zip");
    psp.put("ms0:/ROMs/gba/Pocket.zip", "zip");
    psp.start();
    psp.open_library("Game Boy Advance").to_game("Pocket").press(Key::Ok);
    CHECK(psp.view().title == "Pocket" && holds_row(psp.view(), "Download") && !holds_row(psp.view(), "Play"));
}

TEST(which_disc) {
    Player psp;
    psp.site.games.push_back({50, "Discs", "psp", {{501, "Discs (Disc 1).iso", 1000}, {502, "Discs (Disc 2).iso", 1000}}, true, "Discs"});
    psp.serve();
    psp.put("ms0:/ISO/Discs (Disc 1).iso", an_iso("", 0x9000));
    psp.put("ms0:/ISO/Discs (Disc 2).iso", an_iso("", 0x9001));
    psp.start();
    psp.open_library().to_game("Discs").press(Key::Ok);
    CHECK(psp.chosen());
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Discs" && has(psp.view().detail, "Which one") && !psp.wanted());
    CHECK((psp.row_texts() == Strings{"Discs (Disc 1).iso", "Discs (Disc 2).iso"}));
    psp.press(Key::Back);
    CHECK(psp.chosen() && !psp.wanted());
    psp.press(Key::Ok).go_to("Discs (Disc 2).iso").press(Key::Ok);
    CHECK(psp.wanted()->file == "ms0:/ISO/Discs (Disc 2).iso");
}

TEST(the_stick_is_out) {
    Player psp;
    psp.on_alpha();
    psp.files.losePowerAt = psp.files.calls + 1;
    psp.press(Key::Ok);
    CHECK(psp.message() == away && !psp.wanted() && psp.chosen());
    psp.files.restart();
    psp.press(Key::Ok);
    CHECK(psp.wanted().has_value());
}

// While the question about the downloads is open.
TEST(right_before_the_start) {
    enum Change { Out, Gone, Other };
    for (const Change change : {Out, Gone, Other}) {
        Player psp;
        psp.with_a_download().press(Key::Ok).go_to("Play");
        const std::string path = "ms0:/ISO/Alpha.iso";
        if (change == Out) psp.files.losePowerAt = psp.files.calls + 1;
        if (change == Gone) psp.files.files.erase(path);
        if (change == Other) psp.put(path, "another");
        psp.press(Key::Ok);
        CHECK(!psp.wanted());
        CHECK(psp.message() == (change == Out    ? away
                                : change == Gone ? "This game isn't on the memory stick any more."
                                                 : "This game's file has changed on the memory stick. Try again."));
    }
}

// Nothing of the app's own files changes, and none of the game's.
TEST(play_writes_nothing) {
    Player psp;
    psp.on_alpha();
    const auto before = psp.files.files;
    psp.press(Key::Ok);
    CHECK(psp.wanted().has_value() && before.size() == psp.files.files.size());
    for (const auto& [path, file] : before) CHECK(psp.files.files.at(path).data == file.data);
}

TEST_MAIN

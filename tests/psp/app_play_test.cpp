// "Play" on a game's page: when it is there, what it asks, and what the app then wants to start.
#include "../../core/source/play_with.hpp"
#include "app_tools_psp.hpp"

using Strings = std::vector<std::string>;
using rb::GameStart;
using rb::StartKind;

namespace {

const std::string stopped = "Downloads stop while you play. They go on when you open RomMBridge again.";
const std::string away = "The memory stick can't be read now.";
const std::string otherZip = "It has another size than RomM's";
const std::string playFile = data + "/play-with.txt";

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
    void put_core(const std::string& core, const std::string& name, const std::string& endings) {
        const std::string folder = "ms0:/PSP/GAME/RETROARCH";
        put(folder + "/cores/" + core + "_libretro.PBP", "core");
        put(folder + "/info/" + core + "_libretro.info", "corename = \"" + name + "\"\nsupported_extensions = \"" + endings + "\"\ndatabase = \"x\"\n");
    }
    // A Game Boy Advance game with three programs for it, on its page.
    Player& open_pocket(const std::string& ending = ".gba") {
        site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":3},{"id":7,"slug":"gba","name":"Game Boy Advance","rom_count":1}])";
        add("Pocket", 1000, "gba", ending);
        put("ms0:/ROMs/gba/Pocket" + ending, "game");
        put("ms0:/PSP/GAME/GBAdhoc/EBOOT.PBP", "program");
        put_core("gpsp", "gpSP", "gba|bin");
        put_core("mgba", "mGBA", "gb|gbc|gba");
        start();
        open_library("Game Boy Advance").to_game("Pocket").press(Key::Ok);
        CHECK(view().title == "Pocket" && chosen());
        return *this;
    }
    bool asks_which() const { return view().title == "Pocket" && view().detail == "Play with"; }
    std::string setting() const {
        const auto found = files.files.find(playFile);
        return found == files.files.end() ? "" : found->second.data;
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
    CHECK(psp.chosen() && holds_row(psp.view(), "Get again") && !psp.wanted());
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

TEST(which_program) {
    Player psp;
    psp.open_pocket();
    CHECK(holds_row(psp.view(), "Play opens it in GBAdhoc or RetroArch"));
    psp.press(Key::Ok);
    CHECK(psp.asks_which() && !psp.wanted() && (psp.row_texts() == Strings{"GBAdhoc", "RetroArch: gpSP", "RetroArch: mGBA"}));
    CHECK(psp.row_at_cursor() == "GBAdhoc" && label(psp.view(), Key::Ok) == "Play" && label(psp.view(), Key::Select) == "Always use this one");
    CHECK(row(psp.view(), "RetroArch: mGBA").detail == "Can turn the PSP off" && row(psp.view(), "RetroArch: gpSP").detail.empty());
    psp.press(Key::Back);
    CHECK(psp.chosen() && !psp.wanted() && psp.setting().empty());
    psp.press(Key::Ok).go_to("RetroArch: gpSP").press(Key::Ok);
    auto start = psp.wanted();
    CHECK(start && start->kind == StartKind::RetroArch && start->file == "ms0:/PSP/GAME/RETROARCH/cores/gpsp_libretro.PBP" && psp.setting().empty());
    // Only for that time.
    psp.press(Key::Ok);
    CHECK(psp.asks_which());
    psp.go_to("RetroArch: mGBA").press(Key::Ok);
    start = psp.wanted();
    CHECK(start && start->file.ends_with("mgba_libretro.PBP"));
}

TEST(always_this_program) {
    Player psp;
    psp.open_pocket().press(Key::Ok);
    psp.go_to("RetroArch: gpSP").press(Key::Select);
    CHECK(psp.wanted()->file.ends_with("gpsp_libretro.PBP") && psp.setting().starts_with("play with 2\ngba\tcore gpsp\nsum\t"));
    psp.press(Key::Ok);
    CHECK(!psp.asks_which() && psp.wanted()->file.ends_with("gpsp_libretro.PBP"));
    // Also after the app was closed.
    Player later;
    later.put(playFile, psp.setting());
    later.open_pocket().press(Key::Ok);
    CHECK(later.wanted()->file.ends_with("gpsp_libretro.PBP"));
}

// It comes before the console's, the page shows it, and X there takes it back.
TEST(always_for_this_game) {
    Player psp;
    psp.open_pocket().press(Key::Ok);
    CHECK(label(psp.view(), Key::Search) == "Always for this game");
    psp.go_to("RetroArch: gpSP").press(Key::Search);
    CHECK(psp.wanted()->file.ends_with("gpsp_libretro.PBP") && has(psp.setting(), "\tcore gpsp\tRetroArch: gpSP\tgba\n") && !has(psp.setting(), "gba\t") &&
          !has(psp.setting(), "romm.example"));
    CHECK(row(psp.view(), "Always with").detail == "RetroArch: gpSP" && !holds_row(psp.view(), "Play opens it in GBAdhoc or RetroArch"));

    Player later;
    rb::PlayChoices both;
    both.take(psp.setting());
    both.choose("gba", "gbadhoc");
    later.put(playFile, *both.to_write());
    later.open_pocket();
    CHECK(holds_row(later.view(), "Always with"));
    later.press(Key::Ok);
    CHECK(!later.asks_which() && later.wanted()->file.ends_with("gpsp_libretro.PBP"));
    later.go_to("Always with");
    CHECK(label(later.view(), Key::Ok) == "Take back");
    later.press(Key::Ok);
    CHECK(!holds_row(later.view(), "Always with") && holds_row(later.view(), "Play opens it in GBAdhoc or RetroArch") && later.setting().starts_with("play with 2\ngba\tgbadhoc\nsum\t"));
    later.pass(3);
    later.press(Key::Ok);
    CHECK(later.wanted()->kind == StartKind::GbAdhoc);
}

TEST(the_choice_is_taken_back_without_the_game) {
    Player psp;
    psp.open_pocket().press(Key::Ok).go_to("RetroArch: gpSP").press(Key::Search);
    std::erase_if(psp.files.files, [](const auto& file) { return has(file.first, "Pocket"); });
    psp.app->stop();
    while (psp.app->work(Worker::Jobs)) {}
    psp.start();
    psp.open_library("Game Boy Advance").to_game("Pocket").press(Key::Ok);
    CHECK(!holds_row(psp.view(), "Play") && row(psp.view(), "Always with").detail == "RetroArch: gpSP");
    psp.go_to("Always with").press(Key::Ok);
    CHECK(!holds_row(psp.view(), "Always with") && !has(psp.setting(), "core gpsp"));
}

// The PSP slept meanwhile, and the other stick has this app too: its settings stay as they are.
TEST(another_stick_with_its_own_settings) {
    Player psp;
    psp.open_pocket();
    const auto first = psp.files.files;
    psp.put(data + "/install-id.txt", std::string(32, 'b'));
    const std::string theirs = "play with 1\nhome:1\tgbadhoc\tGBAdhoc\n";
    psp.put(playFile, theirs);
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.settle();
    psp.press(Key::Ok).go_to("RetroArch: gpSP").press(Key::Search);
    CHECK(psp.wanted() && psp.setting() == theirs);
    // Back on its own one, which is looked at again after a while, it is written.
    psp.files.files = first;
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.pass(25);
    psp.app->stop();
    while (psp.app->work(Worker::Jobs)) {}
    CHECK(has(psp.setting(), "RetroArch: gpSP") && !has(psp.setting(), "home:1"));
}

// Before anything has looked at the stick again, and with the app closed at once.
TEST(another_stick_right_after_a_choice) {
    const std::string theirs = "play with 1\nhome:1\tgbadhoc\tGBAdhoc\n";
    for (const bool closes : {true, false}) {
        for (const Key always : {Key::Select, Key::Search}) {
            Player psp;
            psp.open_pocket().press(Key::Ok).go_to("RetroArch: gpSP");
            psp.app->key(always);
            const auto first = psp.files.files;
            psp.put(data + "/install-id.txt", std::string(32, 'b'));
            psp.put(playFile, theirs);
            psp.app->hold("sleep");
            psp.app->hold("");
            if (closes) psp.app->stop();
            while (psp.app->work(Worker::Jobs)) {}
            CHECK(psp.setting() == theirs);
            if (closes) continue;
            psp.pass(25);
            CHECK(psp.setting() == theirs);
            psp.files.files = first;
            psp.app->hold("sleep");
            psp.app->hold("");
            psp.pass(25);
            CHECK(has(psp.setting(), "core gpsp") && !has(psp.setting(), "home:1"));
        }
    }
}

// The first of two files is written, and the stick is another one before the second.
TEST(another_stick_between_two_files) {
    const std::string theirs = "play with 1\nhome:1\tgbadhoc\tGBAdhoc\n", marks = data + "/favourites.dat";
    Player psp;
    psp.packCover = [](const std::string& file, bool&) { return file; };
    psp.open_pocket();
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "write_atomic" && path == marks) psp.files.failAt = psp.files.calls + 1;
    };
    psp.press(Key::Select).press(Key::Ok).go_to("RetroArch: gpSP");
    CHECK(psp.asks_which() && !psp.holds(marks));
    bool written = false, swapped = false;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (written && !std::exchange(swapped, true)) {
            psp.put(data + "/install-id.txt", std::string(32, 'b'));
            psp.put(playFile, theirs);
        }
        written = written || (call == "write_atomic" && path == marks);
    };
    psp.files.failAt = 0;
    psp.press(Key::Search);
    CHECK(swapped && psp.setting() == theirs);
}

// Its own stick is back, and the app closes before anything else has noticed.
TEST(back_on_its_own_stick_and_the_app_closes) {
    const std::string before = "play with 1\ngb\tcore mgba\n";
    Player psp;
    psp.put(playFile, before);
    const auto unreadable = [&](std::string_view call, const std::string& path) {
        if (call == "size" && path == playFile) psp.files.failAt = psp.files.calls + 1;
    };
    psp.files.before = unreadable;
    psp.open_pocket();
    const auto first = psp.files.files;
    psp.put(data + "/install-id.txt", std::string(32, 'b'));
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.settle();
    psp.press(Key::Ok).go_to("RetroArch: gpSP");
    psp.app->key(Key::Select);
    psp.files.files = first;
    psp.files.before = nullptr;
    psp.files.failAt = 0;
    psp.app->stop();
    while (psp.app->work(Worker::Jobs)) {}
    CHECK(has(psp.setting(), "gba\tcore gpsp\n") && has(psp.setting(), "gb\tcore mgba\n"));
}

// The memory stick was full when the app started for the first time.
TEST(no_room_for_the_id_of_the_app) {
    const std::string id = data + "/install-id.txt";
    Player psp;
    psp.files.files.erase(id);
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "write_atomic" && path == id) psp.files.failAt = psp.files.calls + 1;
    };
    psp.open_pocket();
    CHECK(!psp.holds(id));
    psp.files.before = nullptr;
    psp.files.failAt = 0;
    psp.press(Key::Ok).go_to("RetroArch: gpSP").press(Key::Select);
    CHECK(psp.holds(id) && has(psp.setting(), "gba\tcore gpsp\n"));
    const std::string made = psp.files.files.at(id).data;
    // The downloads know it as the same stick.
    psp.home();
    psp.download_one("Alpha").download();
    CHECK(psp.holds("ms0:/ISO/Alpha.iso") && psp.files.files.at(id).data == made);
}

TEST(no_room_for_a_choice_from_before_the_file_was_read) {
    Player psp;
    rb::PlayChoices full;
    full.take("");
    for (size_t i = 0; i < rb::PlayChoices::mostGames; ++i) full.choose_for_game({"home:" + std::to_string(i), "gbadhoc", "GBAdhoc", "gba"});
    const std::string before = *full.to_write();
    psp.put(playFile, before);
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "size" && path == playFile) psp.files.failAt = psp.files.calls + 1;
    };
    psp.open_pocket().press(Key::Ok).go_to("RetroArch: gpSP").press(Key::Search);
    CHECK(psp.wanted());
    psp.files.before = nullptr;
    psp.files.failAt = 0;
    psp.pass(25);
    psp.home();
    CHECK(psp.view().bar == "There was no room for the last choice of emulator.");
    rb::PlayChoices after;
    after.take(psp.setting());
    CHECK(after.games() == full.games());
}

// What the app on the player's PSP has written has no sum.
TEST(settings_of_the_version_before) {
    Player psp;
    psp.put(playFile, "play with 1\ngb\tcore mgba\ngba\tcore gpsp\n");
    psp.open_pocket().press(Key::Ok);
    CHECK(!psp.asks_which() && psp.wanted()->file.ends_with("gpsp_libretro.PBP"));
    psp.put(playFile, "play with 1\ngb\tcore mgba\n");
    psp.open_pocket().press(Key::Ok).go_to("RetroArch: gpSP").press(Key::Search);
    CHECK(psp.setting().starts_with("play with 2\ngb\tcore mgba\n") && has(psp.setting(), "\tcore gpsp\tRetroArch: gpSP\tgba\n"));
}

TEST(a_choice_that_cannot_be_written) {
    const std::string unsaved = "The choice of emulator isn't saved yet.";
    Player psp;
    psp.open_pocket().press(Key::Ok).go_to("RetroArch: gpSP");
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "write_atomic" && path == playFile) psp.files.failAt = psp.files.calls + 1;
    };
    psp.press(Key::Select);
    psp.home();
    CHECK(psp.view().bar == unsaved && psp.setting().empty());
    psp.files.before = nullptr;
    psp.files.failAt = 0;
    psp.pass(25);
    CHECK(psp.view().bar != unsaved && has(psp.setting(), "gba\tcore gpsp\n"));
}

// Nothing of what is there goes for it, and the game waits until the player has seen why.
TEST(no_room_for_the_program_of_one_more_game) {
    Player psp;
    rb::PlayChoices full;
    full.take("");
    for (size_t i = 0; i < rb::PlayChoices::mostGames; ++i) full.choose_for_game({"home:" + std::to_string(i), "gbadhoc", "GBAdhoc", "gba"});
    psp.put(playFile, *full.to_write());
    psp.open_pocket().press(Key::Ok).go_to("RetroArch: gpSP").press(Key::Search);
    CHECK(!psp.wanted() && has(psp.message(), "There is no room for more games with their own emulator."));
    CHECK(psp.setting() == *full.to_write() && !holds_row(psp.view(), "Always with"));
}

TEST(the_program_of_a_game_that_is_gone) {
    Player psp;
    psp.open_pocket().press(Key::Ok);
    psp.go_to("RetroArch: gpSP").press(Key::Search);
    CHECK(psp.wanted());
    psp.files.files.erase("ms0:/PSP/GAME/RETROARCH/cores/gpsp_libretro.PBP");
    psp.press(Key::Ok);
    CHECK(psp.asks_which() && !psp.wanted() && psp.message() == "RetroArch: gpSP isn't there now.");
    // For the whole console now, and so for this game too.
    psp.go_to("RetroArch: mGBA").press(Key::Select);
    CHECK(psp.wanted()->file.ends_with("mgba_libretro.PBP") && psp.setting().starts_with("play with 2\ngba\tcore mgba\nsum\t") && !holds_row(psp.view(), "Always with"));
}

// Which program comes before the extra memory, and that before the downloads. GBAdhoc needs none of it.
TEST(the_order_of_the_questions) {
    Player psp;
    psp.open_pocket();
    psp.memoryIsOff = true;
    psp.press(Key::Ok).press(Key::Ok);
    CHECK(psp.wanted()->kind == StartKind::GbAdhoc);
    psp.home();
    psp.download_one("Alpha").download();
    psp.home();
    psp.download_one("Beta");
    psp.home();
    psp.open_library("Game Boy Advance").to_game("Pocket").press({Key::Ok, Key::Ok});
    const std::string queue = psp.files.files.at(queueFile).data;
    CHECK(psp.asks_which());
    psp.go_to("RetroArch: gpSP").press(Key::Ok);
    CHECK(psp.view().asks && has(psp.message(), "\"Use Extra Memory\"") && !psp.wanted());
    psp.press(Key::Back);
    CHECK(psp.chosen() && psp.message().empty() && !psp.wanted());
    psp.press(Key::Ok).go_to("RetroArch: gpSP").press(Key::Ok).go_to("Play anyway").press(Key::Ok);
    CHECK(psp.view().asks && psp.message() == stopped && !psp.wanted());
    psp.press(Key::Back);
    CHECK(psp.chosen() && !psp.wanted() && psp.setting().empty() && psp.files.files.at(queueFile).data == queue);
}

TEST(only_a_program_that_can_turn_the_psp_off) {
    Player psp;
    psp.open_pocket();
    psp.files.files.erase("ms0:/PSP/GAME/GBAdhoc/EBOOT.PBP");
    psp.files.files.erase("ms0:/PSP/GAME/RETROARCH/cores/gpsp_libretro.PBP");
    psp.press(Key::Ok);
    CHECK(psp.asks_which() && (psp.row_texts() == Strings{"RetroArch: mGBA"}) && !psp.wanted());
    // The player's own choice is used without more questions.
    psp.press(Key::Select);
    CHECK(psp.wanted().has_value());
    psp.press(Key::Ok);
    CHECK(psp.wanted().has_value());
}

TEST(the_program_that_was_set_is_gone) {
    Player psp;
    psp.put(playFile, "play with 1\ngba\tcore gpsp\n");
    psp.open_pocket();
    const std::string core = "ms0:/PSP/GAME/RETROARCH/cores/gpsp_libretro.PBP", other = "ms0:/PSP/GAME/RETROARCH/cores/mgba_libretro.PBP";
    psp.files.files.erase(core);
    psp.files.files.erase(other);
    // Never another one without asking, also when it is the only one.
    psp.press(Key::Ok);
    CHECK(psp.asks_which() && psp.message() == "RetroArch: gpSP isn't there now." && (psp.row_texts() == Strings{"GBAdhoc"}));
    psp.press(Key::Ok);
    CHECK(psp.wanted()->kind == StartKind::GbAdhoc && psp.setting() == "play with 1\ngba\tcore gpsp\n");
    psp.put(core, "core");
    psp.press(Key::Ok);
    CHECK(psp.wanted()->file == core);
    psp.files.files.erase(core);
    psp.files.files.erase("ms0:/PSP/GAME/GBAdhoc/EBOOT.PBP");
    psp.press(Key::Ok);
    CHECK(!psp.asks_which() && !psp.wanted());
    CHECK(psp.message() == "Neither GBAdhoc nor RetroArch is on this memory stick. This game needs one of them in PSP/GAME.");
}

// No installed program has such a name, so nothing is started with it.
TEST(a_setting_that_is_no_program) {
    for (const std::string id : {"core ../../evil", "core picodrive", "ms0:/PSP/GAME/X/EBOOT.PBP", ""}) {
        Player psp;
        psp.put(playFile, "play with 1\ngba\t" + id + "\n");
        psp.open_pocket().press(Key::Ok);
        CHECK(psp.asks_which() && !psp.wanted());
    }
}

TEST(the_setting_cannot_be_written) {
    Player psp;
    psp.open_pocket().press(Key::Ok);
    psp.files.before = [&](std::string_view name, const std::string& path) {
        if (name == "write_atomic" && path == playFile) psp.files.failAt = psp.files.calls + 1;
    };
    psp.press(Key::Select);
    CHECK(psp.wanted().has_value() && psp.setting().empty());
    psp.files.before = nullptr;
    psp.press(Key::Ok);
    CHECK(!psp.asks_which() && psp.wanted().has_value());
    // The app ends for the game.
    psp.app->stop();
    psp.app->work(Worker::Jobs);
    CHECK(psp.setting().starts_with("play with 2\ngba\tgbadhoc\nsum\t"));
}

// Play comes when the look at the stick ends: it isn't put under the finger of a player who is already on another row.
TEST(the_cursor_stays_where_the_player_moved_it) {
    Player psp;
    psp.on_alpha();
    psp.press(Key::Down);
    CHECK(psp.row_at_cursor() == "Get again");
    psp.pass(5);
    CHECK(psp.row_at_cursor() == "Get again");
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
    CHECK(psp.view().asks && has(psp.message(), "\"Use Extra Memory\""));
    psp.press(Key::Back);
    CHECK(nothing_changed());
    psp.press(Key::Ok).go_to("Play anyway").press(Key::Ok);
    CHECK(psp.view().asks && psp.message() == stopped && psp.row_at_cursor() == "Back" && !psp.wanted());
    psp.press(Key::Back);
    CHECK(nothing_changed());
    psp.press(Key::Ok).go_to("Play anyway").press(Key::Ok);
    psp.go_to("Play").press(Key::Ok);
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

// It counts as here, and can still be downloaded: then it is unpacked.
TEST(only_a_zip_is_there) {
    Player psp;
    psp.put_retroarch();
    psp.add("Retro", 1000, "snes", ".zip");
    psp.put("ms0:/ROMs/snes/Retro.zip", std::string(1000, 'z'));
    psp.start();
    psp.open_library("Super Nintendo");
    CHECK(psp.view().cells.at(0).onThisPs3 && psp.view().cells.at(0).state == "On this PSP");
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Retro" && psp.chosen() && holds_row(psp.view(), "Its zip is on this PSP") && holds_row(psp.view(), "Download"));
    CHECK(holds_row(psp.view(), "Play opens it in RetroArch") && psp.view().cells.at(0).onThisPs3 && !holds_row(psp.view(), otherZip));
    psp.press(Key::Ok);
    const auto start = psp.wanted();
    CHECK(start && start->kind == StartKind::RetroArch && start->from.path == "ms0:/ROMs/snes/Retro.zip");
    // It goes while the page is open.
    psp.files.files.erase("ms0:/ROMs/snes/Retro.zip");
    psp.press(Key::Ok);
    CHECK(psp.message() == "This game isn't on the memory stick any more." && !psp.wanted());
}

// It was packed again, or copied only in part. Play leaves that to the player.
TEST(a_zip_of_another_size) {
    Player psp;
    psp.put_retroarch();
    psp.open_retro(".zip");
    CHECK(psp.chosen() && holds_row(psp.view(), "Its zip is on this PSP") && row(psp.view(), otherZip).tone == rb::Tone::Warning);
    psp.press(Key::Ok);
    CHECK(psp.wanted().has_value());
}

TEST(an_empty_zip_is_no_game) {
    Player psp;
    psp.put_retroarch();
    psp.add("Retro", 1000, "snes", ".zip");
    psp.put("ms0:/ROMs/snes/Retro.zip", "");
    psp.start();
    psp.open_library("Super Nintendo");
    CHECK(!psp.view().cells.at(0).onThisPs3);
    psp.press(Key::Ok);
    CHECK(!psp.plays() && holds_row(psp.view(), "Download") && !holds_row(psp.view(), "Its zip is on this PSP"));
}

TEST(a_zip_while_its_game_is_queued) {
    Player psp;
    psp.put_retroarch();
    psp.open_retro(".zip");
    psp.go_to("Download").press(Key::Ok);
    psp.press(Key::Back);
    CHECK(psp.view().title == "Retro" && !psp.plays() && holds_row(psp.view(), "In your downloads") && !holds_row(psp.view(), "Its zip is on this PSP"));
    psp.press(Key::Back);
    CHECK(psp.view().kind == Kind::Library && psp.view().cells.at(0).inDownloads && psp.view().cells.at(0).state != "On this PSP");
}

TEST(a_zip_and_the_stick_is_out) {
    Player psp;
    psp.put_retroarch();
    psp.open_retro(".zip");
    psp.files.losePowerAt = psp.files.calls + 1;
    psp.press(Key::Ok);
    CHECK(psp.message() == away && !psp.wanted() && psp.chosen());
    psp.files.restart();
    psp.press(Key::Ok);
    CHECK(psp.wanted().has_value());
}

TEST(a_zip_that_gbadhoc_cannot_open) {
    Player psp;
    psp.open_pocket(".zip");
    CHECK(holds_row(psp.view(), "Play opens it in RetroArch") && holds_row(psp.view(), "Download"));
    psp.press(Key::Ok);
    CHECK(psp.asks_which() && (psp.row_texts() == Strings{"RetroArch: gpSP", "RetroArch: mGBA"}));
    psp.press(Key::Back);
    psp.put(playFile, "play with 1\ngba\tgbadhoc\n");
    Player other;
    other.put(playFile, "play with 1\ngba\tgbadhoc\n");
    other.open_pocket(".zip").press(Key::Ok);
    CHECK(other.asks_which() && other.message() == "GBAdhoc can't open this file.");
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

// None of the app's other files changes, and none of the game's.
TEST(play_only_writes_what_was_played) {
    Player psp;
    psp.on_alpha();
    const auto before = psp.files.files;
    psp.press(Key::Ok);
    CHECK(psp.wanted().has_value() && before.size() + 1 == psp.files.files.size() && psp.holds(data + "/played.dat"));
    for (const auto& [path, file] : before) CHECK(psp.files.files.at(path).data == file.data);
}

// ---- Settings > "Play with"

TEST(settings_for_play) {
    Player psp;
    psp.open_pocket();
    const std::string page = "Play with";
    psp.to_tab("Settings").go_to(page);
    CHECK(label(psp.view(), Key::Ok) == "Open");
    psp.press(Key::Ok);
    CHECK(psp.view().title == page && (psp.row_texts() == Strings{"Game Boy Advance"}) && row(psp.view(), "Game Boy Advance").detail == "Ask each time");
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Game Boy Advance" && psp.row_at_cursor() == "Ask each time");
    CHECK((psp.row_texts() == Strings{"Ask each time", "GBAdhoc", "RetroArch: gpSP", "RetroArch: mGBA"}));
    psp.press(Key::Back);
    CHECK(psp.view().title == page && psp.setting().empty());
    psp.press(Key::Ok).go_to("RetroArch: gpSP").press(Key::Ok);
    CHECK(psp.view().title == page && row(psp.view(), "Game Boy Advance").detail == "RetroArch: gpSP" && has(psp.setting(), "gba\tcore gpsp\n"));
    // Play uses it, and what Play sets is here.
    psp.home();
    psp.open_library("Game Boy Advance").to_game("Pocket").press({Key::Ok, Key::Ok});
    CHECK(psp.wanted()->file.ends_with("gpsp_libretro.PBP"));
    psp.to_tab("Settings").go_to(page).press({Key::Ok, Key::Ok});
    psp.go_to("Ask each time").press(Key::Ok);
    CHECK(row(psp.view(), "Game Boy Advance").detail == "Ask each time" && psp.setting().starts_with("play with 2\nsum\t"));
}

TEST(settings_for_play_without_the_program_or_the_stick) {
    Player psp;
    psp.put(playFile, "play with 1\nsnes\tcore gone\ngb\tgbadhoc\n");
    psp.open_pocket();
    psp.to_tab("Settings").go_to("Play with").press(Key::Ok);
    // The last two aren't on Home.
    CHECK((psp.row_texts() == Strings{"Game Boy Advance", "Game Boy", "Super Nintendo"}));
    CHECK(row(psp.view(), "Super Nintendo").detail == "RetroArch: gone, isn't there" && psp.view().rows[1].detail == "GBAdhoc");
    psp.press(Key::Back);
    psp.files.losePowerAt = psp.files.calls + 1;
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Play with" && psp.message() == away && psp.view().rows.empty());
    psp.files.restart();
    psp.press(Key::Back);
    psp.press(Key::Ok);
    CHECK(psp.view().rows.size() == 3);
}

// The name that the list had, for as long as it can be found.
TEST(settings_for_a_program_that_is_gone) {
    Player psp;
    psp.put(playFile, "play with 1\ngba\tcore gpsp\n");
    psp.open_pocket();
    psp.files.files.erase("ms0:/PSP/GAME/RETROARCH/cores/gpsp_libretro.PBP");
    psp.to_tab("Settings").go_to("Play with").press(Key::Ok);
    CHECK(row(psp.view(), "Game Boy Advance").detail == "RetroArch: gpSP, isn't there");
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Game Boy Advance" && psp.message() == "RetroArch: gpSP isn't there now.");
}

TEST(settings_for_play_before_home_has_its_consoles) {
    Player psp;
    psp.site.nets[origin] = rb::Net::Offline;
    psp.start();
    psp.to_tab("Settings").go_to("Play with").press(Key::Ok);
    CHECK(psp.view().title == "Play with" && psp.view().rows.empty() && psp.message() == "Your consoles aren't loaded yet. Open Home first.");
}

TEST(no_setting_where_the_psp_cannot_start_games) {
    Player psp;
    psp.startsGames = false;
    psp.start();
    psp.to_tab("Settings");
    CHECK(!holds_row(psp.view(), "Play with"));
}

TEST_MAIN

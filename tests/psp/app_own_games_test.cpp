// My games also has what the player has put on the memory stick by hand. All names are made up.
#include "../../core/source/disc_ids.hpp"
#include "../../core/source/played.hpp"
#include "app_tools_psp.hpp"

using Strings = std::vector<std::string>;

namespace {

const std::string gone = "This game isn't on the memory stick any more.", ownFile = data + "/own-games.dat", notInRomm = "Not in RomM";
const std::string icon = "\x89PNG its own picture";

struct Own : Psp {
    Own() {
        startsGames = true;
        extraMemoryOff = [] { return false; };
        packCover = [](const std::string& file, bool&) { return file; };
        add("Kid", 1000, "snes", ".sfc");
    }
    Own& fill() {
        put("ms0:/ISO/Mine.iso", a_named_disc("My disc", "", icon));
        put("ms0:/PSP/GAME/Tool/EBOOT.PBP", an_eboot("MG", "", "A tool"));
        put("ms0:/PSP/GAME/Tool/data.bin", "data");
        put("ms0:/ROMs/snes/Other (USA).sfc", std::string(500, 'o'));
        put("ms0:/PSP/GAME/PicoDrive/EBOOT.PBP", an_eboot("MG", "", "PicoDrive"));
        return *this;
    }
    Own& begin() {
        start();
        return *this;
    }
    // Without a look yet.
    void wake() {
        app->hold("sleep");
        app->hold("");
    }
    void lists_seen() {
        for (const char* console : {"PSP", "PlayStation", "Super Nintendo"}) open_platform(console).press(Key::Back);
    }
    void off(bool isOff = true) {
        site.nets.clear();
        if (isOff) site.nets[origin] = rb::Net::Offline;
    }
    void end() {
        app->stop();
        while (app->work(Worker::Jobs)) {}
    }
    Own& again(bool online = true) {
        end();
        off(!online);
        ++clock;
        start();
        return *this;
    }
    Own& home() {
        for (int i = 0; i < 5 && view().kind != Kind::Home; ++i) press(Key::Back);
        return *this;
    }
    Own& open() {
        home();
        open_platform("My games");
        return *this;
    }
    std::string number() { return home().my_games_tile().detail; }
    // Without "Surprise me", which app_surprise_test.cpp is about.
    std::vector<Cell> games() const {
        std::vector<Cell> all = view().cells;
        std::erase_if(all, [](const Cell& cell) { return cell.id == rb::surpriseId; });
        return all;
    }
    Strings names() const {
        Strings all;
        for (const Cell& cell : games()) all.push_back(cell.name);
        return all;
    }
    Cell cell_of(const std::string& name) const {
        for (const Cell& cell : view().cells)
            if (cell.name == name) return cell;
        CHECK(!"no such game");
        return {};
    }
    Own& to_page(const std::string& name) {
        to_game(name).press(Key::Ok);
        CHECK(view().kind == Kind::Game && view().title == name);
        return *this;
    }
    // Nothing but Play can be chosen.
    void only_play() {
        int choices = 0;
        for (const Row& row : view().rows) choices += row.kind != rb::RowKind::Fact;
        CHECK(choices == 1 && row_at_cursor() == "Play");
    }
};

}  // namespace

TEST(they_are_in_the_list_with_their_names) {
    Own psp;
    psp.fill().begin();
    CHECK(psp.number() == "4 games");
    psp.open();
    CHECK(psp.names() == Strings({"A tool", "My disc", "Other", "PicoDrive"}));
    CHECK(psp.cell_of("A tool").console == "Programs" && psp.cell_of("My disc").console == "PSP" && psp.cell_of("Other").console == "Super Nintendo");
    CHECK(psp.cell_of("My disc").onThisPs3 && psp.cell_of("Other").size == "500 B" && psp.cell_of("Other").time.empty());

    // They can't be ticked, so nothing can be done with several of them.
    CHECK(label(psp.view(), Key::Select).empty() && label(psp.view(), Key::Ok) == "Open");
    psp.press(Key::Select);
    CHECK(!psp.view().cells.at(0).selected && label(psp.view(), Key::Downloads) == "Downloads");
}

TEST(its_page_only_plays_it) {
    Own psp;
    psp.fill().begin();
    psp.open().to_page("My disc").only_play();
    CHECK(psp.view().detail == "PSP" && std::ranges::contains(psp.row_texts(), "On this PSP"));
    psp.press(Key::Ok);
    const auto disc = psp.app->take_start();
    CHECK(disc && disc->file == "ms0:/ISO/Mine.iso" && disc->kind == rb::StartKind::Disc && disc->game == "My disc");

    psp.again().open().to_page("A tool").only_play();
    CHECK(psp.view().detail == "Programs");
    psp.press(Key::Ok);
    const auto tool = psp.app->take_start();
    CHECK(tool && tool->file == "ms0:/PSP/GAME/Tool/EBOOT.PBP" && tool->kind == rb::StartKind::Homebrew && tool->apitype == 0x141 && tool->key == "game" &&
          tool->arguments == tool->file);
}

// "Play with", as for RomM's games.
TEST(a_rom_starts_in_an_emulator) {
    Own psp;
    psp.fill();
    psp.put("ms0:/PSP/GAME/RETROARCH/EBOOT.PBP", an_eboot("MG", "", "RetroArch"));
    for (const char* core : {"snes9x2005", "snes9x2002"}) {
        psp.put(std::string("ms0:/PSP/GAME/RETROARCH/cores/") + core + "_libretro.PBP", "core");
        psp.put(std::string("ms0:/PSP/GAME/RETROARCH/info/") + core + "_libretro.info", std::string("corename = \"") + core + "\"\nsupported_extensions = \"sfc|smc\"\n");
    }
    psp.begin();
    psp.open().to_page("Other").only_play();
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Play with" || psp.view().title == "Other");
    CHECK(psp.view().rows.size() >= 2 && !psp.app->take_start());
    psp.press(Key::Ok);
    const auto start = psp.app->take_start();
    CHECK(start && start->kind == rb::StartKind::RetroArch && has(start->arguments, "ms0:/ROMs/snes/Other (USA).sfc"));

    // One for this game, which stays when RomM gets the game.
    psp.press(Key::Ok).press({Key::Down, Key::Search});
    CHECK(psp.app->take_start() && std::ranges::contains(psp.row_texts(), "Always with"));
    psp.add("Other", 500, "snes", " (USA).sfc");
    psp.site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":9},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":3}])";
    psp.again();
    psp.open_platform("Super Nintendo").press(Key::Back);
    psp.open().to_page("Other");
    CHECK(std::ranges::contains(psp.row_texts(), "Always with") && std::ranges::contains(psp.row_texts(), "Delete"));
    CHECK(!has(psp.files.files.at(data + "/play-with.txt").data, "own:"));
}

TEST(savebridge_can_be_started_and_this_app_is_not_there) {
    Own psp;
    psp.put("ms0:/PSP/GAME/SaveBridge/EBOOT.PBP", an_eboot("MG", "", "SaveBridge"));
    psp.put("ms0:/PSP/GAME/ROMMBRIDGE/EBOOT.PBP", an_eboot("MG", "", "RomMBridge"));
    psp.put("ms0:/PSP/GAME/ROMMBRIDGE-SPARE/EBOOT.PBP", an_eboot("MG", "", "RomMBridge"));
    psp.put(data + "/old-version.txt", "made up");
    psp.begin();
    CHECK(psp.open().names() == Strings({"SaveBridge"}));
    psp.to_page("SaveBridge").only_play();
    psp.press(Key::Ok);
    CHECK(psp.app->take_start());
}

TEST(not_in_romm_only_when_the_lists_are_known) {
    Own psp;
    psp.fill().begin();
    psp.open();
    for (const Cell& cell : psp.games()) CHECK(cell.state == "On this PSP");
    psp.home();
    psp.lists_seen();
    psp.open();
    for (const Cell& cell : psp.games()) CHECK(cell.state == notInRomm);
    psp.to_page("My disc");
    CHECK(std::ranges::contains(psp.row_texts(), notInRomm));

    // Also without the server.
    psp.again(false).open();
    for (const Cell& cell : psp.games()) CHECK(cell.state == notInRomm);

    // A new file is only said to be missing there after another look through the list.
    psp.put("ms0:/ISO/Beta.iso", a_named_disc("Beta"));
    psp.again().open();
    CHECK(psp.names() == Strings({"A tool", "Beta", "My disc", "Other", "PicoDrive"}) && psp.cell_of("Beta").state == "On this PSP" &&
          psp.cell_of("My disc").state == notInRomm);
    CHECK(psp.to_page("Beta").view().rows.size() > 3);  // it is RomM's
}

TEST(a_console_that_the_server_does_not_have) {
    Own psp;
    psp.put("ms0:/ROMs/gba/Flash.gba", "rom");
    psp.put("ms0:/ROMs/snes/Other.sfc", "rom");
    psp.begin();
    psp.open();
    CHECK(psp.cell_of("Flash").state == notInRomm && psp.cell_of("Flash").console == "Game Boy Advance" && psp.cell_of("Other").state == "On this PSP");
}

TEST(the_filter_and_the_sort) {
    Own psp;
    psp.fill();
    psp.put("ms0:/ISO/Alpha.iso", an_iso("", 40'000));
    psp.begin();
    psp.lists_seen();
    psp.open();
    CHECK(psp.names() == Strings({"A tool", "Alpha", "My disc", "Other", "PicoDrive"}));
    psp.press(Key::Sort).go_to(notInRomm).press(Key::Ok).press(Key::Back);
    CHECK(psp.names() == Strings({"A tool", "My disc", "Other", "PicoDrive"}) && psp.view().detail == "Not in RomM: 4 games");
    psp.press(Key::Sort).go_to("Console").press(Key::Ok);
    CHECK(psp.row_texts() == Strings({"Any", "PlayStation Portable", "Super Nintendo", "Programs"}));
    psp.go_to("Programs").press(Key::Ok).press(Key::Back);
    CHECK(psp.names() == Strings({"A tool", "PicoDrive"}) && psp.view().detail == "Programs, not in RomM: 2 games");
    psp.press(Key::Sort).go_to("Clear filters").press(Key::Ok).go_to("Sort by").press(Key::Ok).go_to("Console").press(Key::Ok).press(Key::Back);
    CHECK(psp.names() == Strings({"Alpha", "My disc", "Other", "A tool", "PicoDrive"}));
}

// It was put there before RomM had it.
TEST(a_game_that_romm_gets_later_is_one_entry_and_keeps_what_was_played) {
    Own psp;
    psp.fill().begin();
    psp.lists_seen();
    for (int i = 0; i < 2; ++i) {
        psp.open().to_page("My disc").press(Key::Ok);
        CHECK(psp.app->take_start());
        psp.again();
    }
    CHECK(psp.open().names().at(0) == "My disc");  // played last

    psp.add("Mine", 1000);
    psp.site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":10},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":2}])";
    psp.again();
    psp.open_platform("PSP").press(Key::Back);
    CHECK(psp.open().names() == Strings({"Mine", "A tool", "Other", "PicoDrive"}) && psp.cell_of("Mine").state == "On this PSP");
    CHECK(std::ranges::contains(psp.to_page("Mine").row_texts(), "Delete"));
    rb::PlayedGames played;
    played.take(*rb::read_played(psp.files));
    CHECK(played.games().size() == 1 && played.games()[0].times == 2 && !has(played.games()[0].game, "own"));
}

TEST(its_own_picture_also_without_a_server) {
    for (const bool online : {true, false}) {
        Own psp;
        psp.fill().begin();
        if (!online) psp.again(false);
        psp.open().to_game("My disc");
        const std::string cover = psp.cell_of("My disc").cover;
        CHECK(!cover.empty() && psp.cell_of("My disc").coverReady);
        CHECK(psp.cell_of("Other").cover.empty() && !psp.cell_of("A tool").coverReady);

        // It is saved, also that there is none, so the game isn't read for it again.
        psp.again(online);
        int reads = 0;
        psp.files.before = [&](std::string_view call, const std::string& path) { reads += call == "read" && path == "ms0:/ISO/Mine.iso"; };
        psp.open().to_game("My disc");
        CHECK(psp.cell_of("My disc").coverReady && reads == 0);
    }
}

// The game is there all the same, and isn't read for it again.
TEST(a_picture_that_is_broken_or_huge) {
    for (const std::string& picture : {std::string("no picture"), icon + std::string(300 << 10, 'x')}) {
        Own psp;
        psp.put("ms0:/ISO/Mine.iso", a_named_disc("My disc", "", picture));
        size_t largest = 0;
        psp.packCover = [&](const std::string& file, bool&) {
            largest = std::max(largest, file.size());
            return file.starts_with(icon) ? file : std::string();
        };
        psp.begin().open().to_game("My disc");
        CHECK(!psp.cell_of("My disc").coverReady && largest < 1000);
        psp.again();
        int reads = 0;
        psp.files.before = [&](std::string_view call, const std::string& path) { reads += call == "read" && path == "ms0:/ISO/Mine.iso"; };
        psp.open().to_page("My disc").only_play();
        CHECK(!psp.view().title.empty() && reads == 0);
    }
}

TEST(one_that_goes_leaves_the_list) {
    Own psp;
    psp.fill().begin();
    psp.open().to_page("My disc");
    psp.files.files.erase("ms0:/ISO/Mine.iso");
    psp.press(Key::Ok);
    CHECK(!psp.app->take_start() && psp.view().message == gone && !std::ranges::contains(psp.row_texts(), "Play"));
    CHECK(psp.press(Key::Back).view().title == "My games" && psp.names() == Strings({"A tool", "Other", "PicoDrive"}));
    psp.files.files.erase("ms0:/ROMs/snes/Other (USA).sfc");
    CHECK(psp.again(false).number() == "2 games");
}

// A part of the stick can't be read at the start. When a list needs the scan again and it works, the rest is there.
TEST(a_scan_that_did_not_see_all) {
    Own psp;
    psp.fill();
    bool broken = true;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (broken && call == "list" && path == "ms0:/ISO") psp.files.failAt = psp.files.calls + 1;
    };
    psp.begin();
    CHECK(psp.number() == "3 games");
    broken = false;
    psp.open_platform("PSP").press(Key::Back);
    CHECK(psp.number() == "4 games");
}

TEST(they_are_there_before_the_stick_is_looked_at) {
    Own psp;
    psp.fill().begin();
    psp.end();
    bool looked = false;
    psp.files.before = [&](std::string_view call, const std::string& path) { looked = looked || (call == "list" && has(path, "ISO")); };
    psp.make();
    for (int i = 0; i < 300 && psp.view().tiles.at(0).detail.empty(); ++i) psp.app->work(Worker::Jobs);
    CHECK(psp.view().tiles.at(0).detail == "4 games" && !looked);
}

// Neither their page nor the list deletes them, and deleting others doesn't touch them. Making room is another thing: see the next test.
TEST(nothing_of_them_can_be_deleted) {
    Own psp;
    psp.fill();
    psp.put("ms0:/ISO/Alpha.iso", an_iso("", 40'000));
    for (auto& game : psp.site.games)
        if (game.name == "Alpha") game.files[0].size = 40'000;
    const auto before = psp.files.files;
    psp.begin();
    psp.lists_seen();
    for (const char* name : {"A tool", "My disc", "Other", "PicoDrive"}) {
        psp.open().to_page(name);
        for (int i = 0; i < 6; ++i) {
            psp.press(Key::Down);
            CHECK(psp.row_at_cursor() == "Play");
        }
        psp.press(Key::Select);
        CHECK(!psp.view().asks);
    }
    psp.open();
    psp.select({"A tool", "Alpha", "My disc", "Other"}).press(Key::Downloads).go_to("Delete").press(Key::Ok);
    CHECK(psp.view().asks && has(psp.view().title + psp.view().message, "Alpha"));
    psp.press({Key::Down, Key::Ok}).download();
    CHECK(!psp.holds("ms0:/ISO/Alpha.iso"));
    for (const auto& [path, file] : before)
        if (!path.starts_with(data) && path != "ms0:/ISO/Alpha.iso") CHECK(psp.files.files.at(path).data == file.data);
}

// It shows those that could be deleted by hand too, and says that they are gone for good. Never a program or a folder with other files.
TEST(making_room_offers_only_own_games) {
    Own psp;
    const std::string own = "ms0:/PSP/GAME/Mine/EBOOT.PBP";
    psp.put("ms0:/ISO/Mine.iso", a_named_disc("My disc") + std::string(400'000, 'x'));
    psp.put(own, an_eboot("ME", "", "My PS1 game") + std::string(200'000, 'x'));
    psp.put("ms0:/PSP/GAME/Tool/EBOOT.PBP", an_eboot("MG", "", "A tool"));
    psp.put("ms0:/PSP/GAME/SaveBridge/EBOOT.PBP", an_eboot("MG", "", "SaveBridge"));
    psp.put("ms0:/PSP/GAME/Extra/EBOOT.PBP", an_eboot("ME", "", "With an extra file"));
    psp.put("ms0:/PSP/GAME/Extra/readme.txt", "text");
    psp.put("ms0:/ROMs/snes/Other.sfc", "rom");
    psp.add("Large", 600'000);
    psp.files.space = rb::spareBytes + 100'000;
    const auto before = psp.files.files;
    psp.begin();
    CHECK(psp.number() == "6 games");
    psp.download_one("Large");
    CHECK(psp.view().kind == Kind::Room && psp.view().rows.size() == 2);
    for (const Row& row : psp.view().rows) CHECK(row.before == "Not on RomM" && row.tick == rb::Tick::Off);
    const Strings rows = psp.row_texts();
    for (const std::string& name : rows) psp.go_to(name).press(Key::Ok);
    psp.press(Key::Downloads);
    CHECK(psp.view().title == "Delete 2 games?");
    const View question = psp.view();
    CHECK(std::ranges::any_of(question.rows, [&](const Row& row) {
        return row.text.starts_with("Not on RomM, so gone for good: ") && has(row.text, rows.at(0)) && has(row.text, rows.at(1));
    }));
    CHECK(psp.holds(own) && psp.holds("ms0:/ISO/Mine.iso"));
    psp.press({Key::Right, Key::Ok}).download().download().pass(5);
    CHECK(!psp.holds(own) && !psp.holds("ms0:/ISO/Mine.iso") && psp.holds("ms0:/ISO/Large.iso"));
    for (const auto& [path, file] : before)
        if (!path.starts_with(data) && path != own && path != "ms0:/ISO/Mine.iso") CHECK(psp.files.files.at(path).data == file.data);
    CHECK(psp.open().names() == Strings({"A tool", "Large", "Other", "SaveBridge", "With an extra file"}));
}

// An unfinished download that waits for the network, and games that were put there while the PSP slept.
TEST(they_are_looked_for_while_a_download_waits) {
    Own psp;
    psp.begin();
    psp.download_one("Alpha");
    psp.fill().wake();
    psp.off();
    bool seen = false;
    psp.onWait = [&] {
        if (std::exchange(seen, true)) return;
        psp.settle();
        CHECK(psp.number() == "4 games" && psp.open().names() == Strings({"A tool", "My disc", "Other", "PicoDrive"}) && !psp.view().waiting);
        psp.off(false);
    };
    psp.downloads.next = {FetchEnd::Offline};
    psp.download();
    CHECK(seen && psp.holds("ms0:/ISO/Alpha.iso"));
}

// While a game really comes, the stick is for that.
TEST(they_are_not_looked_for_while_a_download_runs) {
    Own psp;
    psp.begin();
    psp.download_one("Alpha");
    psp.fill().wake();
    bool seen = false;
    int reads = 0;
    psp.files.before = [&](std::string_view, const std::string& path) { reads += !seen && path == "ms0:/ISO/Mine.iso"; };
    psp.downloads.onChunk = [&](size_t) {
        if (seen) return;
        psp.settle();
        CHECK(psp.number() != "4 games" && reads == 0);
        seen = true;
    };
    psp.download().pass(3);
    CHECK(seen && psp.number() == "5 games");
}

TEST(the_pages_lists_are_not_made_again_after_every_step) {
    Own psp;
    psp.begin();
    psp.end();
    for (int i = 0; i < 100; ++i) psp.put("ms0:/ISO/Mine " + std::to_string(i) + ".iso", a_named_disc("Disc " + std::to_string(i)));
    for (const bool ticks : {false, true}) {
        psp.files.files.erase(ownFile);
        psp.make();
        for (int i = 0; i < 300 && psp.view().tiles.at(0).detail.empty(); ++i) psp.app->work(Worker::Jobs);
        psp.app->key(Key::Ok);
        CHECK(psp.view().title == "My games");
        std::set<int> totals;
        while (psp.app->work(Worker::Jobs)) {
            totals.insert(psp.view().total);
            psp.clock += ticks;
        }
        CHECK(psp.view().total == 101 && (ticks ? totals.size() > 5 : totals.size() <= 3));
        psp.end();
    }
}

// own-games.dat is for one server at a time, and what is known of the other one's lists is forgotten.
TEST(not_in_romm_comes_back_with_the_server) {
    Own psp;
    psp.fill().begin();
    psp.lists_seen();
    CHECK(psp.open().cell_of("My disc").state == notInRomm);
    psp.end();
    rb::save_account(psp.files, {"https://other.example.com:443", "rmm_other", "device-9", std::string(32, 'a'), 40});
    psp.start();
    CHECK(psp.open().cell_of("My disc").state == "On this PSP");
    psp.end();
    rb::save_account(psp.files, {origin, oldToken, "device-7", std::string(32, 'a'), 40});
    psp.start();
    for (const char* name : {"My disc", "Other"}) CHECK(psp.open().cell_of(name).state == notInRomm);
}

TEST(not_in_romm_with_programs_only) {
    Own psp;
    psp.put("ms0:/PSP/GAME/Tool/EBOOT.PBP", an_eboot("MG", "", "A tool"));
    psp.begin();
    psp.lists_seen();
    CHECK(psp.open().cell_of("A tool").state == notInRomm);
}

// At each call for the drive after the start.
TEST(no_memory_in_a_step) {
    Own first;
    int calls = 0;
    first.begin();
    first.end();
    first.fill();
    first.files.before = [&](std::string_view, const std::string& path) { calls += !path.starts_with(data); };
    first.start();
    CHECK(calls > 10);
    for (int fail = 1; fail <= calls; ++fail) {
        Own psp;
        psp.begin();
        psp.end();
        psp.fill();
        int now = 0;
        psp.files.before = [&](std::string_view, const std::string& path) {
            if (!path.starts_with(data) && ++now == fail) throw std::bad_alloc();
        };
        psp.start().pass(25);
        CHECK(psp.number() == "4 games");
    }
}

// It stays so. Then the games in RomM's lists are looked for all the same, and what is known is saved.
TEST(memory_that_stays_short_ends_the_search) {
    for (const int what : {0, 1, 2, 3}) {
        Own psp;
        psp.fill();
        psp.site.games[0].files[0].size = 40'000;
        psp.put("ms0:/ISO/Alpha.iso", an_iso("", 40'000));
        bool isShort = true;
        int tries = 0;
        psp.files.before = [&](std::string_view call, const std::string& path) {
            if (call != "list" || path != "ms0:/ROMs/gba" || !isShort) return;
            ++tries;
            throw std::bad_alloc();
        };
        psp.begin();
        psp.lists_seen();
        psp.pass(60);
        const int before = tries;
        CHECK(before >= 3 && psp.number() == "1 game" && psp.holds(data + "/my-games-" + rb::server_mark(origin) + ".dat"));
        psp.pass(60);
        CHECK(tries == before);
        // Until something asks for it again.
        isShort = false;
        psp.pass(30);
        CHECK(psp.number() == "1 game");
        if (what == 0) psp.open();
        if (what == 1) psp.wake();
        if (what == 2) psp.download_one("Beta").download();
        if (what == 3) {
            psp.open().to_page("Alpha").go_to("Delete").press(Key::Ok).press({Key::Right, Key::Ok}).download();
            CHECK(!psp.holds("ms0:/ISO/Alpha.iso"));
        }
        psp.pass(3);
        CHECK(psp.number() == (what == 2 ? "6 games" : what == 3 ? "4 games" : "5 games"));
    }
}

// All that there is room for is kept, and the next starts have nothing to do.
TEST(what_does_not_fit_is_not_new_at_each_start) {
    Own psp;
    for (int i = 0; i < 300; ++i) psp.put("ms0:/ROMs/snes/" + std::string(4000, 'x') + std::to_string(1000 + i) + ".sfc", "rom");
    psp.begin();
    psp.lists_seen();
    psp.again();
    const std::string number = psp.number();
    CHECK(number != "300 games" && number != "No games yet");
    int writes = 0;
    psp.end();
    psp.files.before = [&](std::string_view call, const std::string& path) { writes += call == "write_atomic" && path == ownFile; };
    psp.start();
    CHECK(psp.number() == number && writes == 0);
}

TEST(a_kept_list_that_is_damaged) {
    Own psp;
    psp.fill().begin();
    psp.end();
    CHECK(psp.holds(ownFile));
    psp.put(ownFile, "nonsense");
    psp.make();
    psp.settle();
    CHECK(psp.number() == "4 games");
}

TEST_MAIN

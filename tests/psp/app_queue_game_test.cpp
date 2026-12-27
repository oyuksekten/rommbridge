// A game's page that was opened from Downloads: what it shows of a download that waits, runs or is finished, the way back, and what it
// says when the server doesn't answer or doesn't have the game any more.
#include "app_tools_psp.hpp"

#include <thread>

using Strings = std::vector<std::string>;

namespace {

const std::string gone = "This game is no longer on the server.", other = "This game is from another server.";
constexpr char queued[] = "In your downloads", again[] = "Download again";

bool shows(const Psp& psp, const std::string& text) { return has(all_text(psp.view()), text); }
bool on_page(const Psp& psp, const std::string& game) { return psp.view().kind == Kind::Game && psp.view().title == game; }
std::string chosen(const Psp& psp) { return psp.view().rows.at(static_cast<size_t>(psp.view().cursor)).text; }
// From Downloads.
void open(Psp& psp, const std::string& game) {
    psp.go_to(game);
    if (label(psp.view(), Key::Ok) != "Game page") psp.press(Key::Ok).go_to("Game page");
    psp.press(Key::Ok);
    CHECK(on_page(psp, game));
}
// These wait, the first one on top.
void queue(Psp& psp, std::initializer_list<const char*> games) {
    psp.open_library().select(games).press({Key::Downloads, Key::Ok});
    CHECK(psp.view().title == "Downloads" && psp.view().total == static_cast<int>(games.size()));
}
// Waits, also after a restart.
void pause(Psp& psp) {
    psp.press(Key::Select).download();
    CHECK(psp.view().rows.at(0).note.starts_with("Paused"));
}
void forget_lists(Psp& psp) {
    std::erase_if(psp.files.files, [](const auto& file) { return file.first.starts_with(data + "/lists/"); });
}
// The app starts without the server, so all it knows is on the drive.
void start_offline(Psp& psp, bool lists) {
    if (!lists) forget_lists(psp);
    psp.site.nets[origin] = rb::Net::Offline;
    psp.start();
    psp.to_tab("Downloads");
}

}  // namespace

// ---- The way there and back

TEST(a_finished_game) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").download();
    CHECK(label(psp.view(), Key::Ok) == "Game page" && label(psp.view(), Key::Select) == "Options");
    psp.press(Key::Ok);
    CHECK(on_page(psp, "Alpha") && shows(psp, "On this PSP") && shows(psp, again) && !shows(psp, queued));
    CHECK(psp.view().detail == "PSP" && psp.view().message.empty() && !psp.view().waiting);
    psp.press(Key::Back);
    CHECK(psp.view().title == "Downloads" && chosen(psp) == "Alpha");
    psp.press(Key::Select);
    CHECK((psp.row_texts() == Strings{"Remove from the list", "Delete from this PSP"}));
}

TEST(the_options_of_the_others_have_it) {
    Psp psp;
    psp.start();
    queue(psp, {"Alpha", "Beta"});
    CHECK(label(psp.view(), Key::Ok) == "Options");
    psp.go_to("Beta").press(Key::Ok);
    CHECK((psp.row_texts() == Strings{"Pause", "Move to the top", "Game page", "Remove from the list", "Pause all"}));
    psp.press({Key::Ok, Key::Ok});
    CHECK((psp.row_texts() == Strings{"Resume", "Move to the top", "Game page", "Remove from the list", "Pause all"}));
    psp.go_to("Game page").press(Key::Ok);
    CHECK(on_page(psp, "Beta") && row(psp.view(), queued).note == "Paused" && !shows(psp, "Download again") && !label(psp.view(), Key::Ok).empty());
    psp.press(Key::Back);
    CHECK(psp.view().title == "Downloads" && chosen(psp) == "Beta");
    // One that failed: trying again comes first.
    psp.downloads.refuses[rb::file_address(origin, 11, 110, "Alpha.iso")] = FetchEnd::Changed;
    psp.download();
    psp.go_to("Alpha").press(Key::Ok);
    CHECK(psp.row_texts().at(0) == "Try again" && std::ranges::contains(psp.row_texts(), "Game page"));
    psp.go_to("Game page").press(Key::Ok);
    CHECK(on_page(psp, "Alpha"));
}

TEST(the_list_stays_where_it_was) {
    Psp psp;
    for (const char* name : {"Pi", "Rho", "Sigma", "Tau", "Upsilon"}) psp.add(name, 1000);
    psp.start();
    queue(psp, {"Alpha", "Beta", "Gamma", "Pi", "Rho", "Sigma", "Tau", "Upsilon"});
    psp.go_to("Tau").press(Key::Up);
    const View before = psp.view();
    CHECK(before.first > 0 && chosen(psp) == "Sigma");
    for (const Key way : {Key::Back, Key::Downloads, Key::Ok}) {
        psp.press(Key::Ok).go_to("Game page").press(Key::Ok);
        CHECK(on_page(psp, "Sigma") && label(psp.view(), way) != "");
        psp.press(way);
        CHECK(psp.view() == before);
    }
    // L and R don't leave a game's page.
    open(psp, "Sigma");
    for (const Key key : {Key::NextTab, Key::PreviousTab}) {
        psp.press(key);
        CHECK(on_page(psp, "Sigma"));
    }
}

// What was open under Home is another page.
TEST(the_library_stays_as_it_was) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").press({Key::Back, Key::Back});
    psp.to_game("Beta").press(Key::Ok);
    const View before = psp.view();
    psp.press(Key::Downloads);
    open(psp, "Alpha");
    psp.press(Key::Back);
    CHECK(psp.view().title == "Downloads" && label(psp.view(), Key::Back) == "Back");
    psp.press(Key::Back);
    CHECK(psp.view() == before);
}

// Home still waits for its consoles.
TEST(what_home_waits_for_is_not_lost) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").download();
    forget_lists(psp);
    psp.make();
    psp.app->work(Worker::Downloads);
    psp.app->tick();
    for (const Key key : {Key::NextTab, Key::Ok}) psp.app->key(key);
    CHECK(on_page(psp, "Alpha"));
    psp.settle();
    CHECK(on_page(psp, "Alpha") && psp.view().message.empty());
    psp.press({Key::Back, Key::Back});
    CHECK(psp.view().kind == Kind::Home && psp.view().tiles.size() == 4 && !psp.view().waiting);
}

// ---- While it downloads

TEST(the_download_goes_on) {
    Psp psp;
    psp.add("Large", 200'000);
    psp.start();
    psp.download_one("Large");
    open(psp, "Large");
    const int asked = psp.site.count("rom_ids=");
    Strings said;
    psp.downloads.onChunk = [&](size_t sent) {
        if (sent != 50'000 && sent != 100'000) return;
        ++psp.clock;
        psp.app->tick();
        said.push_back(row(psp.view(), queued).note);
        CHECK(!shows(psp, again) && !label(psp.view(), Key::Ok).empty());
    };
    psp.download();
    CHECK(said.size() == 2 && has(said.at(0), "25%") && has(said.at(1), "50%"));
    CHECK(on_page(psp, "Large") && shows(psp, "On this PSP") && shows(psp, again) && !shows(psp, queued));
    CHECK(psp.site.count("rom_ids=") == asked);
    psp.press(Key::Back);
    CHECK(chosen(psp) == "Large" && row(psp.view(), "Large").note.starts_with("Ready"));
}

TEST(downloading_again_goes_back_to_the_list) {
    Psp psp;
    psp.start();
    queue(psp, {"Alpha", "Beta"});
    psp.download().download().download();
    open(psp, "Beta");
    psp.go_to(again).press(Key::Ok);
    CHECK(psp.view().title == "Downloads" && chosen(psp) == "Beta" && row(psp.view(), "Beta").note == "Next");
}

// It is finished, and the player has deleted it since.
TEST(a_finished_game_that_is_not_on_the_stick) {
    for (const bool server : {true, false}) {
        Psp psp;
        psp.start();
        psp.download_one("Alpha").download();
        psp.files.files.erase("ms0:/ISO/Alpha.iso");
        if (server) psp.start().press(Key::NextTab);
        else start_offline(psp, false);
        open(psp, "Alpha");
        CHECK(!shows(psp, "On this PSP") && !shows(psp, again) && shows(psp, "Download"));
        psp.pass(3);  // the queue still has it as finished
        CHECK(!shows(psp, "On this PSP") && !shows(psp, again) && shows(psp, "Download"));
        if (server) CHECK(psp.press(Key::Ok).view().title == "Downloads" && row(psp.view(), "Alpha").note == "Next");
    }
}

// The network comes back while the stick is out, so the look that comes with the server's answer proves nothing.
TEST(a_look_without_the_stick_changes_nothing) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").download();
    psp.files.files.erase("ms0:/ISO/Alpha.iso");
    start_offline(psp, false);
    open(psp, "Alpha");
    CHECK(!shows(psp, "On this PSP"));
    psp.files.losePowerAt = psp.files.calls + 1;
    psp.site.nets.clear();
    psp.app->network_back();
    psp.settle();
    CHECK(!shows(psp, "On this PSP"));
    psp.files.restart();
    psp.pass(3);
    CHECK(!shows(psp, "On this PSP") && shows(psp, "Download"));
}

// It finished while no list was open, and its file is gone when the page opens.
TEST(finished_under_home_and_gone_from_the_stick) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").press({Key::Back, Key::Back, Key::Back});
    CHECK(psp.view().kind == Kind::Home);
    psp.app->work(Worker::Downloads);
    CHECK(psp.holds("ms0:/ISO/Alpha.iso"));
    psp.files.files.erase("ms0:/ISO/Alpha.iso");
    psp.pass(4);
    psp.to_tab("Downloads");
    open(psp, "Alpha");
    CHECK(!shows(psp, "On this PSP"));
    psp.pass(3);
    CHECK(!shows(psp, "On this PSP") && !shows(psp, again) && shows(psp, "Download"));
}

TEST(it_finishes_while_its_page_is_open) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha");
    open(psp, "Alpha");
    CHECK(shows(psp, queued) && !shows(psp, "On this PSP"));
    psp.download();
    CHECK(shows(psp, "On this PSP") && shows(psp, again) && !shows(psp, queued));
    psp.pass(3);
    CHECK(shows(psp, "On this PSP"));
}

// A game whose folder has the id that was read from its file. After a restart the queue doesn't have that id.
TEST(a_finished_eboot) {
    for (const bool server : {true, false}) {
        Psp psp;
        const std::string eboot = an_eboot("ME", "ABCD12345", "Delta");
        psp.add("Delta", eboot.size(), "psx", ".pbp");
        psp.serve_as(psp.site.games.back(), eboot);
        psp.start();
        psp.open_library("PlayStation").press({Key::Ok, Key::Ok});
        psp.download();
        CHECK(psp.holds("ms0:/PSP/GAME/ABCD12345/EBOOT.PBP"));
        if (server) psp.start().press(Key::NextTab);
        else start_offline(psp, false);
        open(psp, "Delta");
        CHECK(shows(psp, "On this PSP") && shows(psp, " in ms0:/PSP/GAME") == false);
        CHECK(shows(psp, again) && !shows(psp, "Can't be downloaded"));
    }
}

// ---- Without the server

TEST(offline_with_the_saved_lists) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha");
    pause(psp);
    start_offline(psp, true);
    open(psp, "Alpha");
    CHECK(has(psp.view().message, "The server can't be reached") && has(psp.view().message, "saved list") && !psp.view().waiting);
    CHECK(row(psp.view(), queued).note != "" && shows(psp, "Goes to"));
    psp.press(Key::Back);
    CHECK(psp.view().title == "Downloads");
}

TEST(offline_without_them) {
    for (const bool finished : {true, false}) {
        Psp psp;
        psp.start();
        psp.download_one("Alpha");
        if (finished) psp.download();
        else pause(psp);
        start_offline(psp, false);
        open(psp, "Alpha");
        CHECK(has(psp.view().message, "The server can't be reached") && !has(psp.view().message, "saved list") && !psp.view().waiting);
        CHECK(finished ? shows(psp, "On this PSP") && shows(psp, "ISO") : shows(psp, queued) && shows(psp, "Goes to"));
        // The network is back.
        psp.site.nets.clear();
        psp.app->network_back();
        psp.settle();
        CHECK(on_page(psp, "Alpha") && psp.view().message.empty());
    }
}

// The way back works at once, and the answer that comes later changes nothing.
TEST(a_server_that_takes_long) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").download();
    psp.app->key(Key::Ok);
    CHECK(on_page(psp, "Alpha") && psp.view().waiting && has(psp.view().message, "Asking the server") && shows(psp, "On this PSP"));
    psp.site.hold = true;
    std::thread jobs([&] {
        while (psp.app->work(Worker::Jobs)) {}
    });
    {
        std::unique_lock lock(psp.site.mutex);
        psp.site.changed.wait(lock, [&] { return psp.site.held > 0; });
    }
    CHECK(on_page(psp, "Alpha") && psp.view().waiting);
    psp.app->key(Key::Back);
    CHECK(psp.view().title == "Downloads" && !psp.view().waiting);
    {
        const std::lock_guard lock(psp.site.mutex);
        psp.site.hold = false;
    }
    psp.site.changed.notify_all();
    jobs.join();
    psp.settle();
    CHECK(psp.view().title == "Downloads" && chosen(psp) == "Alpha" && psp.view().message.empty());
}

// The request is on its way when the network comes back, and fails after that.
TEST(the_network_is_back_while_it_asks) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").download();
    psp.app->key(Key::Ok);
    psp.site.nets[origin] = rb::Net::Offline;
    Held asking(psp);
    psp.app->network_back();
    asking.release();
    psp.site.nets.clear();
    psp.settle();
    CHECK(on_page(psp, "Alpha") && psp.view().message.empty() && !psp.view().waiting && shows(psp, "On this PSP"));
}

// ---- What the server says

TEST(no_longer_on_the_server) {
    for (const bool finished : {true, false}) {
        Psp psp;
        psp.start();
        psp.download_one("Alpha");
        if (finished) psp.download();
        std::erase_if(psp.site.games, [](const auto& game) { return game.name == "Alpha"; });
        open(psp, "Alpha");
        CHECK(psp.view().message == gone && !psp.view().waiting && !shows(psp, "Download again"));
        CHECK(finished ? shows(psp, "On this PSP") : shows(psp, queued));
        CHECK(label(psp.view(), Key::Ok) == (finished ? "Delete from this PSP" : "Open Downloads"));
    }
}

// Nobody can download it any more, so nothing offers that.
TEST(gone_from_the_server_and_from_the_stick) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").download();
    psp.files.files.erase("ms0:/ISO/Alpha.iso");
    std::erase_if(psp.site.games, [](const auto& game) { return game.name == "Alpha"; });
    psp.start().press(Key::NextTab);
    open(psp, "Alpha");
    for (int i = 0; i < 2; ++i) {
        CHECK(psp.view().message == gone && !psp.view().rows.empty() && !shows(psp, "On this PSP"));
        for (const Row& one : psp.view().rows) CHECK(!takes_cursor(one));
        psp.pass(3);
    }
}

// An error never makes a game gone.
TEST(an_answer_that_can_not_be_used) {
    for (const bool broken : {true, false}) {
        Psp psp;
        psp.start();
        psp.download_one("Alpha").download();
        if (broken) psp.site.monster = 11;
        else psp.site.replies["rom_ids="] = {502, "<html>"};
        open(psp, "Alpha");
        CHECK(!has(psp.view().message, "no longer") && has(psp.view().message, broken ? "can't be used" : "busy") && shows(psp, again));
    }
}

TEST(the_server_refuses_the_sign_in) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").download();
    psp.site.replies["rom_ids="] = {401, "{}"};
    psp.press(Key::Ok);
    CHECK(psp.view().kind == Kind::Pairing);
}

// Its number is another game's on this server.
TEST(a_game_from_another_server) {
    for (const bool finished : {true, false}) {
        Psp psp;
        psp.start();
        psp.download_one("Beta");
        if (finished) psp.download();
        else pause(psp);
        const std::string elsewhere = "https://other.example:443";
        psp.site.games[1].name = "Someone else's";
        rb::save_account(psp.files, {elsewhere, oldToken, "device-7", std::string(32, 'a'), 40});
        psp.start();
        psp.open_library().to_game("Someone else's").press(Key::Ok);
        const View library = psp.view();
        CHECK(!shows(psp, queued));
        psp.press(Key::Downloads);
        const int asked = psp.site.count("rom_ids=");
        open(psp, "Beta");
        CHECK(psp.view().message == other && !psp.view().waiting && psp.site.count("rom_ids=") == asked);
        CHECK(finished ? shows(psp, "On this PSP") : shows(psp, queued));
        CHECK(!shows(psp, "Download again") && psp.view().cells.at(0).cover.empty());
        psp.press({Key::Back, Key::Back});
        CHECK(psp.view() == library);
    }
}

// The size and the name of the file are others now.
TEST(the_newest_state_of_the_server) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").download();
    psp.files.files.erase("ms0:/ISO/Alpha.iso");
    psp.site.games[0].files[0].size = 3000;
    psp.site.games[0].files[0].updated = "2027-01-01";
    psp.start().press(Key::NextTab);
    open(psp, "Alpha");
    CHECK(psp.view().rows.at(0).text == "Download" && psp.view().rows.at(0).detail == "2.9 KB");
}

TEST(short_of_memory) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").download();
    psp.site.noMemoryFor = "rom_ids=";
    psp.press(Key::Ok);
    CHECK(on_page(psp, "Alpha") && !psp.view().waiting && !psp.view().message.empty() && shows(psp, "On this PSP"));
    psp.site.noMemoryFor.clear();
    CHECK(psp.press(Key::Back).view().title == "Downloads");
}

// The player has asked for it on the page under Home, and looks at another game when it starts.
TEST(a_download_of_the_library_that_starts_late) {
    for (const bool there : {false, true}) {
        Psp psp;
        psp.start();
        psp.download_one("Beta").download().press({Key::Back, Key::Back});
        psp.to_game("Alpha").press(Key::Ok);
        // It came while the page was open.
        if (there) psp.put("ms0:/ISO/Alpha.iso", an_iso(""));
        for (const Key key : {Key::Ok, Key::Downloads, Key::Ok}) psp.app->key(key);
        CHECK(on_page(psp, "Beta"));
        psp.settle();
        CHECK(on_page(psp, "Beta") && shows(psp, "On this PSP") && psp.view().message.empty() && !psp.view().waiting);
        psp.press(Key::Back);
        CHECK(psp.view().total == (there ? 1 : 2));
        psp.press(Key::Back);
        CHECK(on_page(psp, "Alpha") && shows(psp, there ? "already on this PSP" : queued));
    }
}

// Asked for from this page. It opens there, and not on the page under Home.
TEST(room_for_downloading_again) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.start();
    psp.download_one("Large").download();
    psp.fill_stick({"Own"}, 1000);
    open(psp, "Large");
    psp.go_to(again).press(Key::Ok);
    CHECK(psp.view().kind == Kind::Room);
    psp.press(Key::Back);
    CHECK(on_page(psp, "Large"));
    psp.press(Key::Ok).go_to("Own").press({Key::Ok, Key::Downloads, Key::Right, Key::Ok});
    CHECK(psp.view().title == "Downloads" && chosen(psp) == "Large");
}

TEST_MAIN

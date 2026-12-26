// What the PSP's Downloads page says and does: trying again, a stick that is out, times, keys and names.
#include "app_tools_psp.hpp"

using Strings = std::vector<std::string>;

namespace {

// Both of a PSP's drives fail, as when the stick is taken out.
void take_stick_out(Psp& psp) {
    psp.files.noDrives = {"ms0:", "ef0:"};
    psp.files.before = [&psp](std::string_view, const std::string&) { psp.files.failAt = psp.files.calls + 1; };
}
void put_stick_back(Psp& psp) {
    psp.files.noDrives = {"ef0:"};
    psp.files.before = nullptr;
    psp.files.failAt = 0;
}
constexpr char lost[] = "The memory stick isn't there. Changes aren't saved until it is back.";

std::string time_of(Psp& psp, const std::string& game) {
    psp.to_game(game);
    return psp.view().cells.at(static_cast<size_t>(psp.view().cursor)).time;
}
void choose_option(Psp& psp, const std::string& game, const std::string& option) {
    psp.go_to(game);
    psp.press(label(psp.view(), Key::Ok) == "Options" ? Key::Ok : Key::Select).go_to(option).press(Key::Ok);
}

}  // namespace

// ---- Trying again

TEST(download_again_can_be_tried_again_after_a_change_on_the_server) {
    Psp psp;
    psp.put("ms0:/ISO/Alpha.iso", std::string(1000, 'x'));
    psp.start();
    psp.downloads.refuses[rb::file_address(origin, 11, 110, "Alpha.iso")] = FetchEnd::Changed;
    psp.download_one("Alpha").download();
    CHECK(row(psp.view(), "Alpha").note.starts_with("Needs attention"));
    psp.downloads.refuses.clear();
    psp.site.games[0].files[0].updated = "2027-01-01";
    choose_option(psp, "Alpha", "Try again");
    CHECK(psp.view().title == "Downloads" && row(psp.view(), "Alpha").note == "Next");
    psp.download().download();
    CHECK(row(psp.view(), "Alpha").note.starts_with("Ready"));
    CHECK(psp.files.files.at("ms0:/ISO/Alpha.iso").data == bytes(1000, 110));
}

// The game was moved since, so this would be a second one.
TEST(download_again_is_not_tried_again_when_the_game_is_elsewhere) {
    Psp psp;
    psp.put("ms0:/ISO/Alpha.iso", an_iso(""));
    psp.start();
    psp.downloads.refuses[rb::file_address(origin, 11, 110, "Alpha.iso")] = FetchEnd::Changed;
    psp.download_one("Alpha").download();
    psp.downloads.refuses.clear();
    psp.site.games[0].files[0].updated = "2027-01-01";
    psp.files.files.erase("ms0:/ISO/Alpha.iso");
    psp.put("ms0:/ISO/CAT_PSP/Alpha.iso", an_iso(""));
    choose_option(psp, "Alpha", "Try again");
    CHECK(psp.view().title == "Nothing to download");
    psp.press(Key::Back).download().download();
    CHECK(!psp.holds("ms0:/ISO/Alpha.iso"));
}

// ---- A page for making room that was planned before the last one was confirmed

TEST(a_late_room_page_keeps_what_was_confirmed_meanwhile) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.add("Other", 300'000);
    psp.start();
    psp.download_one("Large");
    psp.fill_stick({"Own", "Rare"}, 100'000);
    psp.download();
    psp.press(Key::Ok).go_to("Try again");
    for (const Key key : {Key::Ok, Key::NextTab, Key::NextTab}) psp.app->key(key);
    psp.settle();
    while (psp.view().kind != Kind::Home) psp.press(Key::Back);
    psp.download_one("Other");
    psp.go_to("Own").press({Key::Ok, Key::Downloads, Key::Right});
    CHECK(psp.view().title == "Delete 1 game?");
    psp.app->key(Key::Ok);
    // The offer for Large opens now. Nothing can be chosen before it is planned again.
    CHECK(psp.view().kind == Kind::Room && psp.view().waiting && psp.ticked("Own.iso") == false);
    for (const Key key : {Key::Ok, Key::Downloads}) psp.app->key(key);
    CHECK(psp.view().kind == Kind::Room && row(psp.view(), "Rare").tick == rb::Tick::Off);
    CHECK(label(psp.view(), Key::Downloads).empty() && label(psp.view(), Key::Back) == "Back");
    psp.settle();
    CHECK(!psp.view().waiting && row(psp.view(), "Own").tick == rb::Tick::On && row(psp.view(), "Rare").tick == rb::Tick::Off);
    psp.go_to("Rare").press({Key::Ok, Key::Downloads});
    CHECK(psp.view().title == "Delete 2 games?" && has(all_text(psp.view()), "Own, Rare"));
    psp.press({Key::Right, Key::Ok}).download().download();
    psp.download();
    CHECK(!psp.holds("ms0:/ISO/Own.iso") && psp.view().detail == "2 ready");
}

// The question is answered while the plan for another one is being made.
TEST(a_room_page_planned_during_an_answer_is_planned_again) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.add("Other", 300'000);
    psp.start();
    psp.download_one("Large");
    psp.fill_stick({"Own", "Rare"}, 100'000);
    psp.download().press({Key::Back, Key::Back});
    psp.to_game("Other").press({Key::Ok, Key::Ok}).go_to("Own").press(Key::Ok);
    CHECK(psp.view().kind == Kind::Room);
    psp.press(Key::Back);
    psp.to_tab("Downloads");
    // Downloads is left while the server is asked about Large, and Other's page opens over the library.
    psp.press(Key::Ok).go_to("Try again");
    psp.app->key(Key::Ok);
    psp.app->key(Key::Back);
    psp.app->key(Key::Ok);
    psp.settle();
    CHECK(psp.view().kind == Kind::Room);
    psp.go_to("Own").press({Key::Ok, Key::Downloads, Key::Right, Key::Ok});
    CHECK(psp.view().kind == Kind::Room && row(psp.view(), "Own").tick == rb::Tick::On);
}

TEST(a_late_room_page_without_a_stick_can_only_be_left) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.start();
    psp.download_one("Large");
    psp.fill_stick({"Own"}, 100'000);
    psp.download();
    psp.press(Key::Ok).go_to("Try again");
    for (const Key key : {Key::Ok, Key::NextTab}) psp.app->key(key);
    psp.settle();
    take_stick_out(psp);
    psp.press(Key::PreviousTab);
    CHECK(psp.view().kind == Kind::Room && !psp.view().waiting && psp.view().message == "The memory stick isn't there.");
    psp.press({Key::Ok, Key::Downloads});
    CHECK(psp.view().kind == Kind::Room && row(psp.view(), "Own").tick == rb::Tick::Off);
    CHECK(psp.press(Key::Back).view().title == "Downloads");
    put_stick_back(psp);
}

// ---- Keys

TEST(start_never_downloads_again) {
    Psp psp;
    psp.put("ms0:/ISO/Alpha.iso", an_iso(""));
    psp.start();
    for (const char* game : {"Alpha", "Beta"}) {
        psp.open_library().to_game(game).press(Key::Ok);
        CHECK(psp.view().title == game && label(psp.view(), Key::Downloads) == "Downloads");
        psp.press(Key::Downloads);
        CHECK(psp.view().title == "Downloads" && psp.view().rows.empty());
        CHECK(psp.press(Key::Back).view().title == game);
        psp.press({Key::Back, Key::Back});
    }
}

// Each key that does something is named, except the arrows and those that move further in a list.
TEST(every_key_that_does_something_is_named) {
    const std::vector<std::pair<const char*, std::function<void(Psp&)>>> pages = {
        {"Home", [](Psp&) {}},
        {"a library", [](Psp& psp) { psp.open_library(); }},
        {"a library with a selection", [](Psp& psp) { psp.open_library().select({"Beta"}); }},
        {"a search", [](Psp& psp) { psp.open_library().press(Key::Search).type("a"); }},
        {"the order", [](Psp& psp) { psp.open_library().press(Key::Sort); }},
        {"a game", [](Psp& psp) { psp.open_library().press(Key::Ok); }},
        {"a game that is here", [](Psp& psp) { psp.open_library().to_game("Mine").press(Key::Ok); }},
        {"no downloads", [](Psp& psp) { psp.to_tab("Downloads"); }},
        {"downloads", [](Psp& psp) { psp.download_one("Alpha"); }},
        {"a finished one", [](Psp& psp) { psp.download_one("Alpha").download(); }},
        {"options", [](Psp& psp) { psp.download_one("Alpha").press(Key::Ok); }},
        {"the page of a finished one", [](Psp& psp) { psp.download_one("Alpha").download().press(Key::Ok); }},
        {"the page of a waiting one", [](Psp& psp) { psp.download_one("Alpha").press(Key::Ok).go_to("Game page").press(Key::Ok); }},
        {"the summary", [](Psp& psp) { psp.open_library().select({"Alpha", "Beta"}).press(Key::Downloads); }},
        {"room", [](Psp& psp) { psp.download_one("Large"); }},
        {"the question", [](Psp& psp) { psp.download_one("Large").press({Key::Ok, Key::Downloads}); }},
        {"settings", [](Psp& psp) { psp.to_tab("Settings"); }},
        {"folders", [](Psp& psp) { psp.to_tab("Settings").go_to("Folders").press(Key::Ok); }},
        {"one folder", [](Psp& psp) { psp.to_tab("Settings").go_to("Folders").press({Key::Ok, Key::Ok}); }},
    };
    for (const auto& [name, open] : pages) {
        const auto fresh = [&, &open = open] {
            auto psp = std::make_unique<Psp>();
            psp->add("Mine", 1000);
            psp->add("Large", 300'000);
            for (const char* more : {"Pi", "Rho", "Sigma", "Tau", "Upsilon"}) psp->add(more, 1000);  // more than one page
            psp->fill_stick({"Mine"}, 100'000);
            psp->start();
            open(*psp);
            return psp;
        };
        for (const Key key : {Key::Ok, Key::Back, Key::Select, Key::Search, Key::ChangeView, Key::Sort, Key::Downloads, Key::NextTab, Key::PreviousTab}) {
            const auto psp = fresh();
            const View before = psp->view();
            // L and R page or change the tab, so a page can have only one of the two.
            CHECK(label(before, Key::Next).empty() || label(before, Key::NextTab).empty());
            const View after = psp->press(key).view();
            const bool acts = after != before;
            const Key named = key == Key::PreviousTab ? Key::NextTab : key;
            if (acts && label(before, named).empty()) std::printf("  %s: key %d isn't named\n", name, static_cast<int>(key));
            CHECK(!acts || !label(before, named).empty());
        }
    }
}

TEST(l_and_r_page_in_a_library) {
    Psp psp;
    for (const char* name : {"Pi", "Rho", "Sigma", "Tau", "Upsilon", "Xi"}) psp.add(name, 1000);
    psp.start();
    const auto stays = [&](const std::string& title) {
        CHECK(psp.view().title == title && label(psp.view(), Key::NextTab).empty());
        for (const Key key : {Key::NextTab, Key::PreviousTab}) CHECK(psp.press(key).view().title == title);
    };
    psp.open_library();
    CHECK(label(psp.view(), Key::Next) == "Page");
    stays("PSP");
    psp.press(Key::Next);
    CHECK(psp.view().first + psp.view().cursor > 0);
    psp.press(Key::Previous);
    psp.press(Key::Ok);
    stays("Alpha");
    psp.press(Key::Back).press(Key::Search).type("a");
    stays("Search: a");
    // Over it, the tabs still go round.
    psp.press(Key::Downloads).press(Key::NextTab);
    CHECK(psp.view().title == "Settings");
    CHECK(psp.press(Key::NextTab).view().title == "Search: a");
}

// Settings has them in this order too.
TEST(the_tabs_are_named_before_the_way_back) {
    Psp psp;
    psp.start();
    for (const char* title : {"Downloads", "Settings"}) {
        psp.to_tab(title);
        Strings names;
        for (const auto& [key, name] : psp.view().keys) names.push_back(name);
        CHECK(std::ranges::find(names, "Menu") < std::ranges::find(names, "Home") && std::ranges::contains(names, "Home"));
    }
}

// ---- The stick is out

TEST(lost_changes_are_said_when_all_is_paused) {
    Psp psp;
    psp.start();
    psp.open_library().select({"Alpha", "Beta"}).press({Key::Downloads, Key::Ok});
    choose_option(psp, "Alpha", "Pause all");
    psp.download();
    CHECK(psp.view().message.empty());
    take_stick_out(psp);
    psp.download();
    choose_option(psp, "Alpha", "Remove");
    psp.download();
    CHECK(psp.view().message == lost && psp.view().warns);
    choose_option(psp, "Beta", "Remove");
    psp.download();
    CHECK(psp.view().rows.empty() && psp.view().message == lost && psp.view().warns);
    put_stick_back(psp);
    psp.pass(30).download().download();
    CHECK(psp.view().message == "No downloads yet." && !psp.view().warns);
}

TEST(lost_changes_are_said_with_only_failed_or_finished_games) {
    for (const bool failed : {true, false}) {
        Psp psp;
        psp.start();
        if (failed) psp.downloads.refuses[rb::file_address(origin, 11, 110, "Alpha.iso")] = FetchEnd::Missing;
        psp.open_library().select({"Alpha", "Beta"}).press({Key::Downloads, Key::Ok});
        psp.download().download();
        CHECK(row(psp.view(), "Alpha").note.starts_with(failed ? "Needs attention" : "Ready"));
        take_stick_out(psp);
        choose_option(psp, "Alpha", "Remove");
        psp.download();
        CHECK(psp.view().message == lost && psp.view().warns);
        put_stick_back(psp);
        psp.pass(30).download().download();
        CHECK(psp.view().message.empty());
    }
}

TEST(changes_during_a_hold_are_said_to_wait) {
    Psp psp;
    psp.start();
    psp.open_library().select({"Alpha", "Beta"}).press({Key::Downloads, Key::Ok});
    psp.app->work(Worker::Downloads);
    psp.app->hold("Battery is low. Connect the charger.");
    psp.download();
    CHECK(psp.view().message == "Battery is low. Connect the charger.");
    psp.press(Key::ChangeView);  // clears those that are finished
    CHECK(psp.view().message == "Battery is low. Connect the charger. Changes aren't saved yet." && psp.view().warns);
    psp.app->hold("");
    psp.download().download();
    CHECK(psp.view().message == "No downloads yet.");
}

// ---- Times

TEST(a_stall_does_not_change_the_expected_time) {
    Psp psp;
    psp.add("Large", 1'000'000);
    psp.add("Other", 750 * MB);
    psp.start();
    psp.download_one("Large").press({Key::Back, Key::Back});
    const auto second = [&] {
        ++psp.clock;
        psp.app->tick();
    };
    std::string before, during;
    psp.downloads.onChunk = [&](size_t sent) {
        if (sent == 0 || sent % 100'000 != 0) return;  // 100 000 bytes a second
        second();
        if (sent != 600'000) return;
        before = time_of(psp, "Other");
        for (int i = 0; i < 18; ++i) second();
        during = time_of(psp, "Other");
    };
    psp.download();
    CHECK(before.starts_with("about 2 h") && during == before && time_of(psp, "Other") == before);
}

// Its seconds without bytes leave the average one after another.
TEST(the_seconds_after_a_stall_count_no_silence) {
    for (const int endsAfter : {4, 7, 8, 9, 10, 11, 12}) {
        Psp psp;
        psp.add("Large", 300'000 + 50'000 * static_cast<uint64_t>(endsAfter));
        psp.add("Other", 750 * MB);
        psp.start();
        psp.download_one("Large").press({Key::Back, Key::Back});
        const auto second = [&] {
            ++psp.clock;
            psp.app->tick();
        };
        std::string before;
        psp.downloads.onChunk = [&](size_t sent) {
            if (sent == 0 || sent % 50'000 != 0) return;  // 50 000 bytes a second
            second();
            if (sent > 300'000) CHECK(time_of(psp, "Other") == before);
            if (sent != 300'000) return;
            before = time_of(psp, "Other");
            for (int i = 0; i < 18; ++i) second();
        };
        psp.download();
        CHECK(before.starts_with("about 4 h") && time_of(psp, "Other") == before);
    }
}

// ---- Texts

// It finished while the open search had no games yet, and its file is gone when they come.
TEST(a_search_shows_what_is_on_the_stick) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").press({Key::Back, Key::Back, Key::Back});
    psp.site.nets[origin] = rb::Net::Offline;
    psp.press(Key::Search).type("Alpha");
    CHECK(has(psp.view().message, "can't be reached"));
    psp.download().pass(1);
    CHECK(psp.holds("ms0:/ISO/Alpha.iso"));
    psp.files.files.erase("ms0:/ISO/Alpha.iso");
    psp.site.nets.clear();
    psp.app->network_back();
    psp.settle().pass(3);
    psp.to_game("Alpha");
    CHECK(!psp.view().cells.at(static_cast<size_t>(psp.view().cursor)).onThisPs3);
}

TEST(retro_games_name_their_console) {
    Psp psp;
    psp.add("Copper Kid 2", 1000, "snes", ".sfc");
    psp.start();
    psp.open_library("Super Nintendo").press({Key::Ok, Key::Ok, Key::Back, Key::Back, Key::Back});
    psp.download_one("Alpha");
    CHECK((psp.row_texts() == Strings{"Copper Kid 2 (Super Nintendo)", "Alpha"}));
    psp.go_to("Copper").press(Key::Ok);
    CHECK(psp.view().title == "Copper Kid 2 (Super Nintendo)");
    // queue.tsv doesn't have the console's name.
    psp.press(Key::Back);
    choose_option(psp, "Alpha", "Pause all");
    psp.download();
    psp.start().pass(1).press(Key::NextTab);
    CHECK((psp.row_texts() == Strings{"Copper Kid 2 (Super Nintendo)", "Alpha"}));
}

TEST(the_second_game_is_next_while_the_first_waits) {
    Psp psp;
    psp.add("Above", 200'000);
    psp.start();
    psp.open_library().select({"Above", "Beta", "Gamma"}).press({Key::Downloads, Key::Ok});
    psp.downloads.dropAfter = 100'000;
    psp.downloads.onChunk = [&](size_t) { psp.site.nets[origin] = rb::Net::Offline; };
    int seen = 0;
    psp.onWait = [&] {
        const View view = psp.view();
        CHECK(row(view, "Above").note == "Waiting, 50% is safe on the stick");
        CHECK(row(view, "Beta").note == "Next" && row(view, "Gamma").note == "Waiting");
        ++seen;
        psp.app->stop();
    };
    psp.download();
    CHECK(seen > 0);
}

TEST(the_wait_for_the_network_says_when_it_tries_again) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha");
    psp.downloads.next = {FetchEnd::Offline};
    psp.site.nets[origin] = rb::Net::Offline;
    Strings said;
    psp.onWait = [&] {
        said.push_back(psp.view().message);
        if (said.size() == 5) psp.site.nets.clear();
    };
    psp.download();
    CHECK(said.size() >= 5);
    CHECK(said.at(0) == "Waiting for the network. Trying again in 5 seconds.");
    CHECK(said.at(3) == "Waiting for the network. Trying again in 2 seconds.");
    CHECK(said.at(4) == "Waiting for the network. Trying again in 1 second.");
}

TEST(a_search_is_titled_by_its_words) {
    Psp psp;
    psp.start();
    psp.open_library().press(Key::Search).type("eta");
    CHECK(psp.view().title == "Search: eta");
    psp.press({Key::Back, Key::Back}).press(Key::Search).type("alph");
    CHECK(psp.view().title == "Search: alph");
}

TEST_MAIN

// What the app does on a PSP: its tabs, its pages, making room, and its folders.
#include "app_tools_psp.hpp"
#include "short_memory.hpp"

using Strings = std::vector<std::string>;

namespace {

bool about_a_psp(const View& view) {
    const std::string text = all_text(view);
    return !has(text, "PS3") && !has(text, "hard") && !has(text, "L1") && !has(text, "R3") && !has(text, "drive");
}
std::string size_of_file(const Psp& psp, const std::string& path) {
    return psp.holds(path) ? std::to_string(psp.files.files.at(path).data.size()) : "missing";
}

}  // namespace

// ---- The address

TEST(a_name_that_does_not_exist) {
    const std::string wrong = "This address doesn't exist. Check the spelling.";
    for (const char* address : {"rom.example.com", "https://rom.example.com", "http://rom.example.com:8080"}) {
        Psp psp(false);
        psp.site.missingNames = {"rom.example.com"};
        psp.start().pair_with(address);
        // No question about HTTP: that has the same name.
        CHECK(psp.view().title == "Your RomM server" && psp.view().message == wrong && !psp.view().waiting && psp.site.asked.size() == 1);
        CHECK(psp.press(Key::Ok).view().keyboard->text == address);
        psp.type("romm.example.com");
        CHECK(!psp.view().qr.empty() && psp.view().message != wrong);
    }
    // Without a clear answer all is as before.
    Psp psp(false);
    psp.site.nets["https://"] = rb::Net::Offline;
    psp.start().pair_with("https://rom.example.com");
    CHECK(has(psp.view().message, "can't be reached"));
    psp.pair_with("rom.example.com");
    CHECK(psp.view().title == "Use HTTP?");
}

// A name of the player's own network: the PSP can have asked a server that doesn't know it.
TEST(a_name_that_only_the_home_network_knows) {
    for (const char* address : {"https://nas", "https://romm.lan:8443"}) {
        Psp psp(false);
        psp.site.missingNames = {"nas", "romm.lan"};
        psp.start().pair_with(address);
        CHECK(has(psp.view().message, "can't be reached"));
    }
    Psp psp(false);
    psp.site.missingNames = {"nas"};
    psp.start().pair_with("nas");
    CHECK(psp.view().title == "Use HTTP?");
}

// The address was right once, so the network is at fault, or the server's name has ended.
TEST(a_name_that_is_gone_after_pairing) {
    Psp psp;
    psp.site.missingNames = {"romm.example.com"};
    CHECK(psp.start().view().message == "The server can't be reached. Check the network and the server.");
}

// ---- Covers

// The page keeps the path that RomM gave, and finds the picture under it.
TEST(webp_covers_have_pictures) {
    Psp psp;
    psp.site.games.at(0).webpCover = true;
    psp.serve();
    psp.start();
    psp.open_library().to_game("Alpha");
    const Cell cell = psp.view().cells.at(static_cast<size_t>(psp.view().cursor));
    CHECK(cell.cover.ends_with("/cover/small.webp?ts=1") && cell.coverReady);
    CHECK(has(psp.app->cover(cell.cover), "/cover/small.png?ts=1") && psp.site.count(".webp") == 0);
}

TEST(covers_are_counted_for_the_log) {
    rb::CoverCounts counts;
    CHECK(counts.take().empty());
    Psp psp;
    psp.covers = &counts;
    psp.site.replies["/covers/11.png"] = {404, ""};
    psp.start();
    psp.open_library();
    CHECK(counts.take() == "covers: 2 fetched, 1 failed, 0 offline; 0 opened, 0 not a PNG, 0 too large, 0 damaged or no memory; 0 saved, 0 not saved");
    CHECK(counts.take().empty());
    psp.site.nets[origin + "/covers/"] = rb::Net::Offline;
    psp.start();
    psp.site.nets[origin + "/covers/"] = rb::Net::Offline;
    psp.open_library();
    CHECK(counts.take().starts_with("covers: 0 fetched, 0 failed, 3 offline; "));
}

TEST(a_cover_waits_for_memory) {
    Psp psp;
    int packed = 0;
    bool full = true;
    psp.packCover = [&](const std::string& file, bool& later) {
        ++packed;
        later = full;
        return full ? "" : "packed " + file;
    };
    psp.start();
    psp.open_library();
    const std::string name = psp.view().cells.at(0).cover;
    CHECK(packed == 3 && !psp.view().cells.at(0).coverReady);
    psp.pass(9);
    CHECK(packed == 3);
    full = false;
    psp.pass(1);
    CHECK(packed == 6 && psp.view().cells.at(0).coverReady && has(psp.app->cover(name), "packed "));
    psp.pass(30);
    CHECK(packed == 6);
}

// ---- Tabs

TEST(tabs_go_round_and_there_is_no_menu) {
    Psp psp;
    psp.start();
    const auto now = [&] {
        const View view = psp.view();
        CHECK(!view.inMenu && view.menu.empty() && view.who.empty() && about_a_psp(view));
        CHECK(label(view, Key::NextTab) == "Menu");
        return view.title;
    };
    CHECK(now() == "RomMBridge");
    for (const char* title : {"Downloads", "Settings", "RomMBridge"}) CHECK((psp.press(Key::NextTab), now()) == title);
    for (const char* title : {"Settings", "Downloads", "RomMBridge"}) CHECK((psp.press(Key::PreviousTab), now()) == title);
    for (const Key key : {Key::Left, Key::Back, Key::Up}) CHECK((psp.press(key), now()) == "RomMBridge");
    for (const Key key : {Key::Left, Key::Right}) CHECK((psp.to_tab("Settings").press(key), now()) == "Settings");
    psp.press({Key::Up, Key::Left, Key::Down});  // Left hasn't opened a menu that would take Down
    CHECK(now() == "Settings" && psp.view().cursor > 0);
    CHECK((psp.press(Key::Back), now()) == "RomMBridge");
    CHECK((psp.press({Key::NextTab, Key::Back}), now()) == "RomMBridge");
}

TEST(home_shows_the_open_library_with_its_selection_again) {
    Psp psp;
    psp.start();
    psp.open_library().select({"Beta"});
    const View before = psp.view();
    CHECK(before.bar.starts_with("1 game"));
    // By the game's page, because in the library START downloads what is selected, and L and R page.
    psp.press({Key::Ok, Key::Downloads, Key::NextTab, Key::NextTab});
    CHECK(psp.view().kind == Kind::Game);
    psp.press(Key::Back);
    CHECK(psp.view() == before);
    psp.press({Key::Ok, Key::Downloads, Key::NextTab, Key::Back, Key::Back, Key::Down});  // Back in Settings goes there too
    CHECK(psp.view().cells.at(static_cast<size_t>(psp.view().cursor)).name == "Gamma");
}

TEST(tabs_do_nothing_while_pairing_or_during_a_question) {
    Psp unpaired(false);
    unpaired.start();
    const auto stays = [](Psp& psp) {
        const View before = psp.view();
        CHECK(label(before, Key::NextTab).empty());
        psp.press({Key::PreviousTab, Key::NextTab, Key::NextTab, Key::Downloads});
        CHECK(psp.view() == before && about_a_psp(before));
    };
    stays(unpaired);
    unpaired.pair_with("romm.example.com");
    CHECK(unpaired.view().kind == Kind::Pairing && unpaired.view().message == "Waiting for you to allow it");
    stays(unpaired);

    Psp psp;
    psp.start();
    psp.to_tab("Settings").go_to("Disconnect").press(Key::Ok);
    CHECK(psp.view().title == "Disconnect from RomM?");
    stays(psp);
    psp.press(Key::Back);
    CHECK(psp.view().title == "Settings");
}

// ---- Home and the library

TEST(home_has_eight_tiles_the_free_space_and_a_search) {
    Psp psp;
    std::string platforms;
    for (int i = 0; i < 10; ++i)
        platforms += (i ? "," : "") + std::string(R"({"id":2,"slug":"snes","name":"Console )") + static_cast<char>('A' + i) + R"(","rom_count":2})";
    psp.site.platforms = "[" + platforms + "]";
    psp.files.space = 640 * MB;
    psp.start();
    CHECK(psp.view().kind == Kind::Home && psp.view().tiles.size() == 8 && psp.view().total == 11);
    CHECK(psp.view().detail == "640 MB free" && psp.view().bar.empty());
    CHECK(label(psp.view(), Key::Search) == "Search all");
    psp.press(Key::Search).type("eta");
    CHECK(psp.view().kind == Kind::Library && psp.view().cells.size() == 1 && psp.view().cells[0].name == "Beta");
    CHECK(psp.view().cells[0].console == "PSP");
}

TEST(a_library_has_seven_games_and_keeps_its_view) {
    Psp psp;
    for (const char* name : {"Delta", "Epsilon", "Eta", "Iota", "Kappa", "Lambda"}) psp.add(name, 1000);
    psp.start();
    psp.open_library();
    const View covers = psp.view();
    CHECK(covers.cells.size() == 7 && covers.total == 9 && covers.detail == "9 games" && about_a_psp(covers));
    CHECK(psp.press(Key::ChangeView).view().asList != covers.asList);
    psp.start();
    psp.open_library();
    CHECK(psp.view().asList != covers.asList && psp.view().cells.size() == 7);
    // The arrows to the side go to the next letter in both.
    for (int i = 0; i < 2; ++i) {
        psp.to_game("Alpha").press(Key::Right);
        CHECK(psp.view().letter == 'B');
        psp.press(Key::Left);
        CHECK(psp.view().letter == 'A');
        psp.press(Key::ChangeView);
    }
}

TEST(a_library_shows_time_and_selection) {
    Psp psp;
    psp.site.games.clear();
    psp.add("Alpha", 750 * MB);
    psp.add("Beta", 479 * MB);
    psp.start();
    psp.open_library();
    CHECK(psp.view().bar.empty() && psp.view().cells[0].time == "about 25 min" && psp.view().cells[1].time == "about 16 min");
    psp.select({"Alpha", "Beta"});
    CHECK(psp.view().bar == "2 games, 1.2 GB" && label(psp.view(), Key::Downloads) == "Download");
}

TEST(a_measured_speed_changes_the_expected_time) {
    Psp psp;
    psp.add("Large", 900'000);
    psp.add("Other", 750 * MB);
    psp.start();
    psp.download_one("Large");
    size_t chunks = 0;
    psp.downloads.onChunk = [&](size_t) {
        if (++chunks % 20 == 0) {  // 100 000 bytes a second
            ++psp.clock;
            psp.app->tick();
        }
    };
    psp.download();
    CHECK(psp.view().rows[0].note.starts_with("Ready"));
    psp.press({Key::Back, Key::Back});
    psp.to_game("Other");
    const std::string time = psp.view().cells[static_cast<size_t>(psp.view().cursor)].time;
    CHECK(time.starts_with("about 2 h"));
}

TEST(marks_and_states_in_the_library) {
    Psp psp;
    psp.put("ms0:/ISO/Beta.iso", an_iso(""));
    psp.start();
    psp.open_library();
    CHECK(!psp.view().cells[0].onThisPs3 && psp.view().cells[1].onThisPs3 && psp.view().cells[1].state == "On this PSP");
    psp.to_game("Alpha").press({Key::Ok, Key::Ok});
    CHECK(psp.view().title == "Downloads");
    psp.press({Key::Back});
    CHECK(psp.view().title == "Alpha");
    CHECK(row(psp.view(), "In your downloads").note == "Next");
    psp.press(Key::Back);
    CHECK(psp.view().cells[0].inDownloads && psp.view().cells[0].state == "Waiting");
    psp.download();
    CHECK(psp.view().cells[0].onThisPs3);
}

TEST(sorting_works_in_the_psps_library) {
    Psp psp;
    psp.site.games[1].files[0].size = 5000;
    psp.serve();
    psp.start();
    psp.open_library().press(Key::Sort);
    CHECK(psp.view().title == "Sort and filter" && psp.view().detail == "PSP" && about_a_psp(psp.view()));
    psp.press(Key::NextTab);  // not from there
    CHECK(psp.view().title == "Sort and filter" && row(psp.view(), "Sort by").detail == "Name A-Z");
    psp.press(Key::Back).sort_by("Largest first");
    CHECK(psp.view().kind == Kind::Library && psp.view().cells.at(0).name == "Beta" && psp.view().detail == "3 games");
    // A search over all consoles has only the order, on a card.
    psp.press(Key::Back).press(Key::Search).type("a").press(Key::Sort);
    CHECK(psp.view().kind == Kind::Card && psp.view().under.size() == 1 && about_a_psp(psp.view()));
    psp.press(Key::NextTab);
    CHECK(psp.view().kind == Kind::Card);
    psp.go_to("Name Z-A").press(Key::Ok);
    CHECK(psp.view().kind == Kind::Library && psp.view().cells.at(0).name == "Gamma");
}

// ---- One game

TEST(the_page_of_a_game) {
    Psp psp;
    psp.add("Delta", 300 * MB);
    psp.start();
    psp.open_library().to_game("Delta").press(Key::Ok);
    View view = psp.view();
    CHECK(view.kind == Kind::Game && view.title == "Delta" && view.detail == "PSP" && about_a_psp(view));
    CHECK(view.rows.at(0).text == "Download" && view.rows.at(0).detail == "300 MB" && view.rows.at(1).text == "About 10 min to download" && view.cursor == 0);
    CHECK(view.rows.at(2).text == "Goes to ISO");

    psp.put("ms0:/ISO/CAT_PSP/Beta.iso", an_iso("", 200'000));
    psp.start();
    psp.open_library().to_game("Beta").press(Key::Ok);
    view = psp.view();
    CHECK(view.rows.at(1).text == "On this PSP" && view.rows[1].tone == rb::Tone::Good);
    CHECK(has(view.rows.at(2).text, " in ISO / CAT_PSP"));
    for (const Row& row : view.rows) CHECK(!has(row.text, "Download"));
    CHECK(label(view, Key::Ok) == "Delete from this PSP" && about_a_psp(view));  // it would be a second one
    psp.put("ms0:/ISO/Alpha.iso", an_iso("", 200'000));
    psp.start();
    psp.open_library().press(Key::Ok);
    CHECK(row(psp.view(), "Download again").kind == RowKind::Button);
}

TEST(a_game_that_came_meanwhile_is_not_downloaded_twice) {
    Psp psp;
    psp.start();
    psp.open_library().press(Key::Ok);
    CHECK(psp.view().title == "Alpha");
    psp.put("ms0:/ISO/Alpha.iso", an_iso(""));
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Alpha" && psp.view().message == "This game is already on this PSP.");
    CHECK(row(psp.view(), "Download again").kind == RowKind::Button);
    CHECK(psp.to_tab("Downloads").view().rows.empty());
}

TEST(a_ps1_chd_says_why_not) {
    Psp psp;
    psp.add("Delta", 1000, "psx", ".chd");
    psp.start();
    psp.open_library("PlayStation").press(Key::Ok);
    CHECK(has(all_text(psp.view()), "PS1 games need to be EBOOT.PBP on a PSP"));
    CHECK(label(psp.view(), Key::Ok).empty());
}

// ---- Downloads

TEST(one_game_goes_to_the_queue_without_a_question) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha");
    CHECK(psp.view().title == "Downloads" && psp.view().rows.size() == 1 && psp.view().detail == "1 left");
    CHECK(psp.view().kind == Kind::Downloads && psp.view().rows[0].note == "Next" && about_a_psp(psp.view()));
    psp.download();
    CHECK(psp.view().rows[0].note == "Ready, only the size was checked. Start it from Game > Memory Stick" && psp.view().rows[0].tone == rb::Tone::Good);
    CHECK(psp.holds("ms0:/ISO/Alpha.iso") && psp.view().detail == "1 ready");
}

TEST(one_selected_game_goes_there_too) {
    Psp psp;
    psp.start();
    psp.open_library().select({"Beta"}).press(Key::Downloads);
    CHECK(psp.view().title == "Downloads" && psp.row_texts() == Strings{"Beta"});
}

TEST(several_that_fit_are_shown_first) {
    Psp psp;
    psp.files.space = 2048 * MB;
    psp.add("Large", 300 * MB);
    psp.start();
    psp.open_library().select({"Alpha", "Beta", "Large"}).press(Key::Downloads);
    const View view = psp.view();
    CHECK(view.title == "Ready to download" && view.detail == "2 GB free" && view.bar == "3 games fit" && about_a_psp(view));
    CHECK(view.rows.at(0).text == "Download 3 games" && view.rows.at(0).detail == "300 MB, about 10 min" && view.cursor == 0);
    CHECK(view.rows.at(1).text == "2 small games first, then:" && view.rows.at(2).text == "Large");
    CHECK(psp.press(Key::Back).view().bar.starts_with("3 games"));
    psp.press({Key::Downloads, Key::Ok});
    CHECK(psp.view().title == "Downloads" && psp.view().rows.size() == 3);
}

TEST(options_for_each_state) {
    using enum rb::State;
    Psp psp;
    psp.start();
    psp.open_library().select({"Alpha", "Beta", "Gamma"}).press({Key::Downloads, Key::Ok});
    const auto options = [&](const std::string& game) {
        psp.go_to(game);
        const bool finished = row(psp.view(), game).note.starts_with("Ready");
        CHECK(label(psp.view(), finished ? Key::Select : Key::Ok) == "Options");
        psp.press(finished ? Key::Select : Key::Ok);
        const View view = psp.view();
        CHECK(view.title == game && view.detail == "Downloads" && about_a_psp(view));
        psp.press(Key::Back);
        CHECK(psp.view().title == "Downloads");
        Strings texts;
        for (const Row& row : view.rows) texts.push_back(row.text);
        return texts;
    };
    CHECK((options("Alpha") == Strings{"Pause", "Move to the top", "Game page", "Remove from the list", "Pause all"}));
    psp.go_to("Beta").press({Key::Ok, Key::Ok});
    CHECK(psp.view().title == "Downloads" && row(psp.view(), "Beta").note == "Paused");
    CHECK((options("Beta") == Strings{"Resume", "Move to the top", "Game page", "Remove from the list", "Pause all"}));
    psp.downloads.refuses[rb::file_address(origin, 11, 110, "Alpha.iso")] = FetchEnd::Missing;
    psp.download().download();
    CHECK(row(psp.view(), "Alpha").note.starts_with("Needs attention: ") && row(psp.view(), "Alpha").tone == rb::Tone::Warning);
    CHECK((options("Alpha") == Strings{"Try again", "Move to the top", "Game page", "Remove from the list"}));
    CHECK((options("Gamma") == Strings{"Remove from the list", "Delete from this PSP"}));
}

TEST(options_act_on_their_game) {
    Psp psp;
    psp.start();
    psp.open_library().select({"Alpha", "Beta", "Gamma"}).press({Key::Downloads, Key::Ok});
    const auto choose = [&](const std::string& game, const std::string& option) {
        psp.go_to(game).press(row(psp.view(), game).note.starts_with("Ready") ? Key::Select : Key::Ok).go_to(option).press(Key::Ok);
        CHECK(psp.view().title == "Downloads");
    };
    choose("Gamma", "Move to the top");
    CHECK((psp.row_texts() == Strings{"Gamma", "Alpha", "Beta"}));
    choose("Alpha", "Pause all");
    for (const Row& row : psp.view().rows) CHECK(row.note == "Paused");
    choose("Alpha", "Resume all");
    for (const Row& row : psp.view().rows) CHECK(row.note != "Paused");
    choose("Alpha", "Remove from the list");
    CHECK((psp.row_texts() == Strings{"Gamma", "Beta"}));
    psp.downloads.refuses[rb::file_address(origin, 12, 120, "Beta.iso")] = FetchEnd::Missing;
    psp.download().download();
    psp.downloads.refuses.clear();
    choose("Beta", "Try again");
    psp.download().download();
    CHECK(psp.view().detail == "2 ready");
    choose("Beta", "Remove from the list");
    CHECK(psp.holds("ms0:/ISO/Beta.iso"));  // a finished game stays
}

TEST(remove_deletes_an_unfinished_file) {
    Psp psp;
    psp.add("Large", 200'000);
    psp.start();
    psp.download_one("Large");
    psp.downloads.onChunk = [&](size_t sent) {
        if (sent == 100'000) psp.app->key(Key::Select);  // Square pauses it
    };
    psp.download();
    CHECK(psp.view().rows.at(0).note.starts_with("Paused, 5") && psp.holds("ms0:/ISO/Large.iso.part"));
    CHECK(label(psp.view(), Key::Select) == "Resume" && label(psp.view(), Key::Search).empty());
    psp.press(Key::Ok);
    CHECK(row(psp.view(), "Resume").detail.starts_with("goes on from 5"));
    CHECK(row(psp.view(), "Remove").detail == "deletes what was downloaded of it");
    psp.go_to("Remove").press(Key::Ok).download();
    CHECK(psp.view().rows.empty() && !psp.holds("ms0:/ISO/Large.iso.part"));
}

TEST(short_keys_on_downloads) {
    Psp psp;
    psp.start();
    psp.open_library().select({"Alpha", "Beta", "Gamma"}).press({Key::Downloads, Key::Ok});
    psp.go_to("Gamma").press(Key::Search);
    CHECK((psp.row_texts() == Strings{"Gamma", "Alpha", "Beta"}));
    psp.go_to("Beta").press(Key::Select);
    CHECK(row(psp.view(), "Beta").note == "Paused" && row(psp.view(), "Alpha").note != "Paused");
    CHECK(label(psp.view(), Key::ChangeView).empty());
    psp.download().download();
    CHECK(label(psp.view(), Key::ChangeView) == "Clear finished");
    psp.press(Key::ChangeView);
    CHECK((psp.row_texts() == Strings{"Beta"}) && psp.holds("ms0:/ISO/Alpha.iso"));
}

TEST(the_options_follow_their_game) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").press(Key::Ok);
    CHECK(psp.view().title == "Alpha" && row(psp.view(), "Pause").text == "Pause");
    psp.download();
    CHECK(psp.view().title == "Alpha" && psp.view().rows.size() == 2 && psp.view().rows[0].text == "Remove from the list");
    CHECK(psp.view().message == "Ready, only the size was checked. Start it from Game > Memory Stick.");
}

TEST(five_downloads_are_shown) {
    Psp psp;
    for (const char* name : {"Delta", "Epsilon", "Eta", "Iota"}) psp.add(name, 1000);
    psp.start();
    psp.open_library().select({"Alpha", "Beta", "Gamma", "Delta", "Epsilon", "Eta", "Iota"}).press({Key::Downloads, Key::Ok});
    CHECK(psp.view().rows.size() == 5 && psp.view().total == 7);
    psp.app->hold("Battery is low");
    CHECK(psp.view().rows.size() == 4);
}

// The queue's own words about its drive.
TEST(a_missing_drive_is_said) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha");
    psp.files.before = [&](std::string_view, const std::string& path) {
        if (path.starts_with("ms0:")) psp.files.failAt = psp.files.calls + 1;
    };
    psp.download();
    CHECK(psp.view().rows[0].note == "The memory stick isn't there" && about_a_psp(psp.view()));
    CHECK(psp.view().message == "The memory stick isn't there. Changes aren't saved until it is back." && psp.view().warns);
    psp.files.before = nullptr;
    psp.pass(60).download();
    CHECK(psp.holds("ms0:/ISO/Alpha.iso") && !psp.view().warns && psp.view().message.empty());
}

TEST(the_queues_words_about_the_stick) {
    const auto note_after = [](const std::function<void(Psp&)>& change) {
        Psp psp;
        psp.start();
        psp.download_one("Alpha");
        change(psp);
        psp.download().download();
        CHECK(about_a_psp(psp.view()) && psp.view().rows.at(0).tone == rb::Tone::Warning);
        return psp.view().rows.at(0).note;
    };
    const auto fails = [](const char* call) {
        return [call](Psp& psp) {
            psp.files.before = [&psp, call](std::string_view name, const std::string& path) {
                if (name == call && path.starts_with("ms0:/ISO/")) psp.files.failAt = psp.files.calls + 1;
            };
        };
    };
    CHECK(note_after(fails("append")) == "Needs attention: the memory stick couldn't save this game");
    CHECK(note_after([](Psp& psp) { psp.put("ms0:/ISO/Alpha.iso", an_iso("")); }) == "Needs attention: already on this PSP");
}

TEST(the_network_goes_and_comes) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha");
    psp.downloads.next = {FetchEnd::Offline};
    psp.site.nets[origin] = rb::Net::Offline;
    bool seen = false;
    psp.onWait = [&] {
        if (!has(psp.view().message, "Waiting for the network. Trying again in ")) return;
        seen = seen || (psp.view().warns && about_a_psp(psp.view()));
        psp.site.nets.clear();
    };
    psp.download();
    CHECK(seen && psp.view().rows[0].note.starts_with("Ready"));
}

// ---- Making room

TEST(room_lists_the_games_and_what_romm_has) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.add("Mine", 1000);
    psp.add("Packed", 1000, "psp", ".7z");
    psp.fill_stick({"Mine", "Packed", "Own"}, 100'000);
    psp.start();
    psp.open_library().to_game("Large").press(Key::Ok);
    psp.app->key(Key::Ok);
    psp.app->work(Worker::Jobs);  // the look at the stick
    CHECK(psp.view().kind == Kind::Room);
    CHECK(psp.view().rows.size() == 3);
    for (const Row& row : psp.view().rows) CHECK(row.before == "Checking RomM" && row.tick == rb::Tick::Off);
    psp.settle();
    const View view = psp.view();
    CHECK(view.title == "Make room" && view.bar == "Saves are kept" && about_a_psp(view));
    CHECK(row(view, "Mine").before == "Also on RomM" && row(view, "Mine").tone == rb::Tone::Good);
    CHECK(row(view, "Packed").before == "Can't be downloaded again yet" && row(view, "Own").before == "Not on RomM");
    CHECK(view.detail.starts_with("needed ") && view.detail.ends_with(", chosen 0 B"));
    CHECK(label(view, Key::Ok) == "Choose" && label(view, Key::Downloads) == "Download only what fits");
    psp.press(Key::Ok);
    CHECK(psp.view().rows[0].tick == rb::Tick::On && label(psp.view(), Key::Downloads) == "Continue");
    CHECK(psp.press(Key::Ok).view().rows[0].tick == rb::Tick::Off);
    CHECK(psp.press(Key::Back).view().title == "Large");
    psp.press({Key::Back});
    CHECK(psp.to_tab("Downloads").view().rows.empty());
}

TEST(one_question_before_games_are_deleted) {
    Psp psp;
    psp.add("Large", 1'000'000);
    psp.add("Mine", 1000);
    psp.fill_stick({"Mine", "Own", "Rare"}, 100'000);
    psp.start();
    psp.download_one("Large");
    for (const char* name : {"Mine", "Own", "Rare"}) psp.go_to(name).press(Key::Ok);
    psp.press(Key::Downloads);
    const View view = psp.view();
    CHECK(view.title == "Delete 3 games?" && view.detail.starts_with("frees 1.1 MB") && about_a_psp(view));
    CHECK(view.message == "They are deleted one by one, only when the next download needs the space. This can't be undone. Your saves are kept.");
    CHECK(view.rows.size() == 4 && view.rows[0].text == "Also on RomM: Mine");
    CHECK(view.rows[1].text == "Not on RomM, so gone for good: Own, Rare" && view.rows[1].tone == rb::Tone::Warning);
    CHECK(view.rows[2].text == "Go back" && view.rows[3].text == "Delete and download" && view.cursor == 2);

    // No, in both ways.
    for (const Key no : {Key::Ok, Key::Back}) {
        psp.press(no);
        CHECK(psp.view().kind == Kind::Room && psp.view().rows[0].tick == rb::Tick::On);
        psp.download().download();
        CHECK(!psp.ticked("ms0:/ISO/Own.iso") && psp.holds("ms0:/ISO/Own.iso") && !psp.ticked("Large"));
        psp.press(Key::Downloads);
        CHECK(psp.view().title == "Delete 3 games?");
    }
    psp.press({Key::Right, Key::Ok});
    CHECK(psp.view().title == "Downloads" && (psp.row_texts() == Strings{"Large"}) && psp.holds("ms0:/ISO/Own.iso"));
    psp.download().download();
    CHECK(size_of_file(psp, "ms0:/ISO/Large.iso") == "1000000" && psp.view().title == "Downloads");
}

TEST(only_as_many_are_deleted_as_needed) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.fill_stick({"Own", "Rare"}, 100'000);
    psp.start();
    psp.download_one("Large").go_to("Rare").press(Key::Ok).go_to("Own").press({Key::Ok, Key::Downloads, Key::Right, Key::Ok});
    psp.download().download();
    CHECK(psp.holds("ms0:/ISO/Large.iso") && !psp.holds("ms0:/ISO/Rare.iso") && psp.holds("ms0:/ISO/Own.iso"));
}

TEST(only_what_fits_in_queue_order) {
    Psp psp;
    psp.add("Large", 600'000);
    psp.add("Other", 200'000);
    psp.fill_stick({"Own"}, 300'000);
    psp.start();
    psp.open_library().select({"Alpha", "Large", "Other"}).press(Key::Downloads);
    CHECK(psp.view().kind == Kind::Room);
    psp.press(Key::Downloads);
    CHECK(psp.view().title == "Downloads" && (psp.row_texts() == Strings{"Alpha", "Other"}) && !psp.ticked("Own"));
    psp.download().download();
    CHECK(psp.holds("ms0:/ISO/Own.iso") && psp.holds("ms0:/ISO/Other.iso"));
}

TEST(nothing_fits) {
    Psp psp;
    psp.add("Large", 900'000);
    psp.fill_stick({"Own"}, 10'000);
    psp.start();
    psp.download_one("Large").press(Key::Downloads);
    CHECK(psp.view().kind == Kind::Room && psp.view().message == "None of them fits yet. Choose more games.");
    CHECK(psp.press(Key::Ok).view().message.empty());
}

TEST(a_zip_says_what_it_needs) {
    Psp psp;
    psp.add("Large", 500'000, "snes", ".zip");
    psp.fill_stick({"Own"}, 100'000);
    psp.start();
    psp.open_library("Super Nintendo").press({Key::Ok, Key::Ok});
    CHECK(psp.view().kind == Kind::Room);
    CHECK(psp.view().message == "Large needs 1.4 MB: the zip and the game in it.");
}

TEST(earlier_ticks_are_shown_and_can_be_taken_back) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.add("Other", 300'000);
    psp.fill_stick({"Own"}, 100'000, 400'000);
    psp.fill_stick({"Rare"}, 100'000, 700'000);
    psp.start();
    psp.download_one("Large").go_to("Own").press({Key::Ok, Key::Downloads, Key::Right, Key::Ok});
    CHECK(psp.view().title == "Downloads");
    psp.press({Key::Back, Key::Back});
    psp.to_game("Other").press({Key::Ok, Key::Ok});
    CHECK(row(psp.view(), "Own").tick == rb::Tick::On && row(psp.view(), "Rare").tick == rb::Tick::Off);
    psp.go_to("Own").press(Key::Ok).go_to("Rare").press({Key::Ok, Key::Downloads});
    CHECK(psp.view().title == "Delete 1 game?" && psp.view().message.starts_with("It is deleted only when"));
}

TEST(a_failed_download_gets_room_too) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.start();
    psp.download_one("Large");
    psp.fill_stick({"Own"}, 100'000);  // filled since then
    psp.download();
    CHECK(psp.view().rows[0].note.starts_with("Needs attention: not enough space, needs "));
    psp.press(Key::Ok).go_to("Try again").press(Key::Ok);
    CHECK(psp.view().kind == Kind::Room && (psp.row_texts() == Strings{"Own"}));
    psp.press({Key::Ok, Key::Downloads});
    CHECK(psp.view().title == "Delete 1 game?");
    psp.press({Key::Right, Key::Ok}).download().download();
    CHECK(psp.holds("ms0:/ISO/Large.iso") && !psp.holds("ms0:/ISO/Own.iso") && psp.view().rows.size() == 1);
}

TEST(the_server_is_asked_only_while_room_is_open_and_once) {
    Psp psp;
    psp.add("Large", 300'000);
    for (int i = 0; i < 230; ++i) psp.add("Z" + std::to_string(1000 + i), 1);
    psp.fill_stick({"Own"}, 100'000);
    psp.start();
    psp.open_library().to_game("Large").press(Key::Ok);
    const auto asked = [&] { return psp.site.count("platform_ids=5&platform_ids=10") + psp.site.count("platform_ids=10&platform_ids=5"); };
    psp.pass(30);
    CHECK(asked() == 0);
    psp.press(Key::Ok);
    CHECK(psp.view().kind == Kind::Room && asked() == 3 && row(psp.view(), "Own").before == "Not on RomM");
    psp.press({Key::Back, Key::Ok}).pass(30);
    CHECK(asked() == 3 && row(psp.view(), "Own").before == "Not on RomM");
}

TEST(the_server_is_asked_again_after_a_failure) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.fill_stick({"Own"}, 100'000);
    psp.start();
    psp.open_library().to_game("Large").press(Key::Ok);
    psp.site.replies["&order_by="] = {502, ""};  // not for the game itself: without that nothing starts
    psp.press(Key::Ok);
    CHECK(row(psp.view(), "Own").before == "Checking RomM");
    psp.press({Key::Ok, Key::Downloads});
    CHECK(has(all_text(psp.view()), "RomM isn't checked yet, so maybe gone for good: Own"));
    psp.press(Key::Back);
    psp.site.replies.clear();
    psp.pass(12);
    CHECK(row(psp.view(), "Own").before == "Not on RomM" && psp.view().rows[0].tick == rb::Tick::On);
}

TEST(a_deleted_game_loses_its_mark) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.add("Mine", 1000);
    psp.fill_stick({"Mine"}, 100'000);
    psp.start();
    psp.open_library();
    CHECK(psp.to_game("Mine").view().cells[static_cast<size_t>(psp.view().cursor)].onThisPs3);
    psp.to_game("Large").press({Key::Ok, Key::Ok, Key::Ok, Key::Downloads, Key::Right, Key::Ok}).download().download();
    CHECK(!psp.holds("ms0:/ISO/Mine.iso"));
    psp.pass(5).press({Key::Back, Key::Back});
    psp.to_game("Mine");
    CHECK(!psp.view().cells[static_cast<size_t>(psp.view().cursor)].onThisPs3);
    psp.to_game("Large");
    CHECK(psp.view().cells[static_cast<size_t>(psp.view().cursor)].onThisPs3);
}

TEST(a_deleted_game_loses_its_mark_before_the_download_ends) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.add("Mine", 1000);
    psp.fill_stick({"Mine"}, 100'000);
    psp.start();
    psp.download_one("Large").press({Key::Ok, Key::Downloads, Key::Right, Key::Ok});
    bool looked = false;
    psp.downloads.onChunk = [&](size_t sent) {
        if (sent == 0 || std::exchange(looked, true)) return;  // it is deleted only once the server sends something
        CHECK(!psp.holds("ms0:/ISO/Mine.iso"));
        psp.pass(4).press({Key::Back, Key::Back});
        psp.to_game("Mine");
        CHECK(!psp.view().cells.at(static_cast<size_t>(psp.view().cursor)).onThisPs3);
    };
    psp.download();
    CHECK(looked);
}

// ---- Hold and sleep

TEST(hold_stops_the_queue_and_it_goes_on_there) {
    Psp psp;
    psp.add("Large", 900'000);
    psp.start();
    CHECK(!psp.app->holding());
    psp.download_one("Large");
    psp.downloads.onChunk = [&](size_t sent) {
        if (sent != 400'000) return;
        psp.app->hold("Battery is low");
        CHECK(!psp.app->holding());  // not before it is saved
    };
    const uint64_t before = psp.clock;
    psp.app->work(Worker::Downloads);
    CHECK(psp.app->holding() && psp.clock <= before + 1);
    psp.pass(1);
    CHECK(psp.view().message == "Battery is low" && psp.view().warns && !psp.app->should_sleep());
    CHECK(psp.view().rows[0].note.starts_with("Stopped, 4") && has(psp.view().rows[0].note, "safe on the stick"));
    const size_t asked = psp.downloads.fetches.size();
    psp.download();
    CHECK(psp.downloads.fetches.size() == asked && psp.app->holding());

    psp.downloads.onChunk = nullptr;
    psp.app->hold("");
    CHECK(!psp.app->holding());
    psp.download();
    CHECK(psp.downloads.fetches.size() == asked + 1 && psp.downloads.fetches.back().offset >= 395'000);
    CHECK(psp.view().rows[0].note.starts_with("Ready") && psp.view().message.empty());
}

TEST(stop_is_not_undone_by_the_end_of_a_hold) {
    Psp psp;
    psp.add("Large", 900'000);
    psp.start();
    psp.download_one("Large");
    psp.downloads.onChunk = [&](size_t sent) {
        if (sent != 400'000) return;
        psp.app->hold("Battery is low");
        psp.app->stop();
        psp.app->hold("");
    };
    psp.app->work(Worker::Downloads);
    CHECK(psp.holds("ms0:/ISO/Large.iso.part") && !psp.holds("ms0:/ISO/Large.iso"));
}

TEST(should_sleep_after_the_last_game) {
    Psp psp;
    psp.start();
    CHECK(!psp.app->should_sleep());
    psp.open_library().select({"Alpha", "Beta"}).press({Key::Downloads, Key::Ok});
    CHECK(!psp.app->should_sleep());
    psp.go_to("Beta").press(Key::Select).download().download();
    CHECK(!psp.app->should_sleep());  // one is paused
    psp.press(Key::Select);
    psp.downloads.refuses[rb::file_address(origin, 12, 120, "Beta.iso")] = FetchEnd::Missing;
    psp.download().download();
    CHECK(row(psp.view(), "Beta").note.starts_with("Needs attention"));
    CHECK(psp.app->should_sleep());
    psp.app->hold("Battery is low");
    CHECK(!psp.app->should_sleep());
    psp.app->hold("");
    CHECK(psp.app->should_sleep());
    CHECK(psp.to_tab("Settings").go_to("When downloads are done").view().rows.at(1).detail == "Sleep");
    psp.press(Key::Ok);
    CHECK(row(psp.view(), "When downloads").detail == "Stay on" && !psp.app->should_sleep());
    psp.start();
    CHECK(row(psp.to_tab("Settings").view(), "When downloads").detail == "Stay on");
    psp.go_to("When downloads").press(Key::Ok);
    CHECK(!psp.app->should_sleep());  // nothing ran since this start
}

// The shell sleeps when it becomes true, so it may not change while the queue only looks for something to do.
TEST(should_sleep_stays_true_while_the_queue_looks) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").download();
    CHECK(psp.app->should_sleep());
    std::atomic<bool> over = false;
    std::thread downloads([&] {
        while (!over) psp.app->work(Worker::Downloads);
    });
    int awake = 0;
    for (int i = 0; i < 20'000; ++i) awake += !psp.app->should_sleep();
    over = true;
    downloads.join();
    CHECK(awake == 0);
    psp.press({Key::Back, Key::Back});
    psp.to_game("Beta").press({Key::Ok, Key::Ok});
    CHECK(!psp.app->should_sleep());
    psp.download();
    CHECK(psp.app->should_sleep());
}

TEST(rejoin_is_given_to_the_queue) {
    Psp psp;
    int rejoined = 0;
    psp.start();
    psp.app->rejoin_with([&] { ++rejoined; });
    psp.download_one("Alpha");
    psp.site.nets[origin] = rb::Net::Offline;
    for (int i = 0; i < 3; ++i) psp.downloads.next.push_back(FetchEnd::Offline);
    psp.onWait = [&] {
        if (rejoined > 0) psp.site.nets.clear();
        if (psp.clock > 100'000) psp.app->stop();
    };
    psp.download();
    CHECK(rejoined > 0 && psp.view().rows[0].note.starts_with("Ready"));
}

// ---- Folders and settings

TEST(folders_are_proposed_once_after_pairing) {
    Psp psp(false);
    psp.files.files.erase(foldersFile);
    psp.put("ms0:/ISO/CAT_PSP/Own.iso", an_iso(""));
    psp.site.polls = {"approved"};
    psp.start().pair_with("romm.example.com").pass(5);
    const View view = psp.view();
    CHECK(view.title == "Where games go" && view.message == "These folders were found on the memory stick." && about_a_psp(view));
    CHECK(row(view, "PSP games").detail == "ISO / CAT_PSP" && row(view, "PS1 games").detail == "PSP / GAME");
    CHECK(view.bar == "Settings can change them later" && view.detail.ends_with(" free"));
    CHECK(psp.press({Key::Back, Key::NextTab}).view().title == "Where games go");
    psp.press(Key::Ok);
    CHECK(psp.view().title == "RomMBridge" && psp.holds(foldersFile));
    CHECK(psp.start().view().title == "RomMBridge");

    psp.download_one("Alpha").download();
    CHECK(psp.holds("ms0:/ISO/CAT_PSP/Alpha.iso"));
}

TEST(damaged_folders_are_asked_for_again) {
    for (const std::string text : {"", "folders 1\ndrive\tms0:\n", "folders 2\ndrive\tms0:\nend\n", "folders 1\ndrive\txx:\nend\n"}) {
        Psp psp;
        psp.put(foldersFile, text);
        CHECK(psp.start().view().title == "Where games go");
    }
}

TEST(settings_have_their_rows) {
    Psp psp;
    psp.start();
    psp.to_tab("Settings");
    CHECK((psp.row_texts() == Strings{"RomM server", "When downloads are done", "Folders", "Show all consoles", "Disconnect from RomM", "Version"}));
    CHECK(row(psp.view(), "RomM server").detail == "romm.example.com" && psp.view().detail.ends_with(" free"));
    CHECK(row(psp.view(), "Folders").detail == "ISO and 2 more" && about_a_psp(psp.view()));
    psp.go_to("Disconnect").press(Key::Ok);
    CHECK(psp.view().message == "This PSP is signed out of romm.example.com. Games on the memory stick stay. Unfinished downloads wait until you pair again.");
}

TEST(the_network_is_chosen_in_the_shell) {
    Psp psp;
    psp.start();
    int asked = 0;
    psp.app = std::make_unique<App>(rb::Outside{psp.shared, [&] { return std::make_unique<SiteHttp>(psp.site, psp.downloads); },
                                                [&] { return psp.clock.load(); }, [&](int) { ++psp.clock; }, {1, 2, 3}, {}, {},
                                                [] { return "Home"; }, [&] { ++asked; }});
    psp.settle();
    psp.to_tab("Settings").go_to("Wi-Fi connection");
    CHECK(row(psp.view(), "Wi-Fi connection").detail == "Home");
    psp.press(Key::Ok);
    CHECK(asked == 1 && psp.view().title == "Settings");
}

TEST(a_folder_is_chosen_from_those_that_exist) {
    Psp psp;
    for (const char* path : {"ms0:/ISO/CAT_PSP/Own.iso", "ms0:/ISO/VIDEO/film.iso", "ms0:/ROMs/snes/own.sfc", "ms0:/ROMs/super/own.sfc",
                             "ms0:/PSP/GAME/CAT_PSX/SLUS00001/EBOOT.PBP", "ms0:/PSP/GAME/OWNGAME/EBOOT.PBP"})
        psp.put(path, "x");
    psp.start();
    psp.to_tab("Settings").go_to("Folders").press(Key::Ok);
    CHECK((psp.row_texts() == Strings{"PSP games", "PS1 games", "Super Nintendo"}));  // no drive: a PSP-3000 has one
    CHECK(row(psp.view(), "Super Nintendo").detail == "ROMs / snes" && about_a_psp(psp.view()));

    psp.go_to("PSP games").press(Key::Ok);
    CHECK(psp.view().title == "PSP games" && (psp.row_texts() == Strings{"ISO", "ISO / CAT_PSP"}));
    CHECK(psp.view().rows[0].tick == rb::Tick::On && psp.view().cursor == 0);
    psp.go_to("CAT_PSP").press(Key::Ok);
    CHECK(psp.view().title == "Folders" && row(psp.view(), "PSP games").detail == "ISO / CAT_PSP");
    psp.go_to("PS1 games").press(Key::Ok);
    CHECK((psp.row_texts() == Strings{"PSP / GAME", "PSP / GAME / CAT_PSX"}));
    psp.press(Key::Back).go_to("Super Nintendo").press(Key::Ok);
    CHECK((psp.row_texts() == Strings{"ROMs / snes", "ROMs / super"}));
    psp.go_to("super").press({Key::Ok, Key::Back});
    CHECK(psp.view().title == "Settings" && row(psp.view(), "Folders").detail == "ISO / CAT_PSP and 2 more");

    psp.start();
    psp.download_one("Alpha").download();
    CHECK(psp.holds("ms0:/ISO/CAT_PSP/Alpha.iso"));
    CHECK(has(psp.files.files.at(foldersFile).data, "console snes\tms0:/ROMs/super\n"));
}

TEST(a_drive_is_chosen_only_when_there_are_two) {
    Psp psp;
    psp.files.noDrives.clear();
    psp.put("ef0:/ISO/CAT_PSP/Own.iso", an_iso(""));
    psp.start();
    psp.to_tab("Settings").go_to("Folders").press(Key::Ok);
    CHECK(row(psp.view(), "Save games on").detail == "Memory stick");
    psp.go_to("Save games on").press(Key::Ok);
    CHECK(row(psp.view(), "Save games on").detail == "System Storage" && row(psp.view(), "PSP games").detail == "ISO / CAT_PSP");
    psp.press({Key::Back, Key::Back});
    psp.download_one("Alpha").download();
    CHECK(psp.holds("ef0:/ISO/CAT_PSP/Alpha.iso") && psp.view().rows[0].note.starts_with("Ready"));
}

TEST(a_changed_folder_changes_the_marks) {
    Psp psp;
    psp.put("ms0:/ISO/Alpha.iso", an_iso(""));
    psp.files.noDrives.clear();
    psp.start();
    psp.open_library();
    CHECK(psp.view().cells[0].onThisPs3);
    psp.to_tab("Settings").go_to("Folders").press(Key::Ok).go_to("Save games on").press({Key::Ok, Key::Back, Key::Back});
    CHECK(psp.view().kind == Kind::Library && !psp.view().cells[0].onThisPs3);
}

// What pairing asks and says.
TEST(pairing_on_a_psp) {
    Psp psp(false);
    psp.start();
    CHECK(label(psp.view(), Key::Ok) == "Type the address" && about_a_psp(psp.view()));
    psp.site.nets["https://"] = rb::Net::Offline;
    psp.pair_with("romm.example.com");
    CHECK(has(psp.view().message, "what the PSP ") && psp.view().cursor == 0 && about_a_psp(psp.view()));
    psp.press(Key::Back).pair_with("not an address at all");
    CHECK(has(psp.view().message, "This isn't an address the PSP can use") && about_a_psp(psp.view()));
    psp.site.nets.clear();
    psp.pair_with("romm.example.com");
    CHECK(row(psp.view(), "Scan this").kind == RowKind::Plain && !psp.view().qr.empty());
    CHECK(row(psp.view(), "Scan this").detail == psp.view().qr);  // RomM's page takes the code only from its address
    psp.site.polls = {"approved"};
    psp.pass(5);
    for (const char* title : {"RomMBridge", "Downloads", "Settings"}) CHECK(about_a_psp((psp.to_tab(title), psp.view())));
    for (const auto& [path, file] : psp.files.files) CHECK(path == accountFile || !has(file.data, newToken));
}

// ---- Threads and memory

// The look at the stick, and the server's games, can take seconds. The page stays usable meanwhile.
TEST(room_can_be_left_while_the_server_is_asked) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.fill_stick({"Own"}, 100'000);
    psp.start();
    psp.open_library().to_game("Large").press(Key::Ok);
    psp.app->key(Key::Ok);
    psp.app->work(Worker::Jobs);
    CHECK(psp.view().kind == Kind::Room);
    Held held(psp);
    psp.app->key(Key::Ok);
    CHECK(psp.view().rows[0].tick == rb::Tick::On);
    psp.app->key(Key::Back);
    CHECK(psp.view().title == "Large");
    held.release();
    CHECK(psp.settle().view().title == "Large");
}

TEST(all_threads_on_a_psp) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.fill_stick({"Own", "Rare", "Second"}, 100'000);
    psp.start();
    std::atomic<bool> over = false;
    std::vector<std::thread> threads;
    for (const Worker worker : {Worker::Jobs, Worker::Covers, Worker::Downloads})
        threads.emplace_back([&, worker] {
            while (!over)
                if (!psp.app->work(worker)) std::this_thread::yield();
        });
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    const auto until = [&](auto ready) {
        for (;;) {
            ++psp.clock;
            psp.app->tick();
            (void)psp.app->should_sleep();
            if (ready(psp.app->view())) return;
            if (std::chrono::steady_clock::now() > give_up) {
                std::printf("%s", all_text(psp.app->view()).c_str());
                CHECK(!"it took too long");
                return;
            }
            std::this_thread::yield();
        }
    };
    const auto titled = [](const char* title) { return [title](const View& view) { return view.title == title && !view.waiting; }; };
    for (const Key key : {Key::Right, Key::Ok}) psp.app->key(key);
    until([](const View& view) { return view.cells.size() == 4 && std::ranges::all_of(view.cells, &Cell::loaded); });
    for (int i = 0; i < 3; ++i) psp.app->key(Key::Down);
    psp.app->key(Key::Ok);
    until(titled("Large"));
    psp.app->key(Key::Ok);
    until([](const View& view) { return view.kind == Kind::Room; });
    psp.app->key(Key::Ok);
    until([](const View& view) { return view.rows.at(0).before == "Not on RomM"; });
    psp.app->key(Key::Downloads);
    psp.app->key(Key::Right);
    psp.app->key(Key::Ok);
    for (int i = 0; i < 10; ++i) {
        psp.app->hold("Battery is low");
        until([&](const View&) { return psp.app->holding(); });
        psp.app->hold("");
    }
    until([&](const View&) { return psp.app->should_sleep(); });
    for (int i = 0; i < 3; ++i) for (const Key key : {Key::NextTab, Key::PreviousTab}) psp.app->key(key);
    CHECK(psp.view().detail == "1 ready");
    psp.app->stop();
    over = true;
    for (std::thread& thread : threads) thread.join();
}

// Each allocation of the keys to and from the question fails once. The player has never agreed to more than what the app does.
TEST(short_memory_on_the_way_to_the_question) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.fill_stick({"Own"}, 100'000);
    psp.start();
    psp.download_one("Large").press(Key::Ok);
    const auto key_with = [&](int good, Key key) {
        const ShortMemory memory(good);
        try {
            psp.app->key(key);
        } catch (const std::bad_alloc&) {
        }
        return !ShortMemory::failed();
    };
    int good = 0;
    while (!key_with(good, Key::Downloads)) {
        const View view = psp.view();
        CHECK(view.title == "Make room" || (view.title == "Delete 1 game?" && view.cursor == 1 && view.rows.size() == 3));
        if (view.title != "Make room") psp.app->key(Key::Back);
        ++good;
    }
    CHECK(good > 5 && psp.view().title == "Delete 1 game?");
    psp.press(Key::Right);
    for (good = 0; !key_with(good, Key::Ok) && psp.view().title != "Downloads" && psp.view().title != "Large"; ++good) {
        // The question is closed, and nothing was queued: it has to be answered again.
        CHECK(psp.view().title == "Make room" || psp.view().title == "Delete 1 game?");
        if (psp.view().title == "Make room") psp.app->key(Key::Downloads);
        psp.app->key(Key::Right);
    }
    CHECK(good > 5);
    psp.pass(1);
    if (psp.view().title != "Downloads") psp.to_tab("Downloads");
    CHECK(psp.view().rows.size() == 1 && psp.holds("ms0:/ISO/Own.iso"));
}

// ---- The PSP's name

TEST(the_psp_has_its_short_name) {
    Psp psp;
    psp.start();
    CHECK(psp.view().tiles.at(1).name == "PSP");
    psp.go_to_tile("PSP").press(Key::Ok);
    CHECK(psp.view().kind == Kind::Library && psp.view().title == "PSP");
    // A name that the player gave it stays.
    Psp other;
    other.site.platforms = R"([{"id":10,"slug":"psp","name":"My PlayStation Portable","rom_count":9}])";
    other.start();
    CHECK(other.view().tiles.at(1).name == "My PlayStation Portable");
    other.press({Key::Right, Key::Ok});
    CHECK(other.view().title == "My PlayStation Portable");
}

// ---- Held keys

TEST(a_held_key_only_moves) {
    constexpr Key acts[] = {Key::Ok, Key::Back, Key::Select, Key::Search, Key::Downloads, Key::ChangeView, Key::Sort};
    Psp psp;
    for (const char* name : {"Delta", "Epsilon", "Eta", "Iota", "Kappa", "Lambda"}) psp.add(name, 1000);
    psp.start();
    const auto nothing = [&] {
        const View before = psp.view();
        for (const Key key : acts) {
            psp.app->key(key, true);
            psp.settle();
            CHECK(psp.view() == before);
        }
    };
    nothing();  // Home
    psp.open_library();
    nothing();
    psp.app->key(Key::Down, true);
    CHECK(psp.view().first + psp.view().cursor == 1);
    psp.app->key(Key::Next, true);
    CHECK(psp.view().first + psp.view().cursor > 1);
    psp.app->key(Key::Previous, true);
    const int at = psp.view().first + psp.view().cursor;
    psp.app->key(Key::NextLetter, true);
    CHECK(psp.view().first + psp.view().cursor > at);
    psp.press(Key::Ok);
    nothing();  // a game
    psp.press(Key::Back).press(Key::Search);
    CHECK(psp.view().keyboard && psp.view().keyboard->title == "Search PSP");
    nothing();
    psp.app->cancel_text();
    psp.press(Key::Downloads);
    nothing();
    psp.app->key(Key::NextTab, true);
    CHECK(psp.view().title == "Settings");
    nothing();
}

TEST_MAIN

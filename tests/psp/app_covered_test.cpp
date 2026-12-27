// Behaviour of the PSP's app that could once be broken without a failing test.
#include "app_tools_psp.hpp"

using Strings = std::vector<std::string>;

namespace {

Strings texts_of(const View& view) {
    Strings texts;
    for (const Row& row : view.rows) texts.push_back(row.text);
    return texts;
}
bool holds_row(const View& view, const std::string& text) { return std::ranges::contains(view.rows, text, &Row::text); }

}  // namespace

TEST(download_again_replaces_the_game) {
    Psp psp;
    psp.put("ms0:/ISO/Alpha.iso", std::string(1000, 'x'));
    psp.start();
    psp.open_library().press(Key::Ok).go_to("Download again").press(Key::Ok);
    CHECK(psp.view().title == "Downloads" && texts_of(psp.view()) == Strings{"Alpha"});
    psp.download().download();
    CHECK(psp.files.files.at("ms0:/ISO/Alpha.iso").data == bytes(1000, 110));
}

// Until then the server's refusal would be behind an open page that belongs to the old sign-in.
TEST(a_refused_sign_in_closes_open_pages) {
    Psp psp;
    psp.start();
    psp.downloads.refuses[rb::file_address(origin, 11, 110, "Alpha.iso")] = FetchEnd::Unauthorized;
    psp.site.replies["/api/users/me"] = {401, "{}"};
    psp.download_one("Alpha").press(Key::Ok);
    CHECK(psp.view().title == "Alpha" && psp.view().detail == "Downloads");
    psp.download().pass(2);
    CHECK(psp.view().kind == Kind::Pairing && psp.view().title == "Sign in to RomM again");
    psp.site.polls = {"approved"};
    psp.pass(6);
    CHECK(psp.view().kind == Kind::Home);
}

TEST(the_speed_and_the_time_left) {
    Psp psp;
    psp.add("Above", 1'000'000);
    psp.start();
    psp.open_library().select({"Above", "Beta"}).press({Key::Downloads, Key::Ok});
    std::string note, detail, shortly;
    psp.downloads.onChunk = [&](size_t sent) {
        if (sent == 0 || sent % 5'000 != 0) return;  // 5000 bytes a second
        ++psp.clock;
        psp.app->tick();
        if (sent != 450'000) return;
        note = psp.view().rows.at(0).note;
        detail = psp.view().detail;
    };
    psp.download();
    CHECK(note == "45%, 2 min left");                        // 550 000 bytes
    CHECK(detail == "0.00 MB/s, about 2 min left");          // and the 1000 of Beta
}

TEST(the_speed_in_megabytes) {
    Psp psp;
    psp.add("Above", 1'000'000);
    psp.start();
    psp.download_one("Above");
    std::string detail;
    psp.downloads.onChunk = [&](size_t sent) {
        if (sent == 0 || sent % 100'000 != 0) return;
        ++psp.clock;
        psp.app->tick();
        if (sent == 500'000) detail = psp.view().detail;
    };
    psp.download();
    CHECK(detail == "0.10 MB/s, less than a minute left");
}

TEST(a_retro_games_page_says_how_to_start_it) {
    Psp psp;
    psp.add("Copper Kid", 1000, "snes", ".zip");
    psp.add("Copper Kid 2", 1000, "snes", ".sfc");
    psp.start();
    psp.open_library("Super Nintendo").to_game("Copper Kid").press(Key::Ok);
    CHECK(holds_row(psp.view(), "Unpacked into ROMs / snes") && holds_row(psp.view(), "Open it in RetroArch"));
    psp.press(Key::Back);
    psp.to_game("Copper Kid 2").press(Key::Ok);
    CHECK(holds_row(psp.view(), "Goes to ROMs / snes") && holds_row(psp.view(), "Open it in RetroArch"));
}

TEST(a_psp_games_page_says_where_to_start_it) {
    Psp psp;
    psp.put("ms0:/ISO/Beta.iso", an_iso(""));
    psp.start();
    for (const char* game : {"Alpha", "Beta"}) {
        psp.open_library().to_game(game).press(Key::Ok);
        CHECK(holds_row(psp.view(), "Start it from Game > Memory Stick"));
        psp.press({Key::Back, Key::Back});
    }
}

TEST(ready_to_download_names_the_games_that_are_here) {
    Psp psp;
    psp.put("ms0:/ISO/Beta.iso", an_iso(""));
    psp.start();
    psp.open_library().select({"Alpha", "Beta", "Gamma"}).press(Key::Downloads);
    CHECK(psp.view().title == "3 games ticked");  // because Beta could be deleted
    psp.press(Key::Ok);
    CHECK(psp.view().title == "Ready to download" && psp.view().bar == "2 games fit");
    CHECK((texts_of(psp.view()) == Strings{"Download 2 games, 2 KB, less than a minute", "Will be downloaded", "Alpha", "Gamma",
                                           "Already on this PSP, will be skipped", "Beta"}));
    psp.press(Key::Ok).download().download();
    CHECK((psp.row_texts() == Strings{"Gamma", "Alpha"}) && psp.files.files.at("ms0:/ISO/Beta.iso").data == an_iso(""));
}

TEST(a_started_game_can_not_go_to_the_top) {
    Psp psp;
    psp.add("Above", 200'000);
    psp.start();
    psp.open_library().select({"Above", "Beta"}).press({Key::Downloads, Key::Ok});
    psp.go_to("Above").press(Key::Ok);
    CHECK(holds_row(psp.view(), "Move to the top"));
    bool seen = false;
    psp.downloads.onChunk = [&](size_t sent) {
        if (sent != 100'000) return;
        psp.app->tick();
        ++psp.clock;
        psp.app->tick();
        CHECK((texts_of(psp.view()) == Strings{"Pause", "Game page", "Remove from the list", "Pause all"}));
        psp.app->key(Key::Back);
        CHECK(label(psp.view(), Key::Search).empty());
        psp.app->key(Key::Search);
        CHECK(psp.row_texts().at(0) == "Above");
        seen = true;
    };
    psp.download();
    CHECK(seen);
}

TEST(home_without_a_connection) {
    Psp psp;
    psp.site.nets[origin] = rb::Net::Offline;
    psp.start();
    const View view = psp.view();
    CHECK(view.kind == Kind::Home && view.tiles.empty() && !view.waiting);
    CHECK(view.message == "The server can't be reached. Check the network and the server.");
    CHECK(label(view, Key::Ok) == "Try again" && label(view, Key::Search).empty() && label(view, Key::NextTab) == "Menu");
    psp.press(Key::Ok);
    CHECK(psp.view().tiles.empty());
    psp.site.nets.clear();
    CHECK(psp.press(Key::Ok).view().tiles.size() == 3);
}

TEST(an_empty_library_and_an_empty_search) {
    Psp psp;
    psp.start();
    psp.open_library("PlayStation");
    CHECK(psp.view().cells.empty() && psp.view().message == "This console has no games.");
    CHECK(label(psp.view(), Key::Ok) == "Try again" && label(psp.view(), Key::Select).empty());
    psp.add("Delta", 1000, "psx", ".pbp");
    CHECK(psp.press(Key::Ok).view().cells.size() == 1);
    psp.press(Key::Back);
    psp.open_library().press(Key::Search).type("nothing like this");
    CHECK(psp.view().cells.empty() && psp.view().message == "No games found.");
    CHECK(label(psp.view(), Key::Search) == "New search");
    CHECK(psp.press(Key::Back).view().cells.size() == 3);
}

TEST(downloads_go_to_the_chosen_folders) {
    Psp psp;
    psp.add("Copper Kid", 1000, "snes", ".sfc");
    psp.add("Delta", 1000, "psx", ".pbp");
    const std::string eboot = an_eboot("ME", "SLUS00002", "Delta");
    psp.site.games.back().files[0].size = eboot.size();
    psp.serve_as(psp.site.games.back(), eboot);
    psp.put("ms0:/ROMs/super/own.sfc", "x");
    psp.put("ms0:/PSP/GAME/CAT_PSX/SLUS00001/EBOOT.PBP", "x");
    psp.start();
    psp.to_tab("Settings").go_to("Folders").press(Key::Ok).go_to("PS1 games").press(Key::Ok).go_to("CAT_PSX").press(Key::Ok);
    psp.go_to("Super Nintendo").press(Key::Ok).go_to("super").press({Key::Ok, Key::Back, Key::Back});
    psp.open_library("Super Nintendo").press(Key::Ok);
    CHECK(holds_row(psp.view(), "Goes to ROMs / super"));
    psp.press(Key::Ok).download().download();
    CHECK(psp.holds("ms0:/ROMs/super/Copper Kid.sfc") && !psp.holds("ms0:/ROMs/snes/Copper Kid.sfc"));
    psp.press({Key::Back, Key::Back, Key::Back});
    psp.open_library("PlayStation").press(Key::Ok);
    CHECK(holds_row(psp.view(), "Goes to PSP / GAME / CAT_PSX"));
    psp.press(Key::Ok).download().download();
    CHECK(psp.holds("ms0:/PSP/GAME/CAT_PSX/SLUS00002/EBOOT.PBP"));
}

TEST_MAIN

// The PSP's pages about its memory stick: folders, what can be deleted, and what RomM still has. Also a PSP Go's two drives.
#include "../../core/source/folder_page.hpp"
#include "app_tools_psp.hpp"

using Strings = std::vector<std::string>;

namespace {

void fail_on(Psp& psp, const std::string& call, const std::string& path) {
    psp.files.before = [&psp, call, path](std::string_view name, const std::string& at) {
        if (name == call && at == path) psp.files.failAt = psp.files.calls + 1;
    };
}
// From a page with the tabs.
void open_folders(Psp& psp) { psp.to_tab("Settings").go_to("Folders").press(Key::Ok); }
void choose_folder(Psp& psp, const std::string& what, const std::string& folder) {
    open_folders(psp);
    psp.go_to(what).press(Key::Ok).go_to(folder).press({Key::Ok, Key::Back, Key::Back});
}
// A download that fails after half of its 200 000 bytes.
void fail_halfway(Psp& psp) {
    psp.add("Large", 200'000);
    psp.start();
    psp.download_one("Large");
    psp.downloads.dropAfter = 100'000;
    psp.downloads.onFetch = [&] {
        if (psp.downloads.fetches.size() == 2) psp.downloads.next = {FetchEnd::Missing};
    };
    psp.download();
    psp.downloads.dropAfter = 0;
    psp.downloads.onFetch = nullptr;
    CHECK(row(psp.view(), "Large").note.starts_with("Needs attention"));
    psp.press({Key::Back, Key::Back, Key::Back});
}
void try_again(Psp& psp, const std::string& game) {
    psp.to_tab("Downloads").go_to(game).press(Key::Ok).go_to("Try again").press(Key::Ok);
}

}  // namespace

// ---- Games that are there

TEST(a_retro_game_with_another_ending_is_here) {
    Psp psp;
    psp.add("Kid", 1000, "snes", ".sfc");
    psp.put("ms0:/ROMs/snes/Kid.zip", "PKxx");
    psp.start();
    psp.open_library("Super Nintendo").press(Key::Ok);
    CHECK(row(psp.view(), "On this PSP").text == "On this PSP" && label(psp.view(), Key::Ok) == "Delete from this PSP");
    for (const Row& row : psp.view().rows) CHECK(row.text != "Download again");
    psp.press(Key::Ok).download().download();
    CHECK(!psp.holds("ms0:/ROMs/snes/Kid.sfc"));

    Psp same;
    same.add("Kid", 1000, "snes", ".sfc");
    same.put("ms0:/ROMs/snes/Kid.sfc", "old");
    same.start();
    same.open_library("Super Nintendo").press(Key::Ok).go_to("Download again").press(Key::Ok).download().download();
    CHECK(same.files.files.at("ms0:/ROMs/snes/Kid.sfc").data.size() == 1000);
}

// Its folder has the id that was read from its file, which RomM doesn't give.
TEST(a_downloaded_eboot_is_here_in_the_library) {
    enum When { AtOnce, OpenedAgain, Removed, Restarted, RemovedAndRestarted, Deleted };
    for (const When when : {AtOnce, OpenedAgain, Removed, Restarted, RemovedAndRestarted, Deleted}) {
        Psp psp;
        const std::string eboot = an_eboot("ME", "ABCD12345", "Delta");
        psp.add("Delta", eboot.size(), "psx", ".pbp");
        psp.serve_as(psp.site.games.back(), eboot);
        psp.start();
        psp.open_library("PlayStation").press({Key::Ok, Key::Ok}).download();
        CHECK(psp.holds("ms0:/PSP/GAME/ABCD12345/EBOOT.PBP") && !row(psp.view(), "Delta").text.empty());
        if (when == Removed || when == RemovedAndRestarted) {
            psp.press(Key::Select).go_to("Remove from the list").press(Key::Ok);
            CHECK(psp.view().total == 0);
        }
        if (when == Restarted || when == RemovedAndRestarted) psp.start();
        else psp.press({Key::Back, Key::Back});  // the game's page, then its list
        if (when == Deleted) psp.files.files.erase("ms0:/PSP/GAME/ABCD12345/EBOOT.PBP");
        if (when != AtOnce) {
            if (when != Restarted && when != RemovedAndRestarted) psp.press(Key::Back);
            if (when == Deleted) psp.start();
            psp.open_library("PlayStation");
        }
        CHECK(psp.view().cells.at(0).name == "Delta" && psp.view().cells.at(0).onThisPs3 == (when != Deleted));
        psp.press(Key::Ok);
        CHECK(has(all_text(psp.view()), "Download again") == (when != Deleted));
        // The server's fresh answer, without the saved lists.
        if (when != RemovedAndRestarted) continue;
        std::erase_if(psp.files.files, [](const auto& file) { return file.first.starts_with(data + "/lists/"); });
        psp.start();
        psp.open_library("PlayStation");
        CHECK(psp.view().cells.at(0).onThisPs3);
    }
}

// The same when no library was open while it finished. Its id is kept at once, before it can be taken out of the list.
TEST(an_eboot_that_finished_without_a_library) {
    enum When { Usual, Cleared, Held, Unwritten, AppCloses };
    for (const When when : {Usual, Cleared, Held, Unwritten, AppCloses}) {
        Psp psp;
        const std::string eboot = an_eboot("ME", "ABCD12345", "Another Title"), ids = data + "/eboot-ids.tsv";
        psp.add("Delta", eboot.size(), "psx", ".pbp");
        psp.serve_as(psp.site.games.back(), eboot);
        psp.start();
        psp.open_library("PlayStation").press({Key::Ok, Key::Ok});
        for (int i = 0; i < 6 && psp.view().kind != Kind::Home; ++i) psp.press(Key::Back);
        CHECK(psp.view().kind == Kind::Home);
        if (when == Unwritten)
            psp.files.before = [&](std::string_view name, const std::string& path) {
                if (name == "write_atomic" && path == ids) psp.files.failAt = psp.files.calls + 1;
            };
        if (when == Held || when == AppCloses) {
            psp.app->work(Worker::Downloads);
            if (when == Held) psp.app->hold("The battery is low.");
            else ++psp.clock, psp.app->tick();
            if (when == AppCloses) psp.app->stop();
            for (int i = 0; i < 50 && psp.app->work(Worker::Jobs); ++i) {}
            CHECK(psp.files.files.contains(ids) == (when == AppCloses));
            if (when == Held) psp.app->hold("");
            if (when == AppCloses) psp.start();
        } else {
            psp.download();
        }
        CHECK(psp.holds("ms0:/PSP/GAME/ABCD12345/EBOOT.PBP"));
        if (when == Unwritten) {
            psp.pass(2);
            CHECK(!psp.files.files.contains(ids));
            const int calls = psp.files.calls;
            psp.settle();
            CHECK(psp.files.calls - calls < 5);  // not again and again
            psp.files.before = nullptr;
        }
        psp.pass(15);
        CHECK(psp.files.files.contains(ids));
        psp.to_tab("Downloads");
        if (when == Cleared) psp.press(Key::ChangeView);
        else psp.press(Key::Select).go_to("Remove from the list").press(Key::Ok);
        CHECK(psp.view().total == 0);
        psp.app->work(Worker::Downloads);  // which stores that
        psp.settle();
        psp.start();
        psp.to_tab("Downloads");
        CHECK(psp.view().total == 0);
        for (int i = 0; i < 6 && psp.view().kind != Kind::Home; ++i) psp.press(Key::Back);
        psp.open_library("PlayStation");
        CHECK(psp.view().cells.at(0).name == "Delta" && psp.view().cells.at(0).onThisPs3);
    }
}

// It finished while the open search had no games yet, and its file is gone when they come.
TEST(a_search_shows_what_is_on_the_stick) {
    Psp psp;
    psp.start();
    psp.download_one("Alpha").press({Key::Back, Key::Back, Key::Back});
    psp.site.nets[origin] = rb::Net::Offline;
    psp.press(Key::Search).type("Alpha");
    CHECK(has(psp.view().message, "can't be reached"));
    psp.app->work(Worker::Downloads);
    CHECK(psp.holds("ms0:/ISO/Alpha.iso"));
    psp.files.files.erase("ms0:/ISO/Alpha.iso");
    psp.pass(2);
    psp.site.nets.clear();
    psp.app->network_back();
    psp.settle().pass(3);
    psp.to_game("Alpha");
    CHECK(!psp.view().cells.at(static_cast<size_t>(psp.view().cursor)).onThisPs3);
}

// ---- Trying again after the folders have changed

TEST(a_failed_download_goes_on_in_its_own_folder) {
    Psp psp;
    psp.put("ms0:/ISO/CAT_PSP/Own.iso", an_iso(""));
    fail_halfway(psp);
    choose_folder(psp, "PSP games", "CAT_PSP");
    try_again(psp, "Large");
    CHECK(row(psp.view(), "Large").note == "Waiting, 50% is safe on the stick");
    const size_t asked = psp.downloads.fetches.size();
    psp.download().download();
    CHECK(psp.downloads.fetches.size() > asked && psp.downloads.fetches.at(asked).offset == 100'000);
    CHECK(psp.holds("ms0:/ISO/Large.iso") && !psp.holds("ms0:/ISO/CAT_PSP/Large.iso"));
}

TEST(trying_again_looks_at_the_downloads_own_drive) {
    for (const bool stickIsFull : {true, false}) {
        Psp psp;
        psp.files.noDrives.clear();
        psp.put("ms0:/ISO/Own.iso", an_iso("", 400'000));
        psp.put("ef0:/ISO/Other.iso", an_iso("", 400'000));
        fail_halfway(psp);
        open_folders(psp);
        psp.go_to("Save games on").press({Key::Ok, Key::Back, Key::Back});
        psp.files.freeOn[stickIsFull ? "ms0:" : "ef0:"] = rb::spareBytes + 50'000;
        try_again(psp, "Large");
        if (!stickIsFull) {
            CHECK(psp.view().kind == Kind::Downloads);
            continue;
        }
        CHECK(psp.view().kind == Kind::Room && psp.row_texts() == Strings{"Own"} && row(psp.view(), "Own").before == "Not on RomM");
        psp.press({Key::Ok, Key::Downloads, Key::Right, Key::Ok});
        CHECK(psp.view().kind == Kind::Downloads && row(psp.view(), "Large").note.starts_with("Waiting, 50%"));
        // The other pages are still about the drive that was chosen.
        psp.press(Key::Back);
        psp.to_tab("RomMBridge").open_library();
        CHECK(!psp.view().cells.at(0).onThisPs3);
    }
}

// ---- The file with the folders

TEST(folders_that_can_not_be_read_are_not_asked_for_again) {
    Psp psp;
    const std::string chosen = "folders 1\ndrive\tms0:\ndiscs\tms0:/ISO/CAT_PSP\nend\n";
    psp.put(foldersFile, chosen);
    psp.put("ms0:/ISO/CAT_PSP/Own.iso", an_iso(""));
    fail_on(psp, "read", foldersFile);
    psp.start();
    CHECK(psp.view().title == "RomMBridge" && psp.view().tiles.size() == 4);
    psp.open_library().press(Key::Ok);
    CHECK(row(psp.view(), "Goes to").text == "Goes to ISO");
    CHECK(psp.files.files.at(foldersFile).data == chosen);
    psp.files.before = nullptr;
    psp.press({Key::Back, Key::Back});
    open_folders(psp);  // it is read once more
    CHECK(row(psp.view(), "PSP games").detail == "ISO / CAT_PSP" && psp.files.files.at(foldersFile).data == chosen);
    psp.press(Key::Back);
    CHECK(row(psp.view(), "Folders").detail == "ISO / CAT_PSP and 2 more");
}

TEST(a_file_that_can_not_be_read_is_not_replaced) {
    Psp psp;
    const std::string chosen = "folders 1\ndrive\tms0:\nps1\tms0:/PSP/GAME/CAT_PSX\nend\n";
    psp.put(foldersFile, chosen);
    psp.put("ms0:/ISO/CAT_PSP/Own.iso", an_iso(""));
    fail_on(psp, "read", foldersFile);
    psp.start();
    open_folders(psp);
    psp.go_to("PSP games").press(Key::Ok).go_to("CAT_PSP").press(Key::Ok);
    CHECK(psp.view().message == "The folders couldn't be saved. They are used until RomMBridge is closed.");
    CHECK(row(psp.view(), "PSP games").detail == "ISO / CAT_PSP" && psp.files.files.at(foldersFile).data == chosen);
    // As it says, also when the file can be read later.
    psp.files.before = nullptr;
    psp.press(Key::Back);
    open_folders(psp);
    CHECK(row(psp.view(), "PSP games").detail == "ISO / CAT_PSP");
    psp.go_to("PSP games").press(Key::Ok).go_to("ISO").press(Key::Ok);
    CHECK(has(psp.view().message, "couldn't be saved") && psp.files.files.at(foldersFile).data == chosen);
    psp.start();
    CHECK(psp.view().title == "RomMBridge");
    open_folders(psp);
    CHECK(row(psp.view(), "PS1 games").detail == "PSP / GAME / CAT_PSX");
}

TEST(saved_folders_always_have_their_drive) {
    MemoryFiles files;
    bool unread = false;
    CHECK(rb::save_folders(files, {.retro = {}, .discs = "ms0:/ISO/CAT_PSP"}));
    const auto read = rb::load_folders(files, unread);
    CHECK(read && read->drive == "ms0:" && read->discs == "ms0:/ISO/CAT_PSP" && !unread);
}

TEST(folders_that_can_not_be_saved_are_told) {
    const std::string said = "The folders couldn't be saved. They are used until RomMBridge is closed.";
    Psp psp;
    psp.put("ms0:/ISO/CAT_PSP/Own.iso", an_iso(""));
    psp.start();
    fail_on(psp, "write_atomic", foldersFile);
    open_folders(psp);
    psp.go_to("PSP games").press(Key::Ok).go_to("CAT_PSP").press(Key::Ok);
    CHECK(psp.view().title == "Folders" && psp.view().message == said && row(psp.view(), "PSP games").detail == "ISO / CAT_PSP");
    psp.files.before = nullptr;
    psp.go_to("PSP games").press(Key::Ok).go_to("CAT_PSP").press(Key::Ok);
    CHECK(psp.view().title == "Folders" && psp.view().message.empty());

    Psp first;
    first.files.files.erase(foldersFile);
    first.start();
    CHECK(first.view().title == "Where games go");
    fail_on(first, "write_atomic", foldersFile);
    first.press(Key::Ok);
    CHECK(first.view().kind == Kind::Home && first.view().message == said);
}

TEST(the_first_page_says_when_nothing_was_looked_up) {
    rb::FirstFoldersPage page([](rb::Folders) {});
    page.fail("Out of memory");
    CHECK(page.page().message == "The memory stick couldn't be looked at. These are the usual folders.");
    CHECK(!page.waiting() && page.page().rows.at(0).detail == "ISO");
    page.fill({.retro = {}, .drive = "ms0:", .discs = "ms0:/ISO/CAT_PSP"});
    CHECK(page.page().message == "These folders were found on the memory stick.");
}

TEST(another_drive_is_told_and_the_cursor_keeps_its_row) {
    Psp psp;
    psp.files.noDrives.clear();
    psp.put("ef0:/ISO/CAT_PSP/Own.iso", an_iso(""));
    psp.start();
    psp.to_tab("Settings").go_to("Folders");
    psp.app->key(Key::Ok);
    psp.app->key(Key::Down);
    CHECK(psp.view().rows.at(static_cast<size_t>(psp.view().cursor)).text == "PS1 games");
    psp.settle();
    CHECK(psp.view().rows.at(0).text == "Save games on");
    CHECK(psp.view().rows.at(static_cast<size_t>(psp.view().cursor)).text == "PS1 games" && psp.view().message.empty());
    psp.go_to("Save games on").press(Key::Ok);
    CHECK(psp.view().message == "The folders were looked up again in the System Storage.");
    CHECK(psp.view().rows.at(static_cast<size_t>(psp.view().cursor)).text == "Save games on");
    psp.press(Key::Ok);
    CHECK(psp.view().message == "The folders were looked up again on the memory stick.");
}

TEST(texts_name_the_drive_of_a_psp_go) {
    const std::string before = rb::data_folder();
    rb::set_data_folder("ef0:/PSP/GAME/ROMMBRIDGE/data");
    {
        rb::FirstFoldersPage page([](rb::Folders) {});
        CHECK(page.page().message == "Looking at the System Storage");
        page.fail("Out of memory");
        CHECK(page.page().message == "The System Storage couldn't be looked at. These are the usual folders.");
        page.fill({.retro = {}, .drive = "ef0:"});
        CHECK(page.page().message == "These folders were found in the System Storage.");
    }
    rb::set_data_folder(before);
}

// The game's own drive counts, and not the one that the app is on.
TEST(a_failed_download_names_its_own_drive) {
    for (const std::string drive : {"ms0:", "ef0:"}) {
        Psp psp;
        psp.files.noDrives.clear();
        psp.put("ef0:/ISO/Other.iso", an_iso(""));
        psp.start();
        open_folders(psp);
        if (drive == "ef0:") psp.go_to("Save games on").press(Key::Ok);
        psp.press({Key::Back, Key::Back});
        psp.files.before = [&](std::string_view name, const std::string& path) {
            if (name == "append" && path.starts_with(drive + "/ISO/")) psp.files.failAt = psp.files.calls + 1;
        };
        psp.download_one("Alpha");
        for (int i = 0; i < 20; ++i) psp.download();
        const std::string where = drive == "ef0:" ? "System Storage" : "memory stick";
        CHECK(psp.view().rows.at(0).note == "Needs attention: the " + where + " couldn't save this game");
    }
}

// ---- What RomM still has

TEST(games_that_can_not_be_read_do_not_stop_the_check) {
    for (const int unread : {3, 25}) {
        Psp psp;
        psp.add("Large", 300'000);
        std::set<int> lost;
        for (int i = 0; i < unread; ++i) {
            lost.insert(11 + static_cast<int>(psp.site.games.size()));
            psp.add("Lost " + std::to_string(100 + i), 1000);
        }
        psp.add("Mine", 1000);
        psp.fill_stick({"Mine", "Own", "Lost 101"}, 100'000);
        psp.start();
        psp.open_library().to_game("Large").press(Key::Ok);
        psp.site.monsters = lost;
        psp.press(Key::Ok).pass(60);
        CHECK(psp.view().kind == Kind::Room);
        CHECK(row(psp.view(), "Mine").before == "Also on RomM");
        // One of those could be it.
        CHECK(row(psp.view(), "Own").before == "Checking RomM" && row(psp.view(), "Lost 101").before == "Checking RomM");
        const int asked = psp.site.count("/api/roms?");
        psp.pass(60);
        CHECK(psp.site.count("/api/roms?") == asked);
    }
}

TEST(what_romm_has_is_asked_again_after_an_hour) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.fill_stick({"Own"}, 100'000);
    psp.start();
    psp.download_one("Large");
    CHECK(psp.view().kind == Kind::Room && row(psp.view(), "Own").before == "Not on RomM");
    psp.press(Key::Back);
    psp.add("Own", 1000);
    psp.clock += 1800;
    CHECK(row(psp.press(Key::Ok).view(), "Own").before == "Not on RomM");
    psp.press(Key::Back);
    psp.clock += 1801;
    psp.app->tick();
    psp.app->key(Key::Ok);
    psp.app->work(Worker::Jobs);
    CHECK(psp.view().kind == Kind::Room && row(psp.view(), "Own").before == "Checking RomM");
    psp.settle();
    CHECK(row(psp.view(), "Own").before == "Also on RomM");
}

// Nobody can be asked which consoles there are, so nothing is known, and no longer what was known hours ago.
TEST(old_answers_are_not_shown_without_consoles) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.add("Own", 1000);
    psp.start();
    psp.downloads.refuses[rb::file_address(origin, 14, 140, "Large.iso")] = FetchEnd::Missing;
    psp.download_one("Large").download();
    psp.downloads.refuses.clear();
    psp.fill_stick({"Own"}, 100'000);
    try_again(psp, "Large");
    CHECK(psp.view().kind == Kind::Room && row(psp.view(), "Own").before == "Also on RomM");
    psp.press(Key::Back);
    psp.to_tab("Settings").go_to("Disconnect").press({Key::Ok, Key::Right, Key::Ok});
    psp.site.nets[origin + "/api/platforms"] = rb::Net::Offline;
    psp.site.polls = {"approved"};
    psp.pair_with("romm.example.com").pass(6);
    CHECK(psp.view().kind == Kind::Home && psp.view().tiles.size() == 1);
    psp.clock += 7200;
    psp.app->tick();
    try_again(psp, "Large");
    CHECK(psp.view().kind == Kind::Room && row(psp.view(), "Own").before == "Checking RomM");
}

// ---- The question

namespace {

std::string at_cursor(const Psp& psp) { return psp.view().rows.at(static_cast<size_t>(psp.view().cursor)).text; }
// The question about so many games that aren't on RomM.
void ask_about(Psp& psp, int games) {
    psp.add("Large", 7'000'000);
    for (int i = 0; i < games; ++i)
        psp.put("ms0:/ISO/Silver Kid, the long way back " + std::to_string(10 + i) + ".iso", an_iso("", 7'200'000 / static_cast<size_t>(games)));
    psp.files.space = rb::spareBytes + 100'000;
    psp.start();
    psp.download_one("Large");
    for (int i = 0; i < games; ++i) psp.press({Key::Ok, Key::Down});
    psp.press(Key::Downloads);
    CHECK(psp.view().title == "Delete " + std::to_string(games) + (games == 1 ? " game?" : " games?"));
}

}  // namespace

TEST(paging_and_held_keys_stop_at_go_back) {
    for (const int games : {12, 2}) {
        const std::vector<std::function<void(Psp&)>> ways = {
            [](Psp& psp) { psp.press(Key::Next); },
            [](Psp& psp) { psp.app->key(Key::Down, true); },
            [](Psp& psp) { psp.app->key(Key::Right, true); },
        };
        for (const auto& go_on : ways) {
            Psp psp;
            ask_about(psp, games);
            for (int i = 0; i < 30; ++i) go_on(psp);
            CHECK(at_cursor(psp) == "Go back");
            psp.press(Key::Ok);
            CHECK(psp.view().kind == Kind::Room);
            psp.download().download();
            CHECK(!psp.ticked("Silver Kid") && !psp.ticked("Large") && psp.holds("ms0:/ISO/Silver Kid, the long way back 10.iso"));
            // A press of its own gets there, and paging goes back from there.
            psp.press(Key::Downloads);
            for (int i = 0; i < 30; ++i) go_on(psp);
            CHECK((psp.press(Key::Down), at_cursor(psp)) == "Delete and download");
            CHECK((psp.press(Key::Next), at_cursor(psp)) == "Delete and download");
            CHECK((psp.press(Key::Up), at_cursor(psp)) == "Go back");
            psp.press({Key::Down, Key::Ok});
            CHECK(psp.view().title == "Downloads" && psp.view().rows.size() == 1);
        }
    }
}

// The question with up to three groups: on RomM, not there, and there only as a file that a PSP can't use. From each row.
TEST(no_page_or_held_key_ever_passes_go_back) {
    const std::vector<std::pair<Key, bool>> ways = {{Key::Next, false}, {Key::Next, true}, {Key::Down, true}, {Key::Right, true}};
    int twoHeadings = 0;
    for (const int onRomm : {0, 2})
        for (const int gone : {0, 1, 4, 6, 9})
            for (const int packed : {0, 1, 2, 6}) {
                const int games = onRomm + gone + packed;
                if (games == 0) continue;
                Psp psp;
                psp.add("Large", 7'000'000);
                const auto own = [&](const std::string& name, int count, const char* ending) {
                    for (int i = 0; i < count; ++i) {
                        const std::string each = name + ", the long way back " + std::to_string(10 + i);
                        if (ending) psp.add(each, 1000, "psp", ending);
                        psp.put("ms0:/ISO/" + each + ".iso", an_iso("", 7'200'000 / static_cast<size_t>(games)));
                    }
                };
                own("Copper Kid", onRomm, ".iso");
                own("Silver Kid", gone, nullptr);
                own("Packed Kid", packed, ".7z");
                psp.files.space = rb::spareBytes + 100'000;
                psp.start();
                psp.download_one("Large");
                for (int i = 0; i < games; ++i) psp.press({Key::Ok, Key::Down});
                psp.press(Key::Downloads);
                CHECK(psp.view().title == "Delete " + std::to_string(games) + (games == 1 ? " game?" : " games?"));
                twoHeadings += all_text(psp.view()).find("so gone for good:|||") != std::string::npos && packed > 0;
                for (int start = 0;; ++start) {
                    bool last = false;
                    for (const auto& [key, repeated] : ways) {
                        psp.press({Key::Back, Key::Downloads});
                        for (int i = 0; i < start; ++i) psp.press(Key::Down);
                        last = at_cursor(psp) == "Go back";
                        for (int i = 0; i < 20; ++i) {
                            psp.app->key(key, repeated);
                            if (at_cursor(psp) != "Delete and download") continue;
                            std::printf("  %d on RomM, %d gone, %d packed, from row %d, %s\n", onRomm, gone, packed, start,
                                        key == Key::Next ? "R" : key == Key::Down ? "held Down" : "held Right");
                            CHECK(!"past the safe answer");
                            break;
                        }
                        CHECK(at_cursor(psp) == "Go back");
                    }
                    if (last) break;
                }
                psp.press(Key::Ok);
                CHECK(psp.view().kind == Kind::Room);
                psp.download().download();
                CHECK(!psp.ticked("Kid") && !psp.ticked("Large") && psp.files.files.size() >= static_cast<size_t>(games));
            }
    CHECK(twoHeadings > 10);
}

TEST(the_question_names_all_games_that_would_be_gone) {
    Psp psp;
    psp.add("Large", 7'000'000);
    for (int i = 0; i < 12; ++i) {
        psp.add("Copper Kid, the long journey " + std::to_string(10 + i), 1000);
        psp.put("ms0:/ISO/Copper Kid, the long journey " + std::to_string(10 + i) + ".iso", an_iso("", 300'000));
        psp.put("ms0:/ISO/Silver Kid, the way back " + std::to_string(10 + i) + ".iso", an_iso("", 300'000));
    }
    psp.files.space = rb::spareBytes + 100'000;
    psp.start();
    psp.download_one("Large");
    for (int i = 0; i < 24; ++i) psp.press({Key::Ok, Key::Down});
    psp.press(Key::Downloads);
    CHECK(psp.view().title == "Delete 24 games?" && label(psp.view(), Key::Next) == "Page");
    CHECK(static_cast<int>(psp.view().rows.size()) < psp.view().total);
    std::set<std::string> seen;
    bool more = false;
    const auto look = [&] {
        for (const Row& row : psp.view().rows) {
            seen.insert(row.text);
            more = more || (row.text.starts_with("Also on RomM: ") && has(row.text, " more"));
        }
    };
    look();
    // On a name X does nothing, and it isn't offered.
    CHECK(label(psp.view(), Key::Ok).empty());
    const View before = psp.view();
    CHECK(psp.press(Key::Ok).view() == before);
    for (int i = 0; i < 30 && psp.view().rows.at(static_cast<size_t>(psp.view().cursor)).text != "Go back"; ++i) {
        psp.press(Key::Down);
        look();
    }
    for (int i = 0; i < 12; ++i) CHECK(seen.contains("Silver Kid, the way back " + std::to_string(10 + i)));
    CHECK(more && label(psp.view(), Key::Ok) == "Choose");
    psp.press(Key::Down);
    CHECK(psp.view().rows.at(static_cast<size_t>(psp.view().cursor)).text == "Delete and download");
    CHECK(psp.press(Key::Back).view().kind == Kind::Room);
}

TEST(discs_with_the_same_title_can_be_told_apart) {
    Psp psp;
    psp.add("Large", 300'000);
    for (const char* id : {"SLUS00001", "SLUS00002"})
        psp.put("ms0:/PSP/GAME/" + std::string(id) + "/EBOOT.PBP", an_eboot("ME", id, "Copper Quest") + std::string(200'000, 'x'));
    psp.put("ms0:/PSP/GAME/SLUS00009/EBOOT.PBP", an_eboot("ME", "SLUS00009", "Silver Quest") + std::string(200'000, 'x'));
    psp.files.space = rb::spareBytes + 100'000;
    psp.start();
    psp.download_one("Large");
    CHECK(psp.view().kind == Kind::Room);
    CHECK((psp.row_texts() == Strings{"Copper Quest (SLUS00001)", "Copper Quest (SLUS00002)", "Silver Quest"}));
    psp.go_to("SLUS00002").press({Key::Ok, Key::Downloads});
    CHECK(has(all_text(psp.view()), "Copper Quest (SLUS00002)"));
}

TEST(confirmed_games_are_room_for_a_small_one) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.fill_stick({"Own"}, 100'000);
    psp.start();
    psp.download_one("Large").press({Key::Ok, Key::Downloads, Key::Right, Key::Ok});
    CHECK(psp.view().title == "Downloads");
    psp.press({Key::Back, Key::Back});
    psp.to_game("Alpha").press({Key::Ok, Key::Ok});
    CHECK(psp.view().title == "Downloads" && psp.view().rows.size() == 2 && psp.view().kind == Kind::Downloads);
    psp.download().download();
    psp.download();
    CHECK(psp.view().detail == "2 ready" && !psp.holds("ms0:/ISO/Own.iso"));
}

// Own was confirmed for Large only.
TEST(confirmed_games_are_no_room_once_their_download_has_ended) {
    for (const bool removed : {false, true}) {
        Psp psp;
        psp.add("Large", 300'000);
        psp.add("Small", 150'000);
        psp.fill_stick({"Own"}, 100'000);
        psp.start();
        psp.download_one("Beta").press(Key::Select).press({Key::Back, Key::Back});  // paused, so that the ticks stay
        psp.to_game("Large").press({Key::Ok, Key::Ok, Key::Ok, Key::Downloads, Key::Right, Key::Ok});
        if (!removed) {
            psp.downloads.refuses[rb::file_address(origin, 14, 140, "Large.iso")] = FetchEnd::Missing;
            psp.download().download();
            CHECK(row(psp.view(), "Large").note.starts_with("Needs attention"));
        } else {
            psp.go_to("Large").press(Key::Ok).go_to("Remove").press(Key::Ok).download();
        }
        psp.press({Key::Back, Key::Back});
        psp.to_game("Small").press({Key::Ok, Key::Ok});
        CHECK(psp.view().kind == Kind::Room && row(psp.view(), "Own").tick == rb::Tick::On);
        psp.press(Key::Back).download().download();
        CHECK(psp.holds("ms0:/ISO/Own.iso") && !psp.holds("ms0:/ISO/Small.iso"));
    }
}

// The 64 MB that always stay free are no need of a download that is gone. Own was confirmed for Large.
TEST(only_unfinished_downloads_need_the_confirmed_games) {
    enum class Left { Nothing, Large, Beta };  // the download that isn't finished
    const uint64_t spare = rb::spareBytes;
    for (const Left left : {Left::Nothing, Left::Large, Left::Beta})
        for (const uint64_t free : {uint64_t{0}, uint64_t{1}, spare / 2, spare - 100'000, spare - 1, spare, spare + 1, spare + 999,
                                    spare + 1000, spare + 1001, spare + 100'000, spare + 149'999, spare + 150'000}) {
            Psp psp;
            psp.add("Large", 300'000);
            psp.add("Small", 150'000);
            psp.put("ms0:/ISO/Own.iso", an_iso("", 70 * MB));
            psp.start();
            if (left == Left::Beta) psp.download_one("Beta").press(Key::Select).press({Key::Back, Key::Back, Key::Back});
            psp.files.freeOn["ms0:"] = free;
            psp.download_one("Large").press({Key::Ok, Key::Downloads, Key::Right, Key::Ok});
            CHECK(psp.view().title == "Downloads" && has(row(psp.view(), "Large").text, "Large"));
            if (left != Left::Large) {
                psp.downloads.refuses[rb::file_address(origin, 14, 140, "Large.iso")] = FetchEnd::Missing;
                psp.download().download();
                CHECK(row(psp.view(), "Large").note.starts_with("Needs attention"));
            }
            psp.press({Key::Back, Key::Back});
            psp.to_game("Small").press({Key::Ok, Key::Ok});
            const uint64_t needed = left == Left::Large ? 300'000 : left == Left::Beta ? 1000 : 0;  // Beta or Large, still to come
            const bool fits = free >= spare + needed + 150'000, goesAnyway = needed > 0 && free < spare + needed;
            const bool asks = !fits && !goesAnyway;
            if ((psp.view().kind == Kind::Room) != asks)
                std::printf("  left %d, free: 64 MB %+lld\n", static_cast<int>(left), static_cast<long long>(free - spare));
            CHECK(psp.view().kind == (asks ? Kind::Room : Kind::Downloads));
            if (!asks) continue;
            CHECK(row(psp.view(), "Own").tick == rb::Tick::On);
            psp.press(Key::Back).download().download();
            CHECK(psp.holds("ms0:/ISO/Own.iso") && !psp.holds("ms0:/ISO/Small.iso"));
        }
}

// Large needs only Rare, which was ticked first.
TEST(only_the_confirmed_games_that_are_needed_are_room) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.add("Small", 250'000);
    psp.fill_stick({"Own", "Rare"}, 100'000);
    psp.start();
    psp.download_one("Large").go_to("Rare").press(Key::Ok).go_to("Own").press({Key::Ok, Key::Downloads, Key::Right, Key::Ok});
    psp.press({Key::Back, Key::Back});
    psp.to_game("Small").press({Key::Ok, Key::Ok});
    CHECK(psp.view().kind == Kind::Room && row(psp.view(), "Own").tick == rb::Tick::On && row(psp.view(), "Rare").tick == rb::Tick::On);
}

// ---- Home

TEST(home_loads_again_when_the_network_came_back_during_the_load) {
    Psp psp;
    psp.site.nets[origin] = rb::Net::Offline;
    psp.start();
    psp.app->key(Key::Select);
    Held held(psp);
    psp.app->network_back();
    held.release();
    CHECK(psp.view().waiting && psp.view().tiles.size() == 1);
    psp.site.nets.clear();
    CHECK(psp.settle().view().tiles.size() == 4);
}

TEST(home_loads_again_when_the_network_is_back) {
    Psp psp;
    psp.site.nets[origin] = rb::Net::Offline;
    psp.start();
    CHECK(psp.view().tiles.size() == 1);
    psp.site.nets.clear();
    psp.to_tab("Settings");
    psp.app->network_back();
    CHECK(psp.settle().view().title == "Settings");
    CHECK(psp.press(Key::Back).view().tiles.size() == 4);
    const int asked = psp.site.count("/api/platforms");
    psp.app->network_back();
    psp.settle();
    CHECK(psp.site.count("/api/platforms") == asked);
}

TEST(a_held_ok_deletes_nothing) {
    Psp psp;
    psp.add("Large", 300'000);
    psp.fill_stick({"Copper Kid"}, 100'000);
    psp.start();
    psp.download_one("Large").press(Key::Ok).press(Key::Downloads);
    CHECK(psp.view().title == "Delete 1 game?");
    for (int i = 0; i < 10 && at_cursor(psp) != "Delete and download"; ++i) psp.press(Key::Down);
    const View before = psp.view();
    CHECK(at_cursor(psp) == "Delete and download");
    for (int i = 0; i < 5; ++i) psp.app->key(Key::Ok, true);
    CHECK(psp.view() == before && !psp.ticked("Copper Kid"));
    psp.press(Key::Ok).download();
    CHECK(!psp.holds("ms0:/ISO/Copper Kid.iso"));
}

// ---- A download whose game can't be read from the queue's file

namespace {

enum class Left { Failed, Paused, Waiting };
// "Old" is left like this, and one byte of the record with its game is changed before the app starts again. The stick has two
// other games then, one with the name that Old gets, and one with its title in another folder.
struct Damaged : Psp {
    explicit Damaged(Left left, bool confirmed = false) {
        add("Old", 200'000);
        add("Large", 300'000);
        add("Tiny", 1000);
        for (const char* name : {"Own", "Other"}) put(std::string("ms0:/ISO/") + name + ".iso", an_iso("", 5 * MB));
        start();
        if (confirmed) {
            files.space = rb::spareBytes + 250'000;
            download_one("Large").go_to("Own").press({Key::Ok, Key::Downloads, Key::Right, Key::Ok});
            go_to("Large").press(Key::Select);
            download();
            home();
        }
        const Game old = *std::ranges::find(site.games, "Old", &Game::name);
        download_one("Old");
        if (left == Left::Failed) {
            downloads.refuses[rb::file_address(origin, old.id, old.files[0].id, "Old.iso")] = FetchEnd::Missing;
            download().download();
        }
        if (left == Left::Paused) {
            home().to_tab("Downloads").go_to("Old").press(Key::Select);
            download();
        }
        if (left == Left::Waiting) {
            downloads.onChunk = [this](size_t sent) {
                if (sent >= 50'000) app->stop();
            };
            download();
            downloads.onChunk = {};
        }
        std::string& record = files.files[queueFile].data;
        const size_t at = record.find("\n\ngame\t" + std::to_string(old.id) + "\t");
        CHECK(at != record.npos);
        if (at != record.npos) record[at + 9] ^= 1;
        put("ms0:/ISO/Old.iso", an_iso("", MB));
        put("ms0:/ISO/Cat/Old.iso", an_iso("", MB));
        downloads.refuses.clear();
        app.reset();
        start();
    }
    Damaged& home() {
        for (int i = 0; i < 6 && view().kind != Kind::Home; ++i) press(Key::Back);
        return *this;
    }
    // The room page without any game: each of them can be Old.
    bool lists_nothing() const { return view().kind == Kind::Room && row_texts().empty(); }
};

}  // namespace

TEST(room_lists_no_game_of_a_console_whose_download_is_not_known) {
    for (const Left left : {Left::Failed, Left::Paused, Left::Waiting}) {
        Damaged psp(left);
        psp.files.space = rb::spareBytes + 100'000;
        psp.download_one("Large");
        CHECK(psp.lists_nothing());
        // Once that download is gone, all are there again.
        psp.press(Key::Back);
        psp.to_tab("Downloads").go_to("Old").press(Key::Ok).go_to("Remove from the list").press(Key::Ok).download();
        psp.home().download_one("Large");
        CHECK(psp.view().kind == Kind::Room && psp.row_texts() == std::vector<std::string>{"Other", "Own", "Old", "Old"});
    }
}

TEST(confirmed_games_stay_when_a_record_is_damaged) {
    for (const Left left : {Left::Failed, Left::Paused, Left::Waiting}) {
        Damaged psp(left, true);
        CHECK(psp.ticked("Own.iso"));
        psp.download();
        CHECK(psp.holds("ms0:/ISO/Own.iso") && psp.ticked("Own.iso"));
        psp.files.space = rb::spareBytes + 600'000;
        psp.add("Huge", 20 * MB);
        psp.open_library().select({"Tiny", "Huge"}).press(Key::Downloads);
        CHECK(psp.lists_nothing() && label(psp.view(), Key::Downloads) == "Download only what fits");
        psp.press(Key::Downloads).download();
        CHECK(!psp.view().asks && psp.holds("ms0:/ISO/Tiny.iso"));
        for (const char* path : {"ms0:/ISO/Own.iso", "ms0:/ISO/Other.iso", "ms0:/ISO/Cat/Old.iso"}) CHECK(psp.holds(path));
    }
}

TEST(trying_again_deletes_nothing_when_a_record_is_damaged) {
    Damaged psp(Left::Failed);
    for (const char* copy : {"ms0:/ISO/Old.iso", "ms0:/ISO/Cat/Old.iso"}) psp.files.files.erase(copy);
    psp.files.space = rb::spareBytes + 100'000;
    psp.to_tab("Downloads").go_to("Old").press(Key::Ok).go_to("Try again").press(Key::Ok);
    CHECK(psp.lists_nothing());
    psp.press(Key::Downloads).download();
    CHECK(!psp.holds("ms0:/ISO/Old.iso") && psp.holds("ms0:/ISO/Own.iso") && psp.holds("ms0:/ISO/Other.iso"));
    // With enough space it goes on.
    psp.press(Key::Back);
    psp.files.space = rb::spareBytes + 10 * MB;
    psp.to_tab("Downloads").go_to("Old").press(Key::Ok).go_to("Try again").press(Key::Ok).download();
    CHECK(psp.holds("ms0:/ISO/Old.iso") && psp.holds("ms0:/ISO/Own.iso") && psp.holds("ms0:/ISO/Other.iso"));
}

TEST_MAIN

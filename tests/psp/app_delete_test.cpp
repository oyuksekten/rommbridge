// "Delete from this PSP": what it asks, what goes, and that everything the player sees is right afterwards.
#include "../../core/source/placed_files.hpp"
#include "../zips.hpp"
#include "shelf.hpp"

namespace {

const std::string button = "Delete from this PSP", away = "The memory stick can't be read now.";
const std::string iso = "ms0:/ISO/", snes = "ms0:/ROMs/snes/", placedFile = data + "/placed.tsv";

struct Owner : Shelf {
    // One disc of 40 KB, and one of the same name with another size.
    Owner() : Shelf(12) {
        startsGames = true;
        for (const int i : {1, 2, 3}) {
            site.games[static_cast<size_t>(i)].files[0].size = 40'000;
            put_on_stick({i});
        }
        put(iso + "A004.iso", an_iso("", 40'000));  // RomM's has 1000
        serve();
        files.space = 100 * MB;
    }
    bool has_row(const std::string& text) const { return std::ranges::contains(view().rows, text, &Row::text); }
    bool offers() const { return has_row(button); }
    Owner& open(const std::string& name) {
        if (view().kind == Kind::Home) open_library();
        to_game(name).press(Key::Ok);
        CHECK(view().kind == Kind::Game && view().title == name);
        return *this;
    }
    Owner& press_delete() {
        go_to(button).press(Key::Ok);
        return *this;
    }
    bool asks_about(const std::string& name) const { return view().asks && view().title == "Delete this game?" && view().message.starts_with(name + " goes from the memory stick for good."); }
    bool told_of(const std::string& name) const { return view().asks && view().title == "The game wasn't deleted" && view().message.starts_with(name + "\n"); }
    void answer_delete() {
        CHECK(view().asks);
        press(Key::Right);
        CHECK(row_at_cursor() == "Delete");
        press(Key::Ok);
        CHECK(!view().asks);
    }
    Owner& open_retro(const std::string& ending, uint64_t size, const std::string& name = "Retro") {
        add(name, size, "snes", ending);
        start();
        open_library("Super Nintendo").to_game(name).press(Key::Ok);
        return *this;
    }
    Strings marked() {
        Strings all;
        for (const Cell& cell : view().cells)
            if (cell.onThisPs3) all.push_back(cell.name);
        return all;
    }
    Strings ticked() const {
        Strings all;
        for (const Cell& cell : view().cells)
            if (cell.selected) all.push_back(cell.name);
        return all;
    }
    // All of the list, from the top to "Keep", with what is beside each.
    Strings names_in_question() {
        Strings all;
        for (int i = 0; i < 30; ++i) press(Key::Up);
        for (int i = 0; i < 30 && row_at_cursor() != "Keep"; ++i) {
            all.push_back(row_at_cursor() + ": " + view().rows.at(static_cast<size_t>(view().cursor)).detail);
            press(Key::Down);
        }
        return all;
    }
    // Only a scan of the stick looks into that folder.
    int scans() const { return lists; }
    int lists = 0;
    void count_scans() {
        files.before = [this](std::string_view name, const std::string& path) { lists += name.starts_with("list") && path == "ms0:/PSP/GAME"; };
    }
};

}  // namespace

TEST(it_always_asks_and_keep_is_chosen) {
    Owner psp;
    psp.start();
    psp.open("A001");
    CHECK(row(psp.view(), button).detail == "39 KB" && psp.row_at_cursor() == "Play");
    psp.go_to(button);
    CHECK(label(psp.view(), Key::Ok) == "Delete");
    psp.press(Key::Ok);
    CHECK(psp.asks_about("A001") && psp.view().detail == "frees 39 KB" && psp.row_at_cursor() == "Keep");
    CHECK(has(psp.view().message, "Your saves stay") && has(psp.view().message, "updates and add-ons") && has(psp.view().message, "download it again"));
    psp.press(Key::Ok);
    CHECK(!psp.view().asks && psp.view().title == "A001" && psp.row_at_cursor() == button);
    psp.download();
    CHECK(psp.holds(iso + "A001.iso"));
    // Circle keeps it too.
    psp.press(Key::Ok).press({Key::Right, Key::Back});
    psp.download();
    CHECK(!psp.view().asks && psp.holds(iso + "A001.iso"));
}

// Pressed twice, before the look at the stick is done or after it.
TEST(a_double_press_deletes_nothing) {
    Owner psp;
    psp.start();
    psp.open("A001").go_to(button);
    for (int i = 0; i < 3; ++i) psp.app->key(Key::Ok);
    CHECK(!psp.view().asks);
    psp.settle();
    CHECK(psp.asks_about("A001"));
    psp.app->key(Key::Ok);
    psp.app->key(Key::Ok);
    psp.settle();
    CHECK(psp.asks_about("A001") && psp.row_at_cursor() == "Keep");
    psp.press(Key::Back);
    psp.download();
    CHECK(psp.holds(iso + "A001.iso"));
}

TEST(everything_is_right_afterwards_without_a_new_scan) {
    Owner psp;
    psp.start();
    psp.open_library();
    CHECK((psp.marked() == Strings{"A001", "A002", "A003", "A004"}));
    psp.filter().set("On this PSP").show();
    CHECK((psp.names() == Strings{"A001", "A002", "A003", "A004"}));
    psp.open("A002").press_delete();
    psp.count_scans();
    psp.answer_delete();
    CHECK(psp.has_row("Being deleted from this PSP") && !psp.offers() && !psp.has_row("Play") && !psp.has_row("Download"));
    const std::string free = psp.view().bar;
    psp.files.space += 50 * MB;
    psp.download();
    CHECK(!psp.holds(iso + "A002.iso") && psp.holds(iso + "A001.iso") && psp.holds(iso + "A003.iso") && psp.holds(iso + "A004.iso"));
    CHECK(psp.view().title == "A002" && psp.view().message == "Deleted A002, 39 KB is free again" && psp.has_row("Download") && !psp.offers());
    CHECK(psp.view().bar != free && psp.scans() == 0);
    psp.press(Key::Back);
    CHECK((psp.names() == Strings{"A001", "A003", "A004"}));
    CHECK(psp.site.count("DELETE") == 0 && std::ranges::none_of(psp.site.asked, [](const rb::Request& one) { return one.method == "DELETE"; }));
}

TEST(what_is_not_certain_stays_and_the_page_says_why) {
    Owner psp;
    psp.start();
    psp.open("A004").press_delete();
    CHECK(!psp.view().asks && psp.view().message == "It stays, because A004.iso may be something else: it doesn't match RomM's file.");
    psp.press(Key::Back);
    psp.open("A000");
    CHECK(!psp.offers());
    // It was swapped after the scan, and then it is gone.
    psp.press(Key::Back);
    psp.open("A001");
    psp.put(iso + "A001.iso", an_iso("ABCD-00001", 40'000));
    psp.press_delete();
    CHECK(!psp.view().asks && psp.view().message == "It stays, because it has changed on the memory stick." && psp.holds(iso + "A001.iso"));
    psp.press(Key::Back);
    psp.open("A003");
    psp.files.files.erase(iso + "A003.iso");
    psp.press_delete();
    CHECK(!psp.view().asks && psp.view().message == "This game isn't on the memory stick any more." && !psp.offers());
}

// Between the question and the answer.
TEST(it_is_looked_at_again_when_it_is_deleted) {
    Owner psp;
    psp.start();
    psp.open("A001").press_delete();
    psp.put(iso + "A001.iso", an_iso("ABCD-00001", 40'000));
    psp.answer_delete();
    psp.download();
    CHECK(psp.holds(iso + "A001.iso") && psp.told_of("A001") && has(psp.view().message, "it has changed"));
    psp.press(Key::Ok);
    CHECK(!psp.view().asks && psp.view().title == "A001");
}

TEST(saves_and_states_beside_a_rom_stay) {
    Owner psp;
    psp.put(snes + "Retro.sfc", std::string(1000, 'r'));
    const Strings others = {"Retro.srm", "Retro.sav", "Retro.state", "Retro.state1", "Retro.state.auto", "Retro.png", "Retro 2.sfc"};
    for (const std::string& name : others) psp.put(snes + name, std::string(1000, 's'));
    psp.put("ms0:/PSP/SAVEDATA/ABCD12345/DATA.BIN", "save");
    psp.put("ms0:/PSP/PPSSPP_STATE/a.ppst", "state");
    psp.open_retro(".sfc", 1000).press_delete();
    CHECK(psp.asks_about("Retro") && has(psp.view().message, "saves and save states stay") && psp.view().detail == "frees 1000 B");
    psp.answer_delete();
    psp.download();
    CHECK(!psp.holds(snes + "Retro.sfc") && psp.has_row("Download") && psp.view().message.starts_with("Deleted Retro"));
    for (const std::string& name : others) CHECK(psp.holds(snes + name));
    CHECK(psp.holds("ms0:/PSP/SAVEDATA/ABCD12345/DATA.BIN") && psp.holds("ms0:/PSP/PPSSPP_STATE/a.ppst") && psp.holds(accountFile));
}

TEST(a_zip_that_is_the_game_goes) {
    Owner psp;
    psp.put(snes + "Retro.zip", std::string(1000, 'z'));
    psp.open_retro(".zip", 1000);
    CHECK(psp.has_row("Its zip is on this PSP") && psp.has_row("Download"));
    psp.go_to(button);
    CHECK(row(psp.view(), button).detail == "1000 B");
    psp.press_delete().answer_delete();
    psp.download();
    CHECK(!psp.holds(snes + "Retro.zip") && !psp.offers() && psp.has_row("Download"));
}

// RomM only knows the size of the zip. The app knows what it has unpacked, also after the download has left the list and a restart.
TEST(a_game_that_this_app_has_unpacked) {
    Owner psp;
    const std::string zip = zip_of({{"Retro.sfc", std::string(5000, 'g')}});
    psp.add("Retro", zip.size(), "snes", ".zip");
    psp.serve_as(psp.site.games.back(), zip);
    psp.start();
    psp.open_library("Super Nintendo").to_game("Retro").press({Key::Ok, Key::Ok});
    psp.download();
    CHECK(psp.holds(snes + "Retro.sfc"));
    psp.to_tab("Downloads").press(Key::ChangeView);
    CHECK(psp.view().rows.empty() && psp.holds(placedFile));
    psp.start();
    psp.open_library("Super Nintendo").to_game("Retro").press(Key::Ok);
    psp.press_delete();
    CHECK(psp.asks_about("Retro") && psp.view().detail == "frees 4.9 KB");
    psp.answer_delete();
    psp.download();
    CHECK(!psp.holds(snes + "Retro.sfc"));
    CHECK(!has(psp.files.files.at(placedFile).data, "Retro"));
    // The player's own one with its name isn't known.
    psp.put(snes + "Retro.sfc", std::string(5001, 'g'));
    psp.start();
    psp.open_library("Super Nintendo").to_game("Retro").press(Key::Ok);
    psp.press_delete();
    CHECK(!psp.view().asks && has(psp.view().message, "It stays, because Retro.sfc may be something else"));
}

// A finished download, still in the list: that goes too, and the game can be downloaded again.
TEST(a_game_that_was_just_downloaded) {
    Owner psp;
    psp.start();
    psp.open("A005").press(Key::Ok);
    psp.download();
    psp.to_tab("Downloads").press(Key::Ok);
    psp.press_delete();
    CHECK(psp.asks_about("A005"));
    psp.answer_delete();
    psp.download();
    CHECK(!psp.holds(iso + "A005.iso") && psp.view().title == "A005" && psp.has_row("Download") && !psp.offers());
    psp.press(Key::Back);
    CHECK(psp.view().title == "Downloads" && psp.view().rows.empty());
}

TEST(not_under_a_download_or_what_makes_room) {
    Owner psp;
    psp.start();
    psp.open("A001");
    // "Download again" for the one that is here.
    psp.go_to("Download again").press(Key::Ok);
    while (psp.view().asks) psp.press(Key::Right).press(Key::Ok);
    if (psp.view().title == "Downloads") psp.press(Key::Back);
    if (psp.view().title != "A001") psp.open("A001");
    CHECK(!psp.offers() && psp.has_row("In your downloads"));
}

TEST(the_stick_is_out_before_or_after_the_question) {
    Owner psp;
    psp.start();
    psp.open("A001").go_to(button);
    psp.files.losePowerAt = psp.files.calls + 1;
    psp.press(Key::Ok);
    CHECK(!psp.view().asks && psp.view().message == away);
    psp.files.restart();
    psp.press(Key::Ok);
    CHECK(psp.asks_about("A001"));
    psp.press(Key::Right);
    psp.files.losePowerAt = psp.files.calls + 1;
    psp.app->key(Key::Ok);
    psp.download();
    CHECK(psp.told_of("A001") && has(psp.view().message, "can't be read now"));
    psp.files.restart();
    psp.press(Key::Ok);
    psp.pass(3);
    CHECK(psp.holds(iso + "A001.iso"));
    // Nothing was kept that would delete it later.
    psp.download();
    CHECK(psp.holds(iso + "A001.iso") && psp.offers());
}

// The PSP is about to sleep: nothing starts, and it goes on after it.
TEST(asleep_in_between) {
    Owner psp;
    psp.start();
    psp.open("A001").press_delete();
    psp.press(Key::Right);
    psp.app->key(Key::Ok);
    psp.app->hold("Asleep");
    psp.download();
    CHECK(psp.holds(iso + "A001.iso") && psp.has_row("Being deleted from this PSP"));
    psp.app->hold("");
    psp.download();
    CHECK(!psp.holds(iso + "A001.iso") && psp.view().message.starts_with("Deleted A001"));
}

TEST(the_player_has_gone_on) {
    Owner psp;
    psp.start();
    psp.open("A001").press_delete();
    psp.answer_delete();
    psp.app->key(Key::Back);
    psp.download();
    CHECK(psp.view().kind == Kind::Library && psp.view().message.empty() && (psp.marked() == Strings{"A002", "A003", "A004"}));
    // One that stays is told anywhere.
    psp.open("A002").press_delete();
    psp.put(iso + "A002.iso", "other");
    psp.answer_delete();
    psp.app->key(Key::Back);
    psp.download();
    CHECK(psp.told_of("A002"));
    psp.press(Key::Ok);
    CHECK(psp.view().kind == Kind::Library);
}

TEST(without_a_server) {
    Owner psp;
    psp.start();
    psp.open("A005").press(Key::Ok);
    psp.download();
    psp.site.nets["https://"] = rb::Net::Offline;
    psp.start();
    psp.to_tab("Downloads").press(Key::Ok);
    CHECK(psp.view().title == "A005" && psp.offers());
    psp.press_delete().answer_delete();
    psp.download();
    CHECK(!psp.holds(iso + "A005.iso"));
}

// Pressed before the server has answered.
TEST(while_the_page_still_asks_the_server) {
    Owner psp;
    psp.start();
    psp.open("A005").press(Key::Ok);
    psp.download();
    psp.to_tab("Downloads");
    psp.app->key(Key::Ok);
    Held asking(psp);
    psp.keys_to(button);
    psp.app->key(Key::Ok);
    asking.release();
    psp.settle();
    CHECK(psp.asks_about("A005"));
    psp.press(Key::Ok);
    CHECK(psp.view().title == "A005" && !psp.view().waiting && psp.offers() && psp.has_row("Download again"));
}

TEST(one_that_romm_no_longer_has) {
    Owner psp;
    psp.start();
    psp.open("A005").press(Key::Ok);
    psp.download();
    std::erase_if(psp.site.games, [](const Game& game) { return game.name == "A005"; });
    psp.to_tab("Downloads").press(Key::Ok);
    psp.press_delete();
    CHECK(psp.asks_about("A005") && psp.has_row("Not on RomM any more, so it is gone for good.") && psp.row_at_cursor() == "Keep");
    CHECK(!has(psp.view().message, "again"));
}

// ---- Several that are ticked

TEST(only_ticked_games_that_are_here_can_be_deleted) {
    Owner psp;
    psp.start();
    psp.open_library().select({"A005", "A006"});
    CHECK(label(psp.view(), Key::Downloads) == "Download");
    psp.select({"A001", "A002"});
    CHECK(label(psp.view(), Key::Downloads) == "Download or delete");
    psp.press(Key::Downloads);
    CHECK(psp.view().title == "4 games ticked" && (psp.row_texts() == Strings{"Download", button}) && psp.row_at_cursor() == "Download");
    CHECK(row(psp.view(), button).detail == "2 of 4 games");
    psp.press(Key::Back);
    CHECK(psp.view().kind == Kind::Library && !psp.view().asks);
    psp.press(Key::Downloads).go_to(button);
    // Pressed more than once.
    for (int i = 0; i < 3; ++i) psp.app->key(Key::Ok);
    psp.settle();
    CHECK(psp.view().asks && psp.view().title == "Delete 2 games?" && psp.view().detail == "frees 78 KB" && psp.row_at_cursor() == "Keep");
    CHECK(psp.view().message.starts_with("A001, A002 go from the memory stick for good. Your saves stay") &&
          psp.view().message.ends_with("2 games that you ticked aren't on this PSP."));
    psp.press(Key::Ok);
    psp.download();
    CHECK(psp.holds(iso + "A001.iso") && psp.holds(iso + "A002.iso") && psp.view().bar.starts_with("4 games"));
    psp.press(Key::Downloads).go_to(button).press(Key::Ok);
    psp.answer_delete();
    CHECK(psp.view().kind == Kind::Library && psp.view().message == "Deleting 2 games" && psp.view().bar.starts_with("2 games"));
    psp.count_scans();
    psp.download();
    CHECK(!psp.holds(iso + "A001.iso") && !psp.holds(iso + "A002.iso") && psp.holds(iso + "A003.iso") && psp.scans() == 0);
    CHECK(psp.view().message == "Deleted 2 games, 78 KB is free again" && (psp.marked() == Strings{"A003", "A004"}));
    // The others are still ticked, and nothing deletes them.
    CHECK(label(psp.view(), Key::Downloads) == "Download");
}

TEST(the_question_has_a_list_of_all_and_of_what_stays) {
    Owner psp;
    for (int i = 5; i < 12; ++i) {
        psp.site.games[static_cast<size_t>(i)].files[0].size = 40'000;
        psp.site.games[static_cast<size_t>(i)].name += " with a long name";
        psp.put_on_stick({i});
    }
    psp.start();
    psp.open_library();
    for (int i = 0; i < 12; ++i) psp.press(Key::Select).press(Key::Down);
    psp.press(Key::Downloads).go_to(button).press(Key::Ok);
    CHECK(psp.view().title == "Delete 10 games?" && has(psp.view().message, " more go from the memory stick") && psp.row_at_cursor() == "Keep");
    CHECK(psp.view().message.ends_with("1 game that you ticked isn't on this PSP."));
    Strings all;
    for (int i = 0; i < 30; ++i) psp.press(Key::Up);
    for (int i = 0; i < 30 && psp.row_at_cursor() != "Keep"; ++i) {
        all.push_back(psp.row_at_cursor() + ": " + psp.view().rows.at(static_cast<size_t>(psp.view().cursor)).detail);
        psp.press(Key::Ok);  // nothing to choose there
        CHECK(psp.view().asks);
        psp.press(Key::Down);
    }
    CHECK(all.size() == 11 && all.front() == "A001: 39 KB" && all.back() == "A004: doesn't match RomM's");
    psp.answer_delete();
    psp.download();
    CHECK(psp.holds(iso + "A004.iso") && !psp.holds(iso + "A001.iso") && !psp.holds(iso + "B011.iso"));
}

TEST(one_failure_among_several) {
    Owner psp;
    psp.start();
    psp.open_library().select({"A001", "A002", "A003"});
    psp.press(Key::Downloads).go_to(button).press(Key::Ok);
    psp.put(iso + "A002.iso", an_iso("ABCD-00001", 40'000));
    psp.answer_delete();
    psp.download();
    CHECK(!psp.holds(iso + "A001.iso") && psp.holds(iso + "A002.iso") && !psp.holds(iso + "A003.iso"));
    CHECK(psp.view().asks && psp.view().title == "1 game wasn't deleted" && psp.view().message == "Deleted 2 games, 78 KB is free again.");
    CHECK(row(psp.view(), "A002").detail == "it has changed");
    psp.press(Key::Ok);
    CHECK(psp.view().kind == Kind::Library && (psp.marked() == Strings{"A002", "A004"}));
}

TEST(none_of_the_ticked_ones_can_go) {
    Owner psp;
    psp.start();
    psp.open_library().select({"A004", "A005"});
    psp.press(Key::Downloads).go_to(button).press(Key::Ok);
    CHECK(psp.view().asks && psp.view().title == "No game can be deleted" && row(psp.view(), "A004").detail == "doesn't match RomM's");
    CHECK(psp.row_at_cursor() == "Go back");
    psp.press(Key::Ok);
    psp.download();
    CHECK(psp.view().kind == Kind::Library && psp.holds(iso + "A004.iso"));
    // One alone: the page says it.
    psp.select({"A005"});
    psp.press(Key::Downloads).go_to(button).press(Key::Ok);
    CHECK(!psp.view().asks && psp.view().message.starts_with("It stays, because A004.iso"));
}

TEST(ticked_ones_can_still_be_downloaded) {
    Owner psp;
    psp.start();
    psp.open_library().select({"A001", "A005"});
    psp.press({Key::Downloads, Key::Ok});
    CHECK(psp.view().title != "2 games ticked" && !psp.view().asks);
    if (psp.view().title != "Downloads") psp.press(Key::Ok);
    psp.download();
    CHECK(psp.holds(iso + "A005.iso") && psp.holds(iso + "A001.iso"));
}

// ---- Copies of the player's own

TEST(a_changed_copy_stays_and_is_named) {
    for (const bool both : {false, true}) {
        Owner psp;
        psp.site.games[5].files[0].name = "A005 [ABCD-12345].iso";
        psp.site.games[5].files[0].size = 40'000;
        psp.site.games[5].fsName = psp.site.games[5].files[0].name;
        psp.serve();
        psp.put(iso + "Cat/My translation.iso", an_iso("ABCD-12345", 40'000));
        if (both) psp.put(iso + "A005 [ABCD-12345].iso", an_iso("ABCD-12345", 40'000));
        psp.start();
        psp.open("A005");
        // It counts as here, as before.
        CHECK(psp.has_row("Play") && psp.offers());
        psp.press_delete();
        CHECK(!psp.view().asks && psp.view().message.starts_with("It stays, because My translation.iso has another name than RomM's file"));
        psp.press(Key::Back);
        psp.select({"A001", "A005"}).press(Key::Downloads).go_to(button).press(Key::Ok);
        CHECK(psp.view().title == "Delete 1 game?");
        CHECK((psp.names_in_question() == Strings{"A001: 39 KB", "A005: a file with another name", "My translation.iso: "}));
        psp.answer_delete();
        psp.download();
        CHECK(psp.holds(iso + "Cat/My translation.iso") && psp.holds(iso + "A005 [ABCD-12345].iso") == both && !psp.holds(iso + "A001.iso"));
    }
}

// RomM's name can have changed since the download. Also when the player makes room.
TEST(what_this_app_has_put_there_can_have_another_name) {
    for (const bool placed : {false, true}) {
        Owner psp;
        psp.site.games[5].files[0].name = psp.site.games[5].fsName = "A005 [ABCD-12345].iso";
        psp.site.games[5].files[0].size = 40'000;
        psp.site.games[6].files[0].size = 300'000;
        psp.serve();
        psp.put(iso + "Old name.iso", an_iso("ABCD-12345", 40'000));
        if (placed) {
            rb::PlacedFiles file(psp.files, placedFile);
            file.learn({psp.site.games[5].id, origin, iso + "Old name.iso", 40'000});
            file.save();
        }
        psp.files.space = rb::spareBytes + 100'000;
        psp.start();
        psp.download_one("A006");
        CHECK(psp.view().kind == Kind::Room && row(psp.view(), "Old name").before == (placed ? "Also on RomM" : "Not on RomM"));
        CHECK(row(psp.view(), "A001").before == "Also on RomM");
        for (int i = 0; i < 4 && psp.view().kind != Kind::Library; ++i) psp.press(Key::Back);
        psp.open("A005").press_delete();
        CHECK(psp.view().asks == placed);
        if (!placed) continue;
        CHECK(row(psp.view(), "Old name.iso").detail == "ISO" && psp.row_at_cursor() == "Keep");
        psp.answer_delete();
        psp.download();
        CHECK(!psp.holds(iso + "Old name.iso") && psp.holds(iso + "A001.iso"));
    }
}

TEST(the_question_shows_the_files) {
    Owner psp;
    psp.put(iso + "Cat/a001.iso", an_iso("", 40'000));
    psp.start();
    psp.open("A001").press_delete();
    CHECK(psp.view().asks && psp.view().message.starts_with("All 2 files of A001 go from the memory stick for good."));
    CHECK(row(psp.view(), "A001.iso").detail == "ISO" && row(psp.view(), "a001.iso").detail == "ISO / Cat" && psp.row_at_cursor() == "Keep");
    psp.press({Key::Back, Key::Back});
    // One alone with its own name needs no list.
    psp.open("A002").press_delete();
    CHECK(psp.asks_about("A002") && psp.view().rows.size() == 2);
    psp.press({Key::Back, Key::Back});
    psp.select({"A001", "A002"}).press(Key::Downloads).go_to(button).press(Key::Ok);
    CHECK(psp.view().title == "Delete 2 games?" && (psp.names_in_question() == Strings{"A001: 78 KB", "A001.iso: ISO", "a001.iso: ISO / Cat", "A002: 39 KB"}));
    CHECK(psp.view().detail == "frees 117 KB" && psp.row_at_cursor() == "Keep");
    psp.answer_delete();
    psp.download();
    CHECK(!psp.holds(iso + "A001.iso") && !psp.holds(iso + "Cat/a001.iso") && !psp.holds(iso + "A002.iso"));
}

// RomM can have a game twice.
TEST(two_games_with_the_same_file) {
    Owner psp;
    psp.site.games[5].files[0].name = psp.site.games[5].fsName = "A001.iso";
    psp.site.games[5].files[0].size = 40'000;
    psp.serve();
    psp.start();
    psp.open_library();
    CHECK((psp.marked() == Strings{"A001", "A002", "A003", "A004", "A005"}));
    psp.select({"A001", "A002", "A005"}).press(Key::Downloads).go_to(button).press(Key::Ok);
    CHECK(psp.view().title == "Delete 2 games?" && psp.view().detail == "frees 78 KB");
    CHECK((psp.names_in_question() == Strings{"A001: 39 KB", "A002: 39 KB", "A005: its file goes with another game"}));
    psp.answer_delete();
    psp.download();
    CHECK(!psp.view().asks && psp.view().message == "Deleted 2 games, 78 KB is free again");
    CHECK((psp.marked() == Strings{"A003", "A004"}));
    // Also after one was deleted from its page.
    psp.put(iso + "A001.iso", an_iso("", 40'000));
    psp.start();
    psp.open("A005").press_delete().answer_delete();
    psp.download();
    psp.press(Key::Back);
    CHECK((psp.marked() == Strings{"A003", "A004"}));
}

// Only one of them has the file's name, so for the other one it isn't certain. It goes all the same.
TEST(no_file_is_named_as_staying_that_goes) {
    for (const uint64_t size : {40'000, 50'000}) {
        for (const bool from_its_page : {false, true}) {
            Owner psp;
            psp.site.games[5].files[0].name = psp.site.games[5].fsName = "A005 [ABCD-12345].iso";
            psp.site.games[5].files[0].size = size;
            psp.serve();
            psp.put(iso + "A001.iso", an_iso("ABCD-12345", 40'000));
            psp.start();
            psp.open_library();
            CHECK((psp.marked() == Strings{"A001", "A002", "A003", "A004", "A005"}));
            if (from_its_page) {
                psp.open("A001").press_delete();
            } else {
                psp.select({"A001", "A005"}).press(Key::Downloads).go_to(button).press(Key::Ok);
                CHECK(psp.view().title == "Delete 1 game?" && psp.view().detail == "frees 39 KB");
                CHECK((psp.names_in_question() == Strings{"A001: 39 KB", "A005: its file goes with another game"}));
            }
            psp.answer_delete();
            psp.download();
            CHECK(!psp.view().asks && !psp.holds(iso + "A001.iso") && psp.view().message == "Deleted A001, 39 KB is free again");
            if (from_its_page) psp.press(Key::Back);
            CHECK((psp.marked() == Strings{"A002", "A003", "A004"}) && psp.ticked().empty());
        }
    }
}

// The same name in another folder is another file, and that one stays.
TEST(a_file_that_stays_is_named_beside_one_that_goes) {
    Owner psp;
    psp.site.games[5].files[0].name = psp.site.games[5].fsName = "A005 [ABCD-12345].iso";
    psp.site.games[5].files[0].size = 40'000;
    psp.serve();
    psp.put(iso + "Cat/A001.iso", an_iso("ABCD-12345", 41'000));
    psp.start();
    psp.open_library().select({"A002", "A005"}).press(Key::Downloads).go_to(button).press(Key::Ok);
    CHECK((psp.names_in_question() == Strings{"A002: 39 KB", "A005: doesn't match RomM's", "A001.iso: "}));
    psp.answer_delete();
    psp.download();
    CHECK(psp.holds(iso + "Cat/A001.iso") && (psp.ticked() == Strings{"A005"}));
}

TEST(what_goes_with_another_game_leaves_downloads_too) {
    for (const bool fails : {false, true}) {
        Owner psp;
        psp.site.games[5].files[0].name = psp.site.games[5].fsName = "A001.iso";
        psp.site.games[5].files[0].size = 40'000;
        psp.serve();
        psp.files.files.erase(iso + "A001.iso");
        psp.start();
        psp.open("A005").press(Key::Ok);
        psp.download();
        psp.to_tab("Downloads");
        CHECK((psp.row_texts() == Strings{"A005"}) && psp.holds(iso + "A001.iso"));
        for (int i = 0; i < 4 && psp.view().kind != Kind::Home; ++i) psp.press(Key::Back);
        psp.open_library().select({"A001", "A005"}).press(Key::Downloads).go_to(button).press(Key::Ok);
        CHECK((psp.names_in_question() == Strings{"A001: 39 KB", "A005: its file goes with another game"}));
        if (fails) psp.put(iso + "A001.iso", an_iso("ABCD-00001", 41'000));
        psp.answer_delete();
        psp.download();
        CHECK(psp.view().asks == fails && psp.holds(iso + "A001.iso") == fails);
        if (fails) psp.press(Key::Ok);
        CHECK(psp.ticked() == (fails ? Strings{"A005"} : Strings{}));
        if (!fails) CHECK((psp.marked() == Strings{"A002", "A003", "A004"}));
        psp.start();
        psp.to_tab("Downloads");
        CHECK(psp.view().rows.size() == (fails ? 1 : 0));
    }
}

// ---- From Downloads

TEST(a_finished_download_from_its_options) {
    for (const bool offline : {false, true}) {
        Owner psp;
        psp.start();
        psp.open_library().select({"A005", "A006"});
        psp.press(Key::Downloads);
        if (psp.view().title != "Downloads") psp.press(Key::Ok);
        psp.download();
        if (offline) {
            psp.site.nets["https://"] = rb::Net::Offline;
            psp.start();
        }
        psp.to_tab("Downloads").go_to("A005").press(Key::Select);
        CHECK((psp.row_texts() == Strings{"Remove from the list", button}) && psp.row_at_cursor() == "Remove from the list");
        psp.go_to(button);
        for (int i = 0; i < 2; ++i) psp.app->key(Key::Ok);  // the second one opens the game's page, so nothing asks
        psp.settle();
        CHECK(!psp.view().asks && psp.view().kind == Kind::Game);
        psp.press(Key::Back);
        psp.go_to("A005").press(Key::Select).go_to(button).press(Key::Ok);
        CHECK(psp.asks_about("A005") && psp.row_at_cursor() == "Keep" && psp.view().detail == "frees 1000 B");
        psp.press(Key::Ok);
        CHECK(psp.view().title == "Downloads" && psp.view().rows.size() == 2);
        psp.go_to("A005").press(Key::Select).go_to(button).press(Key::Ok);
        psp.answer_delete();
        psp.count_scans();
        psp.download();
        CHECK(!psp.holds(iso + "A005.iso") && psp.holds(iso + "A006.iso") && psp.view().rows.size() == 1 && !psp.view().asks);
        CHECK(!has(psp.view().message, "Looking") && psp.scans() == 0);
        if (offline) continue;
        for (int i = 0; i < 4 && psp.view().kind != Kind::Home && psp.view().kind != Kind::Library; ++i) psp.press(Key::NextTab);
        if (psp.view().kind == Kind::Home) psp.open_library();
        CHECK((psp.marked() == Strings{"A001", "A002", "A003", "A004", "A006"}));
    }
}

TEST(a_finished_download_that_was_changed_or_is_away) {
    Owner psp;
    psp.start();
    psp.open("A005").press(Key::Ok);
    psp.download();
    psp.to_tab("Downloads").press(Key::Select).go_to(button);
    psp.files.losePowerAt = psp.files.calls + 1;
    psp.press(Key::Ok);
    CHECK(psp.view().asks && psp.view().title == "This game can't be deleted" && has(psp.view().message, "can't be read now"));
    psp.files.restart();
    psp.press(Key::Ok);
    psp.put(iso + "A005.iso", an_iso("ABCD-00001", 40'000));
    psp.press(Key::Select).go_to(button).press(Key::Ok);
    CHECK(psp.view().asks && psp.view().title == "This game can't be deleted" && psp.view().message.starts_with("A005\nIt stays, because"));
    psp.press(Key::Ok);
    psp.download();
    CHECK(psp.holds(iso + "A005.iso") && psp.view().rows.size() == 1);
}

TEST_MAIN

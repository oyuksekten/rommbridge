// "Download all covers" and "Download all game lists" for the consoles that the player has ticked, in the whole app.
#include "app_tools_psp.hpp"

namespace {

const std::string byBoth = "Download all lists and covers", allLists = "Download all game lists", allCovers = "Download all covers";
const std::string psp10 = "PlayStation Portable", snes = "Super Nintendo", psx = "PS one";

// 30 games for the PSP, 10 for the PS1 and 10 for the Super Nintendo, and a console that Home hides.
struct Shelves : Psp {
    std::string more;
    Shelves() {
        packCover = [](const std::string& file, bool&) { return "packed " + file; };
        site.coverTime = "1";
        site.games.clear();
        for (int i = 0; i < 30; ++i) add("Game " + std::to_string(100 + i), 1000);
        for (int i = 0; i < 10; ++i) add("Old " + std::to_string(10 + i), 1000, "psx", ".bin");
        for (int i = 0; i < 10; ++i) add("Other " + std::to_string(10 + i), 1000, "snes", ".sfc");
        list();
    }
    void list(bool withPs1 = true) {
        site.platforms = R"([{"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":30},)" +
                         std::string(withPs1 ? R"({"id":5,"slug":"psx","name":"PS one","rom_count":10},)" : "") +
                         R"({"id":2,"slug":"snes","name":"Super Nintendo","rom_count":10},{"id":8,"slug":"arcade","name":"Arcade","rom_count":70})" + more + "]";
    }
    Shelves& restart() {
        start();
        return *this;
    }
    // Opens the page with the consoles.
    Shelves& pick(const std::string& what) {
        if (view().title != "Lists and covers") to_tab("Settings").go_to("Lists and covers").press(Key::Ok);
        go_to(what).press(Key::Ok);
        CHECK(view().kind == Kind::Room);
        return *this;
    }
    Shelves& tick(const std::string& console) {
        go_to(console).press(Key::Ok);
        return *this;
    }
    Shelves& download() {
        press(Key::Downloads);
        CHECK(view().asks);
        press({Key::Right, Key::Ok});
        CHECK(view().title == "Lists and covers");
        return *this;
    }
    Shelves& back() {
        press(Key::Back);
        return *this;
    }
    // The ticked ones, with a space after each.
    std::string ticked() const {
        std::string all;
        for (const Row& row : view().rows) all += row.tick == rb::Tick::On ? row.text + " " : "";
        return all;
    }
    std::string the(const std::string& text) const { return row(view(), text).detail; }
    // How many covers of a console came.
    int covers(int platform) {
        int count = 0;
        for (const auto& [path, file] : files.files)
            if (path.starts_with(data + "/covers/") && has(path, "/" + std::to_string(platform) + "-")) ++count;
        return count;
    }
    // Only the Jobs thread works, so that what loads goes on later.
    Shelves& jobs(std::initializer_list<Key> keys) {
        for (const Key key : keys) {
            app->key(key);
            while (app->work(Worker::Jobs)) {}
        }
        return *this;
    }
    Shelves& jobs_at(const std::string& text) {
        for (int i = 0; i < 20; ++i) app->key(Key::Up);
        for (int i = 0; i < 20 && view().rows.at(static_cast<size_t>(view().cursor)).text != text; ++i) app->key(Key::Down);
        CHECK(view().rows.at(static_cast<size_t>(view().cursor)).text == text);
        return jobs({Key::Ok});
    }
    int asked(int platform) { return site.count("platform_ids=" + std::to_string(platform) + "&"); }
};

const std::string all = "All consoles " + psp10 + " " + psx + " " + snes + " ";

}  // namespace

TEST(at_first_all_are_ticked) {
    Shelves psp;
    for (const std::string& what : {byBoth, allLists, allCovers}) {
        psp.restart().pick(what);
        CHECK(psp.ticked() == all && psp.view().rows.size() == 4);  // without the hidden one
        CHECK(row(psp.view(), snes).before == "10 games" && !psp.the(snes).empty() && psp.the(snes) != "...");
        CHECK(has(psp.view().bar, " free: fits"));
    }
}

TEST(only_the_ticked_ones_come) {
    Shelves psp;
    psp.restart().pick(allCovers).tick(psp10).press(Key::Downloads);
    CHECK(psp.view().asks && has(psp.view().message, "About 20 covers are missing."));
    psp.press(Key::Back);
    CHECK(psp.view().kind == Kind::Room && psp.ticked() == psx + " " + snes + " ");  // not now, and the ticks stay
    psp.press({Key::Downloads, Key::Right});
    psp.app->key(Key::Ok);
    CHECK(has(psp.the(allCovers), "Counting"));
    while (psp.app->work(Worker::Jobs)) {}
    ++psp.clock;
    psp.app->tick();
    CHECK(psp.the(allCovers) == "0 of 20 covers, 0%");
    psp.settle();
    CHECK(psp.the(allCovers) == "Done" && psp.covers(10) == 0 && psp.covers(5) == 1 && psp.covers(2) == 1 && psp.site.count("/cover/small") == 20);
    // What was chosen is there the next time, and what is saved.
    psp.restart().pick(allCovers);
    CHECK(psp.ticked() == psx + " " + snes + " " && psp.the(snes) == "Saved" && psp.the(psp10) != "Saved");
    psp.press(Key::Downloads);
    CHECK(!psp.view().asks && has(psp.view().message, "All covers of these consoles are saved already."));
    // Unticking deletes nothing.
    psp.tick(psp10).tick(snes).download().settle();
    CHECK(psp.covers(2) == 1 && psp.covers(10) == 1);
}

TEST(nothing_ticked) {
    Shelves psp;
    psp.restart().pick(allCovers).tick("All consoles").press(Key::Downloads);
    CHECK(!psp.view().asks && psp.view().message == "Choose at least one console." && psp.site.count("/cover/small") == 0);
}

TEST(each_has_its_own_choice) {
    Shelves psp;
    psp.restart().pick(allLists).tick(psp10).download();
    psp.settle();
    CHECK(psp.the(allLists) == "Done");
    psp.pick(allCovers);
    CHECK(psp.ticked() == all);
    psp.tick(snes).download();
    psp.settle();
    psp.restart().pick(allLists);
    CHECK(psp.ticked() == psx + " " + snes + " ");
    psp.back().pick(allCovers);
    CHECK(psp.ticked() == psp10 + " " + psx + " ");
    // They differ, so the page for both begins with all; and it sets both.
    psp.back().pick(byBoth);
    CHECK(psp.ticked() == all);
    psp.back().pick(allLists);
    CHECK(psp.ticked() == psx + " " + snes + " ");  // it was only looked at
    psp.back().pick(byBoth).tick(psp10).tick(psx).download();
    psp.settle();
    for (const std::string& what : {allLists, allCovers, byBoth}) {
        psp.pick(what);
        CHECK(psp.ticked() == snes + " ");
        psp.back();
    }
}

TEST(the_same_consoles_after_a_restart) {
    Shelves psp;
    psp.restart().pick(allCovers).tick(psp10).press({Key::Downloads, Key::Right});
    psp.app->key(Key::Ok);
    for (int i = 0; i < 500 && psp.site.count("/cover/small") < 5; ++i) psp.app->work(Worker::Jobs) || psp.app->work(Worker::Covers);
    while (psp.app->work(Worker::Jobs)) {}
    psp.restart();  // settles until all are here
    CHECK(psp.site.count("/cover/small") == 20 && psp.covers(10) == 0);
}

TEST(consoles_that_come_and_go) {
    Shelves psp;
    psp.restart().pick(allLists).tick(psx).download().settle();
    psp.more = R"(,{"id":3,"slug":"nes","name":"Famicom","rom_count":4})";
    psp.list();
    psp.restart().pick(allLists);
    CHECK(psp.ticked() == psp10 + " " + snes + " ");  // the new one isn't ticked
    psp.back().pick(allCovers);
    CHECK(has(psp.ticked(), "Famicom ") && psp.ticked().starts_with("All consoles "));  // here all were
    // One that is gone is left out, and is ticked as before when it comes back.
    psp.back().pick(allLists).tick("Famicom").tick(psx).tick(psp10);
    psp.download().settle();
    psp.list(false);
    psp.restart().pick(allLists);
    CHECK(psp.ticked() == snes + " Famicom " && psp.view().message.empty());
    psp.tick("Famicom").download().settle();
    psp.list();
    psp.restart().pick(allLists);
    CHECK(psp.ticked() == psx + " " + snes + " ");
}

TEST(what_does_not_fit) {
    Shelves psp;
    psp.files.space = rb::spareBytes + 1000;
    psp.restart().pick(allCovers);
    CHECK(has(psp.view().bar, " free: too much") && has(psp.view().message, "64 MB on the memory stick always stay free."));
    psp.press(Key::Downloads);
    CHECK(psp.view().asks && has(psp.view().message, "There is no room for them now"));
}

const std::string noneOnHome = "none of the chosen consoles is on Home";

// The only ticked console is gone from the server, and comes back.
TEST(none_of_the_chosen_consoles_is_there) {
    Shelves psp;
    psp.restart().pick(allCovers).tick("All consoles").tick(psx).jobs({Key::Downloads, Key::Right, Key::Ok});
    CHECK(psp.the(allCovers) == "0 of 10 covers, 0%");
    psp.list(false);
    psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok);
    CHECK(psp.the(allCovers) == "Stopped" && has(psp.view().message, noneOnHome) && psp.view().warns);
    CHECK(psp.site.count("/cover/small") == 0 && !psp.app->should_sleep());
    psp.list();
    psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok);
    CHECK(psp.the(allCovers) == "Done" && psp.site.count("/cover/small") == 10 && !has(psp.view().message, noneOnHome));
}

// The covers of the new choice are saved already, so only the lists are asked about. The covers don't stay stopped.
TEST(a_new_choice_for_both_when_none_was_there) {
    Shelves psp;
    psp.restart().pick(allCovers).tick("All consoles").tick(snes).download().settle();
    psp.pick(allCovers).tick(snes).tick(psx).jobs({Key::Downloads, Key::Right, Key::Ok});
    psp.list(false);
    psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok);
    CHECK(psp.the(allCovers) == "Stopped" && has(psp.view().message, noneOnHome));
    psp.pick(byBoth).tick(psp10).download().settle();
    CHECK(psp.the(allLists) == "Done" && psp.the(allCovers) == "Done" && !has(psp.view().message, noneOnHome));
    CHECK(psp.covers(2) == 1 && psp.covers(10) == 0);
    // It isn't wanted any more after a restart either.
    psp.list();
    psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok);
    CHECK(psp.the(allCovers).empty() && psp.covers(5) == 0);
}

// Nothing goes on, but it is still wanted. That can be taken back where it was asked for.
TEST(what_waits_for_a_console_can_be_cancelled) {
    for (const std::string& what : {allLists, allCovers}) {
        Shelves psp;
        const auto ok = [&] {
            for (const auto& [key, does] : psp.view().keys)
                if (key == Key::Ok) return does;
            return std::string();
        };
        psp.restart().pick(what).tick("All consoles").tick(psx).jobs({Key::Downloads, Key::Right, Key::Ok});
        psp.list(false);
        psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok).go_to(what);
        CHECK(psp.the(what) == "Stopped" && ok() == "Cancel");
        psp.press(Key::Ok);
        CHECK(psp.view().kind != Kind::Room && psp.the(what).empty() && ok() == "Download" && !has(psp.view().message, noneOnHome));
        // Also after a restart with the console.
        psp.list();
        psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok);
        CHECK(psp.the(what).empty() && psp.covers(5) == 0);
        psp.pick(what);
        CHECK(psp.ticked() == psx + " ");  // the choice stays
    }
}

// The same for one that Home hides, while it loads.
TEST(the_chosen_console_is_hidden) {
    Shelves psp;
    psp.restart().to_tab("Settings").go_to("Show all consoles").press(Key::Ok).go_to("Lists and covers").press(Key::Ok);
    psp.pick(allCovers).tick("All consoles").tick("Arcade").jobs({Key::Downloads, Key::Right, Key::Ok});
    CHECK(psp.the(allCovers) == "0 of 70 covers, 0%");
    psp.jobs({Key::Back}).jobs_at("Show all consoles").jobs_at("Lists and covers");
    CHECK(psp.the(allCovers) == "Stopped" && has(psp.view().message, noneOnHome) && !psp.app->should_sleep());
    psp.jobs({Key::Back}).jobs_at("Show all consoles").jobs_at("Lists and covers");
    CHECK(psp.the(allCovers) == "0 of 70 covers, 0%" && !has(psp.view().message, noneOnHome));
    // Another choice ends it.
    psp.jobs({Key::Back}).jobs_at("Show all consoles").jobs_at("Lists and covers");
    psp.go_to(allCovers).press(Key::Ok);
    psp.pick(allCovers).tick(snes).download().settle();
    CHECK(psp.the(allCovers) == "Done" && psp.covers(2) == 1);
}

// Without an answer of the server nobody knows whether they are gone.
TEST(home_is_not_there_yet) {
    Shelves psp;
    psp.restart().pick(allCovers).tick("All consoles").tick(psx).jobs({Key::Downloads, Key::Right, Key::Ok});
    const auto nets = psp.site.nets;
    psp.site.nets[origin] = rb::Net::Offline;
    psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok);
    CHECK(psp.the(allCovers).empty() && !has(psp.view().message, noneOnHome));
    psp.site.nets = nets;
    psp.restart();
    CHECK(psp.site.count("/cover/small") == 10);
}

// "Try again" is about what the player had wanted before the restart too.
TEST(the_notes_can_be_read_again) {
    Shelves psp;
    bool broken = false;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (broken && call == "read" && has(path, "/all-covers-")) psp.files.failAt = psp.files.calls + 1;
    };
    psp.restart().pick(allCovers).tick(psp10).jobs({Key::Downloads, Key::Right, Key::Ok});
    broken = true;
    psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok).go_to(allCovers).press(Key::Ok);
    CHECK(has(psp.view().message, "can't be read now. Try again.") && psp.site.count("/cover/small") == 0);
    broken = false;
    psp.press(Key::Ok);
    CHECK(psp.the(allCovers) == "Done" && psp.site.count("/cover/small") == 20 && !has(psp.view().message, "Try again"));
}

// What is asked is about the ticked ones, and all of them are counted.
TEST(another_console_right_after_start) {
    Shelves psp;
    psp.restart().pick(allCovers).tick(psx).tick(snes).download().settle();
    psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok).go_to(allCovers);
    psp.app->key(Key::Ok);
    for (int i = 0; i < 200 && psp.view().bar == "Counting"; ++i) psp.app->work(Worker::Jobs);
    CHECK(psp.the(psp10) == "Saved" && psp.the(snes) == "...");
    for (const Key key : {Key::Down, Key::Down, Key::Down, Key::Downloads, Key::Ok}) psp.app->key(key);
    psp.settle();
    CHECK(psp.ticked() == psp10 + " " + snes + " " && !psp.view().asks && psp.view().message.empty());
    // Now START comes after the tick.
    psp.press(Key::Downloads);
    CHECK(psp.view().asks && has(psp.view().message, "About 10 covers are missing."));
}

TEST(start_twice_while_the_app_is_busy) {
    for (const bool counted : {false, true}) {
        Shelves psp;
        psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok).go_to(allCovers);
        psp.app->key(Key::Ok);
        if (counted) psp.settle();
        psp.app->key(Key::Downloads);
        CHECK(has(psp.view().message, "Counting what is saved already"));  // so the player sees that it was taken
        psp.app->key(Key::Downloads);
        psp.settle();
        CHECK(psp.view().asks);
        psp.press(Key::Back);
        CHECK(!psp.view().asks && psp.view().kind == Kind::Room && psp.view().message.empty());
        psp.press(Key::Downloads);
        CHECK(psp.view().asks);
    }
}

// Looking through the consoles meanwhile changes nothing.
TEST(arrows_after_start) {
    for (const Key key : {Key::Down, Key::Up, Key::Next, Key::Previous}) {
        Shelves psp;
        psp.restart().pick(allCovers);
        psp.app->key(Key::Downloads);
        psp.app->key(key);
        CHECK(has(psp.view().message, "Counting what is saved already"));
        psp.settle();
        CHECK(psp.view().asks);
    }
}

// After another choice nothing is asked any more, also when the page was closed and opened again.
TEST(another_key_after_start) {
    for (const std::vector<Key>& keys : {std::vector{Key::Ok}, {Key::Down, Key::Ok}, {Key::Back, Key::Ok}, {Key::Select}}) {
        Shelves psp;
        psp.restart().pick(allCovers);
        psp.app->key(Key::Downloads);
        for (const Key key : keys) psp.app->key(key);
        psp.settle();
        CHECK(!psp.view().asks && psp.view().kind == Kind::Room && psp.view().message.empty());
    }
}

// The drive answers for the page about the lists when that about the covers is open already.
TEST(a_late_count_is_not_for_another_page) {
    Shelves psp;
    psp.restart().pick(allLists).download().settle();
    psp.site.platforms.replace(psp.site.platforms.find("\"rom_count\":30"), 14, "\"rom_count\":3030");
    psp.restart().pick(allCovers);
    const std::string covers = psp.the(psp10);
    psp.restart().to_tab("Settings").go_to("Lists and covers").press(Key::Ok).go_to(allLists);
    bool once = false;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (once || call != "size" || !has(path, "/10-name-up") || psp.view().kind != Kind::Room) return;
        once = true;
        psp.app->key(Key::Back);
        while (psp.view().rows[static_cast<size_t>(psp.view().cursor)].text != allCovers) psp.app->key(Key::Down);
        psp.app->key(Key::Ok);
    };
    psp.press(Key::Ok);
    std::printf("  %s, %s\n", covers.c_str(), psp.the(psp10).c_str());
    CHECK(once && psp.view().title == "Covers: which consoles?" && psp.the(psp10) == covers);
}

// Looking at a console saves its covers, whether it is ticked or not.
TEST(browsing_saves_the_others_too) {
    Shelves psp;
    psp.restart().pick(allCovers).tick(psp10).download().settle();
    psp.restart().open_library();
    CHECK(psp.covers(10) == 1);
}

// One that loads goes on when its choice stays, and begins with the new one when it doesn't.
TEST(choosing_again_while_the_covers_come) {
    Shelves psp;
    psp.restart().pick(allCovers).tick(psp10).press({Key::Downloads, Key::Right});
    psp.app->key(Key::Ok);
    for (int i = 0; i < 500 && psp.site.count("/cover/small") < 5; ++i) psp.app->work(Worker::Jobs) || psp.app->work(Worker::Covers);
    psp.app->key(Key::Up);
    while (psp.view().rows[static_cast<size_t>(psp.view().cursor)].text != byBoth) psp.app->key(Key::Up);
    const auto jobs = [&](Key key) {
        psp.app->key(key);
        while (psp.app->work(Worker::Jobs)) {}
    };
    jobs(Key::Ok);
    CHECK(psp.view().kind == Kind::Room && psp.ticked() == all);
    for (const Key key : {Key::Down, Key::Down, Key::Ok, Key::Downloads, Key::Right, Key::Ok}) jobs(key);  // without the PS1
    psp.settle();
    CHECK(psp.the(allLists) == "Done" && psp.the(allCovers) == "Done" && psp.covers(10) == 1 && psp.covers(2) == 1);
}

TEST(disconnecting_forgets_the_choice) {
    Shelves psp;
    psp.restart().pick(allCovers).tick(psp10).download().settle();
    const auto notes = [&] { return std::ranges::count_if(psp.files.files, [](const auto& file) { return has(file.first, "/all-covers-"); }); };
    CHECK(notes() == 1);
    psp.back().back();
    psp.to_tab("Settings").go_to("Disconnect").press({Key::Ok, Key::Right, Key::Ok});
    psp.settle();
    CHECK(notes() == 0);
}

TEST_MAIN

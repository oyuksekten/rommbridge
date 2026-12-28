// Settings > "App updates": what the player sees and is asked, and that an update never meets a download.
#include "update_server.hpp"

using Strings = std::vector<std::string>;
using rb::GameStart;
using rb::StartKind;

namespace {

struct Updating : Psp {
    UpdateServer server{*this};
    Updating() { server.publish("0.2.0", "Games start faster."); }
    Updating& open_page() {
        to_tab("Settings").go_to("App updates").press(Key::Ok);
        CHECK(view().title == "App updates");
        return *this;
    }
    // From the page to the end of the question.
    Updating& install() {
        go_to("Update to 0.2.0").press({Key::Ok, Key::Right, Key::Ok});
        CHECK(!view().asks);
        return *this;
    }
    bool untouched() const { return files.files.at(ownProgram).data == server.before && !holds(oldFolder + "/EBOOT.PBP") && !holds(ownProgram + ".update-new"); }
    std::string home_note() {
        while (view().title == "App updates") press(Key::Back);
        to_tab("RomMBridge");
        return view().bar;
    }
};

}  // namespace

TEST(without_the_setting_there_is_nothing_about_updates) {
    Updating psp;
    psp.updates = {};
    psp.startsGames = false;  // all rows on one screen
    psp.start().pass(120);
    psp.to_tab("Settings");
    CHECK(!std::ranges::contains(psp.row_texts(), "App updates") && psp.row_texts().size() == 6 && psp.server.asked() == 0 && !psp.holds(data + "/updates.txt"));
    psp.app->work(Worker::Downloads);
    CHECK(psp.untouched());
}

TEST(from_the_note_to_the_start) {
    Updating psp;
    psp.start().pass(2);
    CHECK(psp.server.asked() == 1);
    CHECK(psp.view().kind == Kind::Home && psp.view().bar == "Version 0.2.0 is here. See Settings.");
    psp.to_tab("Settings").go_to("App updates");
    CHECK(psp.row_at_cursor() == "App updates" && row(psp.view(), "App updates").detail == "Version 0.2.0 is here");
    psp.open_page();
    CHECK((psp.row_texts() == Strings{"Update to 0.2.0", "Check at the start", "Version"}) && row(psp.view(), "Version").detail == "0.1, stable");
    CHECK(psp.server.asked() == 1);  // it is known
    psp.press(Key::Ok);
    CHECK(psp.view().asks && psp.view().title == "Update to 0.2.0?" && has(psp.view().message, "New: Games start faster.") && psp.row_at_cursor() == "Later");
    psp.press(Key::Ok);
    psp.app->work(Worker::Downloads);
    CHECK(psp.untouched());
    psp.install();
    CHECK(psp.view().working && psp.row_texts()[0] == "Update to 0.2.0" && !psp.app->should_sleep());
    psp.download();
    CHECK(psp.files.files.at(ownProgram).data == psp.server.after && psp.files.files.at(oldFolder + "/EBOOT.PBP").data == psp.server.before);
    CHECK(psp.view().asks && psp.view().title == "Start RomMBridge again?" && psp.row_at_cursor() == "Later" && !psp.view().working);
    CHECK(!psp.app->take_start());
    psp.press(Key::Ok);
    CHECK(psp.view().title == "App updates" && psp.row_at_cursor() == "Start RomMBridge again" && has(psp.view().message, "Version 0.2.0 is installed."));
    psp.pass(3);
    CHECK(!psp.view().asks);  // only once by itself
    psp.press({Key::Ok, Key::Right, Key::Ok});
    const std::optional<GameStart> start = psp.app->take_start();
    CHECK(start && start->kind == StartKind::Self && start->file == ownProgram && start->arguments == ownProgram && start->apitype == 0x141 && start->game == "RomMBridge");
    CHECK(psp.home_note().empty());
}

TEST(the_next_start_tidies_up_after_a_while) {
    Updating psp;
    psp.put(oldFolder + "/EBOOT.PBP", "the old one");
    psp.put(oldNote, "made up");
    psp.start().pass(15);
    CHECK(psp.holds(oldFolder + "/EBOOT.PBP"));
    psp.pass(10);
    CHECK(!psp.holds(oldFolder + "/EBOOT.PBP") && psp.holds(ownProgram) && psp.holds(accountFile) && !psp.holds(oldNote));
    // Without the note it is the player's.
    psp.put(oldFolder + "/EBOOT.PBP", "mine");
    psp.start().pass(130);
    CHECK(psp.holds(oldFolder + "/EBOOT.PBP"));
}

TEST(the_switch_for_the_start) {
    Updating psp;
    psp.start().pass(2);
    psp.open_page().go_to("Check at the start").press(Key::Ok);
    CHECK(row(psp.view(), "Check at the start").detail == "Off" && psp.files.files.at(data + "/updates.txt").data == "don't look\n");
    const int asked = psp.server.asked();
    psp.start().pass(60);
    CHECK(psp.server.asked() == asked && psp.view().bar.empty());
    psp.open_page();
    CHECK(psp.server.asked() == asked + 1 && row(psp.view(), "Check at the start").detail == "Off");  // the page asks by itself
}

TEST(a_check_that_fails_at_the_start_is_not_told) {
    Updating psp;
    psp.site.nets["https://updates"] = rb::Net::Offline;
    psp.start().pass(60);
    CHECK(psp.server.asked() == 1 && psp.view().bar.empty() && psp.view().message.empty());
    psp.site.nets.clear();
    psp.app->network_back();
    psp.pass(2);
    CHECK(psp.server.asked() == 2 && psp.view().bar == "Version 0.2.0 is here. See Settings.");
}

TEST(no_check_before_the_players_own_server_answers) {
    Updating psp;
    psp.site.nets[origin] = rb::Net::Offline;
    psp.start().pass(60);
    CHECK(psp.server.asked() == 0);
}

TEST(the_page_says_what_went_wrong) {
    Updating psp;
    psp.site.replies["/stable/psp.json"] = {200, "{}"};
    psp.start();
    psp.open_page();
    CHECK(psp.view().warns && psp.view().message == "The update server's answer can't be trusted. Nothing was changed." && psp.row_at_cursor() == "Check for updates");
    psp.server.publish("0.1.0", "The same.");
    psp.press(Key::Ok);
    CHECK(!psp.view().warns && psp.view().message == "You have the newest RomMBridge." && row(psp.view(), "Check for updates").detail == "Up to date");
}

TEST(not_beside_downloads_battery_usb_or_a_hold) {
    Updating psp;
    psp.start();
    psp.download_one("Alpha");  // the queue hasn't begun
    psp.to_tab("Settings").go_to("App updates").press({Key::Ok, Key::Ok});
    CHECK(!psp.view().asks && psp.view().warns && psp.view().message == "Wait until your downloads are done, or pause them.");
    psp.download();
    psp.press(Key::Ok);
    CHECK(psp.view().asks);
    psp.press(Key::Back);
    psp.server.batteryLow = true;
    psp.press(Key::Ok);
    CHECK(!psp.view().asks && psp.view().message == "Battery is low. Connect the charger.");
    psp.server.batteryLow = false;
    psp.press(Key::Ok);
    psp.server.usb = rb::UsbNow::On;  // while the question is open
    psp.press({Key::Right, Key::Ok});
    CHECK(psp.view().message == "Turn off the USB connection first.");
    psp.server.usb = rb::UsbNow::Off;
    psp.app->hold("The memory stick isn't there");
    psp.press(Key::Ok);
    CHECK(psp.view().message == "The memory stick isn't there");
    psp.app->hold("");
    CHECK(psp.untouched());
    psp.install().download();
    CHECK(!psp.untouched());
}

TEST(not_beside_a_delete_and_a_delete_waits) {
    Updating psp;
    psp.site.games[0].files[0].size = 40'000;
    psp.put("ms0:/ISO/Alpha.iso", an_iso("", 40'000));
    psp.start();
    const auto delete_alpha = [&] {
        psp.to_tab("RomMBridge");
        psp.open_library().to_game("Alpha").press(Key::Ok).go_to("Delete").press({Key::Ok, Key::Right});
        CHECK(psp.view().asks && psp.row_at_cursor() == "Delete");
        psp.press(Key::Ok);
    };
    const auto to_updates = [&] {
        while (psp.view().title != "RomMBridge") psp.press(Key::Back);
        psp.to_tab("Settings").go_to("App updates").press({Key::Ok, Key::Ok});
    };
    delete_alpha();
    to_updates();
    CHECK(!psp.view().asks && psp.view().message == "Wait until the games are deleted.");
    psp.download();
    CHECK(!psp.holds("ms0:/ISO/Alpha.iso") && psp.untouched());

    // The other way round: the game goes after the last step.
    psp.put("ms0:/ISO/Alpha.iso", an_iso("", 40'000));
    psp.start();
    to_updates();
    psp.press({Key::Right, Key::Ok});
    bool pressed = false;
    psp.downloads.onChunk = [&](size_t) {
        if (std::exchange(pressed, true)) return;
        while (psp.view().title != "RomMBridge") psp.press(Key::Back);
        delete_alpha();
        CHECK(psp.holds("ms0:/ISO/Alpha.iso"));
    };
    bool stillThere = false;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "rename" && path == ownProgram + ".update-new") stillThere = psp.files.files.contains("ms0:/ISO/Alpha.iso");
    };
    psp.download();
    psp.files.before = {};
    CHECK(pressed && stillThere && !psp.holds("ms0:/ISO/Alpha.iso") && psp.files.files.at(ownProgram).data == psp.server.after);
}

TEST(nothing_else_begins_until_the_last_step_is_done) {
    Updating psp;
    psp.start();
    psp.open_page().install();
    psp.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "rename" && path == ownProgram + ".update-new") psp.files.failAt = psp.files.calls + 1;
    };
    psp.app->work(Worker::Downloads);
    psp.pass(1);
    CHECK(psp.view().warns && psp.view().message == "The update isn't finished. Leave the memory stick in and RomMBridge open.");
    CHECK(!psp.holds(ownProgram) && psp.files.files.at(oldFolder + "/EBOOT.PBP").data == psp.server.before);
    psp.press(Key::Back);
    psp.to_tab("RomMBridge");
    psp.download_one("Alpha");
    const size_t fetches = psp.downloads.fetches.size();
    psp.download();
    CHECK(psp.downloads.fetches.size() == fetches && !psp.holds(ownProgram));
    psp.files.before = {};
    psp.download();
    CHECK(psp.files.files.at(ownProgram).data == psp.server.after && psp.holds("ms0:/ISO/Alpha.iso"));
}

TEST(a_new_download_waits_for_the_update) {
    Updating psp;
    psp.start();
    psp.open_page().install();
    bool added = false;
    Strings order;
    psp.downloads.onFetch = [&] { order.push_back(psp.downloads.fetches.back().url); };
    psp.downloads.onChunk = [&](size_t) {
        if (std::exchange(added, true)) return;
        psp.press(Key::Back);
        psp.to_tab("RomMBridge");
        psp.download_one("Alpha");
        CHECK(!psp.app->holding() && psp.view().working);
    };
    psp.app->work(Worker::Downloads);
    CHECK(order.size() == 2 && has(order[0], "updates.example") && has(order[1], "/api/roms/"));
    CHECK(psp.files.files.at(ownProgram).data == psp.server.after && psp.holds("ms0:/ISO/Alpha.iso"));
}

TEST(a_hold_ends_it_and_waits_for_that) {
    Updating psp;
    psp.start();
    psp.open_page().install();
    psp.downloads.onChunk = [&](size_t sent) {
        if (sent < 20'000 || !psp.app) return;
        psp.app->hold("Battery is low. Connect the charger.");
        CHECK(!psp.app->holding());
    };
    psp.app->work(Worker::Downloads);
    CHECK(psp.app->holding() && psp.untouched());
    psp.pass(1);
    CHECK(psp.view().title == "App updates" && psp.view().message == "The update was stopped. Battery is low. Connect the charger." && !psp.view().working);
}

TEST(the_player_can_stop_it) {
    Updating psp;
    psp.start();
    psp.open_page().install();
    psp.downloads.onChunk = [&](size_t sent) {
        if (sent != 20'000) return;
        psp.pass(1);
        CHECK(psp.view().rows[0].percent > 0 && has(psp.view().rows[0].detail, "Downloading, ") && label(psp.view(), Key::Ok) == "Stop");
        psp.press(Key::Ok);
    };
    psp.app->work(Worker::Downloads);
    psp.pass(1);
    CHECK(psp.view().message == "The update was stopped." && psp.untouched());
}

TEST(without_the_custom_firmware_the_player_starts_it) {
    Updating psp;
    psp.startsGames = false;
    psp.start();
    psp.open_page().install().download();
    CHECK(!psp.view().asks && psp.view().message == "Version 0.2.0 is installed. Close RomMBridge and start it again to use it.");
    CHECK((psp.row_texts() == Strings{"Check at the start", "Version"}));
}

TEST(the_older_version_says_so) {
    Updating psp;
    psp.put(oldFolder + "/EBOOT.PBP", "the old one");
    psp.put(oldNote, "made up");
    psp.updates.place.fromSpare = true;
    psp.server.publish("0.1.0", "The same.");
    psp.start().download().pass(60);
    CHECK(psp.holds(oldFolder + "/EBOOT.PBP"));
    psp.site.replies["/stable/psp.json"] = {200, ""};
    psp.open_page();
    CHECK((psp.row_texts() == Strings{"Check for updates", "Start the new version", "Check at the start", "Version"}));
    psp.go_to("Start the new version").press({Key::Ok, Key::Right, Key::Ok});
    CHECK(psp.app->take_start()->file == ownProgram);
}

TEST(with_all_threads) {
    Updating psp;
    psp.start();
    std::atomic<bool> stop = false;
    std::vector<std::thread> threads;
    for (const Worker worker : {Worker::Jobs, Worker::Covers, Worker::Downloads})
        threads.emplace_back([&psp, &stop, worker] {
            while (!stop || psp.app->work(worker))
                if (!psp.app->work(worker)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        });
    // Keys only: the threads do the work.
    const auto until = [&](auto is) {
        for (int i = 0; i < 5000; ++i) {
            ++psp.clock;
            psp.app->tick();
            if (is(psp.view())) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        return false;
    };
    for (int i = 0; i < 4 && psp.view().title != "Settings"; ++i) psp.app->key(Key::NextTab);
    psp.keys_to("App updates");
    psp.app->key(Key::Ok);
    CHECK(until([](const View& view) { return !view.rows.empty() && view.rows[0].text == "Update to 0.2.0"; }));
    for (const Key key : {Key::Ok, Key::Right, Key::Ok}) psp.app->key(key);
    CHECK(until([](const View& view) { return view.asks; }));
    psp.app->stop();
    stop = true;
    for (std::thread& thread : threads) thread.join();
    CHECK(psp.files.files.at(ownProgram).data == psp.server.after);
}

TEST(a_check_ends_with_stop_and_with_the_page) {
    for (const Key key : {Key::Ok, Key::Back}) {
        Updating psp;
        psp.put(data + "/updates.txt", "don't look\n");
        psp.start();
        psp.to_tab("Settings").go_to("App updates");
        bool ended = false;
        psp.site.whileAsked = [&](const rb::Request& request) {
            if (!has(request.url, "updates.example")) return true;
            CHECK(request.keepGoing() && psp.row_at_cursor() == "Check for updates" && label(psp.view(), Key::Ok) == "Stop");
            psp.app->key(key);
            return !(ended = !request.keepGoing());
        };
        psp.press(Key::Ok);
        CHECK(ended && psp.server.asked() == 1 && (psp.view().title == "App updates") == (key == Key::Ok) && !psp.view().warns);
        psp.site.whileAsked = {};
        if (key == Key::Ok) psp.press(Key::Ok);
        else psp.to_tab("Settings").go_to("App updates").press(Key::Ok);
        CHECK(psp.server.asked() == 2 && psp.row_at_cursor() == "Update to 0.2.0");
    }
}

// ---- Beside Play and the search for the player's own games

// A check that nobody waits for begins on the page of Alpha, and Play is pressed when the server has been silent for `seconds`. Alpha's
// file goes before that when !starts.
struct PlayInCheck : Updating {
    int asks = 0;
    std::optional<GameStart> start_;
    void run(int seconds, bool starts) {
        put("ms0:/ISO/Alpha.iso", an_iso("", 40'000));
        site.nets["https://updates.example.invalid"] = rb::Net::Offline;
        start().pass(2);
        CHECK(server.asked() == 1);
        open_library().to_game("Alpha").press(Key::Ok);
        CHECK(view().title == "Alpha" && row_at_cursor() == "Play");
        site.nets.clear();
        if (!starts) files.files.erase("ms0:/ISO/Alpha.iso");
        site.whileAsked = [this, seconds](const rb::Request& request) {
            if (!has(request.url, "updates.example")) return true;
            clock += static_cast<uint64_t>(seconds);
            CHECK(request.keepGoing());
            if (++asks > 1) return true;
            app->key(Key::Ok);  // Play. It ends the request at once
            CHECK(!request.keepGoing());
            return false;
        };
        app->network_back();
        pass(1);
        site.whileAsked = {};
        start_ = app->take_start();
    }
};

TEST(play_ends_a_check_and_the_game_starts) {
    PlayInCheck psp;
    psp.run(2, true);
    CHECK(psp.start_ && psp.start_->file == "ms0:/ISO/Alpha.iso" && psp.asks == 1 && psp.view().message == "Starting Alpha");
    psp.app->stop();
    CHECK(!psp.app->work(Worker::Jobs) || psp.asks == 1);
    CHECK(psp.untouched());
}

// The game is gone, so the app goes on, and so does the check. The time that the server had before doesn't count.
TEST(a_check_goes_on_after_play) {
    PlayInCheck psp;
    psp.run(7, false);
    CHECK(!psp.start_ && psp.asks == 2 && !psp.view().message.empty());
    for (int i = 0; i < 5 && psp.view().kind != Kind::Home; ++i) psp.press(Key::Back);
    CHECK(psp.home_note() == "Version 0.2.0 is here. See Settings.");
}

TEST(play_ends_the_loading_of_an_update) {
    for (const bool starts : {true, false}) {
        Updating psp;
        psp.put("ms0:/ISO/Alpha.iso", an_iso("", 40'000));
        psp.start();
        psp.open_page().install();
        bool pressed = false;
        psp.downloads.onChunk = [&](size_t) {
            if (std::exchange(pressed, true)) return;
            psp.press(Key::Back);
            psp.to_tab("RomMBridge");
            psp.open_library().to_game("Alpha").press(Key::Ok);
            CHECK(psp.row_at_cursor() == "Play");
            if (!starts) psp.files.files.erase("ms0:/ISO/Alpha.iso");
            psp.press(Key::Ok);  // it is looked for while the update is still loaded
            const std::optional<GameStart> start = psp.app->take_start();
            CHECK(start.has_value() == starts && (!start || start->file == "ms0:/ISO/Alpha.iso"));
            if (start) psp.app->stop();  // as the shell does it
        };
        psp.app->work(Worker::Downloads);
        CHECK(pressed && psp.app->take_start() == std::nullopt);
        if (starts) CHECK(psp.untouched() && !psp.holds(ownProgram + ".update-part") && !psp.holds(oldNote));
        else CHECK(psp.files.files.at(ownProgram).data == psp.server.after);
        if (!starts) continue;
        // The next start offers it again.
        psp.start().pass(2);
        CHECK(psp.home_note() == "Version 0.2.0 is here. See Settings.");
    }
}

TEST(the_search_for_own_games_waits_for_an_update) {
    // Until the last step is done too.
    Updating psp;
    psp.start();
    psp.open_page().install();
    psp.put("ms0:/PSP/GAME/Tool/EBOOT.PBP", an_eboot("MG", "", "A tool"));
    psp.app->hold("sleep");
    psp.app->hold("");
    int reads = 0;
    bool fails = false;
    psp.files.before = [&](std::string_view call, const std::string& path) {
        reads += path == "ms0:/PSP/GAME/Tool/EBOOT.PBP";
        if (call == "rename" && path == ownProgram + ".update-new" && !std::exchange(fails, true)) psp.files.failAt = psp.files.calls + 1;
    };
    psp.downloads.onChunk = [&](size_t) { psp.settle(); };
    psp.app->work(Worker::Downloads);
    psp.pass(1);
    CHECK(fails && reads == 0 && !psp.holds(ownProgram));
    psp.app->work(Worker::Downloads);
    psp.pass(3);
    CHECK(psp.files.files.at(ownProgram).data == psp.server.after && reads > 0);
    while (psp.view().title != "RomMBridge") psp.press(Key::Back);
    psp.to_tab("RomMBridge");
    CHECK(psp.view().tiles.at(0).name == "My games" && psp.view().tiles.at(0).detail == "1 game");
}

// The app can have been copied to a folder with another name, and then an update's folder has that name too. Also without updates.
TEST(the_apps_own_folders_are_no_games) {
    struct Elsewhere {
        const std::string before = rb::data_folder();
        explicit Elsewhere(const std::string& folder) { rb::set_data_folder(folder + "/data"); }
        ~Elsewhere() { rb::set_data_folder(before); }
    };
    for (const std::string own : {"ms0:/PSP/GAME/Bridge", "ms0:/PSP/GAME/ROMMBRIDGE", "ms0:/PSP/GAME/CAT_X/bridge"})
        for (const bool updates : {true, false})
            for (const bool ours : {true, false}) {
                const Elsewhere elsewhere(own);
                Updating psp;
                psp.files.files.erase(ownProgram);
                if (own != ownFolder) {
                    const auto kept = psp.files.files;
                    for (const auto& [path, file] : kept)
                        if (path.starts_with(data + "/")) psp.files.files[own + path.substr(ownFolder.size())] = file;
                }
                psp.updates.place = {own, own + "-SPARE", false};
                if (!updates) psp.updates = {};
                psp.put(own + "/EBOOT.PBP", an_eboot("MG", "", "RomMBridge"));
                psp.put(own + "-SPARE/EBOOT.PBP", an_eboot("MG", "", "The other"));
                if (ours) psp.put(own + "/data/old-version.txt", "made up");
                psp.put("ms0:/PSP/GAME/Bridges/EBOOT.PBP", an_eboot("MG", "", "Another one"));
                psp.start();
                psp.open_platform("My games");
                Strings names;
                for (const Cell& cell : psp.view().cells) names.push_back(cell.name);
                std::erase(names, "Surprise me");
                CHECK(names == (ours ? Strings{"Another one"} : Strings{"Another one", "The other"}));
            }
}

// ---- Beside an update: Play, and looks through the stick

namespace {

constexpr char hasToFinish[] = "The update has to finish first.";

// Alpha is on the stick, and an update can be begun.
struct Beside : Updating {
    int walks = 0;  // looks through the stick
    std::function<void(std::string_view, const std::string&)> also = {};
    Beside() {
        put("ms0:/ISO/Alpha.iso", an_iso("", 40'000));
        files.before = [this](std::string_view call, const std::string& path) {
            walks += call.starts_with("list") && path == "ms0:/ISO";
            if (also) also(call, path);
        };
    }
    // After the first half of the last step the second one fails.
    void fail_the_last_step() {
        also = [this](std::string_view call, const std::string& path) {
            if (call == "rename" && path == ownProgram + ".update-new") files.failAt = files.calls + 1;
        };
        app->work(Worker::Downloads);
        CHECK(!holds(ownProgram));
        while (view().title != "RomMBridge") press(Key::Back);
    }
    Beside& to_alpha() {
        to_tab("RomMBridge").open_library().to_game("Alpha").press(Key::Ok);
        CHECK(view().title == "Alpha" && row_at_cursor() == "Play");
        return *this;
    }
};

}  // namespace

TEST(no_game_starts_while_the_last_step_is_not_done) {
    Beside psp;
    psp.start();
    psp.open_page().install();
    psp.fail_the_last_step();
    psp.to_alpha().press(Key::Ok);
    CHECK(psp.view().message == hasToFinish && !psp.app->take_start());
    psp.also = {};
    psp.download();
    CHECK(psp.files.files.at(ownProgram).data == psp.server.after);
    psp.press(Key::Ok);
    const auto start = psp.app->take_start();
    CHECK(start && start->file == "ms0:/ISO/Alpha.iso");
}

// Play is pressed in the last step, or before it and the Jobs thread comes later.
TEST(play_during_the_last_step) {
    for (const bool early : {true, false}) {
        Beside psp;
        psp.start();
        psp.open_page().install();
        bool opened = false, pressed = false;
        psp.downloads.onChunk = [&](size_t) {
            if (std::exchange(opened, true)) return;
            psp.press(Key::Back);
            psp.to_alpha();
            if (early) psp.app->key(Key::Ok);
        };
        psp.also = [&](std::string_view call, const std::string& path) {
            if (call != "rename" || path != ownProgram || std::exchange(pressed, true)) return;
            if (early) psp.settle();
            else psp.press(Key::Ok);
            CHECK(psp.view().message == hasToFinish && !psp.app->take_start());
        };
        psp.app->work(Worker::Downloads);
        CHECK(pressed && psp.files.files.at(ownProgram).data == psp.server.after && !psp.app->take_start());
        psp.press(Key::Ok);
        CHECK(psp.app->take_start());
    }
}

// The shell needs a moment until it ends the app.
TEST(no_last_step_once_a_game_starts) {
    Beside psp;
    psp.start();
    psp.open_page().install();
    std::optional<GameStart> start;
    psp.downloads.onChunk = [&](size_t) {
        if (start) return;
        psp.press(Key::Back);
        psp.to_alpha().press(Key::Ok);
        start = psp.app->take_start();
    };
    psp.app->work(Worker::Downloads);
    CHECK(start && psp.untouched());
    psp.app->work(Worker::Downloads);
    CHECK(psp.untouched());
}

TEST(known_games_are_not_looked_for_during_an_update) {
    Beside psp;
    psp.start().pass(15);
    CHECK(psp.walks > 0);
    psp.open_page().install();
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.walks = 0;
    bool loaded = false;
    psp.downloads.onChunk = [&](size_t) {
        if (!std::exchange(loaded, true)) psp.pass(12);
    };
    psp.fail_the_last_step();
    psp.pass(30);
    CHECK(loaded && psp.walks == 0);
    // Nor when the player opens a list.
    psp.open_library();
    CHECK(psp.view().cells.size() > 0 && psp.walks == 0);
    psp.also = {};
    psp.download().pass(15);
    CHECK(psp.files.files.at(ownProgram).data == psp.server.after && psp.walks > 0);
    psp.to_game("Alpha");
    CHECK(psp.view().cells.at(static_cast<size_t>(psp.view().cursor)).onThisPs3);
}

TEST(play_of_a_moved_game_during_an_update) {
    Beside psp;
    psp.start();
    psp.open_page().install();
    psp.app->hold("sleep");
    psp.app->hold("");  // it can be another stick
    bool pressed = false;
    psp.downloads.onChunk = [&](size_t) {
        if (std::exchange(pressed, true)) return;
        psp.press(Key::Back);
        psp.to_alpha();
        psp.files.files["ms0:/ISO/CAT_X/Alpha.iso"] = psp.files.files.at("ms0:/ISO/Alpha.iso");
        psp.files.files.erase("ms0:/ISO/Alpha.iso");
        psp.press(Key::Ok);
        CHECK(psp.view().message == "The app is being updated. Try again when that is done." && !psp.app->take_start());
    };
    psp.download();
    CHECK(pressed && psp.files.files.at(ownProgram).data == psp.server.after);
    psp.press(Key::Ok);
    const auto start = psp.app->take_start();
    CHECK(start && start->file == "ms0:/ISO/CAT_X/Alpha.iso");
}

TEST(an_update_waits_for_the_end_of_a_look) {
    for (const bool stopped : {false, true}) {
        Beside psp;
        psp.start().pass(15);
        psp.open_page();
        psp.app->hold("sleep");
        psp.app->hold("");
        bool during = false;
        psp.also = [&](std::string_view call, const std::string& path) {
            if (!call.starts_with("list") || path != "ms0:/ISO" || std::exchange(during, true)) return;
            for (const Key key : {Key::Ok, Key::Right, Key::Ok}) psp.app->key(key);
            const size_t files = psp.files.files.size(), fetches = psp.downloads.fetches.size();
            for (int i = 0; i < 3; ++i) psp.app->work(Worker::Downloads);
            CHECK(psp.view().working && psp.files.files.size() == files && psp.downloads.fetches.size() == fetches && psp.untouched());
            if (!stopped) return;
            psp.app->key(Key::Ok);  // Stop
            psp.app->work(Worker::Downloads);
            ++psp.clock;
            psp.app->tick();
            CHECK(!psp.view().working && psp.view().message == "The update was stopped.");
        };
        psp.pass(15);
        CHECK(during);
        psp.app->work(Worker::Downloads);
        CHECK(stopped ? psp.untouched() : psp.files.files.at(ownProgram).data == psp.server.after);
    }
}

TEST(a_repair_counts_as_an_update) {
    Beside psp;
    psp.put(oldFolder + "/EBOOT.PBP", psp.server.before);
    psp.put(oldNote, "made up");
    psp.files.files.erase(ownProgram);
    psp.updates.place.fromSpare = true;
    psp.start();
    psp.to_alpha();
    psp.app->hold("sleep");
    psp.app->hold("");
    psp.walks = 0;
    bool during = false;
    psp.also = [&](std::string_view call, const std::string&) {
        if (call != "append" || std::exchange(during, true)) return;
        psp.press(Key::Ok);
        CHECK(psp.view().message == hasToFinish && !psp.app->take_start());
        psp.pass(12);
        CHECK(psp.walks == 0);
    };
    psp.app->work(Worker::Downloads);
    CHECK(during && psp.files.files.at(ownProgram).data == psp.server.before);
    psp.also = {};
    psp.pass(15);
    CHECK(psp.walks > 0);
    psp.press(Key::Ok);
    CHECK(psp.app->take_start());
}

TEST(short_memory_only_loses_the_try) {
    Updating psp;
    psp.start();
    psp.site.noMemoryFor = "updates.example";
    psp.open_page();
    CHECK(psp.view().message == "Not enough memory. Try again.");
    psp.site.noMemoryFor.clear();
    psp.press(Key::Ok);
    CHECK(psp.row_at_cursor() == "Update to 0.2.0");
}

TEST_MAIN

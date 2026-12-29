#include "app_tools.hpp"
#include "../core/source/making_room.hpp"
#include "../core/source/queue_file.hpp"
#include "ps3_games.hpp"
#include "short_memory.hpp"
#include "zips.hpp"

#include <numeric>

#include "../core/source/app_text.hpp"

#include <set>

// ---- Pairing

TEST(no_account_opens_the_address_page) {
    Ps3 ps3(false);
    CHECK(has(ps3.start().view().title, "RomM server"));
    CHECK(ps3.site.asked.empty());
    CHECK(!ps3.view().keyboard);
    ps3.press(Key::Ok);
    CHECK(ps3.view().keyboard.has_value());
    ps3.press(Key::Back);
    CHECK(!ps3.view().keyboard);
    ps3.app->text("romm.example.com");  // nobody asked
    CHECK(ps3.settle().site.asked.empty());
}

TEST(address_page_says_what_to_type) {
    Ps3 ps3(false);
    const std::string hint = "Type the address of your RomM server, for example romm.example.com";
    CHECK(ps3.start().view().message == hint && !ps3.view().waiting);
    ps3.pair_with("not an address");
    CHECK(has(ps3.view().message, "isn't an address"));  // what went wrong comes first
}

TEST(the_typed_address_is_there_after_a_restart) {
    const auto typed_after = [](Ps3& ps3) {
        const size_t asked = ps3.site.asked.size();
        ps3.start().pass(3);
        CHECK(has(ps3.view().title, "RomM server") && !ps3.view().waiting && !ps3.view().keyboard && ps3.site.asked.size() == asked);
        const std::string shown = ps3.view().rows.at(0).detail;
        CHECK(ps3.press(Key::Ok).view().keyboard->text == shown);
        ps3.press(Key::Back);
        return shown;
    };
    Ps3 ps3(false);
    CHECK(typed_after(ps3).empty());
    ps3.pair_with("romm.example.com");
    CHECK(!ps3.view().qr.empty() && typed_after(ps3) == "romm.example.com");
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.pair_with("https://rom.example.com");
    CHECK(typed_after(ps3) == "https://rom.example.com");
    ps3.pair_with("not an address");
    CHECK(typed_after(ps3) == "not an address");
    // A password can stand before an @.
    ps3.pair_with("https://user:password@romm.example.com");
    CHECK(typed_after(ps3).empty());
    for (const auto& [path, file] : ps3.files.files) CHECK(!has(file.data, "password"));
    // A save that fails, and a damaged file.
    ps3.site.nets.clear();
    const std::string path = data + "/address.txt";
    ps3.files.before = [&](std::string_view name, const std::string& at) {
        if (name == "write_atomic" && at == path) ps3.files.failAt = ps3.files.calls + 1;
    };
    ps3.pair_with("romm.example.com");
    CHECK(!ps3.view().qr.empty() && typed_after(ps3).empty());
    ps3.files.before = nullptr;
    ps3.files.files[path] = {"RomMBridge addr", 0, true};
    CHECK(typed_after(ps3).empty());
}

// It is kept as soon as it is typed: the server may never answer.
TEST(the_typed_address_is_kept_when_the_app_closes_while_connecting) {
    for (const bool begun : {false, true}) {
        Ps3 ps3(false);
        ps3.start().press(Key::Ok);
        ps3.app->text("romm.example.com");
        if (begun) {
            Held held(ps3);
            CHECK(has(ps3.files.files.at(data + "/address.txt").data, "romm.example.com"));
            ps3.app->stop();
            held.release();
        } else {
            ps3.app->stop();
        }
        CHECK(!ps3.app->work(Worker::Jobs));
        CHECK(ps3.start().view().rows.at(0).detail == "romm.example.com");
    }
}

// Then the account's address counts, and after a disconnect it is the one to correct.
TEST(the_address_after_a_disconnect_and_a_restart) {
    for (const bool closed : {false, true}) {
        Ps3 ps3;
        CHECK(rb::save_typed_address(ps3.files, "old.example.com"));
        ps3.start();
        CHECK(ps3.view().title == "Your consoles" && ps3.site.count("old.example.com") == 0);
        ps3.ask_to_disconnect().go_to("Disconnect");
        ps3.app->key(Key::Ok);
        if (closed) ps3.app->stop();
        ps3.settle();
        const std::string shown = ps3.view().rows.at(0).detail;
        CHECK(has(shown, "romm.example.com") && !ps3.files.files.contains(accountFile));
        CHECK(ps3.start().view().rows.at(0).detail == shown);
    }
}

// The PS3's keyboard can still be open when App has gone on, for example because the sign-in was refused.
TEST(cancelling_the_keyboard_does_nothing_on_another_screen) {
    Ps3 ps3(false);
    ps3.start().press(Key::Ok);
    ps3.app->cancel_text();
    CHECK(!ps3.view().keyboard);
    ps3.pair_with("romm.example.com");
    const View before = ps3.view();
    CHECK(!before.qr.empty());
    ps3.app->cancel_text();
    CHECK(ps3.view() == before);
}

TEST(https_first_and_a_question_before_http) {
    Ps3 ps3(false);
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.start().pair_with("romm.example.com");
    CHECK(ps3.site.asked.size() == 1);
    CHECK(ps3.site.asked.at(0).url.starts_with("https://romm.example.com:443/"));
    CHECK(has(ps3.view().title, "HTTP"));
    CHECK(has(ps3.view().message, "anyone on your network can read"));
    CHECK(has(ps3.view().message, "sign-in"));

    ps3.press(Key::Ok);  // the first answer is the safe one
    CHECK(has(ps3.view().title, "RomM server"));
    CHECK(ps3.site.count("http://") == 0);

    ps3.press(Key::Ok);
    CHECK(ps3.view().keyboard && ps3.view().keyboard->text == "romm.example.com");
    ps3.type("romm.example.com").go_to("Use HTTP").press(Key::Ok);
    CHECK(ps3.site.count("http://romm.example.com:80/") == 2);
    CHECK(ps3.view().qr == "http://romm.example.com/pair/device?user_code=ABCD2345");
}

TEST(a_given_scheme_is_used) {
    Ps3 ps3(false);
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.start().pair_with("https://romm.example.com");
    CHECK(has(ps3.view().title, "RomM server"));
    CHECK(has(ps3.view().message, "can't be reached"));
    ps3.pair_with("http://romm.example.com:8080/library");
    CHECK(ps3.view().qr == "http://romm.example.com:8080/pair/device?user_code=ABCD2345");
}

TEST(a_new_address_replaces_the_one_being_tried) {
    for (const bool answers : {false, true}) {
        Ps3 ps3(false);
        if (!answers) ps3.site.nets["https://a.example.com"] = rb::Net::Offline;
        ps3.start().press(Key::Ok);
        ps3.app->text("a.example.com");
        Held held(ps3);
        ps3.app->key(Key::Ok);
        CHECK(ps3.view().keyboard.has_value());
        held.release();
        CHECK(has(ps3.view().title, "RomM server"));  // no question and no code of the first server
        ps3.type("b.example.com");
        CHECK(ps3.view().qr == "https://b.example.com/pair/device?user_code=ABCD2345");
        CHECK(ps3.site.count("https://b.example.com:443/") == 2);
        CHECK(ps3.site.count("http://") == 0);
    }
}

TEST(bad_addresses_and_servers) {
    Ps3 ps3(false);
    ps3.start();
    for (const char* bad : {"not an address", "ftp://romm.example.com", "romm.example.com:99999"}) {
        ps3.pair_with(bad);
        CHECK(has(ps3.view().message, "isn't an address"));
    }
    CHECK(ps3.site.asked.empty());

    ps3.site.version = "5.4.9";
    ps3.pair_with("romm.example.com");
    CHECK(has(ps3.view().message, "5.4.9"));
    CHECK(has(ps3.view().message, "5.5.2 or newer"));

    ps3.site.replies["heartbeat"] = {404, "<html>"};
    ps3.pair_with("romm.example.com");
    CHECK(has(ps3.view().message, "no RomM server"));
    CHECK(ps3.site.count("/init") == 0);
}

TEST(a_bad_certificate_is_explained) {
    Ps3 ps3(false);
    ps3.site.nets["https://"] = rb::Net::BadCertificate;
    ps3.start().pair_with("romm.example.com");
    CHECK(ps3.view().message == certificateText);
    CHECK(has(ps3.view().title, "RomM server"));  // no question about HTTP

    for (const char* address : {"192.0.2.7", "https://192.0.2.7:8443", "[2001:db8::7]"}) {
        ps3.pair_with(address);
        CHECK(has(ps3.view().message, certificateText));
        CHECK(has(ps3.view().message, "use the server's name"));
    }
    rb::Item waiting;  // the same advice for a download
    waiting.reason = rb::badCertificate;
    waiting.origin = "https://192.0.2.7:443";
    CHECK(has(rb::item_row(waiting, 0).detail, "use the server's name"));
    waiting.origin = origin;
    CHECK(rb::item_row(waiting, 0).detail == certificateText);
    ps3.pair_with("1.example.com");
    CHECK(ps3.view().message == certificateText);
}

TEST(code_page) {
    Ps3 ps3(false);
    ps3.site.polls = {"authorization_pending", "offline", "approved"};
    ps3.start().pair_with("romm.example.com");
    const View view = ps3.view();
    CHECK(has(all_text(view), "ABCD2345"));
    // RomM's page takes the code only from its address.
    CHECK(view.rows.at(0).detail == "https://romm.example.com/pair/device?user_code=ABCD2345");
    CHECK(view.qr == "https://romm.example.com/pair/device?user_code=ABCD2345");
    CHECK(!has(all_text(view), ":443"));

    std::string seen = all_text(view);
    ps3.pass(4);
    CHECK(ps3.site.count("/token") == 0);
    ps3.pass(1);
    CHECK(ps3.site.count("/token") == 1);
    ps3.pass(5);
    CHECK(ps3.site.count("/token") == 2);
    CHECK(has(ps3.view().message, "can't be reached"));
    CHECK(has(all_text(ps3.view()), "ABCD2345"));  // it goes on
    seen += all_text(ps3.view());
    ps3.pass(5);
    CHECK(ps3.view().title == "Your consoles");
    seen += all_text(ps3.view());
    CHECK(!has(seen, deviceCode));
    CHECK(!has(seen, newToken));
    CHECK(rb::load_account(ps3.files)->token == newToken);
    CHECK(rb::load_account(ps3.files)->tokenId == 41);
    for (const rb::Request& request : ps3.site.asked) CHECK(!has(request.url, deviceCode) && !has(request.url, newToken));
}

TEST(slow_down_adds_five_seconds) {
    Ps3 ps3(false);
    ps3.site.polls = {"slow_down", "slow_down"};
    ps3.start().pair_with("romm.example.com").pass(5);
    CHECK(ps3.site.count("/token") == 1);
    ps3.pass(9);
    CHECK(ps3.site.count("/token") == 1);
    ps3.pass(1);
    CHECK(ps3.site.count("/token") == 2);
    ps3.pass(14);
    CHECK(ps3.site.count("/token") == 2);
    ps3.pass(1);
    CHECK(ps3.site.count("/token") == 3);
}

TEST(denied_and_expired_codes_offer_a_new_one) {
    for (const std::string end : {"access_denied", "expired_token", "time"}) {
        Ps3 ps3(false);
        if (end != "time") ps3.site.polls = {end};
        ps3.start().pair_with("romm.example.com").pass(end == "time" ? 600 : 5);
        CHECK(has(ps3.view().message, end == "access_denied" ? "refused" : "expired"));
        CHECK(!has(all_text(ps3.view()), "ABCD2345"));
        CHECK(ps3.view().qr.empty());
        const int polls = ps3.site.count("/token");
        ps3.pass(30);
        CHECK(ps3.site.count("/token") == polls);
        CHECK(label(ps3.view(), Key::Ok) == "New code");
        ps3.press(Key::Ok);
        CHECK(ps3.site.count("/init") == 2);
        CHECK(has(all_text(ps3.view()), "ABCD2345"));
        ps3.site.polls = {"approved"};
        CHECK(ps3.pass(5).view().title == "Your consoles");
    }
}

TEST(back_leaves_pairing_and_an_unused_sign_in_is_revoked) {
    Ps3 ps3(false);
    ps3.site.polls = {"approved"};
    ps3.start().pair_with("romm.example.com");
    ps3.clock += 5;
    ps3.app->tick();  // the question is on its way
    std::thread jobs;
    {
        std::unique_lock lock(ps3.site.mutex);
        ps3.site.hold = true;
        jobs = std::thread([&] { ps3.app->work(Worker::Jobs); });
        ps3.site.changed.wait(lock, [&] { return ps3.site.held == 1; });
    }
    ps3.app->key(Key::Back);
    {
        const std::lock_guard lock(ps3.site.mutex);
        ps3.site.hold = false;
        ps3.site.changed.notify_all();
    }
    jobs.join();
    ps3.pass(30);
    CHECK(has(ps3.view().title, "RomM server"));
    CHECK(ps3.site.count("/token") == 1);
    CHECK(ps3.site.asked.back().method == "DELETE");
    CHECK(ps3.site.asked.back().bearer == newToken);
    CHECK(!rb::load_account(ps3.files));
}

TEST(back_while_the_sign_in_is_saved) {
    Ps3 ps3(false);
    ps3.site.polls = {"approved"};
    ps3.start().pair_with("romm.example.com");
    ps3.files.before = [&](std::string_view name, const std::string& path) {
        if (name == "write_atomic" && path == accountFile) ps3.app->key(Key::Back);
    };
    ps3.pass(5);
    CHECK(has(ps3.view().title, "RomM server"));
    CHECK(!ps3.files.files.contains(accountFile));
    CHECK(ps3.site.asked.back().method == "DELETE" && ps3.site.asked.back().bearer == newToken);
}

TEST(a_sign_in_that_cannot_be_saved_still_works_now) {
    Ps3 ps3(false);
    ps3.site.polls = {"approved"};
    ps3.start().pair_with("romm.example.com");
    ps3.files.before = [&](std::string_view name, const std::string& path) {
        if (name == "write_atomic" && path == accountFile) ps3.files.failAt = ps3.files.calls + 1;
    };
    ps3.pass(5);
    CHECK(ps3.view().title == "Your consoles");
    CHECK(has(ps3.view().message, "couldn't save"));
}

TEST(disconnect) {
    const auto disconnect = [](Ps3& ps3) {
        ps3.start().ask_to_disconnect();
        CHECK(has(ps3.view().title, "Disconnect"));
        ps3.press(Key::Ok);  // the first answer is the safe one
        CHECK(ps3.view().title == "Settings");
        ps3.press(Key::Ok).go_to("Disconnect").press(Key::Ok);
        CHECK(has(ps3.view().title, "RomM server"));
    };
    {
        Ps3 ps3;
        disconnect(ps3);
        CHECK(ps3.site.count("/api/client-tokens/40") == 1);
        CHECK(!ps3.files.files.contains(accountFile));
        CHECK(ps3.view().message == "Disconnected" && !ps3.view().waiting);
    }
    {
        Ps3 ps3;
        ps3.site.replies["client-tokens"] = {502, ""};
        disconnect(ps3);
        CHECK(!ps3.files.files.contains(accountFile));  // also when the server couldn't be told
        CHECK(has(ps3.view().message, "server couldn't be told") && !ps3.view().waiting);
    }
    {
        Ps3 ps3;
        ps3.files.before = [&](std::string_view name, const std::string& path) {
            if (name == "remove" && path == accountFile) ps3.files.failAt = ps3.files.calls + 1;
        };
        disconnect(ps3);
        CHECK(has(ps3.view().message, "couldn't be deleted from this PS3") && !ps3.view().waiting);
        CHECK(!has(ps3.view().message, oldToken));
    }
}

TEST(disconnect_just_before_the_app_closes) {
    Ps3 ps3;
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.start();
    ps3.site.nets.clear();
    ps3.app->key(Key::Ok);  // asks for the consoles again
    Held held(ps3);
    for (const Key key : {Key::Left, Key::Down, Key::Down, Key::Right, Key::Down, Key::Down, Key::Down, Key::Down, Key::Down, Key::Down, Key::Ok, Key::Down, Key::Ok}) ps3.app->key(key);
    CHECK(has(ps3.view().message, "Disconnecting"));
    ps3.app->stop();
    held.release();
    CHECK(!ps3.app->work(Worker::Jobs));
    CHECK(!ps3.files.files.contains(accountFile));
    CHECK(ps3.site.count("client-tokens") == 0);  // no time for the server
    CHECK(has(ps3.start().view().title, "RomM server"));
}

// ---- Browsing

namespace {
// Without doing any work, as when the player is faster than the server.
void keys_only(Ps3& ps3, Key key, int times = 1) {
    for (int i = 0; i < times; ++i) ps3.app->key(key);
}
Tile tile_at_cursor(const View& view) {
    if (view.cursor >= 0 && view.cursor < static_cast<int>(view.tiles.size())) return view.tiles[static_cast<size_t>(view.cursor)];
    CHECK(!"the cursor is on a console");
    return {};
}
std::vector<std::string> menu_texts(const View& view) {
    std::vector<std::string> texts;
    for (const rb::MenuItem& item : view.menu) texts.push_back(item.text);
    return texts;
}
// Consoles that the app can use, with a slug and a folder of their own.
std::string many_consoles(int count) {
    std::string all;
    for (int i = 0; i < count; ++i) {
        const std::string id = std::to_string(100 + i);
        all += std::string(all.empty() ? "" : ",") + R"({"id":)" + id + R"(,"slug":"snes","fs_slug":"folder)" + id +
               R"(","name":"Console )" + id + R"(","rom_count":1})";
    }
    return "[" + all + "]";
}
std::vector<std::string> icons_asked(Ps3& ps3) {
    std::vector<std::string> names;
    for (const rb::Request& request : ps3.site.asked)
        if (has(request.url, "/assets/platforms/")) names.push_back(request.url.substr(request.url.rfind('/') + 1));
    return names;
}
}  // namespace

TEST(home_page) {
    Ps3 ps3;
    ps3.files.space = 120 * GB;
    ps3.site.platforms.insert(1, R"({"id":7,"slug":"snes","name":"Empty","rom_count":0},)");
    const View view = ps3.start().show_all_consoles().view();
    CHECK(view.kind == Kind::Home && view.title == "Your consoles" && view.detail == "4 consoles, 10 games");
    CHECK(view.tiles.size() == 4 && view.total == 4 && view.cursor == 0 && view.rows.empty() && view.cells.empty());
    CHECK(view.tiles.at(0).name == "Super Nintendo" && view.tiles.at(0).detail == "2 games" && view.tiles.at(0).usable);
    CHECK(view.tiles.at(1).name == "PlayStation 3" && view.tiles.at(1).usable);
    CHECK(view.tiles.at(2).name == "PlayStation 2" && !view.tiles.at(2).usable);
    CHECK(view.tiles.at(3).name == "Nintendo 64" && view.tiles.at(3).detail == "1 game" && !view.tiles.at(3).usable);
    CHECK(view.bar == "120 GB free" && view.message.empty() && view.who == "romm.example.com");
    CHECK(label(view, Key::Ok) == "Open" && label(view, Key::Search) == "Search all" && label(view, Key::Back) == "Menu");
    ps3.press({Key::Right, Key::Right});
    CHECK(tile_at_cursor(ps3.view()).name == "PlayStation 2" && ps3.view().detail == "PS2 discs don't start on PS3s with HEN");
    CHECK(label(ps3.view(), Key::Ok).empty());
    const View before = ps3.view();
    CHECK(ps3.press({Key::Ok, Key::Previous, Key::Next, Key::PreviousLetter, Key::NextLetter, Key::Select}).view() == before);
    ps3.press(Key::Right);
    CHECK(ps3.view().detail == "Not supported on this PS3 yet");
    CHECK(ps3.press(Key::Back).view().detail == "4 consoles, 10 games");  // no tile is chosen in the menu
}

TEST(home_scrolls_by_rows) {
    Ps3 ps3;
    ps3.site.platforms = many_consoles(30);
    CHECK(ps3.start().view().tiles.size() == rb::tilesShown && ps3.view().total == 30 && ps3.view().detail == "30 consoles, 30 games");
    ps3.press({Key::Down, Key::Down});
    CHECK(ps3.view().first == 0 && ps3.view().cursor == 8);
    ps3.press({Key::Down, Key::Right});
    CHECK(ps3.view().first == 4 && ps3.view().cursor == 9 && tile_at_cursor(ps3.view()).name == "Console 113");
    ps3.press({Key::Up, Key::Up});
    CHECK(ps3.view().first == 4 && ps3.view().cursor == 1);
    ps3.press(Key::Ok);
    CHECK(ps3.view().kind == Kind::Library && ps3.view().title == "Console 105" && label(ps3.view(), Key::Back) == "Home");
    ps3.press(Key::Back);
    CHECK(ps3.view().first == 4 && ps3.view().cursor == 1 && ps3.view().tiles.size() == rb::tilesShown);
    for (int i = 0; i < 9; ++i) ps3.press(Key::Down);
    CHECK(ps3.view().first == 20 && ps3.view().tiles.size() == 10 && ps3.view().cursor == 9);  // the last row is shorter
}

TEST(menu) {
    Ps3 ps3;
    ps3.start();
    const auto in_menu = [&](int place, const std::string& title) {
        const View view = ps3.view();
        CHECK(view.inMenu && view.place == place && view.title == title && label(view, Key::Ok) == "Open");
    };
    CHECK((menu_texts(ps3.view()) == std::vector<std::string>{"Home", "Downloads", "Settings"}));
    CHECK(ps3.view().place == 0 && !ps3.view().inMenu);
    ps3.press({Key::Right, Key::Left});
    CHECK(!ps3.view().inMenu);
    ps3.press(Key::Left);
    in_menu(0, "Your consoles");
    for (const Key key : {Key::Up, Key::Left, Key::Back, Key::Select, Key::Search, Key::Next}) {
        ps3.press(key);
        in_menu(0, "Your consoles");
        CHECK(!ps3.view().keyboard);
    }
    ps3.press(Key::Down);
    in_menu(1, "Downloads");
    CHECK(ps3.view().kind == Kind::Downloads);
    ps3.press(Key::Right);
    CHECK(!ps3.view().inMenu && ps3.view().place == 1 && ps3.view().title == "Downloads" && label(ps3.view(), Key::Back) == "Menu");
    ps3.press(Key::Back);
    in_menu(1, "Downloads");
    ps3.press({Key::Down, Key::Down});
    in_menu(2, "Settings");
    ps3.press(Key::Ok);
    CHECK(!ps3.view().inMenu && ps3.view().place == 2 && ps3.view().kind == Kind::Rows);
    ps3.press(Key::Back);
    in_menu(2, "Settings");
    ps3.press({Key::Up, Key::Up, Key::Ok, Key::Back});
    in_menu(0, "Your consoles");
    ps3.press(Key::Downloads);  // Start opens Downloads and closes it again, from everywhere
    CHECK(!ps3.view().inMenu && ps3.view().title == "Downloads");
    ps3.press(Key::Downloads);
    CHECK(!ps3.view().inMenu && ps3.view().title == "Your consoles");
}

TEST(circle_on_downloads_goes_back_to_where_it_was_opened) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press(Key::Ok);
    const View game = ps3.view();
    CHECK(game.kind == Kind::Game);
    ps3.go_to("Download").press({Key::Ok, Key::Ok});  // the download itself opens Downloads
    CHECK(ps3.view().title == "Downloads" && label(ps3.view(), Key::Back) == "Back");
    ps3.press(Key::Back);
    CHECK(!ps3.view().inMenu && ps3.view().kind == Kind::Game && ps3.view().title == game.title);

    ps3.press({Key::Downloads, Key::Left, Key::Right});  // a look at the menu changes nothing
    CHECK(ps3.view().title == "Downloads" && label(ps3.view(), Key::Back) == "Back");
    ps3.press(Key::Back);
    CHECK(!ps3.view().inMenu && ps3.view().title == game.title);

    // Opened in the menu, it goes back there.
    ps3.press({Key::Left, Key::Down, Key::Ok});
    CHECK(ps3.view().title == "Downloads" && label(ps3.view(), Key::Back) == "Menu");
    ps3.press(Key::Back);
    CHECK(ps3.view().inMenu && ps3.view().title == "Downloads");

    ps3.press({Key::Down, Key::Ok, Key::Downloads});
    CHECK(ps3.view().title == "Downloads" && label(ps3.view(), Key::Back) == "Back");
    ps3.press(Key::Back);
    CHECK(!ps3.view().inMenu && ps3.view().title == "Settings");
}

TEST(no_menu_during_questions_and_pairing) {
    Ps3 ps3(false);
    ps3.site.polls = {"authorization_pending"};
    ps3.start();
    const auto stays = [&](Kind kind, bool menu) {
        const View before = ps3.view();
        CHECK(before.kind == kind && before.menu.empty() == !menu && !before.inMenu && (menu || before.place == -1));
        CHECK(ps3.press(Key::Left).view() == before);
    };
    stays(Kind::Rows, false);
    ps3.pair_with("romm.example.com");
    stays(Kind::Pairing, false);
    ps3.press(Key::Downloads);  // no menu here, so Circle closes it
    stays(Kind::Downloads, false);
    CHECK(label(ps3.view(), Key::Back) == "Back");
    ps3.press(Key::Back);
    stays(Kind::Pairing, false);

    Ps3 paired;
    paired.start().open_platform("Super Nintendo").press({Key::Select, Key::Downloads});
    CHECK(paired.view().title == "Ready to download" && !paired.view().menu.empty());
    CHECK(!paired.press(Key::Left).view().inMenu);
    paired.press({Key::Back, Key::Left});
    CHECK(paired.view().inMenu && paired.view().title == "Super Nintendo");
    paired.press(Key::Right).press(Key::Back).ask_to_disconnect();
    CHECK(!paired.view().inMenu && !paired.press(Key::Left).view().inMenu && has(paired.view().title, "Disconnect"));
}

// A page without games has nothing to the left of the cursor either.
TEST(menu_opens_from_every_page) {
    Ps3 ps3;
    ps3.start().go_to_tile("Super Nintendo");
    keys_only(ps3, Key::Ok);
    CHECK(ps3.view().waiting && ps3.view().kind == Kind::Library && !ps3.view().menu.empty() && ps3.view().cells.empty());
    keys_only(ps3, Key::Left);
    CHECK(ps3.view().inMenu);
    ps3.settle();
    CHECK(ps3.view().inMenu && ps3.view().cells.size() == 2);
    ps3.press({Key::Ok, Key::Right, Key::Left});
    CHECK(!ps3.view().inMenu && ps3.view().cursor == 0);
    ps3.press(Key::Search).type("nothing like it");
    CHECK(ps3.view().kind == Kind::Library && !ps3.view().menu.empty() && ps3.press(Key::Left).view().inMenu);
    ps3.press({Key::Right, Key::Back, Key::Ok, Key::Left});
    CHECK(ps3.view().kind == Kind::Game && ps3.view().inMenu && ps3.view().title == "Alpha");
    CHECK(ps3.press({Key::Down, Key::Up, Key::Right}).view().title == "Alpha");
}

TEST(menu_keeps_the_library) {
    Ps3 ps3;
    ps3.site.games = many_games(60);
    ps3.start().open_platform("Super Nintendo").press({Key::Select, Key::Down, Key::Select, Key::Down, Key::Down});
    const View before = ps3.view();
    CHECK(before.first == 10 && before.bar.starts_with("2 games, "));
    CHECK(ps3.press({Key::Left, Key::Down, Key::Up, Key::Right}).view() == before);
    ps3.press({Key::Up, Key::Up, Key::Up, Key::Select, Key::Down, Key::Select});  // Start opens Downloads only without a selection
    const View none = ps3.view();
    CHECK(!has(none.bar, "game"));
    CHECK(ps3.press({Key::Downloads, Key::Downloads}).view() == none);
}

TEST(menu_badge) {
    Ps3 ps3;
    ps3.site.games = many_games(4);
    ps3.serve();
    ps3.downloads.refuses[rb::file_address(origin, 100, 1000, "Game 100.sfc")] = FetchEnd::Missing;
    const auto badge = [&] { return ps3.view().menu.at(1).badge; };
    ps3.start().open_platform("Super Nintendo");
    CHECK(badge() == 0);
    ps3.select_games(4).press({Key::Downloads, Key::Ok});
    CHECK(badge() == 4 && ps3.view().detail == "4 to go");
    ps3.press({Key::Down, Key::Ok});
    CHECK(badge() == 3 && ps3.view().detail == "1 paused, 3 to go");
    ps3.download();
    CHECK(badge() == 0 && ps3.view().detail == "2 ready, 1 needs attention, 1 paused");
    for (const rb::MenuItem& item : ps3.view().menu) CHECK(item.badge == 0);
}

TEST(settings_page) {
    Ps3 ps3;
    ps3.files.space = 120 * GB;
    ps3.start().open_settings();
    const View view = ps3.view();
    CHECK(view.title == "Settings" && view.rows.size() == 7 && view.bar == "120 GB free");
    CHECK(view.rows.at(0).text == "RomM server" && view.rows.at(0).detail == "romm.example.com");
    CHECK(view.rows.at(1).text == "Version" && view.rows.at(1).detail == "0.1");
    CHECK(view.rows.at(2).text == "Show all consoles" && view.rows.at(2).detail == "Off");
    CHECK(view.rows.at(3).text == "Delete zips after unpacking" && view.rows.at(3).detail == "On");
    CHECK(view.rows.at(4).text == "Emulators and BIOS files" && view.rows.at(5).text == "Save a problem report");
    CHECK(view.rows.at(6).text == "Disconnect from RomM");
    ps3.go_to("Version");
    const View before = ps3.view();
    CHECK(label(before, Key::Ok).empty() && ps3.press(Key::Ok).view() == before);
    ps3.go_to("Disconnect");
    CHECK(label(ps3.view(), Key::Ok) == "Choose" && label(ps3.view(), Key::Back) == "Menu");
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Disconnect from RomM?" && ps3.view().rows.at(0).text == "Stay connected");
    CHECK(ps3.press(Key::Back).view().title == "Settings");
}

// ---- Another address of the same server

const std::string newOrigin = "https://new.example.com:443";
rb::Account stored(Ps3& ps3) { return rb::load_account(ps3.files).value_or(rb::Account{}); }
const std::string movedFile = data + "/moved-server.txt";
// The old address doesn't answer any more.
Ps3& type_new_server(Ps3& ps3, const std::string& address) {
    if (ps3.view().title != "RomM server") ps3.open_settings().go_to("RomM server").press(Key::Ok);
    return ps3.press(Key::Ok).type(address);
}

TEST(another_address_of_the_same_server) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press({Key::Ok, Key::Downloads, Key::Ok});
    ps3.site.nets[origin] = rb::Net::Offline;
    ps3.press({Key::Back, Key::Back, Key::Back});
    ps3.open_settings().go_to("RomM server");
    CHECK(label(ps3.view(), Key::Ok) == "Change");
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "RomM server" && ps3.view().rows.at(0).detail == "https://romm.example.com");
    CHECK(has(ps3.view().message, "stays signed in") && ps3.view().place == 2);
    ps3.press(Key::Ok);
    CHECK(ps3.view().keyboard && ps3.view().keyboard->text == "https://romm.example.com");
    const size_t before = ps3.site.asked.size();
    ps3.type("new.example.com");
    // First without the sign-in: it can be anybody's server.
    CHECK(ps3.site.asked.size() == before + 1 && ps3.site.asked.back().bearer.empty());
    CHECK(ps3.view().title == "Is this your server?" && has(ps3.view().message, "https://new.example.com") && !has(ps3.view().message, "HTTP:"));
    CHECK(ps3.view().rows.at(static_cast<size_t>(ps3.view().cursor)).text == "Go back");
    CHECK(stored(ps3).origin == origin);
    ps3.go_to("It is mine").press(Key::Ok);
    CHECK(ps3.view().title == "Settings" && has(ps3.view().message, "now at https://new.example.com"));
    CHECK(ps3.view().rows.at(0).detail == "new.example.com");
    CHECK(stored(ps3).origin == newOrigin && stored(ps3).token == oldToken && stored(ps3).deviceId == "device-7");
    CHECK(ps3.files.files.contains(movedFile));
    for (const Game& game : ps3.site.games)
        for (const GameFile& f : game.files) ps3.downloads.served[rb::file_address(newOrigin, game.id, f.id, f.name)] = {bytes(f.size, f.id)};
    ps3.download();
    CHECK(!ps3.files.files.contains(movedFile));
    CHECK(!ps3.downloads.fetches.empty());
    for (const rb::Fetch& fetch : ps3.downloads.fetches) CHECK(fetch.url.starts_with(newOrigin + "/"));
    ps3.press({Key::Left, Key::Up, Key::Up});
    CHECK(ps3.view().title == "Your consoles" && ps3.view().tiles.size() > 1);
    ps3.start();
    CHECK(ps3.view().title == "Your consoles" && ps3.view().tiles.size() > 1);
}

TEST(a_server_that_is_not_the_same) {
    Ps3 ps3;
    ps3.start();
    ps3.site.replies["https://new.example.com:443/api/platforms"] = {401, "{}"};
    type_new_server(ps3, "new.example.com").go_to("It is mine").press(Key::Ok);
    CHECK(ps3.view().title == "RomM server" && has(ps3.view().message, "isn't the one you paired with"));
    CHECK(has(ps3.view().message, "Nothing has changed") && stored(ps3).origin == origin && !ps3.files.files.contains(movedFile));
    ps3.press(Key::Back);
    CHECK(ps3.view().title == "Settings" && ps3.view().rows.at(0).detail == "romm.example.com");
    ps3.pass(3);  // and the sign-in still counts
    CHECK(ps3.view().title == "Settings");
}

TEST(new_addresses_that_do_not_work) {
    Ps3 ps3;
    ps3.start();
    const size_t before = ps3.site.asked.size();
    type_new_server(ps3, "not an address");
    CHECK(has(ps3.view().message, "isn't an address"));
    for (const char* same : {"romm.example.com", "https://romm.example.com/", "ROMM.example.com"})
        CHECK(has(type_new_server(ps3, same).view().message, "already uses"));
    CHECK(type_new_server(ps3, "").view().title == "RomM server");
    CHECK(ps3.site.asked.size() == before);
    ps3.site.replies["new.example.com"] = {404, "<html>"};
    CHECK(has(type_new_server(ps3, "new.example.com").view().message, "no RomM server"));
    ps3.site.nets["https://gone.example.com"] = ps3.site.nets["http://gone.example.com"] = rb::Net::Offline;
    CHECK(has(type_new_server(ps3, "gone.example.com").view().message, "can't be reached"));
    ps3.site.missingNames = {"nowhere.example.com"};
    CHECK(has(type_new_server(ps3, "nowhere.example.com").view().message, "doesn't exist"));
    CHECK(ps3.site.count("http://nowhere") == 0);
    CHECK(stored(ps3).origin == origin);
    for (const rb::Request& request : ps3.site.asked) CHECK(request.bearer.empty() || request.url.starts_with(origin));
}

TEST(a_new_address_over_http) {
    Ps3 ps3;
    ps3.start();
    ps3.site.nets["https://new.example.com"] = rb::Net::Offline;
    type_new_server(ps3, "new.example.com");
    CHECK(has(ps3.view().message, "http://new.example.com") && has(ps3.view().message, "anyone on your network can read"));
    ps3.press(Key::Ok);  // the safe answer
    CHECK(ps3.view().title == "RomM server" && stored(ps3).origin == origin);
    for (const rb::Request& request : ps3.site.asked) CHECK(request.bearer.empty() || request.url.starts_with(origin));
    type_new_server(ps3, "http://new.example.com").go_to("It is mine").press(Key::Ok);
    CHECK(stored(ps3).origin == "http://new.example.com:80");
}

TEST(leaving_while_a_new_address_is_tried) {
    Ps3 ps3;
    ps3.start().open_settings().go_to("RomM server").press({Key::Ok, Key::Ok});
    ps3.app->text("new.example.com");
    {
        Held held(ps3);
        CHECK(ps3.view().waiting && has(ps3.view().message, "Connecting to new.example.com"));
        ps3.app->key(Key::Back);
        held.release();
    }
    ps3.settle();
    CHECK(ps3.view().title == "Settings" && stored(ps3).origin == origin);
    // Another one in place of the one being tried.
    ps3.go_to("RomM server").press({Key::Ok, Key::Ok});
    ps3.app->text("new.example.com");
    {
        Held held(ps3);
        ps3.app->key(Key::Ok);
        CHECK(ps3.view().keyboard.has_value());
        held.release();
    }
    ps3.type("third.example.com");
    CHECK(has(ps3.view().message, "third.example.com") && ps3.view().title == "Is this your server?");
}

TEST(a_new_address_that_cannot_be_saved) {
    Ps3 ps3;
    ps3.start();
    type_new_server(ps3, "new.example.com").go_to("It is mine");
    ps3.files.space = 0;
    ps3.press(Key::Ok);
    ps3.files.space = 1ull << 40;
    CHECK(ps3.view().title == "RomM server" && has(ps3.view().message, "couldn't save"));
    CHECK(stored(ps3).origin == origin);
}

TEST(a_power_loss_before_the_queue_has_the_new_address) {
    for (const bool same : {true, false}) {
        Ps3 ps3;
        ps3.start().open_platform("Super Nintendo").press({Key::Ok, Key::Downloads, Key::Ok});
        ps3.app->work(Worker::Jobs);
        ps3.downloads.next = {rb::FetchEnd::Missing};
        ps3.download();
        rb::Account account = stored(ps3);
        account.origin = newOrigin;
        CHECK(rb::save_account(ps3.files, account));
        ps3.files.write_atomic(movedFile, "RomMBridge moved server 1\n" + origin + "\n" + (same ? newOrigin : "https://other.example.com:443") + "\n");
        ps3.start().download();
        CHECK(!ps3.files.files.contains(movedFile));
        CHECK(has(ps3.files.files.at(data + "/queue.tsv").data, "new.example.com") == same);
    }
}

// ---- What the menu and the tiles say about the server and the consoles

TEST(whether_the_server_answers) {
    using rb::Connection;
    Ps3 ps3;
    ps3.make();
    CHECK(ps3.view().connection == Connection::Unknown);
    ps3.settle();
    CHECK(ps3.view().connection == Connection::Good);
    ps3.show_all_consoles();
    ps3.site.nets[origin] = rb::Net::Offline;
    ps3.open_platform("Super Nintendo");
    CHECK(ps3.view().connection == Connection::Lost);
    // Another server that answers says nothing about this one.
    type_new_server(ps3.press(Key::Back), "new.example.com").press(Key::Ok);
    CHECK(ps3.view().title == "RomM server" && ps3.view().connection == Connection::Lost);
    ps3.site.nets.clear();
    ps3.press({Key::Back, Key::Left, Key::Up, Key::Up, Key::Right});
    ps3.open_platform("PlayStation 3");
    CHECK(ps3.view().connection == Connection::Good);
    ps3.site.replies["/api/roms?"] = {502, "bad gateway"};
    ps3.press(Key::Back).open_platform("Super Nintendo");
    CHECK(ps3.view().connection == Connection::Lost);
    ps3.site.replies.clear();
    if (ps3.view().kind != Kind::Home) ps3.press(Key::Back);
    ps3.open_platform("Super Nintendo");
    CHECK(ps3.view().connection == Connection::Good);
}

TEST(programs_on_tiles) {
    Ps3 ps3;
    ps3.start().show_all_consoles();
    for (const Tile& tile : ps3.view().tiles)
        CHECK(tile.program == (tile.name == "Super Nintendo" ? "RetroArch" : ""));
}

// ---- The problem report

TEST(the_problem_report) {
    for (const bool usb : {false, true}) {
        Ps3 ps3;
        ps3.start().open_platform("Super Nintendo").press({Key::Ok, Key::Downloads, Key::Ok, Key::Back, Key::Back});
        if (usb) ps3.files.write_atomic("/dev_usb001/photo.jpg", "x");
        ps3.files.write_atomic(data + "/app.log", "     12 ms  start 1\n     13 ms  romm.example.com " + oldToken + " 2\n");
        const size_t before = ps3.site.asked.size();
        ps3.open_settings().go_to("Save a problem report");
        CHECK(label(ps3.view(), Key::Ok) == "Save");
        ps3.press(Key::Ok);
        const std::string path = usb ? "/dev_usb001/RomMBridge-report.txt" : data + "/RomMBridge-report.txt";
        CHECK(has(ps3.view().message, usb ? "on the USB drive" : path));
        CHECK(ps3.files.files.contains(path));
        const std::string text = ps3.files.files.at(path).data;
        CHECK(has(text, "signed in: yes") && has(text, "RomM: 5.5.2") && has(text, "downloads: 1") && has(text, "start 1"));
        for (const std::string& never : {std::string("example"), oldToken, std::string("Alpha"), std::string("alpha"), std::string("device-7"), std::string(32, 'a')})
            CHECK(!has(text, never));
        for (size_t i = before; i < ps3.site.asked.size(); ++i) CHECK(ps3.site.asked[i].bearer.empty());
        ps3.press(Key::Ok);  // again, over the old one
        // Only the free space differs: the first report takes some.
        const auto after_free = [](const std::string& report) { return report.substr(report.find("consoles: ")); };
        CHECK(after_free(ps3.files.files.at(path).data) == after_free(text));
    }
}

TEST(a_problem_report_without_the_server) {
    Ps3 ps3;
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.start().open_settings().go_to("Save a problem report").press(Key::Ok);
    CHECK(has(ps3.files.files.at(data + "/RomMBridge-report.txt").data, "server: can't be reached"));
    ps3.files.space = 0;
    ps3.press(Key::Ok);
    CHECK(has(ps3.view().message, "couldn't save the report"));
}

TEST(playing_a_game) {
    const std::string retro = "/dev_hdd0/game/SSNE10001/USRDIR/cores/", ask = "/dev_hdd0/tmp/wm_request";
    Ps3 ps3;
    ps3.startsGames = true;
    ps3.site.nets["http://127.0.0.1"] = rb::Net::Stopped;
    ps3.site.games = {{11, "Alpha", "ps3", {{111, "alpha.iso", 1000}}}, {12, "Beta", "ps3", {{121, "beta.iso", 1000}}}, {13, "Gamma", "snes", {{131, "gamma.sfc", 1000}}}};
    ps3.files.write_atomic("/dev_hdd0/PS3ISO/alpha.iso", "x");
    ps3.start().open_platform("PlayStation 3").press(Key::Ok);
    CHECK(ps3.view().rows.at(0).text == "Play" && label(ps3.view(), Key::Ok) == "Play" && !ps3.app->take_start());
    ps3.press(Key::Ok);
    CHECK(has(ps3.view().message, "Starting Alpha") && ps3.files.files.at(ask).data == "/play.ps3/dev_hdd0/PS3ISO/alpha.iso");
    const std::optional<rb::Ps3Start> disc = ps3.app->take_start();
    CHECK(disc && disc->program.empty() && !ps3.app->take_start());
    // No webMAN: the app goes on.
    ps3.site.nets["http://127.0.0.1"] = rb::Net::Offline;
    ps3.press(Key::Ok);
    CHECK(has(ps3.view().message, "webMAN MOD doesn't answer") && !ps3.app->take_start() && !ps3.files.files.contains(ask));
    ps3.press({Key::Back, Key::Right, Key::Ok});
    CHECK(ps3.view().rows.at(0).text == "Download");  // it isn't here

    // Two emulators: the player says which, and that stays.
    ps3.press({Key::Back, Key::Back});
    rb::Rom gamma{};
    gamma.id = 13;
    gamma.name = "Gamma";
    gamma.platformSlug = "snes";
    rb::RomFile file{};
    file.id = 131;
    file.name = "gamma.sfc";
    file.size = 1000;
    gamma.files = {file};
    const rb::Placement placed = rb::place(gamma, {});
    const std::string game = placed.files.at(0).second.folder + "/gamma.sfc";
    ps3.files.write_atomic(game, "x");
    ps3.open_platform("Super Nintendo").press({Key::Ok, Key::Ok});
    CHECK(has(ps3.view().message, "Install an emulator") && !ps3.app->take_start());
    ps3.files.write_atomic(retro + "snes9x_libretro_psl1ght.SELF", "x");
    ps3.files.write_atomic(retro + "snes9x2010_libretro_psl1ght.SELF", "x");
    ps3.press(Key::Ok).go_to("RetroArch: Snes9x 2010").press(Key::Ok);
    const std::optional<rb::Ps3Start> core = ps3.app->take_start();
    CHECK(core && core->program == retro + "snes9x2010_libretro_psl1ght.SELF" && core->argument == game && !ps3.files.files.contains(ask));
}

TEST(emulators_and_bios_files) {
    const std::string retro = "/dev_hdd0/game/SSNE10001/USRDIR", bios = origin + "/api/firmware/7/content/BS-X.bin";
    const auto list = [](const std::string& hash) {
        return R"([{"id":7,"platform_id":1,"file_name":"BS-X.bin","file_size_bytes":7,"sha1_hash":")" + hash + R"(","md5_hash":"","missing_from_fs":false}])";
    };
    Ps3 ps3;
    ps3.site.replies["/api/firmware"] = {200, list("")};
    ps3.downloads.served[bios] = {"content", "v1"};
    ps3.files.write_atomic(retro + "/cores/snes9x_libretro_psl1ght.SELF", "x");
    ps3.files.write_atomic(retro + "/cores/snes9x2010_libretro_psl1ght.SELF", "x");
    ps3.start().open_settings().go_to("Emulators and BIOS files").press(Key::Ok);
    CHECK(ps3.view().title == "Emulators and BIOS files" && ps3.view().message.empty());
    ps3.go_to("Super Nintendo");
    CHECK(has(all_text(ps3.view()), "2 emulators") && has(all_text(ps3.view()), "1 more BIOS file on RomM"));
    ps3.press(Key::Ok).go_to("RetroArch: Snes9x 2010").press(Key::Ok).go_to("BS-X.bin");
    CHECK(label(ps3.view(), Key::Ok) == "Download" && has(all_text(ps3.view()), "Not needed for all games"));
    ps3.press(Key::Ok);
    CHECK(ps3.view().message == "The BIOS file is on this PS3 now." && ps3.files.files.at(retro + "/system/BS-X.bin").data == "content");
    CHECK(has(all_text(ps3.view()), "On this PS3") && label(ps3.view(), Key::Ok).empty());
    ps3.press(Key::Back);
    CHECK(has(all_text(ps3.view()), "RetroArch: Snes9x 2010") && !has(all_text(ps3.view()), "on RomM"));
    // The choice stays, and the console's tile names it.
    ps3.press({Key::Back, Key::Back, Key::Up, Key::Up});
    ps3.start();
    CHECK(std::ranges::any_of(ps3.view().tiles, [](const rb::Tile& tile) { return tile.program == "RetroArch: Snes9x 2010"; }));

    // A file that isn't what RomM says is never saved.
    Ps3 other;
    other.site.replies["/api/firmware"] = {200, list(std::string(40, 'a'))};
    other.downloads.served[bios] = {"content", "v1"};
    other.files.write_atomic(retro + "/cores/snes9x_libretro_psl1ght.SELF", "x");
    other.start().open_settings().go_to("Emulators and BIOS files").press(Key::Ok).go_to("Super Nintendo").press(Key::Ok).go_to("BS-X.bin").press(Key::Ok);
    CHECK(has(other.view().message, "didn't arrive as RomM describes it") && !other.files.files.contains(retro + "/system/BS-X.bin"));

    // Without the permission the emulators are still shown.
    Ps3 refused;
    refused.site.replies["/api/firmware"] = {403, "{}"};
    refused.start().open_settings().go_to("Emulators and BIOS files").press(Key::Ok);
    CHECK(has(refused.view().message, "may not read your BIOS files") && has(all_text(refused.view()), "No emulator found"));
}

TEST(row_above_the_consoles) {
    Ps3 ps3;
    ps3.site.platforms = many_consoles(8);
    ps3.start();
    CHECK(ps3.view().shelf.size() == 3 && ps3.view().shelfCursor == -1 && ps3.view().cursor == 0);
    ps3.press(Key::Up);
    CHECK(ps3.view().shelfCursor == 0 && ps3.view().cursor == -1 && label(ps3.view(), Key::Ok) == "Open");
    CHECK(ps3.press(Key::Up).view().shelfCursor == 0);
    CHECK(ps3.press({Key::Right, Key::Right, Key::Right}).view().shelfCursor == 2);
    CHECK(ps3.press(Key::Down).view().shelfCursor == -1 && ps3.view().cursor == 2);
    CHECK(ps3.press({Key::Right, Key::Up}).view().shelfCursor == 2);
    CHECK(ps3.press({Key::Left, Key::Left, Key::Left}).view().inMenu);
    CHECK(ps3.press(Key::Right).view().shelfCursor == 0);
}

TEST(games_on_this_ps3) {
    Ps3 ps3;
    for (int i = 0; i < 200; ++i) {
        const std::string number = std::to_string(1000 + i);
        ps3.site.games.push_back({1000 + i, "Game " + number, i % 2 ? "snes" : "ps3", {{5000 + i, number + (i % 2 ? ".sfc" : ".iso"), 4}}});
    }
    const std::string first = "/dev_hdd0/ROMS/snes/1001.sfc", last = "/dev_hdd0/ROMS/snes/1199.sfc";
    ps3.files.files[first] = ps3.files.files[last] = {"game", 4, true};
    ps3.start().press({Key::Up, Key::Ok});
    CHECK(ps3.view().title == "On this PS3" && ps3.view().cells.size() == 2 && label(ps3.view(), Key::Sort).empty());
    CHECK(ps3.view().cells.at(0).name == "Game 1001" && ps3.view().cells.at(1).name == "Game 1199" && ps3.view().cells[1].onThisPs3);
    CHECK(ps3.view().cells[0].console == "Super Nintendo");
    // The second time only the drive is looked at.
    const int asked = ps3.site.count("/api/roms?");
    ps3.files.files.erase(first);
    ps3.press({Key::Back, Key::Ok});
    CHECK(ps3.view().cells.size() == 1 && ps3.view().cells[0].name == "Game 1199" && ps3.site.count("/api/roms?") == asked);
    ps3.press(Key::Back);
    CHECK(ps3.view().kind == Kind::Home && ps3.view().shelfCursor == 0);

    // After a failure it goes on where it was.
    Ps3 away;
    away.site.games = ps3.site.games;
    away.files.files[last] = {"game", 4, true};
    away.site.afterPage = [&] { away.site.nets["https://"] = rb::Net::Offline; };
    away.start().press({Key::Up, Key::Ok});
    CHECK(away.view().cells.empty() && !away.view().waiting && !away.view().message.empty());
    const int before = away.site.count("offset=0");
    away.site.nets.clear();
    away.site.afterPage = {};
    away.press(Key::Ok);
    CHECK(away.view().cells.size() == 1 && away.site.count("offset=0") == before);

    Ps3 none;
    none.start().press({Key::Up, Key::Ok});
    CHECK(has(none.view().message, "is on this PS3 yet") && !none.view().waiting);
}

TEST(favourites_and_collections) {
    Ps3 ps3;
    ps3.site.games = {{11, "Alpha", "ps3", {{111, "alpha.iso", 1000}}}, {12, "Beta", "snes", {{121, "beta.sfc", 1000}}}, {13, "Gamma", "snes", {{131, "gamma.sfc", 1000}}}};
    ps3.site.games[1].favourite = true;
    ps3.site.games[0].collections = {"4"};
    ps3.site.games[2].smartCollections = {"4"};
    ps3.site.collections = R"([{"id":3,"name":"Favourites","rom_count":1,"is_favorite":true},{"id":5,"name":"zero","rom_count":0,"is_favorite":false},
        {"id":4,"name":"Racing","rom_count":1,"is_favorite":false}])";
    ps3.site.smartCollections = R"([{"id":4,"name":"Short ones","rom_count":1}])";
    ps3.start().press({Key::Up, Key::Right, Key::Ok});
    CHECK(ps3.view().title == "Favourites" && ps3.view().cells.size() == 1 && ps3.view().cells.at(0).name == "Beta");
    ps3.press({Key::Back, Key::Right, Key::Ok});
    CHECK(ps3.view().title == "Collections" && ps3.view().rows.size() == 3 && ps3.view().rows.at(0).text == "Racing");
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Racing" && ps3.view().cells.size() == 1 && ps3.view().cells.at(0).name == "Alpha" && label(ps3.view(), Key::Back) == "Collections");
    // Back is the list of collections again, at the same one, without asking for it.
    const int asked = ps3.site.count("/api/collections");
    ps3.press(Key::Back).press({Key::Down, Key::Ok});
    CHECK(ps3.view().title == "Short ones" && ps3.view().cells.size() == 1 && ps3.view().cells.at(0).name == "Gamma");
    ps3.press(Key::Back);
    CHECK(ps3.view().title == "Collections" && ps3.view().cursor == 1 && ps3.site.count("/api/collections") == asked);
    ps3.press({Key::Down, Key::Ok});
    CHECK(has(ps3.view().message, "has no games for these consoles"));
    ps3.press({Key::Back, Key::Back});
    CHECK(ps3.view().kind == Kind::Home && ps3.view().shelfCursor == 2);

    // An old pairing doesn't have the permission. The player stays signed in.
    Ps3 refused;
    refused.site.replies["/api/collections"] = {403, "{}"};
    refused.start().press({Key::Up, Key::Right, Key::Right, Key::Ok});
    CHECK(has(refused.view().message, "may not see your collections") && refused.view().rows.empty());
    CHECK(refused.press(Key::Back).view().kind == Kind::Home);
}

TEST(games_found_by_their_own_id) {
    Ps3 ps3;
    ps3.site.games = {{11, "Alpha", "ps3", {{111, "alpha.pkg", 1000}}}, {12, "Bravo", "ps3", {{121, "bravo.iso", 1000}}},
                      {13, "Gamma", "ps3", {{131, "gamma.iso", 1000}}}};
    ps3.site.games[0].titleId = "BLUS00001";
    ps3.site.games[1].titleId = "BLUS-00002";
    ps3.files.write_atomic("/dev_hdd0/game/BLUS00001/PARAM.SFO", a_sfo("BLUS00001"));
    ps3.files.write_atomic("/dev_hdd0/game/BLUS00001/USRDIR/EBOOT.BIN", "program");
    std::string disc(0x9000, '\0');
    ps3.files.write_atomic("/dev_hdd0/PS3ISO/my disc.iso", disc.replace(0x810, 10, "BLUS-00002"));
    ps3.start().open_platform("PlayStation 3");
    CHECK(ps3.view().cells.size() == 3);
    CHECK(ps3.view().cells[0].onThisPs3 && ps3.view().cells[1].onThisPs3 && !ps3.view().cells[2].onThisPs3);
    ps3.press(Key::Ok);
    CHECK(has(all_text(ps3.view()), "installed on this PS3. Start it from the home screen") && !has(ps3.view().message, "Package Manager"));
    ps3.press({Key::Back, Key::Right, Key::Ok});
    CHECK(has(all_text(ps3.view()), "on this PS3 as my disc.iso"));
    // Only a yes downloads it again, and then beside the other one.
    ps3.go_to("Download again").press(Key::Ok);
    CHECK(ps3.app->view().title != "Downloads" && has(all_text(ps3.view()), "Download again what is already on this PS3"));
    CHECK(!has(all_text(ps3.view()), "Replace"));
    CHECK(ps3.files.files.contains("/dev_hdd0/PS3ISO/my disc.iso"));
}

TEST(search_all) {
    Ps3 ps3;
    ps3.site.games = {{11, "Alpha", "snes", {{111, "alpha.sfc", 1000}}},
                      {12, "Alpha Two", "ps3", {{121, "alpha.pkg", 1000}}},
                      {13, "Alpha Three", "ps2", {{131, "alpha.iso", 1000}}},
                      {14, "Beta", "snes", {{141, "beta.sfc", 1000}}}};
    ps3.start().show_all_consoles().press({Key::Right, Key::Search});
    CHECK(ps3.view().keyboard && ps3.view().keyboard->title == "Search all consoles" && ps3.view().keyboard->text.empty());
    ps3.type("  ");
    CHECK(ps3.view().kind == Kind::Home && ps3.site.count("/api/roms?") == 0);
    ps3.press(Key::Search).type(" Alpha ");
    CHECK(ps3.site.count("/api/roms?") == 1 && ps3.site.count("platform_ids") == 0 && ps3.site.count("search_term=Alpha") == 1);
    const View view = ps3.view();
    CHECK(view.kind == Kind::Library && view.title == "All consoles, search: Alpha" && view.letters.empty());
    CHECK(view.cells.size() == 3 && view.cells.at(0).console == "Super Nintendo" && view.cells.at(1).console == "PlayStation 3");
    CHECK(view.cells.at(2).console == "PlayStation 2" && view.cells.at(2).size == "Can't be downloaded");
    ps3.press(Key::Search);
    CHECK(ps3.view().keyboard && ps3.view().keyboard->title == "Search all consoles" && ps3.view().keyboard->text == "Alpha");
    ps3.type("Beta").press({Key::Ok, Key::Back});
    CHECK(ps3.view().title == "All consoles, search: Beta" && ps3.view().cells.size() == 1);
    CHECK(label(ps3.view(), Key::Back) == "Home");
    ps3.press(Key::Back);
    CHECK(ps3.view().kind == Kind::Home && tile_at_cursor(ps3.view()).name == "PlayStation 3");
    ps3.press(Key::Search).type("Alpha").press(Key::Search).type("");  // all games of all consoles aren't a page
    CHECK(ps3.view().kind == Kind::Home);
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "PlayStation 3" && ps3.view().cells.at(0).console.empty());
}

TEST(icons_nearest_first) {
    Ps3 ps3;
    ps3.site.platforms = many_consoles(40);
    ps3.site.icon = [](const std::string& url) {
        const std::string name = url.substr(url.rfind('/') + 1);
        // One slug for all, so the folder's name decides.
        return name == "snes.ico" || name == "folder101.ico" ? rb::Reply{404, ""} : rb::Reply{200, an_ico(smallPng)};
    };
    ps3.start();
    const auto folders = [&] {
        std::vector<std::string> names = icons_asked(ps3);
        std::erase(names, "snes.ico");
        return names;
    };
    std::vector<std::string> asked = folders();
    CHECK(asked.size() == 16 && asked.at(0) == "folder100.ico" && asked.at(1) == "folder101.ico" && icons_asked(ps3).size() == 32);
    for (const rb::Request& request : ps3.site.asked)
        if (has(request.url, "/assets/")) CHECK(request.bearer.empty() && request.url.starts_with(origin));
    CHECK(ps3.view().tiles.at(0).iconReady && ps3.app->icon(ps3.view().tiles.at(0).icon) == smallPng);
    CHECK(!ps3.view().tiles.at(1).iconReady && ps3.view().tiles.at(1).icon.empty() && ps3.view().tiles.at(11).iconReady);
    CHECK(ps3.app->icon("something else").empty() && ps3.app->icon("").empty());

    keys_only(ps3, Key::Down, 7);
    ps3.settle();
    asked = folders();
    CHECK(asked.at(16) == "folder128.ico" && asked.size() == 32);
    for (int i = 0; i < 7; ++i) ps3.press(Key::Up);
    asked = folders();
    CHECK(std::ranges::count(asked, "folder101.ico") == 1 && ps3.view().tiles.at(0).iconReady);
}

TEST(icons_stay_while_there_is_room) {
    Ps3 ps3;
    ps3.site.platforms = many_consoles(40);
    ps3.site.replies["/snes.ico"] = {404, ""};
    ps3.site.icon = [](const std::string&) { return rb::Reply{200, an_ico(smallPng)}; };
    const auto asked = [&] { return ps3.site.count("/folder"); };
    const auto here = [&](int console) { return !ps3.app->icon("snes/folder" + std::to_string(100 + console)).empty(); };
    const auto shown = [&] { return std::ranges::all_of(ps3.view().tiles, &Tile::iconReady); };
    const auto all_here = [&] {
        int count = 0;
        for (int i = 0; i < 40; ++i) count += here(i);
        return count;
    };
    const auto rows = [&](Key key, int count) {
        for (int i = 0; i < count; ++i) CHECK(ps3.press(key).view().tiles.size() == 12 && shown() && all_here() <= 16);
    };
    ps3.start();
    CHECK(asked() == 16 && shown());
    rows(Key::Down, 3);
    CHECK(ps3.view().first == 4 && asked() == 16);
    rows(Key::Up, 3);
    CHECK(ps3.view().first == 0 && asked() == 16);
    rows(Key::Down, 4);
    CHECK(ps3.view().first == 8 && asked() == 20 && !here(0) && here(4));  // the furthest went
    rows(Key::Up, 3);
    CHECK(ps3.view().first == 4 && asked() == 20);
    rows(Key::Down, 8);
    rows(Key::Up, 9);
    CHECK(all_here() == 16);
}

TEST(icons_that_failed_are_asked_for_when_home_opens) {
    for (const bool memory : {false, true}) {
        Ps3 ps3;
        const auto fail = [&](bool on) {
            ps3.site.nets.clear();
            ps3.site.noMemoryFor = on && memory ? "/assets/" : "";
            if (on && !memory) ps3.site.nets[origin + "/assets/"] = rb::Net::Offline;
        };
        ps3.files.files[data + "/consoles.txt"] = {"all\n", 4, true};
        ps3.site.icon = [](const std::string&) { return rb::Reply{200, an_ico(smallPng)}; };
        fail(true);
        ps3.start();
        CHECK(icons_asked(ps3).size() == 4 && !ps3.view().tiles.at(0).iconReady && ps3.view().message.empty());
        for (int i = 0; i < 5; ++i) ps3.press(Key::Right);
        CHECK(icons_asked(ps3).size() == 4);
        ps3.press({Key::Back, Key::Down, Key::Up});  // away and back in the menu
        CHECK(icons_asked(ps3).size() == 8);
        fail(false);
        ps3.press({Key::Right, Key::Up}).open_platform("Super Nintendo").press(Key::Back);
        CHECK(icons_asked(ps3).size() == 12 && ps3.view().tiles.at(0).iconReady && ps3.view().tiles.at(3).iconReady);
        ps3.app->network_back();
        ps3.settle().open_platform("Super Nintendo").press(Key::Back);
        CHECK(icons_asked(ps3).size() == 12);
    }
    Ps3 ps3;
    ps3.site.icon = [](const std::string&) { return rb::Reply{200, an_ico(smallPng)}; };
    ps3.site.nets[origin + "/assets/"] = rb::Net::Offline;
    ps3.start();
    ps3.site.nets.clear();
    ps3.app->network_back();
    CHECK(ps3.settle().view().tiles.at(0).iconReady);
}

TEST(no_consoles) {
    Ps3 ps3;
    const std::string some = ps3.site.platforms;
    ps3.site.platforms = R"([{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":0}])";
    const View view = ps3.start().view();
    CHECK(view.kind == Kind::Home && view.tiles.empty() && view.cursor == -1 && view.detail.empty());
    CHECK(view.message == "RomM shows this PS3 no consoles with games." && label(view, Key::Ok) == "Try again");
    CHECK(label(view, Key::Search).empty() && !ps3.press(Key::Search).view().keyboard);
    ps3.press({Key::Down, Key::Right, Key::Left});
    CHECK(ps3.view().inMenu);
    ps3.press(Key::Right);
    ps3.site.platforms = some;
    keys_only(ps3, Key::Ok);
    CHECK(ps3.view().message == "Loading the consoles" && ps3.view().waiting && ps3.view().kind == Kind::Home);
    CHECK(ps3.settle().view().tiles.size() == 2 && ps3.view().message.empty());
}

TEST(a_notice_on_home) {
    Ps3 ps3(false);
    ps3.site.polls = {"approved"};
    ps3.start().pair_with("romm.example.com");
    ps3.files.before = [&](std::string_view name, const std::string& path) {
        if (name == "write_atomic" && path == accountFile) ps3.files.failAt = ps3.files.calls + 1;
    };
    ps3.pass(8);
    CHECK(ps3.view().tiles.size() == 2 && ps3.view().cursor == 0 && has(ps3.view().message, "couldn't save the sign-in"));
    ps3.press(Key::Right);
    CHECK(ps3.view().message.empty() && ps3.view().cursor == 1);
}

TEST(free_space_is_looked_up_again) {
    Ps3 ps3;
    ps3.files.space = 120 * GB;
    CHECK(ps3.start().view().bar == "120 GB free");
    ps3.files.space = 100 * GB;
    CHECK(ps3.pass(3).view().bar == "120 GB free");  // it isn't looked up all the time
    CHECK(ps3.press(Key::Downloads).view().bar == "100 GB free");
    ps3.files.space = 90 * GB;
    ps3.press({Key::Downloads, Key::Left, Key::Down, Key::Down});
    CHECK(ps3.view().title == "Settings" && ps3.view().bar == "90 GB free");

    ps3.press({Key::Up, Key::Up, Key::Right}).open_platform("Super Nintendo").press({Key::Select, Key::Downloads, Key::Ok});
    ps3.app->work(Worker::Downloads);
    ps3.files.space = 80 * GB;
    CHECK(ps3.pass(1).view().detail == "1 ready" && ps3.view().bar == "80 GB free");

    // What the player asks for comes first.
    ps3.press({Key::Downloads, Key::Back});
    int parts = -1;
    ps3.files.before = [&](std::string_view name, const std::string&) {
        if (name == "free_bytes" && parts < 0) parts = ps3.site.count("/api/roms?");
    };
    keys_only(ps3, Key::Downloads, 2);
    keys_only(ps3, Key::Ok);
    ps3.settle();
    CHECK(parts == 2);
    // A failure only leaves the number out.
    ps3.files.before = [](std::string_view name, const std::string&) {
        if (name == "free_bytes") throw std::bad_alloc();
    };
    ps3.press(Key::Downloads);
    CHECK(ps3.view().bar.empty() && !has(ps3.view().message, "memory"));
    ps3.files.before = nullptr;
    CHECK(ps3.press({Key::Downloads, Key::Downloads}).view().bar == "80 GB free");
}

TEST(keyboard_open_on_home_when_signed_out) {
    Ps3 ps3;
    ps3.downloads.next = {FetchEnd::Unauthorized};
    ps3.start().open_platform("Super Nintendo").press({Key::Select, Key::Downloads, Key::Ok, Key::Downloads, Key::Back, Key::Search});
    CHECK(ps3.view().keyboard && ps3.view().keyboard->title == "Search all consoles");
    ps3.download();
    CHECK(!ps3.view().keyboard && has(ps3.view().title, "Sign in") && ps3.view().menu.empty());
    const View before = ps3.view();
    ps3.app->text("Alpha");
    CHECK(ps3.settle().view() == before && ps3.site.count("/api/roms?") == 1);
}

TEST(a_failed_page_can_be_tried_again) {
    Ps3 ps3;
    ps3.site.nets["https://"] = rb::Net::Offline;
    CHECK(has(ps3.start().view().message, "can't be reached"));
    CHECK(label(ps3.view(), Key::Ok) == "Try again");
    ps3.site.nets.clear();
    CHECK(ps3.press(Key::Ok).view().tiles.size() == 2);
    ps3.site.replies["/api/roms?"] = {503, ""};
    ps3.open_platform("Super Nintendo");
    CHECK(has(ps3.view().message, "busy"));
    ps3.site.replies.clear();
    CHECK(ps3.press(Key::Ok).view().cells.size() == 2);
    CHECK(ps3.view().message.empty());
}

TEST(games_page) {
    Ps3 ps3;
    ps3.files.files["/dev_hdd0/ROMS/snes/beta.sfc"] = {};
    ps3.site.games.at(0).files.at(0).size = 5 * GB / 2;
    ps3.site.games.push_back({13, "Gamma", "snes", {{131, "gamma.txt", 5}}});
    ps3.files.space = 120 * GB;
    ps3.start().open_platform("Super Nintendo");
    const View view = ps3.view();
    CHECK(has(view.title, "Super Nintendo"));
    CHECK(view.rows.empty());
    CHECK(view.cells.size() == 3 && view.cursor == 0);
    CHECK(view.cells.at(0).id == 11 && view.cells.at(0).name == "Alpha" && view.cells.at(0).size == "2.5 GB");
    CHECK(!view.cells.at(0).onThisPs3 && view.cells.at(1).onThisPs3);
    CHECK(view.cells.at(2).size == "Can't be downloaded");
    CHECK(view.bar == "120 GB free");
}

namespace {
Cell at_cursor(const View& view) {
    if (view.cursor >= 0 && view.cursor < static_cast<int>(view.cells.size())) return view.cells[static_cast<size_t>(view.cursor)];
    CHECK(!"the cursor is on a game");
    return {};
}
Ps3& open_games(Ps3& ps3, std::vector<Game> games) {
    ps3.site.games = std::move(games);
    ps3.serve();
    return ps3.start().open_platform("Super Nintendo");
}
// 200 games of A and 100 of Z.
std::vector<Game> a_to_z(uint64_t size = 1000) {
    std::vector<Game> games = many_games(300, size);
    for (size_t i = 0; i < games.size(); ++i) games[i].name = (i < 200 ? "A" : "Z") + games[i].name;
    return games;
}
int requests(Ps3& ps3) { return ps3.site.count("/api/roms?"); }
}  // namespace

TEST(library_scrolls_and_loads_ahead) {
    Ps3 ps3;
    open_games(ps3, many_games(60));
    View view = ps3.view();
    CHECK(view.cells.size() == 15 && view.first == 0 && view.total == 60 && view.cursor == 0);
    CHECK(view.title == "Super Nintendo" && view.detail == "60 games" && view.message.empty() && !view.waiting);
    CHECK(requests(ps3) == 2);
    CHECK(ps3.site.count("with_char_index=true&") == 1);
    for (const rb::Request& request : ps3.site.asked)
        if (has(request.url, "with_char_index=true&")) CHECK(has(request.url, "&offset=0&limit=25&"));
    ps3.press(Key::Up);  // nothing before it
    CHECK(ps3.view().cursor == 0);
    ps3.press({Key::Down, Key::Down, Key::Down});
    CHECK(ps3.view().first == 10 && at_cursor(ps3.view()).name == "Game 115");
    CHECK(requests(ps3) == 2);
    ps3.press(Key::Down);
    CHECK(ps3.view().first == 15 && requests(ps3) == 3);

    for (int i = 0; i < 20; ++i) ps3.press(Key::Down);
    for (int i = 0; i < 9; ++i) ps3.press(Key::Right);
    view = ps3.view();
    CHECK(view.first == 50 && view.cells.size() == 10 && view.cursor == 9 && at_cursor(view).name == "Game 159");
    CHECK(requests(ps3) == 3);
}

TEST(numbers_of_games) {
    CHECK(rb::games_text(0) == "0 games" && rb::games_text(1) == "1 game" && rb::games_text(999) == "999 games");
    CHECK(rb::games_text(1000) == "1,000 games" && rb::games_text(1241) == "1,241 games");
    CHECK(rb::games_text(1000000) == "1,000,000 games");
}

TEST(letters_in_the_library) {
    Ps3 ps3;
    std::vector<Game> games = many_games(100);
    for (size_t i = 0; i < games.size(); ++i) games[i].name = (i < 3 ? "7" : i < 60 ? "D" : "M") + games[i].name;
    open_games(ps3, games);
    CHECK(ps3.view().letters == "#DM" && ps3.view().letter == '#' && label(ps3.view(), Key::NextLetter) == "Letter");
    ps3.press(Key::NextLetter);
    CHECK(ps3.view().letter == 'D' && at_cursor(ps3.view()).name == "DGame 103");
    ps3.press(Key::NextLetter);
    CHECK(ps3.view().letter == 'M' && at_cursor(ps3.view()).name == "MGame 160");
    ps3.press({Key::NextLetter, Key::Down, Key::PreviousLetter});
    CHECK(at_cursor(ps3.view()).name == "DGame 103");

    CHECK(label(ps3.view(), Key::Downloads).empty());  // it still opens Downloads
    ps3.press(Key::Select);
    CHECK(label(ps3.view(), Key::Downloads) == "Download");  // how much stands at the left
    ps3.press(Key::PreviousLetter);
    CHECK(ps3.view().letter == '#' && ps3.view().letters == "#DM");

    ps3.press(Key::Select).press(Key::Search).type("Game");
    const auto no_letters = [&] {
        CHECK(ps3.view().letters.empty() && ps3.view().letter == 0 && label(ps3.view(), Key::NextLetter).empty());
        const View before = ps3.view();
        ps3.press({Key::NextLetter, Key::PreviousLetter});
        CHECK(ps3.view() == before);
    };
    no_letters();
    CHECK(ps3.site.count("with_char_index=true") == 1);
    ps3.site.charIndex = false;
    ps3.press(Key::Back);
    CHECK(ps3.view().total == 100);
    no_letters();
    CHECK(ps3.site.count("with_char_index=true") == 2);  // it isn't asked again and again
}

TEST(pages_in_the_library) {
    Ps3 ps3;
    open_games(ps3, many_games(60)).press({Key::Right, Key::Down, Key::Down});
    CHECK(label(ps3.view(), Key::Next) == "Page" && ps3.view().first == 5);
    ps3.press(Key::Next);
    CHECK(ps3.view().first == 15 && ps3.view().cursor == 6 && at_cursor(ps3.view()).name == "Game 121");
    ps3.press(Key::Previous);
    CHECK(ps3.view().first == 5 && ps3.view().cursor == 6);
    for (int i = 0; i < 9; ++i) ps3.press(Key::Next);
    CHECK(at_cursor(ps3.view()).name == "Game 159");

    // Also in a search and without letters. A single page needs no hint.
    ps3.site.charIndex = false;
    ps3.press(Key::Search).type("Game").press(Key::Next);
    CHECK(at_cursor(ps3.view()).name == "Game 110" && label(ps3.view(), Key::Next) == "Page");
    CHECK(label(ps3.view(), Key::NextLetter).empty());
    ps3.press(Key::Back).press(Key::Next);
    CHECK(at_cursor(ps3.view()).name == "Game 110");
    ps3.site.games.resize(10);
    ps3.press(Key::Search).type("Game");
    CHECK(ps3.view().total == 10 && label(ps3.view(), Key::Next).empty());
    ps3.press(Key::Next);
    CHECK(ps3.view().cursor == 9);
}

TEST(a_part_that_is_still_loading) {
    Ps3 ps3;
    std::vector<Game> games = many_games(200);
    games.back().name = "Zebra";
    open_games(ps3, games);
    const int before = requests(ps3);
    keys_only(ps3, Key::NextLetter);
    const auto waits = [&] {
        const View view = ps3.view();
        CHECK(!view.cells.empty() && std::ranges::none_of(view.cells, &Cell::loaded));
        CHECK(view.message == "Loading the games" && view.waiting && view.total == 200);
        CHECK(label(view, Key::Ok).empty() && label(view, Key::Select).empty() && label(view, Key::Search) == "Search");
    };
    waits();
    CHECK(ps3.view().first == 190 && ps3.view().cursor == 9);
    keys_only(ps3, Key::Ok);
    keys_only(ps3, Key::Select);
    waits();
    CHECK(ps3.view().title == "Super Nintendo" && !has(ps3.view().bar, "1 game"));
    keys_only(ps3, Key::Up, 2);
    keys_only(ps3, Key::Right);
    waits();
    CHECK(ps3.view().first == 185 && ps3.view().cursor == 4 && requests(ps3) == before);
    ps3.settle();
    CHECK(at_cursor(ps3.view()).name == "Game 289" && std::ranges::all_of(ps3.view().cells, &Cell::loaded));
    CHECK(ps3.view().message.empty() && !ps3.view().waiting && label(ps3.view(), Key::Ok) == "Open");
    CHECK(requests(ps3) == before + 2);  // nothing of what lies between
}

TEST(a_failed_part_can_be_tried_again) {
    for (const bool memory : {false, true}) {
        Ps3 ps3;
        open_games(ps3, many_games(300));
        const auto fail = [&](bool on) {
            if (!memory) return ps3.site.nets.clear(), on ? void(ps3.site.nets["https://"] = rb::Net::Offline) : void();
            ps3.files.before = nullptr;
            if (on) ps3.files.before = [](std::string_view name, const std::string&) {
                if (name == "free_bytes") throw std::bad_alloc();
            };
        };
        const auto failed = [&] {
            const View view = ps3.view();
            CHECK(view.message == (memory ? "The PS3 ran out of memory. Try again."
                                          : "The server can't be reached. Check the network and the server."));
            CHECK(!view.waiting && !at_cursor(view).loaded);
            CHECK(label(view, Key::Ok) == "Try again" && label(view, Key::Select).empty());
            const int before = requests(ps3);
            for (int i = 0; i < 10; ++i) ps3.settle();
            CHECK(requests(ps3) == before);
        };
        fail(true);
        for (int i = 0; i < 30 && at_cursor(ps3.view()).loaded; ++i) ps3.press(Key::Down);
        CHECK(ps3.view().first > 0);
        failed();
        ps3.press(Key::Ok);
        failed();
        fail(false);
        ps3.press(Key::Ok);
        CHECK(at_cursor(ps3.view()).loaded && ps3.view().message.empty() && label(ps3.view(), Key::Ok) == "Open");

        // Moving on tries again too, once for each part.
        fail(true);
        const int before = requests(ps3);
        for (int i = 0; i < 20; ++i) ps3.press(Key::Down);
        failed();
        CHECK(requests(ps3) - before <= 6);
        fail(false);
        for (int i = 0; i < 5; ++i) ps3.press(Key::Down);
        CHECK(at_cursor(ps3.view()).loaded && ps3.view().message.empty());
    }
}

// The failure of what the player has left behind says nothing about where they are now.
TEST(a_late_failure_does_not_stop_the_next_part) {
    Ps3 ps3;
    open_games(ps3, a_to_z());
    keys_only(ps3, Key::Down, 12);  // to the third part, which isn't here yet
    ps3.site.nets["https://"] = rb::Net::Offline;
    Held held(ps3);
    keys_only(ps3, Key::NextLetter);
    held.release();
    ps3.site.nets.clear();
    CHECK(ps3.view().message == "Loading the games");
    CHECK(at_cursor(ps3.settle().view()).name == "ZGame 300");
}

// A library that shrinks or grows while the player is in it.
TEST(games_that_come_and_go_while_scrolling) {
    Ps3 ps3;
    open_games(ps3, a_to_z());
    keys_only(ps3, Key::NextLetter);
    keys_only(ps3, Key::Down, 19);
    ps3.site.games.erase(ps3.site.games.begin() + 10, ps3.site.games.end());
    ps3.settle();
    CHECK(ps3.view().total == 10 && ps3.view().detail == "10 games" && ps3.view().letters == "A");
    CHECK(ps3.view().cursor == 9 && at_cursor(ps3.view()).name == "AGame 109");
    ps3.site.games.clear();
    ps3.press({Key::Search}).type("").press(Key::Ok);
    CHECK(ps3.view().cells.empty() && ps3.view().cursor == -1 && ps3.view().message == "This console has no games.");
    ps3.site.games = many_games(3);
    CHECK(label(ps3.view(), Key::Ok) == "Try again" && ps3.press(Key::Ok).view().cells.size() == 3);
}

TEST(a_refused_part_signs_in_again) {
    Ps3 ps3;
    open_games(ps3, many_games(100)).press({Key::Select, Key::Downloads, Key::Ok, Key::Downloads});
    CHECK(ps3.view().title == "Super Nintendo");
    ps3.site.replies["/api/roms?"] = {401, ""};
    for (int i = 0; i < 6; ++i) ps3.press(Key::Down);
    CHECK(has(ps3.view().title, "Sign in") && has(all_text(ps3.view()), "ABCD2345"));
    CHECK(ps3.press(Key::Downloads).view().rows.size() == 1);
}

// Opening a game isn't another visit of the list.
TEST(opening_a_game_does_not_load_the_list_again) {
    Ps3 ps3;
    open_games(ps3, many_games(60)).press({Key::Down, Key::Down, Key::Right});
    const int before = requests(ps3);
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Game 111");
    ps3.open_downloads().press({Key::Downloads, Key::Back});
    CHECK(at_cursor(ps3.view()).name == "Game 111" && ps3.view().first == 5 && requests(ps3) == before);
}

TEST(a_page_too_large_is_read_in_parts) {
    Ps3 ps3;
    ps3.site.mostGames = 7;
    open_games(ps3, many_games(30));
    CHECK(ps3.view().cells.size() == 15 && ps3.view().cells.at(14).name == "Game 114" && ps3.view().message.empty());
    CHECK(ps3.view().letters == "G");
    for (int i = 0; i < 6; ++i) ps3.press(Key::Down);
    CHECK(at_cursor(ps3.view()).name == "Game 125");

    ps3.site.monster = 103;  // one game can't be shown, and the others stay in their places
    ps3.press(Key::Back).open_platform("Super Nintendo");
    CHECK(ps3.view().total == 30 && ps3.view().message.empty());
    CHECK(ps3.view().cells.at(3).name == "This game can't be shown" && ps3.view().cells.at(3).loaded);
    CHECK(ps3.view().cells.at(4).name == "Game 104" && label(ps3.view(), Key::Ok) == "Open");
    ps3.press({Key::Right, Key::Right, Key::Right});
    CHECK(ps3.view().cursor == 3 && label(ps3.view(), Key::Ok).empty() && label(ps3.view(), Key::Select).empty());
    const View before = ps3.view();
    CHECK(ps3.press({Key::Ok, Key::Select}).view() == before);

    ps3.site.mostGames = 0;
    ps3.press(Key::Back);
    const int asked = requests(ps3);
    ps3.open_platform("Super Nintendo");
    CHECK(ps3.view().cells.empty() && has(ps3.view().message, "couldn't be read"));
    CHECK(label(ps3.view(), Key::Ok) == "Try again" && requests(ps3) - asked < 10);
}

TEST(one_game_too_large_costs_few_requests) {
    Ps3 ps3;
    ps3.site.monster = 103;
    open_games(ps3, many_games(25));
    CHECK(!at_cursor(ps3.view()).name.empty() && ps3.view().cells.at(4).name == "Game 104" && ps3.view().cells.at(14).name == "Game 114");
    CHECK(requests(ps3) <= 12);
}

TEST(a_part_the_player_has_left_is_not_read_to_its_end) {
    for (const bool sameList : {false, true}) {
        Ps3 ps3;
        ps3.site.mostGames = 3;
        std::vector<Game> games = a_to_z();
        games.push_back({900, "Pack", "ps3", {{9000, "pack.pkg", 3000}}});
        ps3.site.games = games;
        ps3.serve();
        ps3.start().go_to_tile("Super Nintendo");
        if (sameList) ps3.press(Key::Ok);
        const int before = requests(ps3);
        int left = 0;
        ps3.site.afterPage = [&] {
            if (left > 0 || ps3.site.count_now("/api/roms?") < before + 6) return;
            left = ps3.site.count_now("/api/roms?");
            if (sameList) return ps3.app->key(Key::PreviousLetter);
            for (const Key key : {Key::Back, Key::Right, Key::Ok}) ps3.app->key(key);
        };
        if (sameList) ps3.app->key(Key::NextLetter);
        else ps3.app->key(Key::Ok);
        ps3.app->work(Worker::Jobs);
        CHECK(left == before + 6 && requests(ps3) == left);
        ps3.settle();
        CHECK(at_cursor(ps3.view()).name == (sameList ? "AGame 100" : "Pack"));
    }
}

TEST(a_list_without_memory) {
    const std::string text = "The PS3 ran out of memory. Try again.";
    Ps3 ps3;
    ps3.site.noMemoryFor = "/api/platforms";
    CHECK(ps3.start().view().message == text);
    ps3.site.noMemoryFor = "/api/roms?";
    ps3.press(Key::Ok);
    ps3.site.games = many_games(30);
    ps3.open_platform("Super Nintendo");
    CHECK(ps3.view().message == text && ps3.view().cells.empty() && label(ps3.view(), Key::Ok) == "Try again");
    const int before = requests(ps3);
    CHECK(before <= 5 && requests(ps3.settle()) == before);
    ps3.site.noMemoryFor = "limit=25&";  // smaller replies fit
    ps3.press(Key::Ok);
    CHECK(ps3.view().message.empty() && ps3.view().cells.at(14).name == "Game 114");
}

namespace {
// The part ahead and some covers failed. The game at the cursor is there.
Ps3& lose_what_is_ahead(Ps3& ps3) {
    ps3.site.replies["/covers/121.png"] = {404, ""};
    open_games(ps3, many_games(300));
    ps3.site.nets["https://"] = rb::Net::Offline;
    for (int i = 0; i < 5; ++i) ps3.press(Key::Down);
    ps3.site.nets.clear();
    ps3.site.nets["https://romm.example.com:443/api/"] = rb::Net::Offline;
    ps3.settle();
    CHECK(at_cursor(ps3.view()).loaded && ps3.view().message.empty());
    CHECK(std::ranges::any_of(ps3.view().cells, [](const Cell& cell) { return !cell.coverReady; }));
    return ps3;
}
int covers_missing(const View& view) {
    return static_cast<int>(std::ranges::count_if(view.cells, [](const Cell& cell) { return !cell.coverReady; }));
}
}  // namespace

TEST(what_failed_is_tried_once_for_each_return_of_the_network) {
    Ps3 ps3;
    lose_what_is_ahead(ps3);
    ps3.site.nets["https://"] = rb::Net::Offline;
    for (int times = 0; times < 2; ++times) {
        const int parts = requests(ps3), covers = ps3.site.count("/covers/");
        ps3.app->network_back();
        ps3.settle();
        CHECK(requests(ps3) == parts + 1);
        const int tried = ps3.site.count("/covers/") - covers;
        CHECK(tried > 0 && tried <= 24);
        for (int i = 0; i < 10; ++i) ps3.settle();
        CHECK(requests(ps3) == parts + 1 && ps3.site.count("/covers/") == covers + tried);
    }
    ps3.site.nets.clear();
    ps3.app->network_back();
    ps3.settle();
    const int parts = requests(ps3), missing = ps3.site.count("/covers/121.png");
    CHECK(covers_missing(ps3.view()) == (missing > 0 ? 1 : 0));
    ps3.app->network_back();
    ps3.settle();
    CHECK(requests(ps3) == parts && ps3.site.count("/covers/121.png") == missing);  // there is none, so it isn't asked for again
    ps3.site.nets["https://"] = rb::Net::Offline;
    for (int i = 0; i < 4; ++i) ps3.press(Key::Down);
    CHECK(at_cursor(ps3.view()).loaded);  // the part ahead had come
}

TEST(a_return_of_the_network_during_an_attempt_counts) {
    Ps3 ps3;
    open_games(ps3, a_to_z());
    ps3.site.nets["https://"] = rb::Net::Offline;
    keys_only(ps3, Key::NextLetter);
    Held held(ps3);
    ps3.app->network_back();
    held.release();
    CHECK(ps3.view().waiting);
    ps3.site.nets.clear();
    CHECK(at_cursor(ps3.settle().view()).name == "ZGame 300");
}

TEST(trying_again_gets_the_covers_too) {
    Ps3 ps3;
    lose_what_is_ahead(ps3);
    ps3.site.nets["https://"] = rb::Net::Offline;
    while (at_cursor(ps3.view()).loaded) ps3.press(Key::Down);
    ps3.site.nets.clear();
    ps3.press(Key::Ok);
    CHECK(covers_missing(ps3.view()) == 0 && at_cursor(ps3.view()).loaded);
}

TEST(a_library_that_grows_while_a_part_is_read) {
    Ps3 ps3;
    ps3.site.mostGames = 6;
    ps3.site.afterPage = [&] { ps3.site.games = many_games(ps3.site.count_now("limit=6&") > 0 ? 20 : 8); };
    open_games(ps3, many_games(8));
    CHECK(ps3.view().total == 20 && ps3.view().cells.size() == 15);
    for (size_t i = 0; i < ps3.view().cells.size(); ++i)
        CHECK(ps3.view().cells.at(i).name == "Game " + std::to_string(100 + i));
}

TEST(covers_nearest_first) {
    Ps3 ps3;
    ps3.site.replies["/covers/101.png"] = {404, ""};
    open_games(ps3, a_to_z());
    const auto covers = [&] {
        std::vector<std::string> asked;
        for (const rb::Request& request : ps3.site.asked)
            if (has(request.url, "/covers/")) asked.push_back(request.url.substr(request.url.rfind('/') + 1));
        return asked;
    };
    std::vector<std::string> asked = covers();
    CHECK(asked.size() == 20 && asked.at(0) == "100.png" && asked.at(1) == "101.png");
    const std::string first = ps3.view().cells.at(0).cover;
    CHECK(ps3.view().cells.at(0).coverReady && !ps3.view().cells.at(1).coverReady);
    CHECK(ps3.app->cover(first) == "picture https://romm.example.com:443/covers/100.png");
    ps3.press({Key::Down, Key::Down, Key::Right});
    asked = covers();
    CHECK(std::set(asked.begin(), asked.end()).size() == asked.size());  // each once, also the missing one

    const size_t before = asked.size();
    keys_only(ps3, Key::NextLetter);
    ps3.settle();
    asked = covers();
    CHECK(asked.at(before) == "300.png" && asked.size() - before == 24);
    CHECK(ps3.app->cover(first).empty() && !ps3.app->cover(at_cursor(ps3.view()).cover).empty());
    ps3.settle();
    CHECK(covers().size() == asked.size() && !has(all_text(ps3.view()), oldToken));
}

TEST(games_without_a_cover) {
    Ps3 ps3;
    std::vector<Game> games = many_games(10);
    games.at(0).cover = false;
    open_games(ps3, games);
    CHECK(ps3.view().cells.at(0).cover.empty() && !ps3.view().cells.at(0).coverReady && ps3.view().cells.at(1).coverReady);
    CHECK(ps3.site.count("/covers/") == 9);
}

TEST(selections_survive_scrolling_and_searches) {
    Ps3 ps3;
    std::vector<Game> games = a_to_z(GB);
    for (const size_t place : {0u, 200u}) games.at(place).files.at(0).size = 1000;
    ps3.files.space = 120 * GB;
    open_games(ps3, games).press({Key::Select, Key::NextLetter});
    for (int i = 0; i < 20; ++i) ps3.press(Key::Down);
    ps3.press({Key::Select, Key::PreviousLetter, Key::PreviousLetter});  // to Z, then to A
    CHECK(ps3.view().first == 0 && ps3.view().cells.at(0).selected && !ps3.view().cells.at(1).selected);
    ps3.press({Key::Select, Key::Right, Key::Select});
    CHECK(ps3.view().bar == "2 games, 2 GB, 120 GB free");

    ps3.press(Key::Search).type(" 250 ");
    CHECK(ps3.view().title == "Super Nintendo, search: 250" && ps3.view().detail == "1 game");
    CHECK(ps3.view().cells.size() == 1);
    ps3.press(Key::Select);
    CHECK(ps3.view().bar == "3 games, 3 GB, 120 GB free");
    ps3.press(Key::Search);
    CHECK(ps3.view().keyboard && ps3.view().keyboard->text == "250");
    ps3.type("");
    CHECK(!ps3.view().cells.at(0).selected && ps3.view().cells.at(1).selected);
    ps3.press({Key::Right, Key::Select});
    CHECK(ps3.view().bar == "2 games, 2 GB, 120 GB free");

    ps3.press(Key::Back).open_platform("Super Nintendo");
    CHECK(ps3.view().bar == "120 GB free" && !ps3.view().cells.at(1).selected);

    // Both ends of the list, in one batch.
    ps3.press({Key::Select, Key::NextLetter, Key::Select, Key::Downloads, Key::Ok}).download();
    CHECK(ps3.view().detail == "2 ready" && ps3.view().rows.at(1).text == "AGame 100" && ps3.view().rows.at(0).text == "ZGame 300");
}

TEST(a_left_out_package_survives_scrolling) {
    Ps3 ps3;
    for (int i = 0; i < 300; ++i) {
        const std::string name = (i < 200 ? "A" : "Z") + std::to_string(100 + i);
        ps3.site.games.push_back({100 + i, name, "ps3", {{1000 + i, name + ".pkg", 3000}}});
    }
    ps3.site.games.at(2).files = {{311, "base.pkg", 3000}, {312, "extra.pkg", 2000, "2026", "dlc"}};
    ps3.serve();
    ps3.start().open_platform("PlayStation 3").press(Key::Ok).go_to("extra.pkg").press({Key::Select, Key::Back, Key::Select});
    CHECK(ps3.view().bar.starts_with("1 game, 2.9 KB, "));
    ps3.press({Key::NextLetter, Key::PreviousLetter});
    CHECK(ps3.view().cells.at(0).selected && ps3.view().cells.at(0).size == "2.9 KB");
    ps3.press(Key::Ok);
    CHECK(row(ps3.view(), "extra.pkg").tick == rb::Tick::Off);
    ps3.press({Key::Back, Key::Downloads, Key::Ok}).download();
    CHECK(ps3.view().detail == "1 ready" && ps3.files.files.contains("/dev_hdd0/packages/base.pkg"));
    CHECK(!ps3.files.files.contains("/dev_hdd0/packages/extra.pkg"));
}

TEST(a_game_that_finished_out_of_sight) {
    Ps3 ps3;
    open_games(ps3, a_to_z()).press({Key::Select, Key::Downloads, Key::Ok, Key::Downloads, Key::NextLetter});
    CHECK(ps3.view().letter == 'Z');
    ps3.download().press(Key::PreviousLetter);
    CHECK(ps3.view().cells.at(0).name == "AGame 100" && ps3.view().cells.at(0).onThisPs3);
    CHECK(!ps3.view().cells.at(1).onThisPs3);

    // It finishes while its part is on the way, after the look at the drive.
    ps3.press({Key::Right, Key::Select, Key::Downloads, Key::Ok, Key::Downloads, Key::NextLetter});
    keys_only(ps3, Key::PreviousLetter);
    bool looked = false;
    ps3.files.before = [&](std::string_view name, const std::string&) {
        if (name != "free_bytes" || looked) return;
        looked = true;
        ps3.app->work(Worker::Downloads);
        ps3.clock += 1;
        ps3.app->tick();
    };
    ps3.settle();
    ps3.files.before = nullptr;
    CHECK(looked && ps3.view().cells.at(1).onThisPs3);
}

// Its part is loaded again after its file is gone.
TEST(a_game_that_finished_out_of_sight_and_is_gone) {
    Ps3 ps3;
    open_games(ps3, a_to_z()).press({Key::Select, Key::Downloads, Key::Ok, Key::Downloads, Key::NextLetter});
    const auto before = ps3.files.files;
    ps3.download();
    CHECK(ps3.files.files.size() > before.size());
    std::erase_if(ps3.files.files, [&](const auto& file) { return !before.contains(file.first) && !file.first.starts_with(data); });
    ps3.press(Key::PreviousLetter).pass(3);
    CHECK(ps3.view().cells.at(0).name == "AGame 100" && !ps3.view().cells.at(0).onThisPs3);
}

TEST(a_long_way_down_during_a_download) {
    Ps3 ps3;
    open_games(ps3, many_games(300)).press({Key::Select, Key::Downloads, Key::Ok, Key::Downloads});
    int pressed = 0;
    ps3.downloads.beforeSink = [&](size_t) {
        for (; pressed < 50; ++pressed) ps3.app->key(Key::Down);
        CHECK(ps3.view().waiting && ps3.view().first == 245);
    };
    ps3.download();
    CHECK(pressed == 50 && ps3.downloads.fetches.size() == 1);
    CHECK(ps3.files.files.at("/dev_hdd0/ROMS/snes/Game 100.sfc").data.size() == 1000);
    CHECK(at_cursor(ps3.view()).name == "Game 350" && ps3.press(Key::Downloads).view().detail == "1 ready");
}

TEST(back_ends_a_search_first) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press(Key::Select).press(Key::Search).type("Beta");
    CHECK(ps3.view().cells.size() == 1);
    ps3.press(Key::Back);
    CHECK(ps3.view().cells.size() == 2 && ps3.view().cells.at(0).selected);
    ps3.press(Key::Search).type("nothing like it");
    CHECK(has(ps3.view().message, "No games"));
    ps3.press({Key::Back, Key::Back});
    CHECK(ps3.view().title == "Your consoles");
}

TEST(selection_bar) {
    Ps3 ps3;
    ps3.site.games = many_games(12, 38 * GB / 12);
    ps3.files.space = 120 * GB;
    ps3.start().open_platform("Super Nintendo");
    ps3.select_games(12);
    CHECK(ps3.view().bar == "12 games, 38 GB, 120 GB free");
}

TEST(game_page_and_its_packages) {
    Ps3 ps3;
    ps3.site.games = {{31, "Pack", "ps3",
                       {{311, "base.pkg", 3 * GB}, {312, "extra.pkg", 2 * GB, "2026", "dlc"}, {313, "guide.pdf", 5, "2026", "manual"}}}};
    ps3.start().open_platform("PlayStation 3").press(Key::Ok);
    CHECK(ps3.view().title == "Pack");
    CHECK(ps3.view().cells.size() == 1 && ps3.view().cells.at(0).coverReady);
    CHECK(ps3.view().rows.at(0).text == "Download" && ps3.view().rows.at(0).detail == "5 GB");
    CHECK(ps3.view().cursor == 0);
    CHECK(row(ps3.view(), "base.pkg").tick == rb::Tick::On);
    CHECK(row(ps3.view(), "guide.pdf").tick == rb::Tick::None);
    CHECK(has(row(ps3.view(), "guide.pdf").detail, "can't be downloaded"));

    ps3.go_to("extra.pkg").press(Key::Select);
    CHECK(row(ps3.view(), "extra.pkg").tick == rb::Tick::Off);
    CHECK(ps3.view().rows.at(0).detail == "3 GB");
    ps3.go_to("base.pkg").press(Key::Select);  // the last one stays
    CHECK(row(ps3.view(), "base.pkg").tick == rb::Tick::On);

    ps3.press({Key::Back, Key::Select});
    CHECK(ps3.view().bar.starts_with("1 game, 3 GB, "));
    ps3.press(Key::Downloads).go_to("Download 1 game").press(Key::Ok);
    ps3.app->work(Worker::Downloads);
    CHECK(has(ps3.files.files[queueFile].data, "base.pkg"));
    CHECK(!has(ps3.files.files[queueFile].data, "extra.pkg"));
}

namespace {
const Row& on_row(const View& view) { return view.rows.at(static_cast<size_t>(view.cursor)); }
const std::string packAdvice = "Install it from Package Manager on the home screen.";
}  // namespace

TEST(game_page_facts) {
    Ps3 ps3;
    ps3.site.games = {{31, "Pack", "ps3",
                       {{311, "base.pkg", 3 * GB}, {312, "extra.pkg", 2 * GB, "2026", "dlc"}, {313, licencePath.substr(licencePath.rfind('/') + 1), 16},
                        {314, "guide.pdf", 5, "2026", "manual"}}}};
    ps3.start().open_platform("PlayStation 3").press(Key::Ok);
    const std::vector<Row> rows = ps3.view().rows;
    CHECK(rows.size() == 7 && ps3.view().cursor == 0);
    CHECK(rows.at(0) == Row{.text = "Download", .detail = "5 GB", .kind = RowKind::Button});
    CHECK(rows.at(1) == Row{.text = "Console", .detail = "PlayStation 3", .kind = RowKind::Fact});
    CHECK(rows.at(2) == Row{.text = "Goes to", .detail = "/dev_hdd0/packages", .note = packAdvice, .kind = RowKind::Fact});
    CHECK(rows.at(3).tick == rb::Tick::On && rows.at(4).text == "base.pkg" && rows.at(5).tick == rb::Tick::On);
    CHECK(rows.at(6).text == "guide.pdf" && has(rows.at(6).detail, "can't be downloaded"));
    CHECK(ps3.press(Key::Down).view().cursor == 3 && ps3.press(Key::Up).view().cursor == 0);
    CHECK(ps3.press(Key::Up).view().cursor == 0 && ps3.press(Key::Next).view().cursor == 6);
    CHECK(ps3.press(Key::Previous).view().cursor == 0);

    // In the download list it looks like its row there.
    ps3.press({Key::Ok, Key::Ok});
    CHECK(ps3.view().title == "Downloads");
    ps3.press(Key::Downloads);
    CHECK(ps3.view().rows.at(0) == Row{.text = "In your downloads", .detail = "Waiting, 5 GB"});
    CHECK(ps3.view().rows.at(2).note == packAdvice && ps3.view().cursor == 0);

    // The message already says how to open it.
    ps3.files.files["/dev_hdd0/packages/base.pkg"] = {"old", 3, true};
    ps3.files.files.erase(queueFile);
    ps3.start().open_platform("PlayStation 3").press(Key::Ok);
    CHECK(ps3.view().message == "This game is on this PS3. " + packAdvice);
    CHECK(row(ps3.view(), "Goes to").detail == "/dev_hdd0/packages" && row(ps3.view(), "Goes to").note.empty());
}

TEST(both_buttons) {
    Ps3 ps3;
    ps3.files.files["/dev_hdd0/packages/base.pkg"] = {"old", 3, true};
    ps3.site.games = {{31, "Pack", "ps3", {{311, "base.pkg", 3000}, {312, licencePath.substr(licencePath.rfind('/') + 1), 16}}}};
    ps3.start().open_platform("PlayStation 3").press(Key::Ok);
    CHECK(ps3.view().rows.at(0) == Row{.text = "Download the licence", .detail = "16 B", .kind = RowKind::Button});
    CHECK(ps3.view().rows.at(1) == Row{.text = "Download again", .detail = "2.9 KB", .kind = RowKind::Button});
    CHECK(ps3.view().rows.at(2).kind == RowKind::Fact && ps3.view().cursor == 0);
    CHECK(ps3.press(Key::Down).view().cursor == 1 && ps3.press(Key::Down).view().cursor == 4);
}

TEST(a_game_that_cannot_be_downloaded_says_why) {
    const auto open = [](Ps3& ps3, std::vector<GameFile> files, const std::string& slug = "snes") {
        ps3.site.platforms = R"([{"id":5,"slug":"psx","name":"PlayStation","rom_count":1},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":1}])";
        ps3.site.games = {{1, "Disc", slug, std::move(files)}};
        ps3.start().open_platform(slug == "psx" ? "PlayStation" : "Super Nintendo").press(Key::Ok);
        CHECK(ps3.view().kind == Kind::Game);
        CHECK(std::ranges::none_of(ps3.view().rows, [](const Row& row) { return row.kind == RowKind::Button || row.text == "Goes to"; }));
        CHECK(ps3.view().rows.at(0).text == "Console");
    };
    {
        Ps3 ps3;
        open(ps3, {{10, "disc.chd", 1000}}, "psx");
        CHECK(ps3.view().message == "The PS3 can't play CHD files. This game needs to be .bin and .cue.");
        CHECK(on_row(ps3.view()).text == "disc.chd" && label(ps3.view(), Key::Ok).empty());
        CHECK(label(ps3.view(), Key::Downloads) == "Downloads" && ps3.press(Key::Downloads).view().title == "Downloads");
    }
    {
        Ps3 ps3;  // the reason that says the most, not the first one
        open(ps3, {{10, "cover.jpg", 5}, {11, "lost.sfc", 5, "2026", "game", "roms/x", true}});
        CHECK(ps3.view().message == "Missing on the server");
    }
    {
        Ps3 ps3;  // nothing for the cursor
        open(ps3, {});
        CHECK(ps3.view().message == "This game has no files" && ps3.view().rows.size() == 1 && ps3.view().cursor == -1);
        for (const Key key : {Key::Up, Key::Down, Key::Next, Key::Previous, Key::Ok, Key::Select}) ps3.press(key);
        CHECK(ps3.view().kind == Kind::Game && ps3.view().cursor == -1);
    }
}

TEST(start_downloads_on_the_game_page) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press({Key::Ok, Key::Down});
    CHECK(on_row(ps3.view()).text == "alpha.sfc" && label(ps3.view(), Key::Downloads) == "Download");
    ps3.press(Key::Downloads);
    CHECK(has(ps3.view().message, "automatic power-off"));  // as X there, the first time
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Downloads" && ps3.view().rows.size() == 1);
    ps3.press(Key::Downloads);  // on every page of the list it opens and closes Downloads
    CHECK(ps3.view().title == "Alpha" && label(ps3.view(), Key::Downloads) == "Downloads");
    CHECK(ps3.press(Key::Downloads).view().title == "Downloads" && ps3.view().rows.size() == 1);

    // The first button, also from the second one: a missing licence keeps the game from starting.
    Ps3 other;
    other.files.files["/dev_hdd0/packages/base.pkg"] = {"old", 3, true};
    other.files.files[data + "/reminded.txt"] = {"1", 1, true};
    other.site.games = {{31, "Pack", "ps3", {{311, "base.pkg", 3000}, {312, licencePath.substr(licencePath.rfind('/') + 1), 16}}}};
    other.start().open_platform("PlayStation 3").press({Key::Ok, Key::Down});
    CHECK(on_row(other.view()).text == "Download again" && label(other.view(), Key::Downloads) == "Download the licence");
    keys_only(other, Key::Downloads);
    CHECK(other.view().waiting);
    keys_only(other, Key::Downloads);  // once is enough
    CHECK(other.view().title == "Pack");
    CHECK(other.settle().view().title == "Downloads" && other.view().rows.size() == 1 && other.view().rows.at(0).text == "Pack (licence)");
}

// ---- The page of a game that is downloading or already here

namespace {
const std::string alphaFile = "/dev_hdd0/ROMS/snes/alpha.sfc";
const std::string onPs3 = "This game is on this PS3. Open it from your emulator.";

// Alpha's download is started from its page. The view is the Downloads page, over that one.
Ps3& start_alpha(Ps3& ps3) {
    ps3.site.games.resize(1);
    ps3.start().open_platform("Super Nintendo").press({Key::Ok, Key::Ok, Key::Ok});  // the summary reminds, the first time
    CHECK(ps3.view().title == "Downloads");
    return ps3;
}
}  // namespace

TEST(the_page_of_a_download_follows_it) {
    Ps3 ps3;
    start_alpha(ps3).press(Key::Downloads);
    CHECK(ps3.view().title == "Alpha" && ps3.view().message.empty());
    CHECK(ps3.view().rows.at(0).text == "In your downloads" && ps3.view().rows.at(0).detail == "Waiting, 1000 B");
    CHECK(label(ps3.view(), Key::Ok) == "Open Downloads");
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Downloads");
    ps3.press({Key::Ok, Key::Downloads});  // paused there
    CHECK(ps3.view().rows.at(0).detail == "Paused, 1000 B");
    ps3.press({Key::Ok, Key::Ok, Key::Downloads});

    ps3.press(Key::Down);  // on the file
    std::vector<Row> seen;
    ps3.downloads.beforeSink = [&](size_t) {
        ++ps3.clock;
        ps3.app->tick();
        seen.push_back(ps3.view().rows.at(0));
        CHECK(ps3.view().cursor == 3);
    };
    ps3.download();
    CHECK(seen.size() == 25);
    CHECK(seen.at(10).step.detail == "400 of 1000 B, 40 B/s" && seen.at(10).step.percent == 40 && seen.at(10).percent == 20);

    // Finished while the page is open.
    CHECK(ps3.view().message == onPs3);
    CHECK(ps3.view().rows.at(0).text == "Download again" && ps3.view().rows.at(0).detail == "1000 B");
    CHECK(ps3.view().rows.at(0).percent == -1);
    CHECK(ps3.view().cursor == 3);
    CHECK(ps3.view().cells.at(0).onThisPs3);
}

TEST(downloading_a_game_again_asks_before_it_replaces) {
    Ps3 ps3;
    start_alpha(ps3).download();
    ps3.press({Key::Downloads, Key::Back, Key::Ok});  // opened again
    CHECK(ps3.view().message == onPs3 && ps3.view().rows.at(0).text == "Download again");
    CHECK(label(ps3.view(), Key::Ok) == "Download");
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Nothing to download" && row(ps3.view(), "Replace").tick == rb::Tick::Off);
    ps3.go_to("Go back").press(Key::Ok);
    CHECK(ps3.view().title == "Alpha" && ps3.download().downloads.fetches.size() == 1);  // nothing was replaced
    ps3.press(Key::Ok).go_to("Replace").press(Key::Ok).go_to("Download 1 game").press(Key::Ok);
    CHECK(ps3.view().title == "Downloads");
    ps3.press(Key::Downloads);
    CHECK(ps3.view().rows.at(0).detail == "Waiting, 1000 B" && ps3.view().message.empty());
    ps3.press(Key::Ok).remove().go_to("Remove it").press({Key::Ok, Key::Downloads});
    CHECK(ps3.view().message == onPs3);  // the old one is still there
}

TEST(a_removed_download_can_be_started_from_the_page_again) {
    Ps3 ps3;
    start_alpha(ps3).remove().go_to("Remove it").press({Key::Ok, Key::Downloads});
    CHECK(ps3.view().message.empty());
    CHECK(ps3.view().rows.at(0).text == "Download" && ps3.view().rows.at(0).detail == "1000 B");
    CHECK(label(ps3.view(), Key::Ok) == "Download");
}

TEST(a_game_deleted_outside_the_app_can_be_downloaded_again) {
    for (const bool restart : {false, true}) {
        Ps3 ps3;
        start_alpha(ps3).download();
        ps3.files.files.erase(alphaFile);
        if (restart) ps3.start();
        else ps3.press({Key::Downloads, Key::Back, Key::Back});
        CHECK(ps3.view().title == "Your consoles");
        ps3.open_platform("Super Nintendo");
        ps3.pass(2);
        CHECK(!ps3.view().cells.at(0).onThisPs3);
        ps3.press(Key::Ok);
        CHECK(ps3.view().rows.at(0).text == "Download" && ps3.view().message.empty());
    }
}

TEST(a_download_that_needs_attention_shows_on_the_page) {
    Ps3 ps3;
    ps3.downloads.refuses[rb::file_address(origin, 11, 111, "alpha.sfc")] = FetchEnd::Missing;
    start_alpha(ps3).download();
    ps3.press(Key::Downloads);
    CHECK(ps3.view().rows.at(0).detail == "No longer on the server, 1000 B");
    CHECK(ps3.view().rows.at(0).note == "Try again, or remove it from the list.");
    CHECK(label(ps3.view(), Key::Ok) == "Open Downloads");
}

TEST(packages_of_a_queued_game_cannot_be_changed_on_its_page) {
    Ps3 ps3;
    ps3.site.platforms = R"([{"id":1,"slug":"ps3","name":"PlayStation 3","rom_count":1}])";
    ps3.site.games = {{3, "Pack", "ps3", {{31, "base.pkg", 3000}, {32, "extra.pkg", 2000, "2026", "dlc"}}}};
    ps3.serve();
    ps3.start().open_platform("PlayStation 3").press(Key::Ok).go_to("extra.pkg").press(Key::Select);
    ps3.go_to("Download").press({Key::Ok, Key::Ok, Key::Downloads});
    CHECK(row(ps3.view(), "base.pkg").tick == rb::Tick::None && row(ps3.view(), "extra.pkg").tick == rb::Tick::None);
    CHECK(row(ps3.view(), "base.pkg").detail == "2.9 KB");
    CHECK(row(ps3.view(), "extra.pkg").detail == "Not in this download");
    ps3.go_to("extra.pkg").press(Key::Select);
    CHECK(label(ps3.view(), Key::Select).empty());

    ps3.download();  // and on a finished game the boxes are back
    CHECK(ps3.view().message == "This game is on this PS3. Install it from Package Manager on the home screen.");
    CHECK(row(ps3.view(), "extra.pkg").tick == rb::Tick::Off);
    ps3.press(Key::Select);
    CHECK(row(ps3.view(), "extra.pkg").tick == rb::Tick::On && ps3.view().rows.at(0).detail == "4.9 KB");
}

// ---- Licences

namespace {
const std::string packageFile = "/dev_hdd0/packages/base.pkg";
const std::string installIt = "This game is on this PS3. Install it from Package Manager on the home screen.";

// Pack, a PS3 game with a package and its licence, opened on its page.
Ps3& open_pack(Ps3& ps3) {
    ps3.site.games = {{31, "Pack", "ps3", {{311, "base.pkg", 3000}, {312, licencePath.substr(licencePath.rfind('/') + 1), 16}}}};
    ps3.serve();
    return ps3.start().open_platform("PlayStation 3").press(Key::Ok);
}
void put(Ps3& ps3, const std::string& path, const std::string& content) {
    ps3.files.files[path] = {content, content.size(), true};
}
}  // namespace

TEST(a_licence_is_downloaded_with_its_package) {
    Ps3 ps3;
    open_pack(ps3);
    CHECK(ps3.view().rows.size() == 5 && ps3.view().rows.at(0).text == "Download");
    CHECK(row(ps3.view(), "base.pkg").tick == rb::Tick::On && row(ps3.view(), ".rap").tick == rb::Tick::On);
    CHECK(row(ps3.view(), ".rap").detail == "16 B");
    ps3.press({Key::Ok, Key::Ok}).download();
    CHECK(ps3.files.files.contains(licencePath) && ps3.files.files.contains(packageFile));
    CHECK(ps3.view().rows.size() == 1 && ps3.view().rows.at(0).text == "Pack");
    ps3.press(Key::Downloads);
    CHECK(ps3.view().message == installIt && ps3.view().rows.at(0).text == "Download again");
    CHECK(ps3.start().open_platform("PlayStation 3").press(Key::Ok).view().rows.at(0).text == "Download again");
}

TEST(only_the_licence_of_a_game_that_is_here) {
    Ps3 ps3;
    open_pack(ps3).go_to(".rap").press(Key::Select).go_to("Download").press({Key::Ok, Key::Ok}).download();
    CHECK(!ps3.files.files.contains(licencePath));
    ps3.start().open_platform("PlayStation 3").press(Key::Ok);  // everything is ticked again
    CHECK(ps3.view().message == installIt && ps3.view().cells.at(0).onThisPs3);
    CHECK(ps3.view().rows.at(0).text == "Download the licence" && ps3.view().rows.at(0).detail == "16 B");
    CHECK(ps3.view().rows.at(1).text == "Download again" && label(ps3.view(), Key::Ok) == "Download");

    ps3.files.files.erase(data + "/reminded.txt");
    const std::string package = ps3.files.files.at(packageFile).data;
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Downloads" && ps3.view().rows.size() == 2);  // nothing was asked
    CHECK(ps3.view().rows.at(0).text == "Pack (licence)" && ps3.view().rows.at(0).detail == "Waiting, 16 B");
    ps3.press(Key::Downloads);
    CHECK(ps3.view().rows.at(0).text == "In your downloads" && row(ps3.view(), "base.pkg").detail == "Not in this download");
    ps3.download();
    CHECK(ps3.view().rows.at(0).text == "Download again" && ps3.view().message == installIt);
    CHECK(ps3.files.files.contains(licencePath) && ps3.files.files.at(packageFile).data == package);
    CHECK(ps3.downloads.fetches.size() == 2);
    ps3.open_downloads();
    CHECK(ps3.view().rows.at(1).text == "Pack" && ps3.view().detail == "2 ready");
    CHECK(ps3.view().rows.at(0).detail == "Licence ready, 16 B");
    CHECK(ps3.view().rows.at(0).note == "Once its package is installed, start the game from the home screen.");

    // Deleted outside the app.
    ps3.files.files.erase(licencePath);
    ps3.press({Key::Downloads, Key::Back, Key::Back}).open_platform("PlayStation 3").press(Key::Ok);
    CHECK(ps3.view().rows.at(0).text == "Download the licence");
}

TEST(only_the_licence_of_an_installed_game) {
    Ps3 ps3;
    open_pack(ps3).go_to("base.pkg").press(Key::Select);
    CHECK(row(ps3.view(), "base.pkg").tick == rb::Tick::Off);
    CHECK(ps3.view().rows.size() == 5 && ps3.view().rows.at(0).text == "Download the licence");
    ps3.go_to(".rap").press(Key::Select);
    CHECK(row(ps3.view(), ".rap").tick == rb::Tick::On && ps3.view().message == "At least one file has to stay.");
    ps3.go_to("Download the licence").press(Key::Ok).download();
    CHECK(ps3.view().title == "Downloads" && ps3.view().detail == "1 ready");
    CHECK(ps3.files.files.contains(licencePath) && !ps3.files.files.contains(packageFile));
    ps3.press(Key::Downloads);
    CHECK(ps3.view().message == "Its licence is already on this PS3." && !ps3.view().cells.at(0).onThisPs3);
    CHECK(ps3.view().rows.size() == 4);
    ps3.go_to("base.pkg").press(Key::Select);
    CHECK(ps3.view().rows.at(0).text == "Download" && ps3.view().message.empty());
    CHECK(row(ps3.view(), "base.pkg").tick == rb::Tick::On);
}

TEST(one_of_two_packages_with_its_licence_left_out) {
    Ps3 ps3;
    const std::string first = "UP0001-ABCD12345_00-ABCDEFGHIJKLMNOP.rap", second = "UP0001-ABCD12345_00-0123456789ABCDEF.rap";
    ps3.site.games = {{31, "Pack", "ps3",
                       {{311, "base.pkg", 3000}, {312, "extra.pkg", 2000, "2026", "dlc"}, {313, first, 16}, {314, second, 16}}}};
    ps3.serve();
    ps3.start().open_platform("PlayStation 3").press(Key::Ok);
    for (const std::string& name : {std::string("base.pkg"), std::string("extra.pkg"), first, second})
        CHECK(row(ps3.view(), name).tick == rb::Tick::On);
    ps3.go_to("extra.pkg").press(Key::Select).go_to(second).press(Key::Select);
    CHECK(ps3.view().rows.at(0).detail == "2.9 KB");
    ps3.go_to("Download").press({Key::Ok, Key::Ok}).download();
    CHECK(ps3.view().detail == "1 ready" && ps3.downloads.fetches.size() == 2);
    const auto here = [&](const std::string& path) { return ps3.files.files.contains(path); };
    CHECK(here(packageFile) && here("/dev_hdd0/exdata/" + first));
    CHECK(!here("/dev_hdd0/packages/extra.pkg") && !here("/dev_hdd0/exdata/" + second));

    // The one left out isn't offered until it is ticked again, and then it comes alone.
    ps3.press(Key::Downloads);
    CHECK(ps3.view().rows.at(0).text == "Download again");
    ps3.go_to(second).press(Key::Select);
    CHECK(ps3.view().rows.at(0).text == "Download the licence" && ps3.view().rows.at(0).detail == "16 B");
    ps3.go_to("Download the licence").press(Key::Ok).download();
    CHECK(here("/dev_hdd0/exdata/" + second) && !here("/dev_hdd0/packages/extra.pkg") && ps3.downloads.fetches.size() == 3);
}

namespace {
// What the version before licences wrote after downloading a game of one package and one of two, without its last line.
const std::string oldQueue =
    "RomMBridge queue\t1\n"
    "paused\t0\t13275098041680500354\n"
    "\n"
    "item\t31\tPack\tps3\t/covers/31.png\tInstall it from Package Manager on the home screen.\t"
    "https://romm.example.com:443\t\t31\tready\tplaced\t0\t1\t0\t0\t1\t15205766915562972713\n"
    "file\tbase.pkg\troms/x\tgame\t2026-01-02\t\t\t/dev_hdd0/packages\tbase.pkg\t\t\t311\t3000\t3000\tpackage\t1\t0\n"
    "\n"
    "item\t32\tTwin\tps3\t/covers/32.png\tInstall it from Package Manager on the home screen.\t"
    "https://romm.example.com:443\t\t32\tready\tplaced\t0\t1\t0\t0\t2\t4004032907793862139\n"
    "file\tone.pkg\troms/x\tgame\t2026-01-02\t\t\t/dev_hdd0/packages\tone.pkg\t\t\t321\t2000\t2000\tpackage\t1\t0\n"
    "file\ttwo.pkg\troms/x\tdlc\t2026\t\t\t/dev_hdd0/packages\ttwo.pkg\t\t\t322\t1000\t1000\tpackage\t1\t0\n";
const std::string twinLicence = "UP0001-ABCD12345_00-0123456789ABCDEF.rap", thirdLicence = "UP0001-ABCD12345_00-ZZZZZZZZZZZZZZZZ.rap";
}  // namespace

TEST(licences_of_games_from_an_older_version) {
    Ps3 ps3;
    put(ps3, queueFile, oldQueue + "end\n");
    for (const char* name : {"base", "one", "two"}) put(ps3, "/dev_hdd0/packages/" + std::string(name) + ".pkg", name);
    ps3.site.games = {{31, "Pack", "ps3", {{311, "base.pkg", 3000}, {312, licencePath.substr(licencePath.rfind('/') + 1), 16}}},
                      {32, "Twin", "ps3", {{321, "one.pkg", 2000}, {322, "two.pkg", 1000, "2026", "dlc"},
                                           {323, twinLicence, 16}, {324, thirdLicence, 16}}}};
    ps3.serve();
    ps3.start().open_platform("PlayStation 3").press(Key::Ok);
    CHECK(ps3.view().title == "Pack" && ps3.view().rows.at(0).text == "Download the licence");
    ps3.press(Key::Ok).download().press({Key::Downloads, Key::Back, Key::Right, Key::Ok});
    CHECK(ps3.view().title == "Twin" && ps3.view().rows.at(0).text == "Download the licence");
    CHECK(ps3.view().rows.at(0).detail == "32 B");
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().detail == "4 ready" && ps3.downloads.fetches.size() == 3);
    for (const std::string& path : {licencePath, "/dev_hdd0/exdata/" + twinLicence, "/dev_hdd0/exdata/" + thirdLicence})
        CHECK(ps3.files.files.contains(path));
    for (const char* name : {"base", "one", "two"})
        CHECK(ps3.files.files.at("/dev_hdd0/packages/" + std::string(name) + ".pkg").data == name);
    CHECK(ps3.files.files.at(queueFile).data.starts_with(oldQueue));  // both are as they were
}

TEST(trying_again_never_adds_a_package_that_was_left_out) {
    // The licence goes from the server, or comes back with a new number.
    for (const bool back : {false, true}) {
        Ps3 ps3;
        const std::string name = licencePath.substr(licencePath.rfind('/') + 1);
        ps3.site.games = {{31, "Pack", "ps3", {{311, "base.pkg", 3000}, {312, "extra.pkg", 2000, "2026", "dlc"}, {313, name, 16}}}};
        ps3.serve();
        ps3.downloads.refuses[rb::file_address(origin, 31, 313, name)] = FetchEnd::Missing;
        ps3.start().open_platform("PlayStation 3").press(Key::Ok).go_to("extra.pkg").press(Key::Select);
        ps3.go_to("Download").press({Key::Ok, Key::Ok}).download();
        CHECK(ps3.view().rows.at(0).detail == "Licence: No longer on the server, 2.9 KB");
        ps3.site.games.at(0).files.pop_back();
        if (back) ps3.site.games.at(0).files.push_back({399, name, 16});
        ps3.serve();
        ps3.press(Key::Ok).download();
        CHECK(ps3.view().detail == "1 ready" && ps3.files.files.contains(packageFile));
        CHECK(!ps3.files.files.contains("/dev_hdd0/packages/extra.pkg"));
        CHECK(ps3.files.files.contains(licencePath) == back);
    }
}

TEST(trying_again_tells_packages_of_one_name_apart) {
    Ps3 ps3;
    const std::string name = licencePath.substr(licencePath.rfind('/') + 1);
    ps3.site.games = {{31, "Pack", "ps3", {{311, "base.pkg", 3000, "2026", "game", "roms/x/31/a"},
                                           {312, "base.pkg", 2000, "2026", "game", "roms/x/31/b"},
                                           {313, name, 16}}}};
    ps3.serve();
    ps3.downloads.refuses[rb::file_address(origin, 31, 313, name)] = FetchEnd::Missing;
    ps3.start().open_platform("PlayStation 3").press(Key::Ok).go_to("base (2).pkg").press(Key::Select);
    ps3.go_to("Download").press({Key::Ok, Key::Ok}).download();
    CHECK(ps3.view().rows.at(0).detail == "Licence: No longer on the server, 2.9 KB");
    ps3.site.games.at(0).files.pop_back();
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().detail == "1 ready" && ps3.files.files.at(packageFile).data.size() == 3000);
    CHECK(!ps3.files.files.contains("/dev_hdd0/packages/base (2).pkg"));
}

TEST(a_licence_that_came_while_the_page_was_open) {
    Ps3 ps3;
    put(ps3, packageFile, "old");
    open_pack(ps3);
    CHECK(ps3.view().rows.at(0).text == "Download the licence");
    put(ps3, licencePath, foreignKey);
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Pack" && ps3.view().message == "Its licence is already on this PS3.");
    CHECK(ps3.view().rows.at(0).text == "Download again" && ps3.download().downloads.fetches.empty());
    CHECK(ps3.files.files.at(licencePath).data == foreignKey);
}

TEST(two_games_with_the_same_licence) {
    Ps3 ps3;
    put(ps3, packageFile, "old");
    put(ps3, "/dev_hdd0/packages/other.pkg", "old");
    const std::string name = licencePath.substr(licencePath.rfind('/') + 1);
    ps3.site.games = {{31, "Pack", "ps3", {{311, "base.pkg", 3000}, {312, name, 16}}},
                      {32, "Pack two", "ps3", {{321, "other.pkg", 3000}, {322, name, 16}}}};
    ps3.serve();
    ps3.start().open_platform("PlayStation 3").press({Key::Ok, Key::Ok}).download();
    ps3.press({Key::Downloads, Key::Back, Key::Right, Key::Ok});
    CHECK(ps3.view().title == "Pack two" && ps3.view().rows.at(0).text == "Download again");
}

TEST(removing_a_licence_names_it) {
    Ps3 ps3;
    put(ps3, packageFile, "old");
    open_pack(ps3).press(Key::Ok).remove();
    CHECK(ps3.view().title == "Remove Pack (licence)?");
}

TEST(the_cursor_stays_when_the_licence_row_goes) {
    Ps3 ps3;
    put(ps3, packageFile, "old");
    open_pack(ps3).go_to("base.pkg");
    const auto on = [&] { return ps3.view().rows.at(static_cast<size_t>(ps3.view().cursor)).text; };
    ps3.press(Key::Select);
    CHECK(on() == "base.pkg" && ps3.view().rows.size() == 5);
    ps3.press(Key::Select);
    CHECK(on() == "base.pkg" && ps3.view().rows.size() == 6);
}

TEST(the_page_never_looks_at_the_drive_itself) {
    Ps3 ps3;
    put(ps3, packageFile, "old");
    open_pack(ps3);
    const int calls = ps3.files.calls;
    ++ps3.clock;
    ps3.app->tick();
    for (const Key key : {Key::Down, Key::Down, Key::Select, Key::Select, Key::Left, Key::Ok}) ps3.app->key(key);
    (void)ps3.view();
    CHECK(ps3.files.calls == calls);
}

TEST(a_failed_licence_never_brings_its_package) {
    Ps3 ps3;
    put(ps3, packageFile, "old");
    open_pack(ps3);
    const std::string name = licencePath.substr(licencePath.rfind('/') + 1);
    ps3.downloads.refuses[rb::file_address(origin, 31, 312, name)] = FetchEnd::Missing;
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().rows.at(0).detail == "Licence: No longer on the server, 16 B");
    // Once more, then without it on the server, then with a new number there.
    const std::vector<GameFile> all = ps3.site.games.at(0).files;
    ps3.press(Key::Ok).download();
    ps3.site.games.at(0).files.pop_back();
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().detail == "1 needs attention" && ps3.view().title == "Downloads");
    ps3.site.games.at(0).files = {all[0], {399, name, 16}};
    ps3.serve();
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().rows.size() == 1 && ps3.view().rows.at(0).detail == "Licence ready, 16 B");
    CHECK(ps3.files.files.contains(licencePath) && ps3.files.files.at(packageFile).data == "old");
}

// ---- Starting downloads

TEST(the_first_batch_reminds_of_the_automatic_power_off) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press({Key::Select, Key::Downloads});
    CHECK(has(ps3.view().message, "automatic power-off"));
    CHECK(has(ps3.view().message, "open"));
    ps3.press(Key::Back);
    CHECK(ps3.view().cells.at(0).selected);  // nothing was lost
    ps3.press(Key::Downloads);
    CHECK(has(ps3.view().message, "automatic power-off"));
    ps3.go_to("Download 1 game").press(Key::Ok);
    CHECK(ps3.view().title == "Downloads");
    ps3.press(Key::Downloads);
    CHECK(!ps3.view().cells.at(0).selected);

    ps3.start().open_platform("Super Nintendo").press({Key::Right, Key::Select, Key::Downloads});  // also after a restart
    CHECK(!has(ps3.view().message, "power-off"));
    CHECK(has(row(ps3.view(), "Download").text, "1 game"));
}

TEST(one_game_without_questions_starts_at_once) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press({Key::Ok, Key::Ok});
    CHECK(has(ps3.view().message, "automatic power-off"));  // only the very first time
    ps3.press(Key::Ok).download();
    ps3.press({Key::Downloads, Key::Back, Key::Right, Key::Ok, Key::Ok});
    CHECK(ps3.view().title == "Downloads");
    CHECK(ps3.view().rows.size() == 2);
    ps3.download();
    CHECK(ps3.view().detail == "2 ready");
    ps3.press({Key::Downloads, Key::Back});
    CHECK(ps3.view().cells.at(1).onThisPs3);
}

TEST(the_summary_asks_once) {
    Ps3 ps3;
    ps3.files.space = 10 * GB;
    ps3.site.games = {{1, "Fits", "snes", {{10, "fits.sfc", 2 * GB}}},
                      {2, "Here", "snes", {{20, "here.sfc", GB}}},
                      {3, "Huge", "snes", {{30, "huge.sfc", 50 * GB}}},
                      {4, "Notes", "snes", {{40, "notes.txt", 5}}},
                      {5, "Twin A", "snes", {{50, "twin.sfc", 5}}},
                      {6, "Twin B", "snes", {{60, "twin.sfc", 5}}}};
    ps3.files.files["/dev_hdd0/ROMS/snes/here.sfc"] = {"old", 3, true};
    ps3.start().open_platform("Super Nintendo");
    ps3.select_games(6);
    ps3.press(Key::Downloads);
    const std::string text = all_text(ps3.view());
    const auto under = [](const std::string& all, const std::string& heading, const std::string& name) {
        const size_t at = all.find(heading);
        return at != all.npos && all.find(name, at) != all.npos;
    };
    CHECK(row(ps3.view(), "Download 2 games").text == "Download 2 games, 2 GB");
    CHECK(row(ps3.view(), "Replace").tick == rb::Tick::Off);
    CHECK(under(text, "Already on this PS3", "Here"));
    CHECK(under(text, "Not enough space", "Huge"));
    CHECK(under(text, "Can't be downloaded", "Notes|This file type can't be downloaded"));
    CHECK(under(text, "Same file name as another game", "Twin B"));
    ps3.press({Key::Next, Key::Next});  // further down
    CHECK(under(text + all_text(ps3.view()), "These fit", "Fits|2 GB"));

    ps3.go_to("Replace").press(Key::Ok);
    CHECK(row(ps3.view(), "Replace").tick == rb::Tick::On);
    CHECK(row(ps3.view(), "Download 3 games").text == "Download 3 games, 3 GB");
    CHECK(ps3.view().rows.at(static_cast<size_t>(ps3.view().cursor)).tick == rb::Tick::On);  // the cursor stayed on it
    CHECK(row(ps3.press({Key::Next, Key::Next}).view(), "Here").detail == "Replaces the one on this PS3");
    ps3.go_to("Replace").press(Key::Ok);
    ps3.go_to("Download 2 games").press(Key::Ok);
    CHECK(ps3.view().title == "Downloads");
    CHECK(ps3.view().rows.size() == 2);
    CHECK(ps3.view().rows.at(0).text == "Fits" && ps3.view().rows.at(1).text == "Twin A");

    ps3.press({Key::Downloads, Key::Up, Key::Select, Key::Downloads});
    CHECK(has(ps3.view().title, "Nothing to download"));
    CHECK(under(all_text(ps3.view()), "Already in your downloads", "Fits"));
    CHECK(ps3.press(Key::Ok).view().cells.size() == 6);  // Go back is the only choice
}

namespace {
void keys_only(Ps3& ps3, std::initializer_list<Key> keys) {
    for (const Key key : keys) keys_only(ps3, key);
}
// The first game of a console is selected, and Start has just been pressed: the PS3 hasn't looked at its drive yet.
void ask_for_a_summary(Ps3& ps3) {
    ps3.start().open_platform("Super Nintendo").press(Key::Select);
    keys_only(ps3, Key::Downloads);
    CHECK(ps3.view().waiting);
}
bool is_summary(const View& view) { return view.title == "Ready to download"; }
int badge(const View& view) { return view.menu.at(1).badge; }
}  // namespace

TEST(a_summary_never_comes_under_a_question) {
    Ps3 ps3;
    ask_for_a_summary(ps3);
    keys_only(ps3, {Key::Left, Key::Down, Key::Down, Key::Right, Key::Down, Key::Down, Key::Down, Key::Down, Key::Down, Key::Down, Key::Ok});
    CHECK(ps3.settle().view().title == "Disconnect from RomM?");
    CHECK(ps3.press(Key::Ok).view().title == "Settings");  // stay connected
    CHECK(is_summary(ps3.press({Key::Left, Key::Up, Key::Up, Key::Right}).view()));

    ask_for_a_summary(ps3);
    keys_only(ps3, {Key::Left, Key::Down, Key::Down, Key::Right, Key::Down, Key::Down, Key::Down, Key::Down, Key::Down, Key::Down, Key::Ok});
    ps3.settle().press({Key::Down, Key::Ok});
    CHECK(ps3.view().title == "Your RomM server" && ps3.view().message == "Disconnected");
    CHECK(ps3.press(Key::Ok).view().keyboard.has_value());
    ps3.press({Key::Back, Key::Downloads});
    CHECK(ps3.view().title == "Downloads" && ps3.view().rows.empty());
    ps3.site.polls = {"approved"};
    ps3.press(Key::Downloads).pair_with("romm.example.com").pass(5);
    CHECK(ps3.view().kind == Kind::Home);
    CHECK(ps3.open_platform("Super Nintendo").view().kind == Kind::Library);
}

TEST(a_summary_waits_until_the_menu_is_closed) {
    for (const Key close : {Key::Ok, Key::Right}) {
        Ps3 ps3;
        ask_for_a_summary(ps3);
        keys_only(ps3, Key::Left);
        ps3.settle();
        CHECK(ps3.view().inMenu && ps3.view().kind == Kind::Library && !ps3.view().waiting);
        ps3.press(close);
        CHECK(is_summary(ps3.view()) && badge(ps3.view()) == 0);
        ps3.press(Key::Back);
        CHECK(ps3.view().kind == Kind::Library && ps3.view().cells.at(0).selected);
        CHECK(ps3.press({Key::Left, Key::Right}).view().kind == Kind::Library);  // it comes once
        CHECK(ps3.press({Key::Downloads, Key::Ok}).view().title == "Downloads" && badge(ps3.view()) == 1);
    }
}

TEST(a_summary_waits_while_another_page_is_open) {
    Ps3 ps3;
    ask_for_a_summary(ps3);
    keys_only(ps3, {Key::Left, Key::Down, Key::Down, Key::Right});
    CHECK(ps3.settle().view().title == "Settings" && !ps3.view().inMenu);
    CHECK(ps3.press({Key::Downloads}).view().title == "Downloads" && ps3.view().rows.empty());
    CHECK(ps3.press(Key::Downloads).view().title == "Settings");
    CHECK(is_summary(ps3.press({Key::Left, Key::Up, Key::Up, Key::Right}).view()));
    CHECK(ps3.press(Key::Ok).view().title == "Downloads" && ps3.view().rows.size() == 1);
}

TEST(a_summary_is_dropped_when_another_library_or_game_opens) {
    {
        Ps3 ps3;
        ask_for_a_summary(ps3);
        keys_only(ps3, Key::Search);
        CHECK(ps3.settle().view().keyboard.has_value());
        ps3.type("Beta");
        CHECK(ps3.view().title == "Super Nintendo, search: Beta" && ps3.view().cells.size() == 1);
        CHECK(ps3.press(Key::Back).view().kind == Kind::Library);
        CHECK(ps3.press(Key::Ok).view().kind == Kind::Game);
    }
    {
        Ps3 ps3;
        ask_for_a_summary(ps3);
        keys_only(ps3, Key::Search);
        ps3.settle().app->cancel_text();
        CHECK(is_summary(ps3.view()));  // the same library
    }
    {
        Ps3 ps3;
        ask_for_a_summary(ps3);
        keys_only(ps3, Key::Back);
        CHECK(ps3.settle().open_platform("PlayStation 3").view().title == "PlayStation 3");
        CHECK(ps3.press(Key::Back).open_platform("Super Nintendo").view().kind == Kind::Library);
    }
}

TEST(a_game_starts_without_moving_the_player) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press({Key::Ok, Key::Ok, Key::Ok});  // the reminder comes only once
    ps3.remove().press({Key::Down, Key::Ok, Key::Downloads});
    const auto open_game = [&] {
        CHECK(ps3.view().kind == Kind::Game && badge(ps3.view()) == 0);
        keys_only(ps3, Key::Ok);
        CHECK(ps3.view().waiting);
    };
    const auto remove = [&] { ps3.press(Key::Downloads).remove().press({Key::Down, Key::Ok, Key::Downloads}); };
    open_game();
    keys_only(ps3, {Key::Left, Key::Down, Key::Down, Key::Right});
    ps3.settle();
    CHECK(ps3.view().title == "Settings" && !ps3.view().inMenu && badge(ps3.view()) == 1);
    remove();
    ps3.press({Key::Left, Key::Up, Key::Up, Key::Right});
    open_game();
    keys_only(ps3, Key::Left);
    ps3.settle();
    CHECK(ps3.view().inMenu && ps3.view().kind == Kind::Game && badge(ps3.view()) == 1);
    CHECK(ps3.press(Key::Ok).view().rows.at(0).text == "In your downloads");
    remove();
    open_game();
    CHECK(ps3.settle().view().title == "Downloads" && badge(ps3.view()) == 1);
}

TEST(a_batch_starts_in_the_order_of_the_list) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press({Key::Right, Key::Select, Key::Left, Key::Select, Key::Downloads, Key::Ok});
    CHECK(ps3.view().rows.at(0).text == "Alpha" && ps3.view().rows.at(1).text == "Beta");
}

// ---- Downloads

namespace {
// Starts all games of the platform. The view is the Downloads page.
Ps3& start_all(Ps3& ps3) {
    ps3.start().open_platform("Super Nintendo");
    ps3.select_games(static_cast<int>(ps3.site.games.size()));
    ps3.press({Key::Downloads, Key::Ok});
    CHECK(ps3.view().title == "Downloads");
    return ps3;
}
}  // namespace

TEST(the_queue_never_waits_for_a_key) {
    Ps3 ps3;
    ps3.site.games = many_games(12);
    ps3.serve();
    ps3.downloads.refuses[rb::file_address(origin, 100, 1000, "Game 100.sfc")] = FetchEnd::Missing;
    ps3.downloads.refuses[rb::file_address(origin, 105, 1005, "Game 105.sfc")] = FetchEnd::Changed;
    ps3.downloads.next = {FetchEnd::Offline, FetchEnd::BadCertificate};
    std::set<std::string> messages;
    start_all(ps3);
    ps3.onWait = [&] {
        messages.insert(ps3.view().message);
        CHECK(ps3.view().title == "Downloads");
    };
    ps3.download();  // one call and no key
    CHECK(ps3.view().detail == "10 ready, 2 need attention");
    CHECK(messages.contains("Waiting for the network"));
    CHECK(row(ps3.view(), "Game 100").detail == "No longer on the server, 1000 B");
    CHECK(!row(ps3.view(), "Game 100").note.empty());
    CHECK(row(ps3.view(), "Game 101").detail ==
          "Ready, 1000 B. RomM has no checksum, so only the size was checked.");
    CHECK(has(row(ps3.view(), "Game 101").note, "Open it from your emulator"));
    CHECK(ps3.view().message.empty());
}

TEST(progress) {
    Ps3 ps3;
    ps3.site.games = {{11, "Alpha", "snes", {{111, "alpha.sfc", 1000}}}};
    ps3.serve();
    start_all(ps3);
    CHECK(ps3.view().detail == "1 to go");
    std::vector<Row> rows;
    ps3.downloads.beforeSink = [&](size_t) {
        ++ps3.clock;
        ps3.app->tick();
        rows.push_back(ps3.view().rows.at(0));
    };
    ps3.download();
    CHECK(rows.size() == 25);
    CHECK(rows.at(10).step.percent == 40 && rows.at(10).percent == 20);  // of the download, and with the check
    CHECK(rows.at(10).step.detail == "400 of 1000 B, 40 B/s" && rows.at(10).detail.empty());
    CHECK(ps3.view().rows.at(0).percent == -1);
}

namespace {
rb::Item pack(std::vector<std::pair<std::string, uint64_t>> files) {
    rb::Item item;
    for (const auto& [name, size] : files) {
        rb::RomFile file{};
        file.size = size;
        item.place.files.push_back({file, {"/dev_hdd0/packages", name, rb::Check::Package}});
        item.total += size;
    }
    return item;
}
using Lines = std::vector<rb::FileLine>;
}  // namespace

// ---- The expected time, and the two bars of the running game

namespace {
const std::string speedsFile = data + "/speeds.txt";
constexpr uint64_t MB = 1 << 20;
// 7.9 MB/s, 60 MB/s and 20 MB/s.
const std::string ps3Speeds = rb::speeds_text({79 * MB / 10, 60 * MB, 20 * MB});
Ps3& with_iron_tide(Ps3& ps3, uint64_t size = 74 * GB / 10) {
    ps3.files.files[data + "/reminded.txt"] = {"1", 1, true};
    ps3.site.games = {{51, "Iron Tide", "ps3", {{511, "Iron Tide.iso", size}}}};
    return ps3;
}
bool has_time(const View& view) { return std::ranges::contains(view.rows, "Time", &Row::text); }
}  // namespace

TEST(time_on_the_game_page) {
    Ps3 ps3;
    with_iron_tide(ps3).start().open_platform("PlayStation 3").press(Key::Ok);
    CHECK(ps3.view().title == "Iron Tide" && !has_time(ps3.view()));
    for (const std::string& unread : {std::string("what is this"), rb::speeds_text({79 * MB / 10, 0, 0})}) {
        ps3.files.files[speedsFile] = {unread, unread.size(), true};
        CHECK(!has_time(ps3.start().open_platform("PlayStation 3").press(Key::Ok).view()));
    }

    ps3.files.files[speedsFile] = {ps3Speeds, ps3Speeds.size(), true};
    ps3.start().open_platform("PlayStation 3").press(Key::Ok);
    const std::vector<Row> rows = ps3.view().rows;
    CHECK(rows.at(0).kind == RowKind::Button && rows.at(1).text == "Console" && rows.at(3).text == "Goes to");
    CHECK(rows.at(2) == Row{.text = "Time", .detail = "About 18 min: 16 to download, 2 to check", .kind = RowKind::Fact});
    // In the list its row has it.
    ps3.press({Key::Ok, Key::Downloads});
    CHECK(ps3.view().title == "Iron Tide" && !has_time(ps3.view()) && ps3.view().rows.at(0).detail == "Waiting, 7.4 GB, about 18 min");

    // Speeds that can't be right say nothing, neither here nor in the list.
    const std::string slow = rb::speeds_text({1, 1, 1});
    ps3.files.files[speedsFile] = {slow, slow.size(), true};
    ps3.start().open_platform("PlayStation 3").press(Key::Ok);
    CHECK(ps3.view().rows.at(0).text == "Download" && !has_time(ps3.view()));
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Downloads" && ps3.view().rows.at(0).detail == "Waiting, 7.4 GB");

    Ps3 small;
    small.files.files[speedsFile] = {ps3Speeds, ps3Speeds.size(), true};
    with_iron_tide(small, 100 * MB).start().open_platform("PlayStation 3").press(Key::Ok);
    CHECK(row(small.view(), "Time").detail == "Less than a minute");

    // Without the files that the player leaves out, and nothing for a game that can't be downloaded.
    small.site.games = {{31, "Pack", "ps3", {{311, "base.pkg", 3 * GB}, {312, "extra.pkg", 3 * GB, "2026", "dlc"}}},
                        {32, "Papers", "ps3", {{321, "guide.txt", GB}}}};
    small.start().open_platform("PlayStation 3").press(Key::Ok);
    CHECK(row(small.view(), "Time").detail == "About 15 min: 13 to download, 2 to check");
    small.go_to("extra.pkg").press(Key::Select);
    CHECK(row(small.view(), "Time").detail == "About 7 min: 6 to download, 1 to check");
    small.press({Key::Back, Key::Right, Key::Ok});
    CHECK(small.view().title == "Papers" && !has_time(small.view()));
}

TEST(waiting_game_has_its_time) {
    Ps3 ps3;
    ps3.files.files[speedsFile] = {ps3Speeds, ps3Speeds.size(), true};
    with_iron_tide(ps3).start().open_platform("PlayStation 3").press({Key::Ok, Key::Ok});
    CHECK(ps3.view().title == "Downloads" && ps3.view().rows.at(0).detail == "Waiting, 7.4 GB, about 18 min");
    ps3.press(Key::Ok);
    CHECK(ps3.view().rows.at(0).detail == "Paused, 7.4 GB");

    rb::WholeJob whole;
    rb::Item item = pack({{"a.iso", 74 * GB / 10}});
    const rb::Speeds speeds = rb::read_speeds(ps3Speeds);
    CHECK(rb::timed_row(item, whole, {}, 0, false).detail == "Waiting, 7.4 GB");
    item.fileDone = {item.done = 37 * GB / 10};
    CHECK(rb::timed_row(item, whole, speeds, 0, false).detail == "Waiting, 3.7 of 7.4 GB, about 10 min");
    item.reason = "The server is busy";
    CHECK(rb::timed_row(item, whole, speeds, 0, false).detail == "The server is busy, 3.7 of 7.4 GB");
}

TEST(step_has_its_name) {
    using rb::State;
    using Step = rb::JobStep;
    const rb::Speeds speeds = rb::read_speeds(ps3Speeds);
    rb::WholeJob whole;
    rb::Item item = pack({{"MAIN-PACKAGE.pkg", 7 * GB}, {"Extra.pkg", GB}});
    const auto now = [&](State state, int file, std::vector<uint64_t> have, uint64_t checked = 0, uint64_t speed = 0, bool stalled = false) {
        item.state = state;
        item.file = file;
        item.fileDone = std::move(have);
        item.done = std::accumulate(item.fileDone.begin(), item.fileDone.end(), uint64_t{0});
        item.checked = checked;
        const Row row = rb::timed_row(item, whole, speeds, speed, stalled);
        CHECK(row.steady && row.before.empty() && row.note.empty() && row.percent >= 0);
        return row;
    };
    const uint64_t part = 29 * GB / 10;
    Row row = now(State::Downloading, 0, {part, 0}, 0, 79 * MB / 10);
    CHECK(row.detail == "about 13 min left" && row.percent == 32);
    CHECK(row.step == Step{"Downloading, file 1 of 2", "2.9 of 7 GB, 7.9 MB/s", 41, "MAIN-PACKAGE.pkg", "Then: 1 more file, check"});
    row = now(State::Downloading, 0, {part, 0}, 0, 0, true);
    CHECK(row.detail.empty() && row.step.detail == "2.9 of 7 GB, Waiting for the server");
    row = now(State::Checking, 0, {7 * GB, 0}, 35 * GB / 10, 60 * MB);
    CHECK(row.step == Step{"Checking", "3.5 of 7 GB, 60 MB/s", 50, "MAIN-PACKAGE.pkg", "Then: 1 more file, check"});
    row = now(State::Downloading, 1, {7 * GB, GB / 2});
    CHECK(row.step == Step{"Downloading, file 2 of 2", "0.5 of 1 GB", 50, "Extra.pkg", "Then: check"});
    row = now(State::Checking, 1, {7 * GB, GB}, GB / 4, 60 * MB);
    CHECK(row.step.then.empty() && row.detail == "less than a minute left");
    // Between two files.
    row = now(State::Downloading, -1, {7 * GB, GB});
    CHECK(row.step.text == "Downloading" && row.step.file.empty() && row.step.then.empty());

    item = pack({{"One.zip", GB}});
    item.place.files[0].second.gameFolder = "/dev_hdd0/ROMS/gb";
    CHECK(now(State::Downloading, 0, {GB / 2}).step == Step{"Downloading", "0.5 of 1 GB", 50, "One.zip", "Then: check, unpack"});
    CHECK(now(State::Checking, 0, {GB}).step == Step{"Checking", "0 of 1 GB", 0, "One.zip", "Then: unpack"});
    item.unpackWork = 4 * GB;
    CHECK(now(State::Unpacking, 0, {GB}, GB).step == Step{"Unpacking", "25%", 25, "One.zip", ""});
    // Nothing is guessed before the first download.
    CHECK(rb::timed_row(item, whole, {}, 0, false).detail.empty());
    item.place.files[0].first.size = item.total = 0;
    row = now(State::Downloading, 0, {0}, 0, MB);
    CHECK(row.detail.empty() && row.step.detail == "1 MB/s" && row.step.percent == 0);
}

TEST(two_bars_only_for_the_running_one) {
    Ps3 ps3;
    ps3.site.games = {{11, "Alpha", "snes", {{111, "a.sfc", 1000}, {112, "b.sfc", 500}}}, {12, "Beta", "snes", {{121, "c.sfc", 1000}, {122, "d.sfc", 500}}}};
    ps3.serve();
    start_all(ps3).press(Key::Downloads);
    if (ps3.view().cursor > 0) ps3.press(Key::Left);
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Alpha");
    ps3.press(Key::Downloads);  // over its page
    CHECK(std::ranges::all_of(ps3.view().rows, [](const Row& row) { return row.step == rb::JobStep{} && row.percent == -1; }));
    std::vector<int> whole;
    std::set<std::string> steps;
    ps3.downloads.beforeSink = [&](size_t) {
        ++ps3.clock;
        ps3.app->tick();
        const View view = ps3.view();
        CHECK(std::ranges::count_if(view.rows, [](const Row& row) { return !row.step.text.empty(); }) == 1);
        const Row running = *std::ranges::find_if(view.rows, [](const Row& row) { return !row.step.text.empty(); });
        CHECK(running.files.empty());  // the step names the file
        if (running.text != "Alpha") return;
        whole.push_back(running.percent);
        steps.insert(running.step.text + ", " + running.step.file);
        // The game's own page has the same.
        ps3.app->key(Key::Downloads);
        CHECK(ps3.view().title == "Alpha");
        const Row there = ps3.view().rows.at(0);
        CHECK(there.text == "In your downloads" && there.step == running.step && there.percent == running.percent);
        ps3.app->key(Key::Downloads);
    };
    ps3.download();
    CHECK(whole.size() == 38 && std::ranges::is_sorted(whole) && whole.front() < 5 && whole.back() > 80 && whole.back() < 100);
    CHECK((steps == std::set<std::string>{"Downloading, file 1 of 2, a.sfc", "Downloading, file 2 of 2, b.sfc"}));
    CHECK(std::ranges::all_of(ps3.view().rows, [](const Row& row) { return row.step == rb::JobStep{} && row.percent == -1; }));
}

TEST(the_bar_stays_when_the_connection_drops) {
    // Without speeds, and with some that weigh the check more than the download.
    for (const std::string& speeds : {std::string(), rb::speeds_text({100, 50, 0})}) {
        Ps3 ps3;
        if (!speeds.empty()) ps3.files.files[speedsFile] = {speeds, speeds.size(), true};
        ps3.site.games.resize(1);
        start_all(ps3);
        ps3.downloads.dropAfter = 800;
        std::vector<Row> seen;
        const auto look = [&] {
            ps3.app->tick();
            seen.push_back(ps3.view().rows.at(0));
        };
        ps3.downloads.beforeSink = [&](size_t) {
            ++ps3.clock;
            look();
        };
        ps3.onWait = look;
        ps3.download();
        CHECK(ps3.view().detail == "1 ready" && ps3.downloads.fetches.size() == 2);
        const auto waits = [](const Row& row) { return row.step.text.empty(); };
        const auto drop = std::ranges::find_if(seen, waits), again = std::find_if_not(drop, seen.end(), waits);
        CHECK(drop != seen.begin() && drop != seen.end() && again != seen.end());
        if (check::failed) return;
        const int before = std::prev(drop)->percent;
        std::printf("  before %d, during %d, after %d\n", before, drop->percent, again->percent);
        CHECK(before > 0 && drop->percent >= before && drop->percent <= before + 2);  // what came last is counted by now
        CHECK(again->percent >= drop->percent && again->percent <= drop->percent + 2);
        CHECK(std::ranges::is_sorted(seen, {}, &Row::percent));
        // Its text has the bytes, and no other percentage than the bar's.
        CHECK(drop->detail.starts_with("Waiting, 800 of 1000 B") && !has(drop->detail, "%"));
    }
}

TEST(speeds_are_remembered) {
    Ps3 ps3;
    ps3.site.games = {{11, "Alpha", "snes", {{111, "alpha.sfc", 1000000}}}, {12, "Beta", "snes", {{121, "beta.sfc", 5000}}}};
    ps3.serve();
    ps3.downloads.chunk = 40000;
    start_all(ps3);
    int writes = 0;
    const auto second = [&] {
        ++ps3.clock;
        ps3.app->tick();
        while (ps3.app->work(Worker::Jobs)) {}
    };
    ps3.downloads.beforeSink = [&](size_t) { second(); };
    ps3.files.before = [&](std::string_view call, const std::string& path) {
        writes += call == "write_atomic" && path == speedsFile;
        if (call == "read" && path.ends_with(".part")) second();
    };
    ps3.download();
    CHECK(ps3.view().detail == "2 ready" && writes == 2);  // Beta's steps were too short
    const rb::Speeds speeds = rb::read_speeds(ps3.files.files[speedsFile].data);
    CHECK(speeds.download == 40000 && speeds.check > 60000 && speeds.check < 70000 && speeds.unpack == 0);

    // At the next start, also when they can't be written any more.
    ps3.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "write_atomic" && path == speedsFile) ps3.files.failAt = ps3.files.calls + 1;
    };
    ps3.site.games = {{13, "Gamma", "snes", {{131, "gamma.sfc", 40000 * 600}}}};
    ps3.start().open_platform("Super Nintendo").press(Key::Ok);
    CHECK(row(ps3.view(), "Time").detail == "About 16 min: 10 to download, 6 to check");
    CHECK(rb::read_speeds(ps3.files.files[speedsFile].data) == speeds);
}

TEST(idle_writes_nothing) {
    Ps3 ps3;
    ps3.files.files[speedsFile] = {ps3Speeds, ps3Speeds.size(), true};
    start_all(ps3).press(Key::Select);  // all paused
    ps3.download().download();
    const int calls = ps3.files.calls;
    for (int second = 0; second < 100; ++second) ps3.download();
    CHECK(ps3.files.calls == calls && ps3.files.files[speedsFile].data == ps3Speeds);
}

TEST(files_of_the_chosen_download) {
    using rb::State;
    const uint64_t main = 78 * GB / 10, extra = 26 * GB / 10;
    rb::Item item = pack({{"Main.pkg", main}, {"Extra.pkg", extra}});
    CHECK((rb::file_lines(item) == Lines{{"Main.pkg", "7.8 GB, next"}, {"Extra.pkg", "2.6 GB, waiting"}}));
    // As the queue counts them.
    const auto have = [&](std::vector<uint64_t> bytes) {
        item.fileDone = std::move(bytes);
        item.done = std::accumulate(item.fileDone.begin(), item.fileDone.end(), uint64_t{0});
    };
    item.state = State::Downloading;
    item.file = 0;
    have({2 * GB, 0});
    CHECK((rb::file_lines(item) == Lines{{"Main.pkg", "2 of 7.8 GB"}, {"Extra.pkg", "2.6 GB, next"}}));
    item.state = State::Checking;
    have({main, 0});
    item.checked = main * 455 / 1000;
    CHECK((rb::file_lines(item) == Lines{{"Main.pkg", "7.8 GB, checking, 45%"}, {"Extra.pkg", "2.6 GB, next"}}));
    item.state = State::Downloading;
    item.file = 1;
    item.checked = 0;
    have({main, 11 * GB / 10});
    CHECK((rb::file_lines(item) == Lines{{"Main.pkg", "7.8 GB, downloaded"}, {"Extra.pkg", "1.1 of 2.6 GB"}}));
    item.file = -1;  // after a restart the sizes tell
    item.state = State::Paused;
    CHECK((rb::file_lines(item) == Lines{{"Main.pkg", "7.8 GB, downloaded"}, {"Extra.pkg", "1.1 of 2.6 GB"}}));
    // The first one was lost and starts again, with what there is of the second.
    have({0, 11 * GB / 10});
    CHECK((rb::file_lines(item) == Lines{{"Main.pkg", "7.8 GB, next"}, {"Extra.pkg", "1.1 of 2.6 GB"}}));
    item.state = State::Downloading;
    item.file = 0;
    have({GB, 11 * GB / 10});
    CHECK((rb::file_lines(item) == Lines{{"Main.pkg", "1 of 7.8 GB"}, {"Extra.pkg", "1.1 of 2.6 GB"}}));
    have({GB, extra});
    CHECK((rb::file_lines(item) == Lines{{"Main.pkg", "1 of 7.8 GB"}, {"Extra.pkg", "2.6 GB, downloaded"}}));
    item.file = -1;
    have({main, extra});
    CHECK(rb::file_lines(item).at(1).detail == "2.6 GB, downloaded");
    for (const State state : {State::Ready, State::NeedsAttention}) {
        item.state = state;
        CHECK(rb::file_lines(item).empty());
    }
    CHECK(rb::file_lines(pack({{"One.pkg", GB}})).empty());

    // Of many, those around the running one.
    std::vector<std::pair<std::string, uint64_t>> tracks;
    for (int i = 1; i <= 20; ++i) tracks.push_back({"Track " + std::to_string(i), GB});
    item = pack(tracks);
    item.state = State::Downloading;
    item.file = 9;
    item.fileDone.assign(20, 0);
    std::fill_n(item.fileDone.begin(), 9, GB);
    CHECK((rb::file_lines(item) == Lines{{"Track 9", "1 GB, downloaded"}, {"Track 10", "0 of 1 GB"}, {"Track 11", "1 GB, next"}, {"and 17 more", ""}}));
    item.file = 0;
    item.fileDone.assign(20, 0);
    CHECK(rb::file_lines(item).at(0).name == "Track 1" && rb::file_lines(item).at(2).detail == "1 GB, waiting");
    item.file = 19;
    CHECK(rb::file_lines(item).at(2).name == "Track 20" && rb::file_lines(item).at(3).name == "and 17 more");
    item = pack({tracks.begin(), tracks.begin() + 4});
    CHECK(rb::file_lines(item).size() == 4 && rb::file_lines(item).at(3).name == "Track 4");

    // On the screen only the chosen one has them.
    Ps3 ps3;
    ps3.site.games = {{11, "Alpha", "snes", {{111, "a.sfc", 1000}, {112, "b.sfc", 500}}}, {12, "Beta", "snes", {{121, "c.sfc", 1000}, {122, "d.sfc", 500}}}};
    ps3.serve();
    start_all(ps3);
    CHECK(ps3.view().rows.at(0).files.size() == 2 && ps3.view().rows.at(1).files.empty());
    ps3.press(Key::Down);
    CHECK(ps3.view().rows.at(0).files.empty() && ps3.view().rows.at(1).files.at(0).name == "c.sfc");
    ps3.press(Key::Up);
    // The running one has its step instead. Paused, it has them again.
    ps3.downloads.beforeSink = [&](size_t sent) {
        if (ps3.downloads.fetches.size() > 1) return;
        ++ps3.clock;
        ps3.app->tick();
        CHECK(ps3.view().rows.at(0).files.empty() && !ps3.view().rows.at(0).step.file.empty());
        if (sent == 400) ps3.app->key(Key::Ok);
    };
    ps3.download();
    CHECK(has(ps3.view().rows.at(0).files.at(0).detail, " of 1000 B") && ps3.view().rows.at(0).files.at(1).detail == "500 B, next");
    ps3.downloads.beforeSink = nullptr;
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().rows.at(0).files.empty());
}

TEST(checking_shows_progress) {
    using rb::State;
    rb::Item item = pack({{"Main.pkg", 78 * GB / 10}, {"Extra.pkg", 2 * GB}});
    item.state = State::Checking;
    item.file = 1;
    item.done = item.total;
    CHECK(rb::item_row(item, 0).detail == "Checking, 0%" && rb::item_row(item, 0).percent == 0);
    item.checked = GB * 91 / 100;
    CHECK(rb::item_row(item, 8 << 20).detail == "Checking, 45%, 2 min left" && rb::item_row(item, 0).percent == 45);
    item.file = 0;
    CHECK(rb::item_row(item, 0).before == "Main.pkg");
    CHECK(rb::item_row(item, 0).detail == "Checking, 11%");
    item.file = 1;
    CHECK(rb::item_row(item, 0).before.empty());  // the last one
    for (const State state : {State::Waiting, State::Downloading, State::Checking, State::Unpacking, State::Paused, State::Ready, State::NeedsAttention}) {
        item.state = state;
        CHECK(rb::item_row(item, 0).steady == (state == State::Downloading || state == State::Checking || state == State::Unpacking));
    }

    Ps3 ps3;
    ps3.site.games = {{11, "Alpha", "snes", {{111, "alpha.sfc", 1000000}}}};
    ps3.serve();
    ps3.downloads.chunk = 100000;
    start_all(ps3);
    std::vector<Row> rows;
    ps3.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "read" || !path.ends_with(".part")) return;
        ++ps3.clock;
        ps3.app->tick();
        rows.push_back(ps3.view().rows.at(0));
    };
    ps3.download();
    CHECK(rows.size() == 16);
    CHECK(std::ranges::all_of(rows, [](const Row& row) { return row.step.text == "Checking"; }));
    CHECK(rows.at(0).step.percent == 0 && rows.at(1).step.percent == 6 && rows.at(2).step.percent == 13);
    CHECK(rows.at(2).step.detail == "128 of 977 KB");  // the speed comes later
    CHECK(rows.at(5).step.detail == "320 of 977 KB, 64 KB/s" && rows.at(5).step.percent == 32);
}

TEST(waiting_for_the_server) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3);
    const auto later = [&](int seconds) {
        for (int i = 0; i < seconds; ++i) {
            ++ps3.clock;
            ps3.downloads.idle();
            ps3.app->tick();
        }
        return ps3.view().rows.at(0).step.detail;
    };
    int stage = 0;
    ps3.downloads.onChunk = [&](size_t sent) {
        if (sent == 0) {
            CHECK(!has(later(9), "Waiting"));
            CHECK(later(1) == "0 of 1000 B, Waiting for the server");
            ++stage;
        } else if (sent == 400) {
            CHECK(has(later(1), "/s"));
            CHECK(has(later(8), "/s"));
            CHECK(later(1) == "400 of 1000 B, Waiting for the server");
            CHECK(ps3.view().message.empty());
            ++stage;
        } else if (sent == 440) {
            CHECK(!has(later(1), "Waiting"));
            later(20);
            ps3.app->key(Key::Ok);
            CHECK(ps3.view().rows.at(0).detail == "Paused, 440 of 1000 B, 44%");
            ++stage;
        }
    };
    ps3.download();
    CHECK(stage == 3);

    // The drive is slow, not the server.
    bool slow = true;
    ps3.files.before = [&](std::string_view call, const std::string& path) {
        if (!slow || (call != "append" && call != "flush") || !path.ends_with(".part")) return;
        for (int i = 0; i < 30; ++i) {
            ++ps3.clock;
            ps3.app->tick();
            CHECK(!has(ps3.view().rows.at(0).step.detail, "Waiting"));
        }
        slow = false;
    };
    ps3.press(Key::Ok);
    ps3.downloads.onChunk = nullptr;
    ps3.downloads.beforeSink = [&](size_t sent) {
        if (sent == 80) ps3.app->key(Key::Ok);
    };
    ps3.download();
    CHECK(!slow && has(ps3.view().rows.at(0).detail, "Paused"));
    ps3.files.before = nullptr;
    ps3.downloads.beforeSink = nullptr;

    // A lost network has its own text, also after a long time.
    ps3.downloads.onChunk = nullptr;
    ps3.downloads.next = {4, FetchEnd::Offline};
    std::set<std::string> seen;
    ps3.onWait = [&] {
        seen.insert(ps3.view().rows.at(0).detail);
        CHECK(ps3.view().message == "Waiting for the network");
    };
    ps3.press(Key::Ok).download();
    CHECK(seen == std::set<std::string>{"Waiting, 520 of 1000 B"} && ps3.view().detail == "1 ready");
}

TEST(downloads_show_their_covers) {
    Ps3 ps3;
    ps3.site.games = many_games(30);
    ps3.site.replies["/covers/102.png"] = {404, ""};
    start_all(ps3).press(Key::Select).download();  // saved, but nothing starts
    ps3.start();  // now without the library
    ps3.site.asked.clear();
    ps3.press({Key::Downloads});
    const auto asked = [&] {
        std::vector<std::string> names;
        for (const rb::Request& request : ps3.site.asked)
            if (has(request.url, "/covers/")) names.push_back(request.url.substr(request.url.rfind('/') + 1));
        return names;
    };
    CHECK(asked().size() == rb::rowsShown && asked().at(0) == "100.png" && asked().at(1) == "101.png");
    CHECK(ps3.view().rows.at(0).cover == "/covers/100.png" && ps3.view().rows.at(0).coverReady && !ps3.view().rows.at(2).coverReady);
    for (int i = 0; i < 5; ++i) keys_only(ps3, Key::Next);
    ps3.settle();
    const View end = ps3.view();
    CHECK(end.first == 14 && on_row(end).text == "Game 125" && std::ranges::all_of(end.rows, &Row::coverReady));
    CHECK(asked().at(12) == "125.png" && asked().at(13) == "124.png" && asked().at(23) == "114.png");
    ps3.settle();
    CHECK(asked().size() == 24);  // each once, also the missing one

    // The library's stay while there is room.
    Ps3 other;
    other.site.games = many_games(20);
    start_all(other);
    const auto kept = [&] {
        int count = 0;
        for (int i = 0; i < 20; ++i) count += !other.app->cover("/covers/" + std::to_string(100 + i) + ".png").empty();
        return count;
    };
    CHECK(kept() == 20);
    other.press({Key::Downloads, Key::Back});
    other.site.asked.clear();
    other.open_platform("Super Nintendo").press(Key::Downloads);
    CHECK(kept() == 20 && other.site.count("/covers/") == 20);
}

TEST(covers_of_downloads_come_before_a_long_library) {
    Ps3 ps3;
    ps3.site.games = many_games(300);
    ps3.serve();
    ps3.start().open_platform("Super Nintendo").select_games(12).press({Key::Downloads, Key::Ok, Key::Downloads});
    for (int i = 0; i < 20; ++i) ps3.press(Key::Down);
    const auto kept = [&] {
        int count = 0;
        for (int i = 0; i < 300; ++i) count += !ps3.app->cover("/covers/" + std::to_string(100 + i) + ".png").empty();
        return count;
    };
    CHECK(kept() == 24);
    ps3.press(Key::Downloads);
    CHECK(kept() == 24 && std::ranges::all_of(ps3.view().rows, &Row::coverReady));
    ps3.press(Key::Downloads);
    CHECK(kept() == 24 && std::ranges::all_of(ps3.view().cells, &Cell::coverReady));
}

TEST(no_cover_from_another_server) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3);
    CHECK(ps3.view().rows.at(0).cover == "/covers/11.png");
    ps3.press(Key::Select).download();  // saved, but nothing starts
    rb::save_account(ps3.files, {"https://other.example.com:443", newToken, "device-7", std::string(32, 'a'), 40});
    ps3.start();
    ps3.site.asked.clear();
    ps3.press(Key::Downloads);
    CHECK(ps3.view().rows.size() == 1 && ps3.view().rows.at(0).cover.empty() && ps3.site.count("/covers/") == 0);

    // Nor without a sign-in.
    Ps3 other;
    other.site.games.resize(1);
    start_all(other).press({Key::Downloads}).ask_to_disconnect().press({Key::Down, Key::Ok});
    other.site.asked.clear();
    CHECK(other.press(Key::Downloads).view().rows.at(0).cover.empty() && other.site.count("/covers/") == 0);
}

TEST(every_download_shows_its_size) {
    rb::Item item;
    item.total = 29 * GB / 10;
    const auto text = [&](rb::State state, uint64_t done, const std::string& reason = "", uint64_t speed = 0) {
        item.state = state;
        item.done = done;
        item.reason = reason;
        return rb::item_row(item, speed).detail;
    };
    using rb::State;
    const uint64_t part = 11 * GB / 10;
    CHECK(text(State::Downloading, part, "", 8600000) == "1.1 of 2.9 GB, 37%, 8.2 MB/s, 3 min left");
    CHECK(text(State::Downloading, part) == "1.1 of 2.9 GB, 37%");
    CHECK(text(State::Downloading, 5 << 20) == "0 of 2.9 GB, 0%");  // one unit, the total's
    CHECK(text(State::Waiting, 0) == "Waiting, 2.9 GB");
    CHECK(text(State::Waiting, part) == "Waiting, 1.1 of 2.9 GB");
    CHECK(text(State::Waiting, part, "The server is busy") == "The server is busy, 1.1 of 2.9 GB");
    item.origin = "https://192.0.2.7:443";  // that advice is two sentences
    CHECK(has(text(State::Waiting, 0, rb::badCertificate), "IP addresses. 2.9 GB"));
    CHECK(text(State::Paused, 0) == "Paused, 2.9 GB");
    CHECK(text(State::Paused, part) == "Paused, 1.1 of 2.9 GB, 37%");
    CHECK(rb::item_row(item, 0).percent == -1);  // the bar is for what goes on
    CHECK(text(State::Checking, item.total) == "Checking, 2.9 GB");
    CHECK(text(State::Ready, item.total) == "Ready, 2.9 GB");
    item.sizeOnly = true;
    CHECK(text(State::Ready, item.total) == "Ready, 2.9 GB. RomM has no checksum, so only the size was checked.");
    CHECK(rb::queue_text({item}) == "1 ready");
    CHECK(text(State::NeedsAttention, 0, "Not enough space") == "Not enough space, 2.9 GB");
    CHECK(text(State::NeedsAttention, part, "Not enough space") == "Not enough space, 1.1 of 2.9 GB");

    // An unknown size is left out.
    item = {};
    CHECK(text(State::Waiting, 0) == "Waiting");
    CHECK(text(State::Paused, 0) == "Paused");
    CHECK(text(State::Checking, 0) == "Checking");
    CHECK(text(State::Ready, 0) == "Ready");
    item.sizeOnly = true;
    CHECK(text(State::Ready, 0) == "Ready. RomM has no checksum, so only the size was checked.");
    CHECK(text(State::Downloading, 0) == "0%");
    CHECK(text(State::NeedsAttention, 0, "Not enough space") == "Not enough space");
}

TEST(a_game_of_several_files_shows_their_total) {
    Ps3 ps3;
    ps3.site.games = {{11, "Alpha", "snes", {{111, "a.sfc", GB}, {112, "b.sfc", GB / 2}}}};
    ps3.serve();
    start_all(ps3);
    CHECK(ps3.view().rows.at(0).detail == "Waiting, 1.5 GB");
}

TEST(a_ps1_chd_game_says_why_it_cannot_be_downloaded) {
    const std::string why = "The PS3 can't play CHD files. This game needs to be .bin and .cue.";
    Ps3 ps3;
    ps3.site.platforms = R"([{"id":5,"slug":"psx","name":"PlayStation","rom_count":1}])";
    ps3.site.games = {{1, "Disc", "psx", {{10, "disc.chd", 1000}}}};
    ps3.serve();
    ps3.start().open_platform("PlayStation");
    CHECK(ps3.view().cells.at(0).size == "Can't be downloaded");
    ps3.press(Key::Ok);
    CHECK(ps3.view().message == why && row(ps3.view(), "disc.chd").detail == "1000 B");  // once is enough
    ps3.press({Key::Back, Key::Select, Key::Downloads});
    CHECK(row(ps3.view(), "Disc").detail == why);
}

TEST(back_never_stops_a_download) {
    Ps3 ps3;
    start_all(ps3);
    bool pressed = false;
    ps3.downloads.beforeSink = [&](size_t sent) {
        if (pressed || sent < 400) return;
        pressed = true;
        ps3.app->key(Key::Downloads);
        for (int i = 0; i < 6; ++i) ps3.app->key(Key::Back);
        CHECK(ps3.view().title == "Your consoles");
    };
    ps3.download();
    CHECK(pressed);
    CHECK(ps3.downloads.fetches.size() == 2);  // no download was interrupted
    ps3.press(Key::Downloads);
    CHECK(ps3.view().detail == "2 ready");
}

TEST(pause_and_resume_one) {
    Ps3 ps3;
    start_all(ps3);
    CHECK(label(ps3.view(), Key::Ok) == "Pause");
    ps3.press(Key::Ok);
    CHECK(has(row(ps3.view(), "Alpha").detail, "Paused"));
    CHECK(label(ps3.view(), Key::Ok) == "Resume");
    ps3.download();
    CHECK(ps3.view().detail == "1 ready, 1 paused");
    CHECK(has(row(ps3.view(), "Beta").detail, "checksum"));
    ps3.start().press(Key::Downloads);
    CHECK(has(row(ps3.view(), "Alpha").detail, "Paused"));  // after a restart
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().detail == "2 ready");
}

TEST(pause_and_resume_all) {
    Ps3 ps3;
    ps3.site.games = many_games(3);
    ps3.serve();
    start_all(ps3);
    CHECK(label(ps3.view(), Key::Select) == "Pause all");
    ps3.press(Key::Select);
    CHECK(ps3.view().detail == "3 paused");
    CHECK(label(ps3.view(), Key::Select) == "Resume all");
    ps3.download();
    CHECK(ps3.downloads.fetches.empty());

    ps3.press({Key::Down, Key::Ok}).download();  // only the second one
    CHECK(ps3.view().detail == "1 ready, 2 paused");
    CHECK(has(row(ps3.view(), "Game 101").detail, "checksum"));

    ps3.press(Key::Select).download();  // both were paused one by one now, and still all resume
    CHECK(ps3.view().detail == "3 ready");
    CHECK(label(ps3.view(), Key::Select).empty());
}

TEST(pause_all_ends_with_its_last_download) {
    for (const bool restart : {false, true}) {
        Ps3 ps3;
        start_all(ps3).press(Key::Select);
        for (int i = 0; i < 2; ++i) ps3.remove().go_to("Remove it").press(Key::Ok);
        CHECK(ps3.view().rows.empty());
        ps3.download();
        if (restart) ps3.start().open_platform("Super Nintendo");
        else ps3.press(Key::Downloads);
        ps3.press({Key::Select, Key::Downloads, Key::Ok});
        CHECK(ps3.view().detail == "1 to go" && ps3.view().message.empty());
        CHECK(ps3.download().view().detail == "1 ready");
    }
}

TEST(try_again_after_pause_all_lost_its_downloads) {
    Ps3 ps3;
    ps3.downloads.refuses[rb::file_address(origin, 11, 111, "alpha.sfc")] = FetchEnd::Missing;
    start_all(ps3).press({Key::Down, Key::Ok}).download();
    CHECK(ps3.view().detail == "1 needs attention, 1 paused");
    ps3.press({Key::Ok, Key::Select}).remove().go_to("Remove it").press(Key::Ok);
    CHECK(ps3.view().detail == "1 needs attention");
    ps3.downloads.refuses.clear();
    CHECK(ps3.press(Key::Ok).download().view().detail == "1 ready");
}

TEST(new_downloads_join_the_paused_ones) {
    Ps3 ps3;
    start_all(ps3).press(Key::Select);
    CHECK(ps3.view().message.empty());
    ps3.site.games.push_back({13, "Gamma", "snes", {{131, "gamma.sfc", 1000}}});
    ps3.serve();
    ps3.press({Key::Downloads, Key::Back}).open_platform("Super Nintendo");
    ps3.press({Key::Right, Key::Right, Key::Select, Key::Downloads, Key::Ok});
    CHECK(ps3.view().detail == "3 paused");
    CHECK(has(ps3.view().message, "new ones are paused too"));
    ps3.press(Key::Select);
    CHECK(ps3.view().message.empty());
    CHECK(ps3.download().view().detail == "3 ready");
}

TEST(remove_keeps_its_question) {
    Ps3 ps3;
    start_all(ps3).remove();
    CHECK(ps3.view().title == "Remove Alpha?" && ps3.view().message == "What was downloaded of it so far is deleted.");
    ps3.press(Key::Ok);  // Keep
    CHECK(ps3.view().rows.size() == 2);
    ps3.remove().go_to("Remove").press(Key::Ok);
    CHECK(ps3.view().rows.size() == 1);
    ps3.download();
    CHECK(ps3.view().detail == "1 ready");
    ps3.remove();  // a finished game only leaves the list
    CHECK(ps3.view().title == "Downloads" && ps3.view().rows.empty());
    ps3.download();
    CHECK(ps3.files.files.contains("/dev_hdd0/ROMS/snes/beta.sfc"));
    CHECK(has(ps3.view().message, "No downloads"));
}

namespace {
// The games on the page, without the start of their names, which is the same for all.
std::string order(const View& view) {
    std::string text;
    for (const Row& row : view.rows) text += row.text.substr(row.text.size() - 3) + " ";
    return text;
}
}  // namespace

TEST(finished_downloads_are_below_the_others) {
    Ps3 ps3;
    ps3.site.games = many_games(4);
    ps3.serve();
    ps3.downloads.refuses[rb::file_address(origin, 101, 1001, "Game 101.sfc")] = FetchEnd::Missing;
    start_all(ps3);
    CHECK(order(ps3.view()) == "100 101 102 103 " && on_row(ps3.view()).text == "Game 100");
    std::vector<std::string> seen;
    ps3.downloads.beforeSink = [&](size_t) {
        ++ps3.clock;
        ps3.app->tick();
        const View now = ps3.view();
        if (seen.empty() || seen.back() != order(now)) seen.push_back(order(now));
        CHECK(on_row(now).text == "Game 100" && label(now, Key::Ok) == (seen.size() == 1 ? "Pause" : ""));
        CHECK(has(now.detail, std::to_string(now.menu.at(1).badge) + " to go"));
    };
    ps3.download();
    ps3.downloads.beforeSink = nullptr;
    CHECK((seen == std::vector<std::string>{"100 101 102 103 ", "101 102 103 100 ", "101 103 102 100 "}));
    CHECK(order(ps3.view()) == "101 103 102 100 " && ps3.view().detail == "3 ready, 1 needs attention");
    CHECK(on_row(ps3.view()).text == "Game 100");
    ps3.start().press(Key::Downloads);
    CHECK(order(ps3.view()) == "101 103 102 100 ");

    // The keys are for the row that has the cursor.
    ps3.go_to("Game 102").remove();
    CHECK(order(ps3.view()) == "101 103 100 " && on_row(ps3.view()).text == "Game 100");
    ps3.downloads.refuses.clear();
    ps3.go_to("Game 101").press(Key::Ok).download();
    CHECK(order(ps3.view()) == "101 103 100 " && ps3.view().detail == "3 ready");
}

TEST(a_download_from_its_page_with_finished_ones_below) {
    Ps3 ps3;
    ps3.site.games = many_games(3);
    ps3.serve();
    start_all(ps3).press({Key::Down, Key::Ok}).download();
    CHECK(order(ps3.view()) == "101 102 100 ");
    ps3.press({Key::Downloads, Key::Back}).open_platform("Super Nintendo").press({Key::Right, Key::Ok, Key::Ok});
    CHECK(ps3.view().title == "Downloads" && on_row(ps3.view()).text == "Game 101" && label(ps3.view(), Key::Ok) == "Resume");
}

TEST(clear_finished) {
    Ps3 ps3;
    ps3.site.games = many_games(4);
    ps3.serve();
    start_all(ps3);
    const View none = ps3.view();
    CHECK(label(none, Key::ChangeView).empty());
    CHECK(ps3.press(Key::ChangeView).view() == none);

    ps3.press({Key::Down, Key::Ok, Key::Down, Key::Down, Key::Ok}).download();
    CHECK(order(ps3.view()) == "101 103 102 100 " && ps3.view().detail == "2 ready, 2 paused");
    CHECK(label(ps3.view(), Key::ChangeView) == "Clear finished");
    CHECK(ps3.press(Key::Left).view().inMenu && label(ps3.view(), Key::ChangeView).empty());
    CHECK(ps3.press(Key::ChangeView).view().rows.size() == 4);
    ps3.press(Key::Right).go_to("Game 100").press(Key::ChangeView);  // no question first
    CHECK(ps3.view().title == "Downloads" && order(ps3.view()) == "101 103 " && ps3.view().detail == "2 paused");
    CHECK(on_row(ps3.view()).text == "Game 103" && label(ps3.view(), Key::Ok) == "Resume" && label(ps3.view(), Key::ChangeView).empty());
    ps3.download();
    CHECK(order(ps3.start().press(Key::Downloads).view()) == "101 103 ");

    ps3.go_to("Game 101").press(Key::Select).download();
    CHECK(ps3.view().detail == "2 ready");
    ps3.press(Key::ChangeView).download();
    CHECK(ps3.view().rows.empty() && ps3.view().cursor == -1 && ps3.view().message == "No downloads yet." && ps3.view().detail.empty());
    CHECK(label(ps3.view(), Key::ChangeView).empty());
    for (const Game& game : ps3.site.games) CHECK(ps3.files.files.contains("/dev_hdd0/ROMS/snes/" + game.name + ".sfc"));
    CHECK(ps3.downloads.fetches.size() == 4);

    ps3.press(Key::Downloads).open_platform("Super Nintendo");
    CHECK(std::ranges::all_of(ps3.view().cells, &Cell::onThisPs3));
    CHECK(ps3.press(Key::ChangeView).view().asList);  // there the key does what it did
}

TEST(clear_finished_during_the_next_download) {
    Ps3 ps3;
    start_all(ps3);
    bool pressed = false;
    ps3.downloads.beforeSink = [&](size_t sent) {
        if (ps3.downloads.fetches.size() != 2 || sent < 400) return;
        ++ps3.clock;
        ps3.app->tick();
        if (!std::exchange(pressed, true)) ps3.app->key(Key::ChangeView);
        CHECK(ps3.view().rows.size() == 1 && ps3.view().detail == "1 to go" && on_row(ps3.view()).text == "Beta");
        CHECK(ps3.view().rows.at(0).step.percent >= 40);
    };
    ps3.download();
    CHECK(pressed && ps3.downloads.fetches.size() == 2 && ps3.view().detail == "1 ready");
    // The library was open all the time.
    ps3.press({Key::ChangeView, Key::Downloads});
    CHECK(ps3.view().kind == Kind::Library && ps3.view().cells.at(0).onThisPs3 && ps3.view().cells.at(1).onThisPs3);
}

// What the page doesn't show as finished yet stays: the library and the covers wait for that news.
TEST(clear_finished_before_the_page_knows_of_another) {
    Ps3 ps3;
    start_all(ps3);
    ps3.downloads.onFetch = [&] {
        ++ps3.clock;
        ps3.app->tick();
    };
    ps3.app->work(Worker::Downloads);  // both, and the page knows only of the first one
    CHECK(ps3.view().detail == "1 ready, 1 to go");
    ps3.app->key(Key::ChangeView);
    CHECK(ps3.view().rows.size() == 1 && ps3.view().rows.at(0).text == "Beta" && ps3.view().detail == "1 ready");
    ps3.press(Key::ChangeView).download().press(Key::Downloads);
    CHECK(ps3.view().cells.at(0).onThisPs3 && ps3.view().cells.at(1).onThisPs3);
}

TEST(retry_gets_fresh_details_when_the_game_changed) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3);
    ps3.site.games.at(0).files.at(0) = {111, "alpha.sfc", 1500, "2026-02-02"};
    ps3.serve();
    ps3.download();
    CHECK(row(ps3.view(), "Alpha").detail == "It changed on the server, 1000 B");
    CHECK(label(ps3.view(), Key::Ok) == "Try again");
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().detail == "1 ready");
    CHECK(ps3.files.files["/dev_hdd0/ROMS/snes/alpha.sfc"].data.size() == 1500);
}

TEST(retry_twice_is_the_same_as_once) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3);
    ps3.site.games.at(0).files.at(0) = {111, "alpha.sfc", 1500, "2026-02-02"};
    ps3.serve();
    ps3.download();
    ps3.app->key(Key::Ok);
    ps3.app->key(Key::Ok);  // before the server has answered
    CHECK(has(ps3.view().message, "Asking the server"));
    ps3.settle();
    CHECK(ps3.view().title == "Downloads" && ps3.view().detail == "1 to go" && ps3.view().message.empty());
}

TEST(a_failed_retry_does_not_leave_its_message) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    ps3.downloads.refuses[rb::file_address(origin, 11, 111, "alpha.sfc")] = FetchEnd::Missing;
    start_all(ps3).download();
    ps3.files.before = [](std::string_view name, const std::string&) {
        if (name == "free_bytes") throw std::bad_alloc();
    };
    CHECK(has(ps3.press(Key::Ok).view().message, "out of memory"));
}

TEST(retry_keeps_what_arrived_when_the_game_is_the_same) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3);
    ps3.downloads.dropAfter = 400;
    ps3.downloads.onFetch = [&] {
        if (ps3.downloads.fetches.size() == 2) ps3.downloads.next = {FetchEnd::Missing};
    };
    ps3.download();
    CHECK(row(ps3.view(), "Alpha").detail == "No longer on the server, 400 of 1000 B");
    ps3.downloads.dropAfter = 0;
    ps3.press(Key::Ok).download();
    CHECK(ps3.view().detail == "1 ready");
    CHECK(ps3.downloads.fetches.back().offset == 400);

    // Without the server it is only put back in the queue.
    Ps3 other;
    other.site.games.resize(1);
    other.downloads.refuses[rb::file_address(origin, 11, 111, "alpha.sfc")] = FetchEnd::Missing;
    start_all(other).download();
    other.site.nets["https://"] = rb::Net::Offline;
    CHECK(other.press(Key::Ok).view().detail == "1 to go");
}

TEST(retry_offers_to_replace_a_game_that_is_there) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3);
    ps3.files.files["/dev_hdd0/ROMS/snes/alpha.sfc"] = {"old", 3, true};
    ps3.download();
    CHECK(row(ps3.view(), "Alpha").detail == "Already on this PS3, 1000 B");
    ps3.press(Key::Ok).go_to("Replace").press(Key::Ok).go_to("Download 1 game").press(Key::Ok).download();
    CHECK(ps3.view().detail == "1 ready");
    CHECK(ps3.files.files["/dev_hdd0/ROMS/snes/alpha.sfc"].data.size() == 1000);
}

TEST(what_a_retry_asks_waits_for_its_page) {
    const auto retry = [](Ps3& ps3) {
        ps3.site.games.resize(1);
        start_all(ps3);
        ps3.files.files["/dev_hdd0/ROMS/snes/alpha.sfc"] = {"old", 3, true};
        ps3.download();
        keys_only(ps3, Key::Ok);
    };
    {
        Ps3 ps3;
        retry(ps3);
        keys_only(ps3, Key::Left);
        CHECK(ps3.settle().view().inMenu && ps3.view().title == "Downloads");
        CHECK(ps3.press({Key::Down}).view().title == "Settings");
        CHECK(has(all_text(ps3.press({Key::Up, Key::Ok}).view()), "Replace the games"));
    }
    {
        Ps3 ps3;  // disconnected before the server has answered
        retry(ps3);
        Held held(ps3);
        keys_only(ps3, {Key::Left, Key::Down, Key::Right, Key::Down, Key::Down, Key::Down, Key::Down, Key::Down, Key::Down, Key::Ok, Key::Down, Key::Ok});
        held.release();
        CHECK(ps3.settle().view().title == "Your RomM server");
        CHECK(ps3.press(Key::Downloads).view().title == "Downloads");
        CHECK(row(ps3.view(), "Alpha").detail == "Already on this PS3, 1000 B" && ps3.view().message != "Asking the server about Alpha");
    }
}

TEST(a_removed_download_is_not_offered_again) {
    const auto fail = [](Ps3& ps3, bool replace) {
        ps3.site.games.resize(1);
        start_all(ps3);
        if (replace) ps3.files.files["/dev_hdd0/ROMS/snes/alpha.sfc"] = {"old", 3, true};
        else ps3.site.games.at(0).files.at(0) = {111, "alpha.sfc", 1500, "2026-02-02"};
        ps3.serve();
        ps3.download();
        CHECK(ps3.view().detail == "1 needs attention");
        keys_only(ps3, Key::Ok);
    };
    for (const bool replace : {true, false}) {
        Ps3 ps3;  // removed before the server has answered
        fail(ps3, replace);
        Held held(ps3);
        keys_only(ps3, {Key::Search, Key::Down, Key::Down, Key::Ok, Key::Down, Key::Ok});
        held.release();
        CHECK(ps3.settle().view().title == "Downloads" && ps3.view().rows.empty());
        CHECK(ps3.press({Key::Downloads, Key::Downloads}).view().rows.empty());
    }
    {
        Ps3 ps3;  // removed while the answer waits under the question
        fail(ps3, true);
        keys_only(ps3, {Key::Search, Key::Down, Key::Down, Key::Ok, Key::Down});
        CHECK(ps3.settle().view().title == "Remove Alpha?");
        CHECK(ps3.press(Key::Ok).view().title == "Downloads" && ps3.view().rows.empty());
    }
    {
        Ps3 ps3;  // removed before the server was asked
        fail(ps3, true);
        keys_only(ps3, {Key::Search, Key::Down, Key::Down, Key::Ok, Key::Down, Key::Ok});
        CHECK(has(ps3.view().message, "Asking the server"));
        CHECK(ps3.settle().view().rows.empty() && ps3.view().message == "No downloads yet.");
    }
    {
        Ps3 ps3;  // kept: the question comes
        fail(ps3, true);
        keys_only(ps3, {Key::Search, Key::Down, Key::Down, Key::Ok});
        CHECK(has(all_text(ps3.settle().press(Key::Ok).view()), "Replace the games"));
    }
}

TEST(another_download_keeps_what_a_retry_asks) {
    Ps3 ps3;
    ps3.files.files[data + "/reminded.txt"] = {"1", 1, true};
    ps3.start().open_platform("Super Nintendo").press({Key::Ok, Key::Ok});
    ps3.files.files["/dev_hdd0/ROMS/snes/alpha.sfc"] = {"old", 3, true};
    ps3.download();
    CHECK(ps3.view().detail == "1 needs attention");
    keys_only(ps3, {Key::Ok, Key::Downloads});
    ps3.settle().press({Key::Back, Key::Right, Key::Ok});
    CHECK(ps3.view().title == "Beta");
    keys_only(ps3, {Key::Ok, Key::Left});  // its download begins while the menu is open
    CHECK(ps3.settle().view().menu.at(1).badge == 1);
    CHECK(has(all_text(ps3.press({Key::Down, Key::Right}).view()), "Replace the games"));
}

TEST(signed_out_while_in_the_menu) {
    Ps3 ps3;
    ps3.start().site.replies["/api/roms?"] = {401, ""};
    ps3.go_to_tile("Super Nintendo");
    keys_only(ps3, {Key::Ok, Key::Left});
    CHECK(ps3.view().inMenu && ps3.view().kind == Kind::Library);
    ps3.settle();
    CHECK(has(ps3.view().title, "Sign in") && ps3.view().menu.empty() && !ps3.view().inMenu);
    const View before = ps3.view();
    CHECK(ps3.press({Key::Ok, Key::Left}).view() == before);
    ps3.site.replies.clear();
    ps3.site.polls = {"approved"};
    CHECK(ps3.pass(5).view().kind == Kind::Home && !ps3.view().inMenu && ps3.view().menu.size() == 3);
}

TEST(signed_out_shows_pairing_and_keeps_the_queue) {
    for (const bool browsing : {true, false}) {
        Ps3 ps3;
        start_all(ps3);
        if (browsing) {
            ps3.site.replies["/api/roms?"] = {401, ""};
            ps3.press({Key::Downloads, Key::Back, Key::Ok});
        } else {
            ps3.downloads.next = {FetchEnd::Unauthorized};
            ps3.download();
        }
        CHECK(has(ps3.view().title, "Sign in"));
        CHECK(has(all_text(ps3.view()), "ABCD2345"));
        CHECK(has(ps3.view().bar, "Your downloads are kept"));
        ps3.press(Key::Downloads);
        CHECK(ps3.view().rows.size() == 2 && ps3.view().detail == "2 to go");
        ps3.press({Key::Back, Key::Back});
        CHECK(has(ps3.view().title, "RomM server"));  // it doesn't come back by itself
        ps3.download();
        CHECK(has(ps3.view().title, "RomM server"));

        ps3.site.replies.clear();
        ps3.site.polls = {"approved"};
        ps3.pair_with("romm.example.com").pass(5);
        CHECK(ps3.view().title == "Your consoles");
        ps3.pass(2);
        CHECK(ps3.view().title == "Your consoles");
        ps3.download().press(Key::Downloads);
        CHECK(ps3.view().detail == "2 ready");
        CHECK(browsing || ps3.downloads.fetches.back().bearer == newToken);
    }
}

TEST(a_failed_connection_does_not_replace_an_open_question) {
    Ps3 ps3;
    start_all(ps3).press({Key::Downloads, Key::Back}).ask_to_disconnect().go_to("Disconnect").press(Key::Ok);
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.press(Key::Ok);
    ps3.app->text("new.example.com");
    Held held(ps3);
    ps3.app->key(Key::Downloads);
    keys_only(ps3, {Key::Search, Key::Down, Key::Down, Key::Ok});
    CHECK(ps3.view().title == "Remove Alpha?");
    held.release();
    CHECK(ps3.view().title == "Remove Alpha?");
    ps3.press({Key::Down, Key::Ok});  // Remove it
    CHECK(ps3.site.count("http://") == 0);
    CHECK(ps3.view().title == "Use HTTP?");  // only now, with the cursor on the safe answer
    CHECK(ps3.view().cursor == 0);
    ps3.press(Key::Ok);
    CHECK(ps3.site.count("http://") == 0);
    CHECK(ps3.view().title == "Downloads");
    CHECK(ps3.view().rows.size() == 1 && ps3.view().rows.at(0).text == "Beta");
}

TEST(a_refused_sign_in_does_not_replace_an_open_question) {
    {
        Ps3 ps3;
        start_all(ps3).press({Key::Downloads, Key::Back});
        ps3.site.replies["/api/roms?"] = {401, ""};
        ps3.app->key(Key::Ok);
        Held held(ps3);
        ps3.app->key(Key::Downloads);
        keys_only(ps3, {Key::Search, Key::Down, Key::Down, Key::Ok});
        held.release();
        CHECK(ps3.view().title == "Remove Alpha?");
        ps3.press({Key::Down, Key::Ok});
        CHECK(has(ps3.view().title, "Sign in"));
        CHECK(ps3.press(Key::Downloads).view().rows.size() == 1);
    }
    {
        Ps3 ps3;  // the same when a download was refused
        ps3.downloads.next = {FetchEnd::Unauthorized};
        start_all(ps3).remove().download();
        CHECK(ps3.view().title == "Remove Alpha?");
        CHECK(has(ps3.press(Key::Back).pass(1).view().title, "Sign in"));
    }
}

TEST(long_lists_come_in_parts) {
    Ps3 ps3;
    ps3.site.games = many_games(20);
    start_all(ps3);
    const auto on = [&] { return ps3.view().rows.at(static_cast<size_t>(ps3.view().cursor)).text; };
    CHECK(ps3.view().rows.size() == rb::rowsShown && ps3.view().first == 0 && ps3.view().total == 20);
    for (int i = 0; i < 11; ++i) ps3.press(Key::Down);
    CHECK(ps3.view().first == 0 && on() == "Game 111");
    ps3.press(Key::Down);
    CHECK(ps3.view().first == 1 && ps3.view().rows.size() == rb::rowsShown && on() == "Game 112");
    ps3.press(Key::Next);
    CHECK(ps3.view().first == 6 && on() == "Game 117");
    ps3.press(Key::Next);
    CHECK(ps3.view().first == 8 && on() == "Game 119");
    ps3.press({Key::Previous, Key::Previous});
    CHECK(ps3.view().first == 8 && ps3.view().cursor == 1);
    ps3.press(Key::Previous);
    CHECK(ps3.view().first == 4 && ps3.view().cursor == 0);
    const View before = ps3.view();
    CHECK(ps3.press(Key::Right).view() == before);
}

TEST(a_hint_for_pages_in_long_lists) {
    for (const int games : {12, 13}) {
        Ps3 ps3;
        open_games(ps3, many_games(games)).select_games(games).press(Key::Downloads);
        CHECK(label(ps3.view(), Key::Next) == "Page");  // the choices and headings count too
        ps3.press(Key::Ok);
        CHECK(ps3.view().title == "Downloads" && label(ps3.view(), Key::Next) == (games > rb::rowsShown ? "Page" : ""));
        CHECK(label(ps3.open_settings().view(), Key::Next).empty());
    }
}

// A heading has no cursor, so it comes along with the row below it.
TEST(headings_scroll_along) {
    Ps3 ps3;
    ps3.files.files["/dev_hdd0/ROMS/snes/Game 100.sfc"] = {"old", 3, true};
    open_games(ps3, many_games(20)).select_games(20).press(Key::Downloads);
    ps3.press({Key::Next, Key::Next, Key::Next, Key::Next, Key::Next});
    CHECK(ps3.view().first > 3);
    for (int i = 0; i < 30 && ps3.view().rows.at(static_cast<size_t>(ps3.view().cursor)).text != "Game 100"; ++i) ps3.press(Key::Up);
    CHECK(ps3.view().cursor == 1 && has(ps3.view().rows.at(0).text, "Already on this PS3"));
}

// ---- Threads

TEST(keys_and_views_never_wait_for_the_server) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press({Key::Select, Key::Back});
    ps3.app->key(Key::Ok);
    std::thread jobs;
    {
        std::unique_lock lock(ps3.site.mutex);
        ps3.site.hold = true;
        jobs = std::thread([&] { ps3.app->work(Worker::Jobs); });
        ps3.site.changed.wait(lock, [&] { return ps3.site.held == 1; });
    }
    // This would never end if one of them waited.
    CHECK(has(ps3.view().message, "Loading"));
    ps3.app->tick();
    ps3.app->key(Key::Downloads);
    CHECK(ps3.view().title == "Downloads");
    ps3.app->key(Key::Downloads);
    ps3.app->key(Key::Back);
    CHECK(ps3.view().title == "Your consoles");
    {
        const std::lock_guard lock(ps3.site.mutex);
        ps3.site.hold = false;
        ps3.site.changed.notify_all();
    }
    jobs.join();
    ps3.settle();
    CHECK(ps3.view().title == "Your consoles" && ps3.view().tiles.size() == 2);  // the late answer changed nothing
}

TEST(all_threads_together) {
    Ps3 ps3;
    ps3.site.games = many_games(40);
    ps3.serve();
    ps3.start();
    std::atomic<bool> over = false;
    std::vector<std::thread> threads;
    for (const Worker worker : {Worker::Jobs, Worker::Covers, Worker::Downloads})
        threads.emplace_back([&, worker] {
            while (!over)
                if (!ps3.app->work(worker)) std::this_thread::yield();
        });
    const auto give_up = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    const auto until = [&](auto ready) {
        for (;;) {
            ++ps3.clock;
            ps3.app->tick();
            const View view = ps3.app->view();
            for (const Cell& cell : view.cells)
                if (cell.coverReady) (void)ps3.app->cover(cell.cover);
            if (ready(view)) return;
            if (std::chrono::steady_clock::now() > give_up) {
                CHECK(!"it took too long");
                return;
            }
            std::this_thread::yield();
        }
    };
    ps3.app->key(Key::Ok);
    const auto all_loaded = [](const View& view) { return view.cells.size() == 15 && std::ranges::all_of(view.cells, &Cell::loaded); };
    until(all_loaded);
    for (int i = 0; i < 24; ++i) {
        if (i > 0) ps3.app->key(i % 5 == 0 ? Key::Down : Key::Right);
        for (int left = 0; left < 4 && i > 0 && i % 5 == 0; ++left) ps3.app->key(Key::Left);
        until(all_loaded);
        ps3.app->key(Key::Select);
    }
    ps3.app->key(Key::Downloads);
    until([](const View& view) { return view.title == "Ready to download"; });
    ps3.app->key(Key::Ok);
    ps3.app->key(Key::Select);  // pause all and resume all, while it works
    ps3.app->key(Key::Select);
    until([](const View& view) { return view.detail == "24 ready"; });
    ps3.app->stop();
    over = true;
    for (std::thread& thread : threads) thread.join();
}

TEST(a_job_without_enough_memory_can_be_tried_again) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press(Key::Select);
    ps3.files.before = [](std::string_view name, const std::string&) {
        if (name == "free_bytes") throw std::bad_alloc();
    };
    ps3.press(Key::Downloads);
    CHECK(has(ps3.view().message, "out of memory"));
    ps3.files.before = nullptr;
    CHECK(ps3.press(Key::Downloads).view().title == "Ready to download");
}

// The page that waited says why nothing happened, whatever the player has opened meanwhile.
TEST(a_job_without_memory_while_settings_are_open) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press(Key::Select);
    for (const Key key : {Key::Downloads, Key::Left, Key::Down, Key::Down}) keys_only(ps3, key);
    CHECK(ps3.view().title == "Settings");
    ps3.files.before = [](std::string_view name, const std::string&) {
        if (name == "free_bytes") throw std::bad_alloc();
    };
    ps3.settle();
    CHECK(ps3.view().title == "Settings" && ps3.view().message.empty());
    CHECK(has(ps3.press({Key::Up, Key::Up}).view().message, "out of memory"));
}

TEST(network_back_reaches_the_queue) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3);
    ps3.downloads.next = {5, FetchEnd::Offline};
    int waited = 0;
    ps3.onWait = [&] {
        if (++waited == 80) ps3.app->network_back();
    };
    ps3.app->work(Worker::Downloads);
    CHECK(waited == 80 && ps3.downloads.fetches.size() == 6);
}

TEST(view_says_when_it_waits_for_an_answer) {
    Ps3 ps3;
    ps3.start();
    CHECK(!ps3.view().waiting);
    ps3.go_to_tile("Super Nintendo").app->key(Key::Ok);
    CHECK(ps3.view().waiting && has(ps3.view().message, "Loading"));
    ps3.app->key(Key::Downloads);
    CHECK(!ps3.view().waiting);  // another screen is on top
    ps3.app->key(Key::Downloads);
    CHECK(ps3.view().waiting);
    CHECK(!ps3.settle().view().waiting);
}

TEST(stop_ends_a_download_and_keeps_it) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3);
    ps3.downloads.beforeSink = [&](size_t sent) {
        if (sent == 400) ps3.app->stop();
    };
    ps3.app->work(Worker::Downloads);
    CHECK(!ps3.app->work(Worker::Downloads));
    ps3.downloads.beforeSink = nullptr;
    ps3.clock += 100;
    ps3.start().download().press(Key::Downloads);
    CHECK(ps3.view().detail == "1 ready");
    CHECK(ps3.downloads.fetches.size() == 2 && ps3.downloads.fetches.back().offset >= 400);
}

TEST(without_locks_the_app_only_says_so) {
    Ps3 ps3;
    rb::Lock::failForTest = true;
    ps3.start();
    rb::Lock::failForTest = false;
    ps3.press({Key::Ok, Key::Downloads, Key::Back}).download();
    CHECK(has(ps3.view().message, "Close RomMBridge and start it again"));
    CHECK(ps3.site.asked.empty());
}

TEST(pair_browse_and_download_from_the_python_server) {
    const char* port = std::getenv("RB_PORT_MAIN");
    CHECK(port != nullptr);
    if (!port) return;
    MemoryFiles files;
    uint64_t clock = 1000;
    App app({files, [] { return rb::curl_http(""); }, [&] { return clock; },
             [&](int seconds) { clock += static_cast<uint64_t>(seconds); }, {9}});
    const auto settle = [&] {
        while (app.work(Worker::Jobs) || app.work(Worker::Covers)) {}
        ++clock;
        app.tick();
    };
    app.key(Key::Ok);
    app.text(std::string("http://127.0.0.1:") + port);
    for (int i = 0; i < 15; ++i) settle();  // pending once, then approved
    CHECK(app.view().title == "Your consoles");
    app.key(Key::Right);
    app.key(Key::Ok);
    settle();
    CHECK(app.view().cells.size() == 1 && app.view().cells.at(0).coverReady);
    app.key(Key::Ok);
    app.key(Key::Ok);
    settle();
    app.key(Key::Ok);
    app.work(Worker::Downloads);
    settle();
    CHECK(app.view().detail == "1 ready");
    CHECK(files.files["/dev_hdd0/ROMS/snes/small.sfc"].data.size() == 512);
}

// ---- The library as a list

namespace {
const std::string viewFile = data + "/view.txt";
std::vector<std::string> names(const View& view) {
    std::vector<std::string> all;
    for (const Cell& cell : view.cells) all.push_back(cell.name);
    return all;
}
Cell cell_of(const View& view, const std::string& name) {
    for (const Cell& cell : view.cells)
        if (cell.name == name) return cell;
    CHECK(!"the game is in the View");
    return {};
}
}  // namespace

TEST(library_as_a_list) {
    Ps3 ps3;
    open_games(ps3, a_to_z()).press({Key::Down, Key::Right, Key::Right});
    CHECK(!ps3.view().asList && label(ps3.view(), Key::ChangeView) == "List" && at_cursor(ps3.view()).state.empty());
    ps3.app->key(Key::ChangeView);
    View view = ps3.view();
    CHECK(view.asList && view.kind == Kind::Library && label(view, Key::ChangeView) == "Covers");
    CHECK(view.cells.size() == 8 && view.first == 0 && view.cursor == 7 && at_cursor(view).name == "AGame 107");
    CHECK(view.total == 300 && view.letters == "AZ" && view.detail == "300 games" && label(view, Key::Next) == "Page");
    ps3.press({Key::Down, Key::Right});
    CHECK(ps3.view().first == 1 && ps3.view().cursor == 7 && !ps3.view().inMenu);
    ps3.press({Key::Next, Key::Next, Key::Previous});
    CHECK(at_cursor(ps3.view()).name == "AGame 116" && ps3.view().first == 9);
    ps3.press(Key::NextLetter);
    CHECK(at_cursor(ps3.view()).name == "ZGame 300" && ps3.view().cursor == 0 && ps3.view().cells.at(7).loaded);
    ps3.press(Key::Left);
    CHECK(ps3.view().inMenu);
    ps3.press({Key::ChangeView, Key::Right, Key::Up});
    CHECK(ps3.view().asList && at_cursor(ps3.view()).name == "AGame 299");
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "AGame 299");
    ps3.press({Key::Back, Key::ChangeView});
    CHECK(!ps3.view().asList && ps3.view().cells.size() == 15 && at_cursor(ps3.view()).name == "AGame 299");
}

TEST(a_page_of_the_list_needs_more_than_8_games) {
    Ps3 ps3;
    open_games(ps3, many_games(9)).press(Key::ChangeView);
    CHECK(label(ps3.view(), Key::Next) == "Page");
    ps3.press(Key::ChangeView);
    CHECK(label(ps3.view(), Key::Next).empty());
    ps3.site.games.resize(8);
    ps3.press({Key::Back, Key::Ok, Key::ChangeView});
    CHECK(ps3.view().total == 8 && label(ps3.view(), Key::Next).empty());
}

TEST(the_view_changes_only_in_a_library) {
    Ps3 ps3;
    ps3.start();
    const auto nothing = [&] {
        CHECK(label(ps3.view(), Key::ChangeView).empty());
        const View before = ps3.view();
        ps3.press(Key::ChangeView);
        CHECK(ps3.view() == before);
    };
    nothing();
    ps3.press(Key::Left);
    nothing();
    ps3.press(Key::Down);
    nothing();
    ps3.press(Key::Down).press(Key::Right);
    nothing();
    ps3.go_to("Disconnect").press(Key::Ok);
    nothing();
    ps3.press({Key::Back, Key::Left, Key::Up, Key::Up, Key::Right}).open_platform("Super Nintendo").press(Key::Search);
    CHECK(ps3.view().keyboard.has_value());
    const View before = ps3.view();
    ps3.press(Key::ChangeView);
    CHECK(ps3.view() == before);
    ps3.type("").press(Key::Ok);
    CHECK(ps3.view().kind == Kind::Game);
    nothing();
    ps3.press({Key::Back, Key::Select, Key::Downloads});
    CHECK(ps3.view().title == "Ready to download");
    nothing();
    ps3.press(Key::Back);
    CHECK(!ps3.view().asList && !ps3.files.files.contains(viewFile));

    Ps3 unpaired(false);
    unpaired.start().press(Key::ChangeView);
    CHECK(!unpaired.files.files.contains(viewFile));
}

TEST(the_view_is_remembered) {
    Ps3 ps3;
    open_games(ps3, many_games(20)).press(Key::ChangeView);
    CHECK(ps3.files.files.at(viewFile).data == "list\n");
    ps3.press(Key::Search).type("Game");
    CHECK(ps3.view().asList);
    ps3.start().open_platform("Super Nintendo");
    CHECK(ps3.view().asList && ps3.view().cells.size() == 8);
    ps3.start().open_platform("PlayStation 3");
    CHECK(ps3.view().asList && ps3.view().cells.empty() && label(ps3.view(), Key::ChangeView) == "Covers");
    ps3.press(Key::ChangeView);
    CHECK(ps3.files.files.at(viewFile).data == "covers\n" && !ps3.start().open_platform("Super Nintendo").view().asList);
    for (const char* damaged : {"", "list", "lis", "list\nx", "LIST\n", "\0\0\0\0\0"}) {
        ps3.files.files[viewFile] = {damaged, 0, true};
        const View view = ps3.start().open_platform("Super Nintendo").view();
        CHECK(!view.asList && view.cells.size() == 15 && view.message.empty());
    }
}

TEST(a_view_that_cannot_be_read_or_written) {
    Ps3 ps3;
    open_games(ps3, many_games(20));
    const auto fails = [&](std::string_view call, bool throws) {
        ps3.files.before = [&ps3, call, throws](std::string_view name, const std::string& path) {
            if (name != call || path != viewFile) return;
            if (throws) throw std::bad_alloc();
            ps3.files.failAt = ps3.files.calls + 1;
        };
    };
    for (const bool throws : {false, true}) {
        ps3.files.files.erase(viewFile);
        fails("write_atomic", throws);
        ps3.press(Key::ChangeView);
        CHECK(ps3.view().asList && ps3.view().message.empty() && !ps3.view().waiting && !ps3.files.files.contains(viewFile));
        ps3.files.before = nullptr;
        ps3.press({Key::ChangeView, Key::ChangeView});  // the next change is written again
        CHECK(ps3.files.files.at(viewFile).data == "list\n");
        fails("read", throws);
        ps3.start();
        CHECK(ps3.view().kind == Kind::Home && ps3.view().tiles.size() == 2 && ps3.view().message.empty());
        ps3.files.before = nullptr;
        CHECK(!ps3.open_platform("Super Nintendo").view().asList);
    }
}

// The drive can be slow, so only the Jobs thread uses it, and nothing waits for it.
TEST(the_view_never_waits_for_the_drive) {
    Ps3 ps3;
    open_games(ps3, many_games(20));
    const int calls = ps3.files.calls;
    ps3.app->key(Key::ChangeView);
    ps3.app->tick();
    CHECK(ps3.view().asList && ps3.files.calls == calls);
    int used = 0;
    ps3.files.before = [&](std::string_view, const std::string& path) {
        if (path != viewFile) return;
        ++used;
        CHECK(ps3.view().asList);  // would never end with the lock held
    };
    ps3.settle();
    CHECK(used == 1);
    ps3.files.before = nullptr;

    // Changed just before the app closes.
    keys_only(ps3, Key::ChangeView);
    ps3.app->stop();
    ps3.app->work(Worker::Jobs);
    CHECK(ps3.files.files.at(viewFile).data == "covers\n");
    ps3.app->work(Worker::Jobs);
    CHECK(ps3.files.files.at(viewFile).data == "covers\n");
}

// Closing at once, before the choice was even read, must not replace it.
TEST(stopping_early_keeps_the_view) {
    Ps3 ps3;
    ps3.files.files[viewFile] = {"list\n", 5, true};
    ps3.app = std::make_unique<App>(rb::Outside{ps3.shared, [&] { return std::make_unique<SiteHttp>(ps3.site, ps3.downloads); },
                                                [&] { return ps3.clock.load(); }, [](int) {}, {1, 2, 3}});
    ps3.app->stop();
    ps3.app->work(Worker::Jobs);
    CHECK(ps3.files.files.at(viewFile).data == "list\n");
}

TEST(another_view_asks_the_server_for_nothing_again) {
    for (const bool up : {false, true}) {
        Ps3 ps3;
        open_games(ps3, a_to_z()).press({Key::NextLetter, Key::PreviousLetter, Key::Down, Key::Down, Key::Down, Key::Down, Key::Down});
        for (int i = 0; i < 30; ++i) {
            ps3.press(up ? Key::Up : Key::Down).press(i % 3 == 0 ? Key::Right : Key::Down);
            const int parts = requests(ps3), covers = ps3.site.count("/covers/");
            const std::string name = at_cursor(ps3.view()).name;
            std::set<std::string> ready;
            for (const Cell& cell : ps3.view().cells) ready.insert(cell.cover);
            ps3.press(Key::ChangeView);
            CHECK(ps3.view().asList && at_cursor(ps3.view()).name == name);
            CHECK(std::ranges::all_of(ps3.view().cells, &Cell::coverReady));
            ps3.press({Key::ChangeView, Key::ChangeView, Key::ChangeView});
            CHECK(at_cursor(ps3.view()).name == name && requests(ps3) == parts && ps3.site.count("/covers/") == covers);
            for (const Cell& cell : ps3.view().cells) CHECK(cell.coverReady && ps3.app->cover(cell.cover) != "");
        }
    }
}

// The view changes after these of the server's answers, while the part that only the covers need is on its way.
TEST(another_view_during_a_request) {
    const auto asked = [](size_t mostGames, std::vector<int> changes) {
        Ps3 ps3;
        ps3.site.mostGames = mostGames;
        open_games(ps3, many_games(300)).press({Key::Down, Key::Down, Key::Down});
        const int before = requests(ps3);
        keys_only(ps3, Key::Down);
        int answers = 0;
        ps3.site.afterPage = [&] {
            ++answers;
            for (const int change : changes)
                if (change == answers) ps3.app->key(Key::ChangeView);
        };
        ps3.settle();
        CHECK(ps3.view().asList == (changes.size() % 2 == 1));
        if (ps3.view().asList) ps3.press(Key::ChangeView);
        CHECK(!ps3.view().asList && at_cursor(ps3.view()).name == "Game 120" && ps3.view().first == 15);
        return requests(ps3) - before;
    };
    CHECK(asked(1000, {}) == 1);
    for (const auto& changes : {std::vector{1}, {1, 1}}) CHECK(asked(1000, changes) == 1);
    const int inPieces = asked(7, {});
    CHECK(inPieces > 3);
    for (const auto& changes : {std::vector{1}, {1, 2}, {2, 4}, {3}}) CHECK(asked(7, changes) == inPieces);
}

TEST(never_more_than_24_covers) {
    Ps3 ps3;
    open_games(ps3, many_games(200)).press(Key::ChangeView);
    for (int i = 0; i < 60; ++i) ps3.press(i % 7 == 0 ? Key::ChangeView : Key::Down);
    int here = 0;
    for (const Game& game : ps3.site.games) here += !ps3.app->cover("/covers/" + std::to_string(game.id) + ".png").empty();
    CHECK(here > 0 && here <= 24);
}

TEST(another_view_keeps_the_selection_and_left_out_packages) {
    Ps3 ps3;
    for (int i = 0; i < 40; ++i) {
        const std::string name = "Game " + std::to_string(100 + i);
        ps3.site.games.push_back({100 + i, name, "ps3", {{1000 + i, name + ".pkg", 3000}}});
    }
    ps3.site.games.at(2).files = {{311, "base.pkg", 3000}, {312, "extra.pkg", 2000, "2026", "dlc"}};
    ps3.serve();
    ps3.start().open_platform("PlayStation 3").press(Key::Ok).go_to("extra.pkg").press({Key::Select, Key::Back, Key::Select});
    const std::string bar = ps3.view().bar;
    CHECK(bar.starts_with("1 game, 2.9 KB, "));
    ps3.press(Key::ChangeView);
    CHECK(ps3.view().bar == bar && ps3.view().cells.at(0).selected && ps3.view().cells.at(0).size == "2.9 KB");
    ps3.press({Key::Down, Key::Down, Key::Select});
    CHECK(ps3.view().cells.at(2).selected && ps3.view().bar.starts_with("2 games, "));
    ps3.press({Key::Up, Key::Up, Key::Ok});
    CHECK(row(ps3.view(), "extra.pkg").tick == rb::Tick::Off);
    ps3.press({Key::Back, Key::ChangeView});
    CHECK(!ps3.view().asList && ps3.view().cells.at(0).selected && ps3.view().cells.at(2).selected);
}

TEST(states_in_the_list) {
    Ps3 ps3;
    ps3.files.files[data + "/reminded.txt"] = {"1", 1, true};
    ps3.files.files["/dev_hdd0/ROMS/snes/beta.sfc"] = {};
    ps3.site.games = {{11, "Alpha", "snes", {{111, "alpha.sfc", 1000}}}, {12, "Beta", "snes", {{121, "beta.sfc", 1000}}},
                      {13, "Gamma", "snes", {{131, "gamma.txt", 3000}}}, {14, "Delta", "snes", {{141, "delta.sfc", 1000}}},
                      {15, "Empty", "snes", {}}};
    ps3.serve();
    ps3.start().open_platform("Super Nintendo").press(Key::ChangeView);
    const auto state = [&](const std::string& name) { return cell_of(ps3.view(), name).state; };
    CHECK(state("Alpha").empty() && cell_of(ps3.view(), "Alpha").size == "1000 B");
    CHECK(state("Beta") == "On this PS3" && cell_of(ps3.view(), "Beta").onThisPs3 && !cell_of(ps3.view(), "Beta").inDownloads);
    CHECK(state("Gamma") == "Can't be downloaded" && cell_of(ps3.view(), "Gamma").size == "2.9 KB");
    CHECK(state("Empty") == "Can't be downloaded" && cell_of(ps3.view(), "Empty").size.empty());

    ps3.press({Key::Select, Key::Downloads, Key::Ok, Key::Downloads});
    CHECK(ps3.view().asList && state("Alpha") == "Waiting" && cell_of(ps3.view(), "Alpha").inDownloads);
    std::vector<std::string> seen;
    ps3.downloads.beforeSink = [&](size_t sent) {
        ++ps3.clock;
        if (sent == 400) {
            // Another view, and back, while it goes on.
            ps3.app->key(Key::ChangeView);
            CHECK(!ps3.view().asList && cell_of(ps3.view(), "Alpha").state.empty());
            ps3.app->key(Key::ChangeView);
        }
        ps3.app->tick();
        seen.push_back(state("Alpha"));
    };
    std::string checking;
    ps3.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "read" || !path.ends_with(".part")) return;
        ++ps3.clock;
        ps3.app->tick();
        checking = state("Alpha");
    };
    ps3.download();
    ps3.files.before = nullptr;
    CHECK(seen.size() == 25 && seen.at(10) == "Downloading, 40%" && seen.at(24) == "Downloading, 96%");
    CHECK(checking == "Checking, 0%");
    CHECK(state("Alpha") == "On this PS3" && !cell_of(ps3.view(), "Alpha").inDownloads && ps3.downloads.fetches.size() == 1);
}

TEST(short_states) {
    using rb::State;
    rb::Item item = pack({{"Main.pkg", 4 * GB}, {"Extra.pkg", 2 * GB}});
    CHECK(rb::item_state(item) == "Waiting");
    item.reason = "RomM is busy";
    CHECK(rb::item_state(item) == "Waiting");
    item.done = 3 * GB;
    item.state = State::Downloading;
    CHECK(rb::item_state(item) == "Downloading, 50%");
    item.state = State::Paused;
    CHECK(rb::item_state(item) == "Paused, 50%");
    item.done = 0;
    CHECK(rb::item_state(item) == "Paused");
    item.state = State::Checking;
    item.file = 1;
    item.checked = GB;
    CHECK(rb::item_state(item) == "Checking, 50%");
    item.state = State::NeedsAttention;
    CHECK(rb::item_state(item) == "Needs attention");
}

TEST(a_search_over_all_consoles_as_a_list) {
    Ps3 ps3;
    ps3.site.games = {{11, "Alpha", "snes", {{111, "alpha.sfc", 1000}}}, {12, "Alpha Two", "ps3", {{121, "alpha.pkg", 1000}}},
                      {13, "Alpha Three", "ps2", {{131, "alpha.iso", 1000}}}};
    ps3.start().show_all_consoles().press(Key::Search).type("Alpha").press(Key::ChangeView);
    const View view = ps3.view();
    CHECK(view.asList && view.title == "All consoles, search: Alpha" && names(view).size() == 3);
    CHECK(view.cells.at(0).console == "Super Nintendo" && view.cells.at(1).console == "PlayStation 3");
    CHECK(view.cells.at(2).state == "Can't be downloaded" && view.cells.at(2).size == "1000 B");
    ps3.press({Key::Back, Key::Ok});
    CHECK(ps3.view().asList && ps3.view().cells.at(0).console.empty());
}

TEST(a_list_that_is_loading_or_failed) {
    Ps3 ps3;
    open_games(ps3, a_to_z()).press(Key::ChangeView);
    keys_only(ps3, Key::NextLetter);
    CHECK(ps3.view().cells.size() == 8 && std::ranges::none_of(ps3.view().cells, &Cell::loaded));
    CHECK(ps3.view().message == "Loading the games" && ps3.view().waiting && ps3.view().cells.at(0).state.empty());
    keys_only(ps3, Key::ChangeView);
    CHECK(ps3.view().message == "Loading the games" && ps3.view().cells.size() == 15);
    keys_only(ps3, Key::ChangeView);
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.settle();
    CHECK(has(ps3.view().message, "can't be reached") && label(ps3.view(), Key::Ok) == "Try again");
    ps3.site.nets.clear();
    CHECK(at_cursor(ps3.press(Key::Ok).view()).name == "ZGame 300");
}

// ---- Only consoles that the PS3 can play

namespace {
const std::string consolesFile = data + "/consoles.txt";
std::vector<std::string> tile_names(const View& view) {
    std::vector<std::string> all;
    for (const Tile& tile : view.tiles) all.push_back(tile.name);
    return all;
}
std::string setting(const Ps3& ps3) { return row(ps3.view(), "Show all consoles").detail; }
const std::vector<std::string> playable = {"Super Nintendo", "PlayStation 3"},
                               all = {"Super Nintendo", "PlayStation 3", "PlayStation 2", "Nintendo 64"};
// Without its first jobs, unlike start.
void open_without_jobs(Ps3& ps3) {
    ps3.app.reset();
    ps3.app = std::make_unique<App>(rb::Outside{ps3.shared, [&] { return std::make_unique<SiteHttp>(ps3.site, ps3.downloads); },
                                                [&] { return ps3.clock.load(); }, [](int) {}, {1, 2, 3}});
}
}  // namespace

TEST(only_playable_consoles) {
    Ps3 ps3;
    const View view = ps3.start().view();
    CHECK(tile_names(view) == playable && view.total == 2 && std::ranges::all_of(view.tiles, &Tile::usable));
    CHECK(view.detail == "2 consoles, 2 hidden" && view.message.empty());
    CHECK(tile_at_cursor(ps3.press({Key::Right, Key::Right}).view()).name == "PlayStation 3");
    for (const std::string& name : icons_asked(ps3)) CHECK(name == "snes.ico" || name == "ps3.ico");
    ps3.site.platforms = R"([{"id":3,"slug":"nds","name":"Nintendo DS","rom_count":1},{"id":9,"slug":"ps2","name":"PlayStation 2","rom_count":0}])";
    CHECK(ps3.start().view().detail == "1 console, 1 game");  // the empty one isn't hidden by this

    ps3.site.platforms = R"([{"id":9,"slug":"ps2","name":"PlayStation 2","rom_count":4}])";
    const View none = ps3.start().view();
    CHECK(none.kind == Kind::Home && none.tiles.empty() && none.cursor == -1 && none.total == 0 && !none.waiting);
    CHECK(none.message == "Your RomM server has no games for this PS3.\nSettings can show all consoles." && none.detail.empty());
    CHECK(label(none, Key::Ok) == "Try again" && label(none, Key::Search).empty());
    CHECK(ps3.press({Key::Search, Key::Down, Key::Right}).view() == none);
    CHECK(ps3.press(Key::Ok).view() == none && ps3.site.count("/api/platforms") == 4);
    ps3.show_all_consoles();
    CHECK(tile_names(ps3.view()) == std::vector<std::string>{"PlayStation 2"} && ps3.view().message.empty());
    CHECK(ps3.view().detail == "PS2 discs don't start on PS3s with HEN" && label(ps3.view(), Key::Ok).empty());
}

TEST(a_notice_without_playable_consoles) {
    Ps3 ps3(false);
    ps3.site.platforms = R"([{"id":9,"slug":"ps2","name":"PlayStation 2","rom_count":4}])";
    ps3.site.polls = {"approved"};
    ps3.start().pair_with("romm.example.com");
    ps3.files.before = [&](std::string_view name, const std::string& path) {
        if (name == "write_atomic" && path == accountFile) ps3.files.failAt = ps3.files.calls + 1;
    };
    CHECK(has(ps3.pass(8).view().message, "couldn't save the sign-in"));
    CHECK(ps3.press(Key::Right).view().message.starts_with("Your RomM server has no games for this PS3."));
}

TEST(show_all_consoles) {
    Ps3 ps3;
    ps3.start().press(Key::Right).press(Key::Left).open_settings().go_to("Show all");
    const int asked = ps3.site.count("/api/");
    CHECK(setting(ps3) == "Off" && label(ps3.view(), Key::Ok) == "Change" && !ps3.files.files.contains(consolesFile));
    CHECK(ps3.press(Key::Ok).view().title == "Settings" && setting(ps3) == "On" && ps3.view().cursor == 2);
    CHECK(ps3.files.files.at(consolesFile).data == "all\n");
    ps3.press({Key::Left, Key::Up, Key::Up, Key::Right});
    CHECK(tile_names(ps3.view()) == all && ps3.view().detail == "4 consoles, 10 games" && ps3.site.count("/api/") == asked);

    CHECK(tile_names(ps3.start().view()) == all);
    CHECK(setting(ps3.open_settings().go_to("Show all")) == "On");
    CHECK(setting(ps3.press(Key::Ok)) == "Off" && ps3.files.files.at(consolesFile).data == "playable\n");
    CHECK(tile_names(ps3.start().view()) == playable);
    for (const char* damaged : {"", "all", "al", "all\nx", "ALL\n", "On\n", "all\nall\nall\nall\nall\n"}) {
        ps3.files.files[consolesFile] = {damaged, 0, true};
        CHECK(tile_names(ps3.start().view()) == playable && ps3.view().message.empty());
    }
}

TEST(show_all_consoles_keeps_the_tile) {
    Ps3 ps3;
    ps3.start().go_to_tile("PlayStation 3");
    const auto change = [&](std::initializer_list<Key> back = {Key::Left, Key::Up, Key::Up, Key::Right}) {
        ps3.press(Key::Back).press({Key::Down, Key::Down, Key::Right}).go_to("Show all").press(Key::Ok).press(back);
    };
    change();
    CHECK(tile_at_cursor(ps3.view()).name == "PlayStation 3" && ps3.view().total == 4);
    change();
    CHECK(tile_at_cursor(ps3.view()).name == "PlayStation 3" && ps3.view().total == 2);
    change();
    ps3.go_to_tile("Nintendo 64");
    change();
    CHECK(tile_at_cursor(ps3.view()).name == "Super Nintendo" && ps3.view().total == 2);

    // Two rows of the last screen are gone, and the rows above move into their place.
    std::string many = many_consoles(18);
    many.pop_back();
    for (int id = 200; id < 208; ++id)
        many += R"(,{"id":)" + std::to_string(id) + R"(,"slug":"n64","name":"Other )" + std::to_string(id) + R"(","rom_count":1})";
    ps3.site.platforms = many + "]";
    ps3.start();
    change();
    ps3.go_to_tile("Other 207").go_to_tile("Console 117");
    for (int i = 0; i < 6; ++i) ps3.press(Key::Down);
    ps3.press({Key::Up, Key::Up});
    CHECK(ps3.view().first == 16 && tile_at_cursor(ps3.view()).name == "Console 117");
    change();
    CHECK(ps3.view().first == 8 && ps3.view().tiles.size() == 10 && tile_at_cursor(ps3.view()).name == "Console 117");
}

TEST(show_all_consoles_that_cannot_be_read_or_written) {
    Ps3 ps3;
    const auto fails = [&](std::string_view call, bool throws) {
        ps3.files.before = [&ps3, call, throws](std::string_view name, const std::string& path) {
            if (name != call || path != consolesFile) return;
            if (throws) throw std::bad_alloc();
            ps3.files.failAt = ps3.files.calls + 1;
        };
    };
    for (const bool throws : {false, true}) {
        ps3.files.files.erase(consolesFile);
        fails("write_atomic", throws);
        ps3.start().open_settings().go_to("Show all").press(Key::Ok);
        CHECK(setting(ps3) == "On" && ps3.view().message.empty() && !ps3.files.files.contains(consolesFile));
        ps3.files.before = nullptr;
        ps3.press({Key::Ok, Key::Ok});  // the next change is written again
        CHECK(ps3.files.files.at(consolesFile).data == "all\n");
        fails("read", throws);
        CHECK(tile_names(ps3.start().view()) == playable && ps3.view().message.empty());
        ps3.files.before = nullptr;
    }
}

TEST(show_all_consoles_never_waits_for_the_drive) {
    Ps3 ps3;
    ps3.start().open_settings().go_to("Show all");
    const int calls = ps3.files.calls;
    ps3.app->key(Key::Ok);
    ps3.app->tick();
    CHECK(setting(ps3) == "On" && ps3.files.calls == calls);
    int used = 0;
    ps3.files.before = [&](std::string_view, const std::string& path) {
        if (path == consolesFile) used += setting(ps3) == "On";  // would never end with the lock held
    };
    ps3.settle();
    CHECK(used == 1);
    ps3.files.before = nullptr;

    // Changed just before the app closes.
    ps3.app->key(Key::Ok);
    ps3.app->stop();
    ps3.app->work(Worker::Jobs);
    CHECK(ps3.files.files.at(consolesFile).data == "playable\n");

    // Closed, or changed by the player, before the file was read.
    ps3.files.files[consolesFile] = {"all\n", 4, true};
    open_without_jobs(ps3);
    ps3.app->stop();
    ps3.app->work(Worker::Jobs);
    CHECK(ps3.files.files.at(consolesFile).data == "all\n");
    open_without_jobs(ps3);
    keys_only(ps3, Key::Left);
    keys_only(ps3, Key::Down, 2);
    CHECK(setting(ps3) == "Off");
    CHECK(setting(ps3.settle()) == "On");  // an open page follows the file
    ps3.files.files.erase(consolesFile);
    open_without_jobs(ps3);
    keys_only(ps3, Key::Left);
    keys_only(ps3, Key::Down, 2);
    keys_only(ps3, Key::Right);
    keys_only(ps3, Key::Down, 2);
    keys_only(ps3, Key::Ok);
    CHECK(setting(ps3) == "On" && setting(ps3.settle()) == "On" && ps3.files.files.at(consolesFile).data == "all\n");
}

// ---- Zips

namespace {
const std::string keepFile = data + "/keep-zips.txt", gbZip = "/dev_hdd0/ROMS/gb/Tetra.zip", gbGame = "/dev_hdd0/ps3gba/roms/Tetra.gb";
// A Game Boy with one zipped game of `size` bytes.
struct ZipPs3 : Ps3 {
    const std::string game, zip;
    explicit ZipPs3(size_t size = 200000) : game(bytes(size, 5)), zip(zip_of({{"inside.gb", game, 0}})) {
        files.files[data + "/reminded.txt"] = {"1", 1, true};
        site.platforms = R"([{"id":4,"slug":"gb","name":"Game Boy","rom_count":1}])";
        site.games = {{11, "Tetra", "gb", {{111, "Tetra.zip", zip.size()}}}};
        serve_as(site.games[0], zip);
        downloads.chunk = 1 << 16;
        start();
    }
    // From Home.
    ZipPs3& change_setting() {
        open_settings().go_to("Delete zips").press({Key::Ok, Key::Left, Key::Up, Key::Up, Key::Right});
        CHECK(view().kind == Kind::Home);
        return *this;
    }
    ZipPs3& open_game() {
        open_platform("Game Boy").press(Key::Ok);
        CHECK(view().title == "Tetra");
        return *this;
    }
};
std::string delete_zips(Ps3& ps3) { return row(ps3.view(), "Delete zips after unpacking").detail; }
}  // namespace

TEST(unpacking_shows_progress) {
    ZipPs3 ps3;
    ps3.open_game();
    CHECK(row(ps3.view(), "Goes to").detail == "/dev_hdd0/ps3gba/roms");
    ps3.press(Key::Ok);
    CHECK(ps3.view().title == "Downloads");
    std::vector<Row> rows, onPage;
    ps3.files.before = [&](std::string_view, const std::string& path) {
        if (path.starts_with(data)) return;
        ++ps3.clock;
        ps3.app->tick();
        const Row now = ps3.view().rows.at(0);
        if (now.step.text != "Unpacking") return;
        rows.push_back(now);
        CHECK(now.steady && now.before.empty() && now.note.empty() && now.percent >= 0 && now.files.empty());
        CHECK(!has(now.step.detail, "Waiting") && ps3.view().message.empty());
        ps3.app->key(Key::Downloads);
        CHECK(ps3.view().title == "Tetra");
        onPage.push_back(ps3.view().rows.at(0));
        ps3.app->key(Key::Downloads);
    };
    ps3.download();
    ps3.files.before = nullptr;
    CHECK(rows.size() > 10 && rows.front().step.detail == "0%" && rows.back().step.percent > 80 && rows.back().percent > 90);
    CHECK(std::ranges::is_sorted(rows, {}, &Row::percent));
    CHECK(rows.back().detail == "less than a minute left");
    for (size_t i = 0; i < onPage.size(); ++i)
        CHECK(onPage[i].text == "In your downloads" && onPage[i].step == rows[i].step && onPage[i].percent == rows[i].percent);
    const Row ready = ps3.view().rows.at(0);
    CHECK(ready.detail == "Ready, 195 KB" && ready.note == "Open it from your emulator." && ready.percent == -1);
    CHECK(ps3.files.files.at(gbGame).data == ps3.game && !ps3.files.files.contains(gbZip));

    ps3.press(Key::Downloads);
    CHECK(has(ps3.view().message, "This game is on this PS3.") && ps3.view().cells.at(0).onThisPs3);
}

TEST(short_states_of_zips) {
    using rb::State;
    rb::Item item = pack({{"One.zip", GB}, {"Two.zip", GB}});
    item.state = State::Unpacking;
    item.fileDone = {GB, GB};
    item.file = 1;
    item.unpackWork = 8 * GB;
    item.checked = 2 * GB;
    CHECK(rb::item_state(item) == "Unpacking, 25%" && rb::item_row(item, 0).detail == "Unpacking, 25%" && rb::item_row(item, 0).percent == 25);
    CHECK(rb::item_row(item, 50 << 20).detail == "Unpacking, 25%, 2 min left");
    CHECK(rb::file_lines(item) == (Lines{{"One.zip", "1 GB, downloaded"}, {"Two.zip", "1 GB, unpacking"}}));
    CHECK(rb::queue_text({item}) == "1 to go");
    item.checked = item.unpackWork = 0;  // not known yet
    CHECK(rb::item_row(item, 0).detail == "Unpacking, 0%");
}

TEST(an_unpacked_game_is_found_again) {
    ZipPs3 ps3;
    const auto there = [&] {
        ps3.start().open_platform("Game Boy");
        return ps3.view().cells.at(0).onThisPs3;
    };
    CHECK(!there());
    ps3.press({Key::Ok, Key::Ok}).download();
    CHECK(there());  // with the record in the queue
    ps3.files.files.erase(queueFile);
    CHECK(there());
    ps3.press(Key::Ok);
    CHECK(ps3.view().rows.at(0).text == "Download again");
    ps3.files.files.erase(gbGame);
    ps3.files.files[gbZip] = {"kept", 4, true};
    CHECK(!there());  // the zip alone is no game
}

TEST(what_was_wrong_with_a_zip) {
    ZipPs3 ps3;
    const std::string two = zip_of({{"a.gb", "one"}, {"b.gb", "two"}});
    ps3.site.games[0].files[0].size = two.size();
    ps3.serve_as(ps3.site.games[0], two);
    ps3.start();
    ps3.open_game().press(Key::Ok).download();
    const Row found = ps3.view().rows.at(0);
    CHECK(found.detail == "This zip has several games. Unpack it on a PC. " + rb::size_text(two.size()));
    CHECK(found.note == "Try again, or remove it from the list.");
    ps3.press(Key::Ok).download();  // the zip is still here
    CHECK(ps3.view().rows.at(0) == found && ps3.downloads.fetches.size() == 1);
}

TEST(delete_zips_setting) {
    for (const bool keep : {false, true}) {
        ZipPs3 ps3;
        CHECK(!ps3.files.files.contains(keepFile));
        if (keep) {
            ps3.change_setting();
            CHECK(ps3.files.files.at(keepFile).data == "keep\n");
            ps3.start();
        }
        ps3.open_game().press(Key::Ok).download();
        CHECK(ps3.view().rows.at(0).detail == "Ready, 195 KB" && ps3.files.files.at(gbGame).data == ps3.game);
        CHECK(ps3.files.files.contains(gbZip) == keep);
        // The kept one stays when the item goes and the setting changes.
        ps3.remove().download();
        CHECK(ps3.view().rows.empty() && ps3.files.files.contains(gbZip) == keep && ps3.files.files.contains(gbGame));
    }
    ZipPs3 ps3;
    ps3.open_settings().go_to("Delete zips");
    CHECK(delete_zips(ps3) == "On" && label(ps3.view(), Key::Ok) == "Change");
    CHECK(delete_zips(ps3.press(Key::Ok)) == "Off" && ps3.view().cursor == 3 && ps3.view().title == "Settings");
    CHECK(delete_zips(ps3.press(Key::Ok)) == "On" && ps3.files.files.at(keepFile).data == "delete\n");
    for (const char* damaged : {"", "keep", "keep\nx", "KEEP\n", "Off\n", "keep\nkeep\nkeep\nkeep\n"}) {
        ps3.files.files[keepFile] = {damaged, 0, true};
        CHECK(delete_zips(ps3.start().open_settings()) == "On" && ps3.view().message.empty());
    }
}

namespace {
// The next calls of this kind for the file of the setting fail, or find no memory.
void fail_on(Ps3& ps3, std::string_view call, int times, bool throws, std::function<void()> meanwhile = {}, std::string path = keepFile) {
    ps3.files.before = [&ps3, call, throws, left = times, meanwhile, path](std::string_view name, const std::string& at) mutable {
        if (name != call || at != path || left == 0) return;
        --left;
        if (meanwhile) meanwhile();
        if (throws) throw std::bad_alloc();
        ps3.files.failAt = ps3.files.calls + 1;
    };
}
}  // namespace

TEST(a_choice_that_cannot_be_read_never_deletes_a_zip) {
    for (const std::string file : {"keep\n", "delete\n", ""}) {
        for (const int failures : {0, 1, 1000}) {
            for (const bool throws : {false, true}) {
                ZipPs3 ps3;
                if (!file.empty()) ps3.files.files[keepFile] = {file, file.size(), true};
                fail_on(ps3, "read", failures, throws);
                ps3.start().open_settings();
                CHECK(delete_zips(ps3) == (failures > 0 || file == "keep\n" ? "Off" : "On") && ps3.view().message.empty());
                ps3.press({Key::Left, Key::Up, Key::Up, Key::Right});
                ps3.open_game().press(Key::Ok).download();
                const bool kept = file == "keep\n" || failures > 1;
                CHECK(ps3.view().rows.at(0).detail == "Ready, 195 KB" && ps3.files.files.at(gbGame).data == ps3.game);
                CHECK(ps3.files.files.contains(gbZip) == kept);
                ps3.files.before = nullptr;
                ps3.press({Key::Left, Key::Down, Key::Right});
                CHECK(delete_zips(ps3) == (kept ? "Off" : "On"));
                // The player chose nothing, so the file stays as it was.
                ps3.app->stop();
                ps3.app->work(Worker::Jobs);
                CHECK(file.empty() ? !ps3.files.files.contains(keepFile) : ps3.files.files.at(keepFile).data == file);
                CHECK(delete_zips(ps3.start().open_settings()) == (file == "keep\n" ? "Off" : "On"));
                if (check::failed) return std::printf("  file %s, %d failures, throws %d\n", file.c_str(), failures, throws), void();
            }
        }
    }
}

TEST(a_choice_made_while_the_file_is_read_counts) {
    for (const bool throws : {false, true}) {
        ZipPs3 ps3;
        ps3.files.files[keepFile] = {"keep\n", 5, true};
        fail_on(ps3, "read", 1, throws);
        ps3.start();
        ps3.open_game().press(Key::Ok).press({Key::Left, Key::Down, Key::Right}).go_to("Delete zips");
        int presses = 0;
        fail_on(ps3, "read", 1000, throws, [&] {
            if (presses++ == 0) ps3.app->key(Key::Ok);
        });
        ps3.download();
        CHECK(presses == 1 && delete_zips(ps3) == "On" && ps3.files.files.contains(gbGame) && !ps3.files.files.contains(gbZip));
    }
}

TEST(choices_that_cannot_be_written_are_tried_again) {
    for (const bool throws : {false, true}) {
        for (const bool newer : {false, true}) {  // the player changes it again during the failure
            ZipPs3 ps3;
            ps3.open_settings().go_to("Delete zips");
            int writes = 0;
            fail_on(ps3, "write_atomic", 1, throws, [&] {
                ++writes;
                if (newer) ps3.app->key(Key::Ok);
            });
            ps3.press(Key::Ok);
            CHECK(writes == 1 && delete_zips(ps3) == (newer ? "On" : "Off") && ps3.view().message.empty());
            ps3.app->stop();
            ps3.app->work(Worker::Jobs);
            CHECK(ps3.files.files.at(keepFile).data == (newer ? "delete\n" : "keep\n"));
            CHECK(delete_zips(ps3.start().open_settings()) == (newer ? "On" : "Off"));
        }
        // Never written: no endless tries.
        ZipPs3 ps3;
        ps3.open_settings().go_to("Delete zips");
        int writes = 0;
        fail_on(ps3, "write_atomic", 1000, throws, [&] { ++writes; });
        ps3.press(Key::Ok).pass(5);
        ps3.app->stop();
        CHECK(!ps3.app->work(Worker::Jobs) && writes == 2 && !ps3.files.files.contains(keepFile));
    }
    for (const std::string& file : {data + "/view.txt", data + "/sort.txt", data + "/consoles.txt"}) {
        Ps3 ps3;
        ps3.start();
        fail_on(ps3, "write_atomic", 1, false, {}, file);
        if (file.ends_with("view.txt")) ps3.open_platform("Super Nintendo").press(Key::ChangeView);
        else if (file.ends_with("sort.txt")) ps3.open_platform("Super Nintendo").press({Key::Sort, Key::Down, Key::Ok});
        else ps3.open_settings().go_to("Show all").press(Key::Ok);
        CHECK(!ps3.files.files.contains(file));
        ps3.app->stop();
        ps3.app->work(Worker::Jobs);
        CHECK(ps3.files.files.contains(file));
    }
}

TEST(try_again_unpacks_a_zip_of_the_version_before) {
    ZipPs3 ps3;
    ps3.downloads.refuses[rb::file_address(origin, 11, 111, "Tetra.zip")] = FetchEnd::Missing;
    ps3.open_game().press(Key::Ok).download();
    CHECK(ps3.app->view().rows.at(0).detail.starts_with("No longer on the server"));
    // As that version wrote it.
    std::vector<std::unique_ptr<rb::Entry>> entries;
    bool paused = false;
    CHECK(rb::from_text(ps3.files.files.at(queueFile).data, entries, paused) == rb::Loaded::All && entries.size() == 1);
    entries.at(0)->item.place.files.at(0).second.gameFolder.clear();
    const std::string text = rb::to_text(entries, paused);
    ps3.files.files[queueFile] = {text, text.size(), true};
    ps3.downloads.refuses.clear();
    ps3.start().download();
    ps3.press(Key::Downloads).press(Key::Ok).download();
    CHECK(ps3.view().rows.size() == 1 && ps3.view().rows.at(0).detail == "Ready, 195 KB");
    CHECK(ps3.files.files.contains(gbGame) && !ps3.files.files.contains(gbZip));
}

TEST(a_game_with_a_capital_ending_is_found_and_replaced) {
    ZipPs3 ps3;
    const std::string capital = "/dev_hdd0/ps3gba/roms/Tetra.GB";
    ps3.files.files[capital] = {"old", 3, true};
    ps3.open_platform("Game Boy");
    CHECK(ps3.view().cells.at(0).onThisPs3);
    ps3.press({Key::Ok, Key::Ok}).go_to("Replace").press(Key::Ok).go_to("Download").press(Key::Ok).download();
    CHECK(ps3.files.files.at(capital).data == ps3.game && !ps3.files.files.contains(gbGame));
}

TEST(delete_zips_never_waits_for_the_drive) {
    ZipPs3 ps3;
    ps3.open_settings().go_to("Delete zips");
    const int calls = ps3.files.calls;
    keys_only(ps3, Key::Ok);
    CHECK(delete_zips(ps3) == "Off" && ps3.files.calls == calls);
    int used = 0;
    ps3.files.before = [&](std::string_view, const std::string& path) {
        if (path == keepFile) used += delete_zips(ps3) == "Off";  // would never end with the lock held
    };
    ps3.settle();
    CHECK(used == 1);
    ps3.files.before = nullptr;
    keys_only(ps3, Key::Ok);
    ps3.app->stop();
    ps3.app->work(Worker::Jobs);
    CHECK(ps3.files.files.at(keepFile).data == "delete\n");
}

TEST(downloads_need_no_setting_until_they_are_unpacked) {
    // The start job hasn't come to the setting yet: then the queue reads it.
    ZipPs3 ps3;
    ps3.change_setting().open_game().press(Key::Ok);
    ps3.downloads.next = {FetchEnd::Offline};
    ps3.onWait = [&] { ps3.app->stop(); };
    ps3.app->work(Worker::Downloads);
    CHECK(ps3.downloads.fetches.size() == 1);
    open_without_jobs(ps3);
    ps3.app->work(Worker::Downloads);
    CHECK(ps3.files.files.contains(gbZip) && ps3.files.files.contains(gbGame));
}

TEST(a_setting_without_memory_loses_the_whole_key) {
    // Before the file was read. What it holds must not be replaced by a change that didn't happen.
    bool done = false;
    int thrown = 0;
    for (int good = 0; good < 500 && !done; ++good) {
        ZipPs3 ps3;
        ps3.files.files[keepFile] = {"keep\n", 5, true};
        open_without_jobs(ps3);
        keys_only(ps3, Key::Left);
        keys_only(ps3, Key::Down, 2);
        keys_only(ps3, Key::Right);
        keys_only(ps3, Key::Down, 3);
        bool threw = false;
        try {
            const ShortMemory memory(good);
            ps3.app->key(Key::Ok);
        } catch (const std::bad_alloc&) {
            threw = true;
            ++thrown;
        }
        done = !ShortMemory::failed();
        if (!threw) continue;
        ps3.settle();
        CHECK(ps3.files.files.at(keepFile).data == "keep\n" && delete_zips(ps3) == "Off");
        if (check::failed) return std::printf("  allocation %d\n", good), void();
    }
    CHECK(done && thrown > 5);
}

TEST(a_kept_zip_that_is_there_is_replaced_only_by_choice) {
    ZipPs3 ps3;
    ps3.files.files[gbZip] = {"an old zip", 10, true};
    ps3.change_setting().open_game().press(Key::Ok);
    CHECK(ps3.view().title == "Nothing to download");
    ps3.go_to("Replace").press(Key::Ok).go_to("Download").press(Key::Ok).download();
    CHECK(ps3.files.files.at(gbZip).data == ps3.zip && ps3.files.files.at(gbGame).data == ps3.game);
}

TEST(search_only_playable_consoles) {
    Ps3 ps3;
    ps3.site.games = {{11, "Alpha", "snes", {{111, "alpha.sfc", 1000}}}, {12, "Alpha Two", "ps3", {{121, "alpha.pkg", 1000}}},
                      {13, "Alpha Three", "ps2", {{131, "alpha.iso", 1000}}}};
    ps3.start().press(Key::Search).type("Alpha");
    CHECK(ps3.view().title == "All consoles, search: Alpha" && ps3.view().total == 2 && ps3.view().detail == "2 games");
    CHECK(ps3.site.count("&platform_ids=2&platform_ids=1&search_term=Alpha") == 1 && ps3.site.count("platform_ids") == 1);
    // The setting is for the next search: an open one keeps its games and its numbers.
    const View before = ps3.view();
    ps3.press(Key::Left).press({Key::Down, Key::Down, Key::Right}).go_to("Show all").press({Key::Ok, Key::Left, Key::Up, Key::Up, Key::Right});
    CHECK(ps3.view() == before && ps3.site.count("/api/roms?") == 1);
    ps3.press(Key::Search);
    CHECK(ps3.view().keyboard && ps3.view().keyboard->title == "Search all consoles");
    ps3.type("Alpha");
    CHECK(ps3.view().total == 3 && ps3.site.count("/api/roms?") == 2 && ps3.site.count("platform_ids") == 1);

    // No console is left to ask for. That must not become a search over all.
    ps3.site.platforms = R"([{"id":9,"slug":"ps2","name":"PlayStation 2","rom_count":4}])";
    ps3.start().press(Key::Search).type("Alpha");
    CHECK(ps3.view().total == 3);
    ps3.press(Key::Left).press({Key::Down, Key::Down, Key::Right}).go_to("Show all").press({Key::Ok, Key::Left, Key::Up, Key::Up, Key::Right});
    const int asked = ps3.site.count("/api/roms?");
    ps3.press(Key::Search).type("Alpha");
    CHECK(ps3.view().cells.empty() && ps3.view().message == "No games found." && ps3.site.count("/api/roms?") == asked);

    // All that have games are playable, so a search needs no numbers.
    Ps3 other;
    other.site.platforms = R"([{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":2},{"id":9,"slug":"ps2","name":"PlayStation 2","rom_count":0}])";
    other.start().press(Key::Search).type("Alpha");
    CHECK(other.view().total == 1 && other.site.count("platform_ids") == 0);
}

TEST(parts_of_a_search_have_the_same_consoles) {
    Ps3 ps3;
    ps3.site.games = many_games(80);
    ps3.start().press(Key::Search).type("Game");
    ps3.press(Key::Left).press({Key::Down, Key::Down, Key::Right}).go_to("Show all").press({Key::Ok, Key::Left, Key::Up, Key::Up, Key::Right});
    for (int i = 0; i < 12; ++i) ps3.press(Key::Down);
    const int asked = ps3.site.count("/api/roms?");
    CHECK(asked == 4 && ps3.site.count("&platform_ids=2&platform_ids=1&") == asked);
}

// ---- Sorting

namespace {
const std::string sortFile = data + "/sort.txt";
// 60 games. The larger ones have the lower numbers.
std::vector<Game> smaller_and_smaller() {
    std::vector<Game> games = many_games(60);
    for (size_t i = 0; i < games.size(); ++i) games[i].files[0].size = 100000 - 1000 * i;
    std::ranges::rotate(games, games.begin() + 7);
    for (size_t i = 0; i < games.size(); ++i) games[i].name = (i < 30 ? "A" : "B") + std::to_string(100 + i);
    return games;
}
// Opens the card and chooses this row.
Ps3& sort_by(Ps3& ps3, const std::string& text) { return ps3.press(Key::Sort).go_to(text).press(Key::Ok); }
std::string last_list(Ps3& ps3) {
    std::string url;
    for (const rb::Request& request : ps3.site.asked)
        if (has(request.url, "/api/roms?")) url = request.url;
    return url;
}
}  // namespace

TEST(sort_card) {
    Ps3 ps3;
    open_games(ps3, smaller_and_smaller()).press({Key::Down, Key::Down, Key::Select, Key::Right, Key::Select});
    const View page = ps3.view();
    CHECK(label(page, Key::Sort) == "Sort" && page.under.empty());
    const int asked = requests(ps3);
    View card = ps3.press(Key::Sort).view();
    CHECK(card.kind == Kind::Card && card.title == "Sort by" && card.cursor == 0 && card.total == 6);
    std::vector<std::string> texts;
    for (const Row& row : card.rows) {
        texts.push_back(row.text);
        CHECK(row.tick == (row.text == "Name A-Z" ? rb::Tick::On : rb::Tick::Off));
    }
    CHECK((texts == std::vector<std::string>{"Name A-Z", "Name Z-A", "Newest added", "Largest first", "Release date", "Best rated"}));
    CHECK((card.keys == std::vector<std::pair<Key, std::string>>{{Key::Ok, "Choose"}, {Key::Back, "Back"}}));
    CHECK(card.under.size() == 1 && card.under.at(0) == page);  // the page below it stays as it was

    // Nothing else can be done meanwhile, and Circle changes nothing.
    ps3.press({Key::Left, Key::Right, Key::Select, Key::Search, Key::Downloads, Key::ChangeView, Key::NextLetter, Key::Sort});
    CHECK(ps3.view() == card);
    CHECK(ps3.press({Key::Down, Key::Down}).view().cursor == 2);
    CHECK(ps3.press(Key::Back).view() == page && requests(ps3) == asked && !ps3.files.files.contains(sortFile));

    sort_by(ps3, "Largest first");
    const View sorted = ps3.view();
    CHECK(sorted.kind == Kind::Library && sorted.title == "Super Nintendo" && sorted.cursor == 0 && sorted.first == 0);
    CHECK(at_cursor(sorted).id == 100 && sorted.cells.at(14).id == 114 && sorted.total == 60);
    CHECK(sorted.bar == page.bar && sorted.bar.starts_with("2 games, "));
    CHECK(has(last_list(ps3), "&order_by=fs_size_bytes&order_dir=desc&"));
    card = ps3.press(Key::Sort).view();
    CHECK(card.cursor == 3 && card.rows.at(3).tick == rb::Tick::On && card.rows.at(0).tick == rb::Tick::Off);
    ps3.press(Key::Back).press({Key::Select, Key::Down});
    CHECK(ps3.view().bar.starts_with("3 games, "));

    // Also the one that is chosen already.
    const int before = requests(ps3);
    sort_by(ps3, "Largest first");
    CHECK(ps3.view().cursor == 0 && ps3.view().first == 0 && requests(ps3) > before);
}

TEST(sort_inside_a_search_over_all_consoles) {
    Ps3 ps3;
    ps3.site.games = {{11, "Alpha", "snes", {{111, "alpha.sfc", 1000}}},
                      {12, "Alpha Two", "ps3", {{121, "alpha.pkg", 3000}}},
                      {13, "Beta", "snes", {{131, "beta.sfc", 9000}}},
                      {14, "Alpha Three", "snes", {{141, "three.sfc", 2000}}}};
    ps3.start().show_all_consoles().press(Key::Search).type("Alpha");
    const std::string title = ps3.view().title;
    CHECK(title == "All consoles, search: Alpha" && names(ps3.view()).size() == 3);
    sort_by(ps3, "Largest first");
    CHECK(ps3.view().title == title && label(ps3.view(), Key::Back) == "Home");
    CHECK((names(ps3.view()) == std::vector<std::string>{"Alpha Two", "Alpha Three", "Alpha"}));
    CHECK(ps3.view().cells.at(0).console == "PlayStation 3");
    CHECK(has(last_list(ps3), "&search_term=Alpha") && !has(last_list(ps3), "platform_ids"));
    CHECK(ps3.press(Key::Back).view().kind == Kind::Home);
}

TEST(a_selected_game_keeps_its_tick_in_another_order) {
    Ps3 ps3;
    ps3.site.games.at(1).files.at(0).size = 5000;
    ps3.serve();
    ps3.start().open_platform("Super Nintendo").press(Key::Select);
    CHECK(cell_of(ps3.view(), "Alpha").selected && !cell_of(ps3.view(), "Beta").selected);
    for (const char* order : {"Largest first", "Name Z-A", "Name A-Z"}) {
        sort_by(ps3, order);
        CHECK(ps3.view().cells.at(0).name == (order == std::string("Name A-Z") ? "Alpha" : "Beta"));
        CHECK(cell_of(ps3.view(), "Alpha").selected && !cell_of(ps3.view(), "Beta").selected);
    }
}

TEST(sorting_only_in_a_list_of_games) {
    Ps3 ps3;
    ps3.start();
    const auto nothing = [&] {
        CHECK(label(ps3.view(), Key::Sort).empty());
        const View before = ps3.view();
        CHECK(ps3.press(Key::Sort).view() == before);
    };
    nothing();
    ps3.press(Key::Left);
    nothing();
    ps3.press(Key::Right).open_platform("Super Nintendo").press(Key::Ok);
    CHECK(ps3.view().kind == Kind::Game);
    nothing();
    ps3.press({Key::Back, Key::Left});
    CHECK(ps3.view().inMenu);
    nothing();
    ps3.press(Key::Right).open_downloads();
    nothing();
}

TEST(sort_is_remembered) {
    const struct {
        std::string text, word, asked;
    } sorts[] = {{"Name Z-A", "name-down", "name&order_dir=desc"},        {"Newest added", "added", "created_at&order_dir=desc"},
                 {"Largest first", "largest", "fs_size_bytes&order_dir=desc"}, {"Release date", "released", "first_release_date&order_dir=desc"},
                 {"Best rated", "rated", "average_rating&order_dir=desc"}, {"Name A-Z", "name-up", "name&order_dir=asc"}};
    Ps3 ps3;
    ps3.start();
    for (const auto& [text, word, asked] : sorts) {
        sort_by(ps3.open_platform("Super Nintendo"), text);
        CHECK(ps3.files.files.at(sortFile).data == word + "\n");
        CHECK(has(last_list(ps3), "&order_by=" + asked + "&"));
        ps3.start();
        for (const char* console : {"PlayStation 3", "Super Nintendo"}) {
            ps3.open_platform(console);
            CHECK(has(last_list(ps3), "&order_by=" + asked + "&") && has(last_list(ps3), console[0] == 'P' ? "&platform_ids=1" : "&platform_ids=2"));
            ps3.press(Key::Back);
        }
        ps3.press(Key::Search).type("Alpha");
        CHECK(has(last_list(ps3), "&order_by=" + asked + "&") && has(last_list(ps3), "&search_term=Alpha"));
        CHECK(row(ps3.press(Key::Sort).view(), text).tick == rb::Tick::On);
        ps3.press({Key::Back, Key::Back});
    }
    const auto is_by_name = [&] {
        CHECK(has(last_list(ps3), "&order_by=name&order_dir=asc&") && ps3.view().message.empty());
        CHECK(ps3.press(Key::Sort).view().cursor == 0);
    };
    for (const std::string damaged : {"", "added", "adde", "added\nx", "ADDED\n", "a line that is much longer than any of them\n"}) {
        ps3.files.files[sortFile] = {damaged, 0, true};
        ps3.start().open_platform("Super Nintendo");
        is_by_name();
    }
    ps3.files.files[sortFile] = {"added\n", 6, true};
    for (const bool throws : {false, true}) {
        fail_on(ps3, "read", 1, throws, {}, sortFile);
        ps3.start().open_platform("Super Nintendo");
        is_by_name();
    }
    ps3.files.files.erase(sortFile);
    ps3.start().open_platform("Super Nintendo");
    is_by_name();
}

TEST(a_sort_that_cannot_be_written_is_used_until_the_app_closes) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo");
    fail_on(ps3, "write_atomic", 1, false, {}, sortFile);
    sort_by(ps3, "Name Z-A");
    CHECK(!ps3.files.files.contains(sortFile) && at_cursor(ps3.view()).name == "Beta" && ps3.view().message.empty());
    ps3.press(Key::Back).open_platform("Super Nintendo");
    CHECK(at_cursor(ps3.view()).name == "Beta");
}

TEST(letters_only_by_name) {
    Ps3 ps3;
    open_games(ps3, smaller_and_smaller());
    CHECK(ps3.view().letters == "AB" && !ps3.view().fromZ);
    sort_by(ps3, "Largest first");
    CHECK(ps3.view().letters.empty() && ps3.view().letter == 0 && label(ps3.view(), Key::NextLetter).empty());
    CHECK(has(last_list(ps3), "with_char_index=false"));
    ps3.press({Key::Down, Key::Right});
    const View before = ps3.view();
    CHECK(ps3.press({Key::NextLetter, Key::PreviousLetter}).view() == before);

    sort_by(ps3, "Name Z-A");
    CHECK(ps3.view().letters == "BA" && ps3.view().fromZ && ps3.view().letter == 'B' && label(ps3.view(), Key::NextLetter) == "Letter");
    CHECK(at_cursor(ps3.view()).name == "B159" && at_cursor(ps3.press(Key::NextLetter).view()).name == "A129");
    CHECK(ps3.view().letter == 'A' && at_cursor(ps3.press(Key::PreviousLetter).view()).name == "B159");
}

TEST(sort_during_loading) {
    Ps3 ps3;
    open_games(ps3, smaller_and_smaller());
    keys_only(ps3, Key::Next, 3);
    Held held(ps3);
    for (const Key key : {Key::Sort, Key::Down, Key::Ok}) ps3.app->key(key);
    CHECK(ps3.view().kind == Kind::Library && ps3.view().waiting && ps3.view().cells.empty());
    held.release();
    CHECK(ps3.view().waiting && ps3.view().cells.empty());  // the old order's answer came, and was dropped
    ps3.settle();
    CHECK(ps3.view().cursor == 0 && at_cursor(ps3.view()).name == "B159" && ps3.view().cells.at(1).name == "B158");
}

// What was asked for before the card was opened: a summary never comes under the player's fingers, and a refused sign-in
// closes the card.
TEST(what_comes_while_the_card_is_open) {
    Ps3 ps3;
    ps3.start().open_platform("Super Nintendo").press(Key::Select);
    for (const Key key : {Key::Downloads, Key::Sort}) ps3.app->key(key);
    ps3.settle();
    CHECK(ps3.view().kind == Kind::Card && ps3.view().title == "Sort by");
    CHECK(ps3.press(Key::Back).view().title == "Ready to download");

    ps3.press({Key::Back, Key::Sort});
    ps3.site.replies["/api/roms?"] = {401, "{}"};
    ps3.press(Key::Ok);
    CHECK(ps3.view().kind == Kind::Pairing && ps3.view().under.empty());

    Ps3 refused;
    refused.files.files[data + "/reminded.txt"] = {"1", 1, true};
    refused.start().open_platform("Super Nintendo").press({Key::Ok, Key::Downloads, Key::Back, Key::Back, Key::Sort});
    CHECK(refused.view().kind == Kind::Card);
    refused.downloads.next = {FetchEnd::Unauthorized};
    refused.download();
    CHECK(refused.view().kind == Kind::Pairing);
}

// ---- The options card

namespace {

using Options = std::vector<std::pair<std::string, std::string>>;  // text and detail
const std::string toRemove = "Remove from the list", toPage = "Open the game's page", deletes = "deletes what has arrived";
Options options(const View& card) {
    CHECK(card.kind == Kind::Card);
    Options found;
    for (const Row& row : card.rows) found.emplace_back(row.text, row.detail);
    return found;
}
// On the card or the page: does this in each second while Alpha is downloaded.
void during_a_download(Ps3& ps3, const std::function<void(size_t sent)>& look) {
    ps3.downloads.beforeSink = [&ps3, look](size_t sent) {
        ++ps3.clock;
        ps3.app->tick();
        look(sent);
    };
}
const std::string alphaAddress = rb::file_address(origin, 11, 111, "alpha.sfc");
Ps3& open_page(Ps3& ps3) { return ps3.press(Key::Search).go_to(toPage).press(Key::Ok); }

}  // namespace

TEST(options_card) {
    Ps3 ps3;
    ps3.start().press(Key::Downloads);
    CHECK(ps3.press(Key::Search).view().kind == Kind::Downloads);  // without a game
    start_all(ps3);
    const View page = ps3.view();
    CHECK(label(page, Key::Search) == "Options" && page.under.empty());
    const View card = ps3.press(Key::Search).view();
    CHECK(card.title == "Alpha" && card.cursor == 0 && card.total == 3 && card.message.empty());
    CHECK((options(card) == Options{{"Pause", ""}, {toPage, ""}, {toRemove, ""}}));  // waiting: nothing has arrived
    CHECK((card.keys == std::vector<std::pair<Key, std::string>>{{Key::Ok, "Choose"}, {Key::Back, "Close"}}));
    CHECK(card.under.size() == 1 && card.under.at(0) == page);

    // Nothing else can be done meanwhile, and Circle changes nothing.
    ps3.press({Key::Left, Key::Right, Key::Select, Key::Search, Key::Downloads, Key::ChangeView, Key::NextLetter, Key::Sort});
    CHECK(ps3.view() == card);
    CHECK(ps3.press(Key::Down).press(Key::Back).view() == page);

    ps3.press({Key::Down, Key::Search});
    CHECK(ps3.view().title == "Beta" && ps3.view().cursor == 0);
}

TEST(the_first_row_of_the_card_does_what_x_does) {
    const auto alpha = [](const Ps3& ps3) { return row(ps3.view(), "Alpha").detail; };
    Ps3 ps3;
    start_all(ps3).press({Key::Search, Key::Ok});
    CHECK(ps3.view().kind == Kind::Downloads && ps3.view().detail == "1 paused, 1 to go" && has(alpha(ps3), "Paused"));
    ps3.press(Key::Search);
    CHECK((options(ps3.view()) == Options{{"Resume", ""}, {toPage, ""}, {toRemove, ""}}));
    CHECK(ps3.press(Key::Ok).view().detail == "2 to go");

    // With all of them paused, only this one goes on.
    ps3.press({Key::Select, Key::Search, Key::Ok});
    CHECK(ps3.view().detail == "1 paused, 1 to go" && alpha(ps3) == "Waiting, 1000 B");

    ps3.downloads.refuses[alphaAddress] = FetchEnd::Missing;
    CHECK(ps3.download().view().detail == "1 needs attention, 1 paused");
    ps3.press(Key::Search);
    CHECK((options(ps3.view()) == Options{{"Try again", ""}, {toPage, ""}, {toRemove, ""}}));
    ps3.downloads.refuses.clear();
    keys_only(ps3, Key::Ok);
    CHECK(ps3.view().message == "Asking the server about Alpha");
    CHECK(ps3.settle().download().view().detail == "1 ready, 1 paused");

    ps3.go_to("Alpha").press(Key::Search);
    CHECK(ps3.view().title == "Alpha" && (options(ps3.view()) == Options{{toPage, ""}, {toRemove, ""}}));
}

TEST(the_card_says_what_remove_deletes) {
    Ps3 ps3;
    ps3.site.games.resize(1);
    start_all(ps3).press(Key::Search);
    std::vector<std::string> said;
    during_a_download(ps3, [&](size_t sent) {
        said.push_back(row(ps3.view(), toRemove).detail);
        if (sent == 400) ps3.app->key(Key::Ok);  // Pause
    });
    ps3.download();
    CHECK(said.front().empty() && said.at(1) == deletes && said.back() == deletes);
    ps3.press(Key::Search);
    CHECK((options(ps3.view()) == Options{{"Resume", ""}, {toPage, ""}, {toRemove, deletes}}));
    ps3.press({Key::Down, Key::Down, Key::Ok});
    CHECK(ps3.view().title == "Remove Alpha?" && ps3.view().cursor == 0);
    CHECK(ps3.press(Key::Ok).view().kind == Kind::Downloads && ps3.view().rows.size() == 1);  // Keep it
    ps3.remove().go_to("Remove it").press(Key::Ok).download();
    CHECK(ps3.view().rows.empty());
    CHECK(std::ranges::none_of(ps3.files.files, [](const auto& file) { return has(file.first, "alpha"); }));
}

TEST(card_follows_the_queue) {
    // Finished while the card is open: the cursor stays on its row when that is still there.
    for (const int down : {0, 1, 2}) {
        Ps3 ps3;
        start_all(ps3).press(Key::Search);
        for (int i = 0; i < down; ++i) ps3.press(Key::Down);
        const std::string before = on_row(ps3.view()).text;
        during_a_download(ps3, [&](size_t) { CHECK(ps3.view().title == "Alpha"); });
        ps3.download();
        CHECK(ps3.view().title == "Alpha" && ps3.view().kind == Kind::Card);
        CHECK((options(ps3.view()) == Options{{toPage, ""}, {toRemove, ""}}));
        CHECK(on_row(ps3.view()).text == (before == "Pause" ? toPage : before));
        // Alpha has another place in the list now, and the choice is still for it.
        CHECK(ps3.view().under.at(0).rows.at(0).text == "Beta");
        ps3.press(Key::Back).remove();
        CHECK(ps3.view().rows.size() == 1 && ps3.view().rows.at(0).text == "Beta");
    }
    {
        Ps3 ps3;  // a failure
        ps3.downloads.refuses[alphaAddress] = FetchEnd::Missing;
        start_all(ps3).press(Key::Search).download();
        CHECK(ps3.view().kind == Kind::Card && options(ps3.view()).at(0).first == "Try again" && ps3.view().cursor == 0);
    }
    {
        // The queue has it finished already, but the player still sees "Pause".
        Ps3 ps3;
        ps3.site.games.resize(1);
        start_all(ps3).press(Key::Search);
        ps3.app->work(Worker::Downloads);
        CHECK(options(ps3.view()).at(0).first == "Pause");
        ps3.app->key(Key::Ok);
        CHECK(ps3.settle().view().kind == Kind::Downloads && ps3.view().detail == "1 ready");
    }
}

// Another game brings the same licence, so its download takes over from the one of only the licence.
TEST(card_closes_when_its_download_is_gone) {
    const std::string licence = licencePath.substr(licencePath.rfind('/') + 1);
    for (const bool pressed : {false, true}) {
        Ps3 ps3;
        put(ps3, packageFile, "old");
        put(ps3, data + "/reminded.txt", "1\n");
        ps3.site.games = {{31, "Pack", "ps3", {{311, "base.pkg", 3000}, {312, licence, 16}}},
                          {32, "Pack two", "ps3", {{321, "other.pkg", 3000}, {322, licence, 16}}}};
        ps3.serve();
        ps3.downloads.refuses[rb::file_address(origin, 31, 312, licence)] = FetchEnd::Missing;
        ps3.start().open_platform("PlayStation 3").press({Key::Ok, Key::Ok}).download();
        CHECK(ps3.view().detail == "1 needs attention");
        ps3.press({Key::Back, Key::Back, Key::Right, Key::Ok});
        CHECK(ps3.view().title == "Pack two");
        keys_only(ps3, {Key::Ok, Key::Left, Key::Down, Key::Right, Key::Search});  // it starts while the card is open
        CHECK(ps3.view().kind == Kind::Card && ps3.view().title == "Pack (licence)");
        ps3.settle();
        if (pressed) ps3.press(Key::Ok);  // before the card has followed: it was for the other one, so nothing is done
        else ps3.pass(2);
        CHECK(ps3.view().kind == Kind::Downloads && ps3.view().rows.size() == 1 && ps3.view().rows.at(0).text == "Pack two");
        CHECK(ps3.view().rows.at(0).detail == "Waiting, 2.9 KB");
    }
}

TEST(page_of_a_game_opens_and_circle_comes_back_to_downloads) {
    Ps3 ps3;
    start_all(ps3).press(Key::Down).press(Key::Search).go_to(toPage);
    keys_only(ps3, Key::Ok);
    View page = ps3.view();  // at once, with what the queue knows
    CHECK(page.kind == Kind::Game && page.title == "Beta" && page.waiting && page.message == "Loading the game");
    CHECK(page.rows.at(0).text == "In your downloads" && page.rows.at(1) == (Row{.text = "Console", .detail = "Super Nintendo", .kind = RowKind::Fact}));
    CHECK(page.cells.at(0).cover == "/covers/12.png");
    page = ps3.settle().view();
    CHECK(page.kind == Kind::Game && page.title == "Beta" && !page.waiting && page.message.empty());
    CHECK(row(page, "Goes to").detail == "/dev_hdd0/ROMS/snes" && row(page, "beta.sfc").detail == "1000 B");
    CHECK(ps3.site.count("/api/roms/12") == 1);

    ps3.press(Key::Back);
    CHECK(ps3.view().title == "Downloads" && on_row(ps3.view()).text == "Beta");
    CHECK(ps3.press(Key::Back).view().kind == Kind::Library && ps3.view().cells.size() == 2);  // where Downloads was opened
    CHECK(ps3.view().cells.at(0).selected == false && ps3.view().cursor == 1);

    // Start and the row of the download go back too.
    for (const Key key : {Key::Downloads, Key::Ok}) {
        ps3.press(Key::Downloads).go_to("Beta");
        CHECK(open_page(ps3).view().kind == Kind::Game);
        CHECK(ps3.press(key).view().title == "Downloads" && on_row(ps3.view()).text == "Beta");
        CHECK(ps3.press(Key::Downloads).view().kind == Kind::Library);
    }
}

TEST(the_page_from_downloads_leaves_the_other_pages_as_they_were) {
    Ps3 ps3;  // over the page of another game
    ps3.files.files[data + "/reminded.txt"] = {"1", 1, true};
    ps3.start().open_platform("Super Nintendo").press({Key::Ok, Key::Ok, Key::Downloads});
    CHECK(ps3.view().title == "Alpha");
    ps3.press({Key::Back, Key::Right, Key::Ok});
    const View beta = ps3.view();
    CHECK(beta.title == "Beta");
    ps3.open_downloads().download();
    CHECK(open_page(ps3).view().title == "Alpha" && ps3.view().message == onPs3 && ps3.view().cells.at(0).onThisPs3);
    ps3.press(Key::Back);
    CHECK(ps3.view().title == "Downloads" && ps3.view().rows.size() == 1);
    ps3.press(Key::Back);
    CHECK(ps3.view().title == "Beta" && ps3.view().rows == beta.rows && ps3.view().cursor == beta.cursor);
    CHECK(ps3.press(Key::Back).view().kind == Kind::Library && ps3.view().cells.at(0).onThisPs3);

    Ps3 home;  // over the consoles, before they are there
    start_alpha(home).press(Key::Ok).download();  // paused
    home.site.nets["https://"] = rb::Net::Offline;
    home.start().site.nets.clear();
    keys_only(home, {Key::Ok, Key::Downloads, Key::Search, Key::Down, Key::Ok});
    CHECK(home.settle().view().title == "Alpha" && home.view().message.empty() && home.view().kind == Kind::Game);
    CHECK(home.press(Key::Back).view().title == "Downloads");
    CHECK(home.press(Key::Back).view().kind == Kind::Home && home.view().tiles.size() == 2);

}

TEST(the_menu_marks_where_a_page_came_from) {
    Ps3 ps3;
    start_all(ps3).press({Key::Downloads, Key::Ok});
    CHECK(ps3.view().kind == Kind::Game && ps3.view().title == "Beta" && ps3.view().place == 0);  // opened from the library
    ps3.press({Key::Back, Key::Downloads}).go_to("Alpha");
    const View page = open_page(ps3).view();
    CHECK(page.kind == Kind::Game && page.title == "Alpha" && page.place == 1 && !page.inMenu);

    // The menu starts there. The page stays while Settings is open.
    ps3.press(Key::Left);
    CHECK(ps3.view().inMenu && ps3.view().place == 1 && ps3.view().title == "Alpha");
    CHECK(ps3.press(Key::Right).view() == page);
    CHECK(ps3.press({Key::Left, Key::Down}).view().title == "Settings" && ps3.view().place == 2);
    CHECK(ps3.press({Key::Up, Key::Right}).view() == page);

    // Home shows what was open there, and Downloads is then the list again.
    ps3.press({Key::Left, Key::Up});
    CHECK(ps3.view().inMenu && ps3.view().place == 0 && ps3.view().kind == Kind::Library && ps3.view().cells.size() == 2);
    ps3.press(Key::Down);
    CHECK(ps3.view().inMenu && ps3.view().place == 1 && ps3.view().kind == Kind::Downloads);

    // Start opens the list from the menu, and from Settings with the way back there.
    open_page(ps3.press(Key::Right)).press({Key::Left, Key::Downloads});
    CHECK(ps3.view().kind == Kind::Downloads && !ps3.view().inMenu);
    open_page(ps3).press({Key::Left, Key::Down, Key::Right, Key::Downloads});
    CHECK(ps3.view().kind == Kind::Downloads && ps3.view().place == 1);
    CHECK(ps3.press(Key::Back).view().title == "Settings");
}

namespace {
const std::initializer_list<Key> toAlphasPage = {Key::Left, Key::Down, Key::Right, Key::Search, Key::Down, Key::Ok};  // from another page
bool on_alphas_page(const View& view) { return view.kind == Kind::Game && view.title == "Alpha" && !view.waiting; }
// Alpha waits in Downloads, and the library is open, with the cursor on it.
Ps3& with_alpha_waiting(Ps3& ps3) {
    put(ps3, data + "/reminded.txt", "1\n");
    ps3.start().open_platform("Super Nintendo").press({Key::Ok, Key::Ok, Key::Downloads, Key::Back});
    CHECK(ps3.view().kind == Kind::Library && badge(ps3.view()) == 1);
    return ps3;
}
}  // namespace

TEST(a_download_is_not_lost_when_a_page_opens_from_downloads) {
    Ps3 ps3;
    with_alpha_waiting(ps3).press({Key::Right, Key::Ok});
    CHECK(ps3.view().title == "Beta");
    keys_only(ps3, Key::Ok);
    CHECK(ps3.view().waiting && badge(ps3.view()) == 1);
    keys_only(ps3, toAlphasPage);
    CHECK(ps3.view().title == "Alpha" && badge(ps3.view()) == 1);
    CHECK(on_alphas_page(ps3.settle().view()) && badge(ps3.view()) == 2);  // it starts without moving the player
    CHECK(ps3.press({Key::Back, Key::Down}).view().rows.size() == 2 && on_row(ps3.view()).text == "Beta");
    CHECK(ps3.press(Key::Downloads).view().title == "Beta" && ps3.view().rows.at(0).text == "In your downloads");
}

TEST(a_summary_is_not_lost_when_a_page_opens_from_downloads) {
    Ps3 ps3;
    with_alpha_waiting(ps3).press({Key::Right, Key::Select});
    keys_only(ps3, Key::Downloads);
    CHECK(ps3.view().waiting);
    keys_only(ps3, {Key::Left, Key::Left, Key::Down, Key::Right, Key::Search, Key::Down, Key::Ok});
    CHECK(on_alphas_page(ps3.settle().view()) && badge(ps3.view()) == 1);  // not over the page of another game
    CHECK(is_summary(ps3.press(Key::Back).view()));
    CHECK(ps3.press(Key::Ok).view().title == "Downloads" && ps3.view().rows.size() == 2);
    CHECK(ps3.press(Key::Downloads).view().kind == Kind::Library && !ps3.view().cells.at(1).selected);
}

// The same for what is asked on the page from Downloads, when the player leaves it through the menu.
TEST(a_request_from_a_page_from_downloads_is_not_lost) {
    for (const bool arrived : {false, true}) {
        Ps3 ps3;
        start_all(ps3).download().go_to("Alpha");
        CHECK(open_page(ps3).view().rows.at(0).text == "Download again");
        keys_only(ps3, {Key::Ok, Key::Left});
        if (arrived) ps3.settle();
        CHECK(ps3.view().title == "Alpha" && ps3.view().inMenu);
        keys_only(ps3, Key::Up);
        CHECK(ps3.settle().view().kind == Kind::Library && ps3.view().inMenu);
        ps3.press({Key::Down, Key::Right});
        CHECK(has(all_text(ps3.view()), "Replace the games"));
        CHECK(ps3.press(Key::Back).view().title == "Downloads");
        CHECK(ps3.press(Key::Back).view().title == "Downloads" && ps3.view().inMenu);  // asked only once
    }
    // Circle is still the way to change one's mind.
    Ps3 ps3;
    start_all(ps3).download().go_to("Alpha");
    keys_only(open_page(ps3), {Key::Ok, Key::Back});
    CHECK(ps3.settle().view().kind == Kind::Downloads && ps3.press(Key::Down).view().kind == Kind::Downloads);
}

TEST(two_requests_wait_for_each_other_in_downloads) {
    Ps3 ps3;
    with_alpha_waiting(ps3).download().press({Key::Right, Key::Select});
    keys_only(ps3, Key::Downloads);  // Beta
    keys_only(ps3, {Key::Left, Key::Left, Key::Down, Key::Right, Key::Search, Key::Ok});
    CHECK(on_alphas_page(ps3.settle().view()) && ps3.view().rows.at(0).text == "Download again");
    keys_only(ps3, {Key::Ok, Key::Left, Key::Up});
    ps3.settle().press({Key::Down, Key::Right});
    CHECK(is_summary(ps3.view()) && has(all_text(ps3.view()), "Download 1 game") && !has(all_text(ps3.view()), "Replace"));
    CHECK(has(all_text(ps3.press(Key::Back).view()), "Replace the games"));
    CHECK(ps3.press(Key::Back).view().title == "Downloads" && ps3.view().rows.size() == 1);
}

namespace {
// Alpha is finished, and its page is open from Downloads. Home has no consoles: the server couldn't be reached at the start.
Ps3& over_an_empty_home(Ps3& ps3) {
    start_all(ps3).download();
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.start();
    CHECK(ps3.view().kind == Kind::Home && ps3.view().tiles.empty() && !ps3.view().waiting);
    ps3.site.nets.clear();
    open_page(ps3.press(Key::Downloads).go_to("Alpha"));
    CHECK(on_alphas_page(ps3.view()) && ps3.view().rows.at(0).text == "Download again");
    return ps3;
}
bool asks_to_replace(const View& view) { return has(all_text(view), "Replace the games"); }
}  // namespace

TEST(a_kept_question_survives_an_empty_home) {
    for (const bool arrived : {false, true}) {
        for (const Key way : {Key::Up, Key::Downloads}) {  // from the menu to Home, or to the list
            Ps3 ps3;
            keys_only(over_an_empty_home(ps3), {Key::Ok, Key::Left});
            if (arrived) ps3.settle();
            CHECK(on_alphas_page(ps3.view()) == arrived && ps3.view().inMenu);
            keys_only(ps3, way);
            ps3.settle();
            if (way == Key::Up) ps3.press({Key::Down, Key::Right});
            CHECK(asks_to_replace(ps3.view()));
            CHECK(ps3.press(Key::Back).view().title == "Downloads");
            CHECK(ps3.press(Key::Downloads).view().kind == Kind::Home && ps3.view().tiles.size() == 2);
            if (check::failed) std::printf("  arrived %d, %s\n", arrived, way == Key::Up ? "to Home" : "with Start");
        }
    }
}

TEST(a_kept_question_survives_another_try_of_home) {
    Ps3 ps3;
    over_an_empty_home(ps3).site.nets["https://"] = rb::Net::Offline;
    keys_only(ps3, {Key::Ok, Key::Left, Key::Up});
    ps3.settle().press(Key::Right);
    CHECK(ps3.view().kind == Kind::Home && ps3.view().tiles.empty() && label(ps3.view(), Key::Ok) == "Try again");
    ps3.site.nets.clear();
    CHECK(ps3.press(Key::Ok).view().tiles.size() == 2);
    CHECK(asks_to_replace(ps3.press(Key::Downloads).view()));
}

TEST(start_in_settings_loads_an_empty_home_too) {
    Ps3 ps3;
    over_an_empty_home(ps3).press({Key::Left, Key::Down, Key::Right, Key::Downloads});
    CHECK(ps3.view().kind == Kind::Downloads);
    ps3.press({Key::Left, Key::Up});
    CHECK(ps3.view().kind == Kind::Home && ps3.view().inMenu && ps3.view().tiles.size() == 2);
}

TEST(a_kept_request_ends_with_the_pairing) {
    const auto disconnect = [](Ps3& ps3) {
        keys_only(ps3, {Key::Left, Key::Down, Key::Right, Key::Down, Key::Down, Key::Down, Key::Down, Key::Down, Key::Down, Key::Ok, Key::Down, Key::Ok});
        CHECK(ps3.view().title == "Your RomM server");
    };
    const auto refused = [](Ps3& ps3) {
        ps3.downloads.next = {FetchEnd::Unauthorized};
        CHECK(ps3.download().view().kind == Kind::Pairing);
    };
    // The question is there already. It doesn't come back, also not after pairing with the same server.
    for (const bool byServer : {false, true}) {
        Ps3 ps3;
        with_alpha_waiting(ps3).press({Key::Right, Key::Select});
        keys_only(ps3, {Key::Downloads, Key::Left, Key::Left, Key::Down, Key::Right, Key::Search, Key::Down, Key::Ok});
        CHECK(on_alphas_page(ps3.settle().view()));
        if (byServer) refused(ps3);
        else disconnect(ps3);
        CHECK(ps3.settle().press(Key::Downloads).view().title == "Downloads" && ps3.view().rows.size() == 1);
        ps3.site.polls = {"approved"};
        ps3.press(Key::Downloads);
        if (!byServer) ps3.pair_with("romm.example.com");
        CHECK(ps3.pass(6).view().kind == Kind::Home && ps3.view().tiles.size() == 2);
        CHECK(ps3.press(Key::Downloads).view().title == "Downloads" && ps3.view().rows.size() == 1);
        if (check::failed) std::printf("  by the server: %d\n", byServer);
    }
    // The look is still under way.
    Ps3 ps3;
    with_alpha_waiting(ps3).press({Key::Right, Key::Ok});
    keys_only(ps3, Key::Ok);
    keys_only(ps3, toAlphasPage);
    disconnect(ps3);
    CHECK(ps3.settle().press(Key::Downloads).view().title == "Downloads" && ps3.view().rows.size() == 1);
}

TEST(a_finished_game_can_be_downloaded_again_from_its_page) {
    Ps3 ps3;
    start_all(ps3).download().go_to("Alpha");
    CHECK(open_page(ps3).view().rows.at(0).text == "Download again");
    ps3.press(Key::Ok).go_to("Replace").press(Key::Ok).go_to("Download 1 game").press(Key::Ok);
    CHECK(ps3.view().title == "Downloads" && ps3.view().detail == "1 ready, 1 to go" && on_row(ps3.view()).text == "Alpha");
    CHECK(ps3.press(Key::Back).view().kind == Kind::Library);
}

TEST(the_page_of_a_game_deleted_outside_the_app) {
    Ps3 ps3;
    start_alpha(ps3).download();
    ps3.files.files.erase(alphaFile);
    ps3.start().press(Key::Downloads);
    CHECK(open_page(ps3).view().rows.at(0).text == "Download" && ps3.view().message.empty() && !ps3.view().cells.at(0).onThisPs3);
}

TEST(a_page_that_cannot_be_loaded_says_why) {
    Ps3 ps3;
    start_all(ps3);
    ps3.site.games.erase(ps3.site.games.begin());
    open_page(ps3);
    CHECK(ps3.view().title == "Alpha" && ps3.view().message == "This game is no longer on the server." && !ps3.view().waiting);
    CHECK(ps3.pass(3).view().message == "This game is no longer on the server.");
    CHECK(ps3.press(Key::Back).view().title == "Downloads" && on_row(ps3.view()).text == "Alpha" && ps3.view().message.empty());
    ps3.site.replies["/api/roms/"] = {200, "<html>a page of the network</html>"};
    CHECK(open_page(ps3).view().message == "The server's answer couldn't be read.");
    ps3.press(Key::Back).site.replies.clear();
    ps3.site.nets["https://"] = rb::Net::Offline;
    CHECK(has(open_page(ps3).view().message, "can't be reached"));
    ps3.press(Key::Back).site.nets.clear();
    ps3.site.replies["/api/roms/"] = {401, "{}"};
    CHECK(has(open_page(ps3).view().title, "Sign in"));

    // Not signed in: there is nobody to ask. The page below stays, and so does the pairing.
    ps3.site.replies.clear();
    CHECK(ps3.press(Key::Downloads).view().title == "Downloads");
    open_page(ps3);
    CHECK(ps3.view().title == "This page can't be opened" && ps3.view().message == "Pair with RomM first.");
    CHECK(ps3.press(Key::Ok).view().title == "Downloads" && ps3.view().rows.size() == 2);
    ps3.site.polls = {"approved"};
    CHECK(ps3.press(Key::Downloads).pass(6).view().kind == Kind::Home);

    // The number means another game on another server.
    ps3.download();
    rb::save_account(ps3.files, {"https://other.example.com:443", oldToken, "device-7", std::string(32, 'a'), 40});
    ps3.start().press(Key::Downloads);
    open_page(ps3);
    CHECK(ps3.view().message == "This game is from another RomM server." && ps3.press(Key::Back).view().title == "Downloads");
}

TEST(going_back_before_the_page_is_loaded) {
    Ps3 ps3;
    start_all(ps3);
    keys_only(ps3, {Key::Search, Key::Down, Key::Ok});
    Held held(ps3);
    keys_only(ps3, Key::Ok);  // Open Downloads
    CHECK(ps3.view().title == "Downloads");
    held.release();
    CHECK(ps3.settle().view().title == "Downloads" && ps3.view().message.empty());
    CHECK(ps3.press(Key::Back).view().kind == Kind::Library && ps3.view().cells.size() == 2 && ps3.view().message.empty());
}

TEST(other_keys_as_before) {
    Ps3 ps3;
    ps3.site.games = many_games(3);
    ps3.serve();
    start_all(ps3);
    CHECK(label(ps3.view(), Key::Ok) == "Pause" && label(ps3.view(), Key::Select) == "Pause all");
    CHECK(ps3.press(Key::Ok).view().detail == "1 paused, 2 to go" && label(ps3.view(), Key::Ok) == "Resume");
    ps3.download();
    CHECK(label(ps3.view(), Key::ChangeView) == "Clear finished");
    CHECK(ps3.press(Key::ChangeView).view().detail == "1 paused" && ps3.view().kind == Kind::Downloads);
    CHECK(ps3.press(Key::Select).view().detail == "1 to go" && ps3.press(Key::Select).view().detail == "1 paused");
    CHECK(ps3.press(Key::Downloads).view().kind == Kind::Library);
}

TEST(what_comes_while_the_options_card_is_open) {
    Ps3 ps3;  // the answer to an earlier "Try again" waits
    ps3.site.games.resize(1);
    start_all(ps3);
    ps3.files.files[alphaFile] = {"old", 3, true};
    ps3.download();
    CHECK(ps3.view().detail == "1 needs attention");
    keys_only(ps3, {Key::Ok, Key::Search});
    CHECK(ps3.settle().view().kind == Kind::Card);
    CHECK(has(all_text(ps3.press(Key::Back).view()), "Replace the games"));

    Ps3 refused;
    start_all(refused).press(Key::Search);
    refused.downloads.next = {FetchEnd::Unauthorized};
    refused.download();
    CHECK(refused.view().kind == Kind::Pairing && refused.press(Key::Downloads).view().kind == Kind::Downloads);
}

// The page is there, or says why it isn't, and can be opened again.
TEST(a_page_from_downloads_without_memory) {
    for (int good = 0; good < 400; ++good) {
        Ps3 ps3;
        start_alpha(ps3);
        keys_only(ps3, {Key::Search, Key::Down, Key::Ok});
        try {
            const ShortMemory memory(good);
            for (int i = 0; i < 3; ++i) ps3.app->work(Worker::Jobs);
        } catch (const std::bad_alloc&) {
            CHECK(false);
        }
        ps3.settle();
        CHECK(ps3.view().title == "Alpha" && !ps3.view().waiting);
        if (!ps3.view().message.empty()) {
            CHECK(has(ps3.view().message, "out of memory") || has(ps3.view().message, "couldn't be loaded"));
            open_page(ps3.press(Key::Back));
        }
        CHECK(row(ps3.view(), "alpha.sfc").detail == "1000 B");
        if (check::failed) {
            std::printf("  allocation %d\n", good);
            break;
        }
    }
}

// ---- Short memory

namespace {

std::string whole_text(const View& view) {
    std::string text = all_text(view) + std::to_string(view.first + view.cursor) + (view.waiting ? " waiting" : "") +
                       (view.inMenu ? " in the menu" : "") + " at " + std::to_string(view.place) + (view.asList ? " as a list" : "") + "\n";
    for (const Row& row : view.rows) text += std::to_string(static_cast<int>(row.tick));
    for (const Cell& cell : view.cells) text += cell.selected ? "+" : "-";
    return text;
}

struct Scene {
    const char* name;
    std::function<void(Ps3&)> prepare;
    std::function<void(Ps3&)> act;  // only one call to App
    std::string between = {};  // part of a page that may be left when it is neither the one before nor the one after
};

// The main thread's calls: they may throw, but then all is as before, or done, and the same key works again.
void without_memory(const Scene& scene) {
    const auto ready = [&](Ps3& ps3) {
        ps3.site.games.push_back({13, "Gamma", "ps3", {{131, "Main.pkg", 5000}, {132, "Extra.pkg", 700}}});
        ps3.serve();
        ps3.files.write_atomic(data + "/reminded.txt", "1\n");
        ps3.start();
        scene.prepare(ps3);
    };
    Ps3 fine;
    ready(fine);
    const std::string before = whole_text(fine.view());
    scene.act(fine);
    fine.pass(2);
    const std::string after = whole_text(fine.view());
    CHECK(before != after);
    bool done = false;
    for (int good = 0; good < 3000 && !done; ++good) {
        Ps3 ps3;
        ready(ps3);
        bool threw = false;
        try {
            const ShortMemory memory(good);
            scene.act(ps3);
        } catch (const std::bad_alloc&) {
            threw = true;
        }
        done = !ShortMemory::failed();
        // Also right after it, and while the memory is still short.
        (void)ps3.view();
        try {
            const ShortMemory memory(good % 50);
            ps3.app->tick();
            (void)ps3.view();
        } catch (const std::bad_alloc&) {
        }
        ps3.pass(2);
        const std::string now = whole_text(ps3.view());
        const bool between = !scene.between.empty() && has(now, scene.between);
        if (now != after && !(threw && (now == before || between))) {
            std::printf("  %s, allocation %d%s:\n%s\n", scene.name, good, threw ? "" : ", which didn't throw", now.c_str());
            CHECK(false);
            return;
        }
        if (now != before) continue;
        scene.act(ps3);
        ps3.pass(2);
        if (whole_text(ps3.view()) != after) {
            std::printf("  %s, allocation %d, again:\n%s\n", scene.name, good, whole_text(ps3.view()).c_str());
            CHECK(false);
            return;
        }
    }
    if (!done) std::printf("  %s has no end\n", scene.name);
    CHECK(done);
}

const auto press_only = [](Key key) { return [key](Ps3& ps3) { ps3.app->key(key); }; };

}  // namespace

TEST(keys_without_memory_leave_nothing_half_done) {
    const auto snes = [](Ps3& ps3) { ps3.open_platform("Super Nintendo"); };
    const auto package = [](Ps3& ps3) { ps3.open_platform("PlayStation 3").press(Key::Ok); };
    const auto downloads = [](Ps3& ps3) {
        ps3.open_platform("Super Nintendo").press(Key::Ok).press(Key::Downloads);
    };
    const Scene scenes[] = {
        {"open a console", [](Ps3& ps3) { ps3.go_to_tile("Super Nintendo"); }, press_only(Key::Ok)},
        {"open a game", snes, press_only(Key::Ok)},
        {"select", snes, press_only(Key::Select)},
        {"as a list", snes, press_only(Key::ChangeView)},
        {"open the sort card", snes, press_only(Key::Sort)},
        {"sort", [=](Ps3& ps3) { snes(ps3); ps3.press({Key::Select, Key::Sort, Key::Down}); }, press_only(Key::Ok)},
        {"to Downloads", snes, press_only(Key::Downloads)},
        {"summary", [=](Ps3& ps3) { snes(ps3); ps3.press(Key::Select); }, press_only(Key::Downloads)},
        {"start two", [=](Ps3& ps3) { snes(ps3); ps3.select_games(2).press(Key::Downloads); }, press_only(Key::Ok)},
        {"search", [=](Ps3& ps3) { snes(ps3); ps3.press(Key::Search); }, [](Ps3& ps3) { ps3.app->text("Alpha"); }, "SNES"},
        {"end a search", [=](Ps3& ps3) { snes(ps3); ps3.press(Key::Search).type("Alpha"); }, press_only(Key::Back)},
        {"leave out", [=](Ps3& ps3) { package(ps3); ps3.go_to("Extra.pkg"); }, press_only(Key::Select)},
        {"download a game", package, press_only(Key::Ok)},
        {"pause", downloads, press_only(Key::Ok)},
        {"pause all", downloads, press_only(Key::Select)},
        {"options", downloads, press_only(Key::Search)},
        {"pause on the card", [=](Ps3& ps3) { downloads(ps3); ps3.press(Key::Search); }, press_only(Key::Ok), "Downloads"},
        {"ask to remove", [=](Ps3& ps3) { downloads(ps3); ps3.press({Key::Search, Key::Down, Key::Down}); }, press_only(Key::Ok)},
        {"remove", [=](Ps3& ps3) { downloads(ps3); ps3.remove().press(Key::Down); }, press_only(Key::Ok), "Downloads"},
        {"remove a finished one", [=](Ps3& ps3) { downloads(ps3); ps3.download().press({Key::Search, Key::Down}); }, press_only(Key::Ok), "Downloads"},
        {"open a game's page", [=](Ps3& ps3) { downloads(ps3); ps3.press({Key::Search, Key::Down}); }, press_only(Key::Ok), "Console|"},
        {"back to Downloads", [=](Ps3& ps3) { downloads(ps3); ps3.press({Key::Search, Key::Down, Key::Ok}); }, press_only(Key::Back), "Downloads"},
        {"from that page to Home", [=](Ps3& ps3) { downloads(ps3); ps3.press({Key::Search, Key::Down, Key::Ok, Key::Left}); }, press_only(Key::Up), "Downloads"},
        {"clear finished", [](Ps3& ps3) {
             ps3.open_platform("Super Nintendo").select_games(2).press({Key::Downloads, Key::Ok, Key::Down, Key::Ok}).download().press(Key::Down);
         }, press_only(Key::ChangeView)},
        {"settings", [](Ps3& ps3) { ps3.press({Key::Left, Key::Down}); }, press_only(Key::Down)},
        {"show all consoles", [](Ps3& ps3) { ps3.open_settings().go_to("Show all consoles"); }, press_only(Key::Ok)},
        {"delete zips", [](Ps3& ps3) { ps3.open_settings().go_to("Delete zips"); }, press_only(Key::Ok)},
        {"disconnect", [](Ps3& ps3) { ps3.ask_to_disconnect().press(Key::Down); }, press_only(Key::Ok), "Settings"},
        {"another address", [](Ps3& ps3) { ps3.ask_to_disconnect().press({Key::Down, Key::Ok, Key::Ok}); },
         [](Ps3& ps3) { ps3.app->text("romm.example.com"); }, "Server address"},
    };
    for (const Scene& scene : scenes) without_memory(scene);
}

TEST(seconds_without_memory_are_only_late) {
    const auto start = [](Ps3& ps3) {
        ps3.open_platform("Super Nintendo").press(Key::Ok).press(Key::Downloads);
        ps3.app->work(Worker::Downloads);  // finished, and the page doesn't know it yet
        ++ps3.clock;
    };
    const auto moved = [](Ps3& ps3) {
        ps3.open_platform("Super Nintendo").select_games(2).press({Key::Downloads, Key::Ok, Key::Down, Key::Ok, Key::Up});
        ps3.app->work(Worker::Downloads);  // the first one, which goes below the other now
        ++ps3.clock;
    };
    const auto refused = [](Ps3& ps3) {
        ps3.open_platform("Super Nintendo").press(Key::Ok).press(Key::Downloads);
        ps3.downloads.next = {FetchEnd::Unauthorized};
        ps3.app->work(Worker::Downloads);
        ++ps3.clock;
    };
    const auto pairing = [](Ps3& ps3) {
        ps3.ask_to_disconnect().press({Key::Down, Key::Ok}).pair_with("romm.example.com");
        ps3.site.polls = {"access_denied"};
        ps3.clock += 5;
    };
    const auto card = [=](Ps3& ps3) {
        ps3.open_platform("Super Nintendo").press(Key::Ok).press({Key::Downloads, Key::Search});
        ps3.app->work(Worker::Downloads);
        ++ps3.clock;
    };
    const auto tick = [](Ps3& ps3) { ps3.app->tick(); };
    without_memory({"the options of a game that finishes", card, tick, "Open the game's page"});
    without_memory({"a finished download", start, tick});
    without_memory({"a finished download that moves", moved, tick});
    without_memory({"a refused sign-in", refused, tick, "New code"});
    without_memory({"a poll", pairing, tick});
}

TEST(jobs_without_memory_never_throw) {
    for (int good = 0; good < 400; ++good) {
        Ps3 ps3;
        ps3.start().go_to_tile("Super Nintendo").app->key(Key::Ok);
        try {
            const ShortMemory memory(good);
            for (int i = 0; i < 5; ++i) {
                ps3.app->work(Worker::Jobs);
                ps3.app->work(Worker::Covers);
            }
        } catch (const std::bad_alloc&) {
            std::printf("  allocation %d\n", good);
            CHECK(false);
            return;
        }
        ps3.settle();
        if (has(ps3.view().message, "out of memory")) ps3.press(Key::Ok);
        CHECK(ps3.view().cells.size() == 2 && ps3.view().cursor == 0);
    }
}

// The memory runs out after the first game of two was added, and that one is ready before the player presses again.
TEST(a_batch_added_in_part_starts_nothing_twice) {
    int inPart = 0;
    bool done = false;
    for (int good = 0; good < 3000 && !done; ++good) {
        Ps3 ps3;
        ps3.files.write_atomic(data + "/reminded.txt", "1\n");
        ps3.start().open_platform("Super Nintendo").select_games(2).press(Key::Downloads);
        CHECK(ps3.view().title == "Ready to download");
        try {
            const ShortMemory memory(good);
            ps3.app->key(Key::Ok);
        } catch (const std::bad_alloc&) {
        }
        done = !ShortMemory::failed();
        ps3.download();
        const bool part = ps3.downloads.fetches.size() == 1;
        inPart += part;
        if (ps3.view().title == "Ready to download") ps3.press(Key::Ok);
        const std::string first = row(ps3.view(), "Alpha").detail;
        ps3.download();
        if (ps3.downloads.fetches.size() == 2 && (!part || first.starts_with("Ready"))) continue;
        std::printf("  allocation %d: %zu downloads, %s\n", good, ps3.downloads.fetches.size(), first.c_str());
        CHECK(false);
        return;
    }
    CHECK(done && inPart > 0);
}

// Another game is opened before the first one's size could be measured again.
TEST(a_left_out_package_counts_also_after_short_memory) {
    bool done = false;
    int late = 0;
    for (int good = 0; good < 3000 && !done; ++good) {
        Ps3 ps3;
        ps3.site.games = {{13, "Gamma", "ps3", {{131, "Main.pkg", 5000}, {132, "Extra.pkg", 700}}},
                          {14, "Zeta", "ps3", {{141, "One.pkg", 3000}, {142, "Two.pkg", 900}}}};
        ps3.start().open_platform("PlayStation 3").press({Key::Select, Key::Ok}).go_to("Extra.pkg");
        bool threw = false;
        try {
            const ShortMemory memory(good);
            ps3.app->key(Key::Select);
        } catch (const std::bad_alloc&) {
            threw = true;
        }
        done = !ShortMemory::failed();
        for (const Key key : {Key::Back, Key::Right, Key::Ok}) ps3.app->key(key);
        CHECK(ps3.view().title == "Zeta");
        ps3.go_to("Two.pkg").press({Key::Select, Key::Back});
        const std::string size = ps3.view().cells.at(0).size, bar = ps3.view().bar;
        CHECK(ps3.view().cells.at(1).size == "2.9 KB");
        ps3.press({Key::Left, Key::Ok});
        const bool out = row(ps3.view(), "Extra.pkg").tick == rb::Tick::Off;
        const std::string whole = out ? "4.9 KB" : "5.6 KB";
        late += threw && out;
        if (size == whole && has(bar, "1 game, " + whole)) continue;
        std::printf("  allocation %d: %s, %s\n", good, size.c_str(), bar.c_str());
        CHECK(false);
        return;
    }
    CHECK(done && late > 0);
}

// The server refused the old token, and the first run after the new sign-in has little memory.
TEST(a_new_sign_in_without_memory_is_not_refused) {
    bool done = false;
    for (int good = 0; good < 3000 && !done; ++good) {
        Ps3 ps3;
        ps3.downloads.next = {FetchEnd::Unauthorized};
        start_alpha(ps3).download();
        CHECK(has(ps3.view().title, "Sign in"));
        ps3.site.polls = {"approved"};
        ps3.pass(6);
        CHECK(ps3.view().kind == Kind::Home);
        try {
            const ShortMemory memory(good);
            ps3.app->work(Worker::Downloads);
        } catch (const std::bad_alloc&) {
            // From the test's own tick, in the wait for more memory.
        }
        done = !ShortMemory::failed();
        ps3.pass(2);
        CHECK(ps3.view().kind == Kind::Home);
        ps3.download().download();
        CHECK(ps3.view().kind == Kind::Home && ps3.files.files.contains("/dev_hdd0/ROMS/snes/alpha.sfc"));
        if (check::failed) {
            std::printf("  allocation %d\n", good);
            break;
        }
    }
    CHECK(done);
}

// ---- Making room

namespace {

const std::string stone = "/dev_hdd0/PS3ISO/Stone Valley.iso", river = "/dev_hdd0/PSPISO/River Kings.iso", cloud = "/dev_hdd0/salsads/Cloud Courier.nds";
const std::string brick = "/dev_hdd0/packages/Brick Harbor.pkg", lost = "/dev_hdd0/packages/Lost Lake.pkg", ironTide = "/dev_hdd0/PS3ISO/Iron Tide.iso";
const std::string again = "Can be downloaded again.", goneForGood = "Not in RomM: it would be gone for good.", notKnown = "It isn't known whether RomM has it.";

// Files that may go, and so little free space that Iron Tide (6400000 bytes) doesn't fit.
struct Crowded : Ps3 {
    // small: for a test that needs hundreds of them. Then Iron Tide has 100000 bytes, and both discs are needed on the page.
    explicit Crowded(bool small = false) {
        site.platforms = R"([{"id":1,"slug":"ps3","name":"PlayStation 3","rom_count":4},{"id":11,"slug":"nds","name":"Nintendo DS","rom_count":1},
            {"id":10,"slug":"psp","name":"PlayStation Portable","rom_count":1},{"id":2,"slug":"snes","name":"Super Nintendo","rom_count":2}])";
        site.games = {{1, "Iron Tide", "ps3", {{10, "Iron Tide.iso", small ? 100000ull : 6400000ull}}},
                      {2, "Lost Lake", "ps3", {{20, "Lost Lake.pkg", 2080000}}},
                      {3, "Stone Valley", "ps3", {{30, "Stone Valley.iso", 3840000}}},
                      {4, "Cloud Courier", "nds", {{40, "Cloud Courier.nds", 96000}}},
                      {5, "Other", "psp", {{50, "Other.iso", 2880000}}},
                      {6, "Amber Road", "snes", {{60, "Amber Road.sfc", 3200000}}}};
        serve();
        for (const Game& game : small ? std::vector<Game>{} : site.games) {  // serve leaves out what is as large as these
            static std::map<int, std::string> made;
            std::string& content = made[game.id];
            if (content.empty()) content = bytes(game.files[0].size, game.files[0].id);
            serve_as(game, content);
        }
        files.files[data + "/reminded.txt"] = {"1", 1, true};
        put(stone, a_disc(small ? 640000 : 3840000));
        put(river, a_disc(small ? 600000 : 3520000));
        put(brick, a_package({.size = small ? size_t{64000} : size_t{2048000}}));
        put(lost, a_package({.id = "UP9999-BLUS00002_00-MADEUPGAME000002", .size = small ? size_t{65000} : size_t{2080000}}));
        put(cloud, std::string(96000, 'n'));
        put("/dev_hdd0/game/BLUS00001/PARAM.SFO", a_sfo("BLUS00001"));
        put("/dev_hdd0/game/BLUS00001/USRDIR/EBOOT.BIN", "program");
        Ps3::start();  // so that its own files are there
        files.space = rb::spareBytes + (small ? 50000 : 1600000);
    }
    Crowded& start() { return Ps3::start(), *this; }
    Crowded& settle() { return Ps3::settle(), *this; }
    Crowded& pass(int seconds) { return Ps3::pass(seconds), *this; }
    Crowded& press(Key key) { return Ps3::press(key), *this; }
    Crowded& press(std::initializer_list<Key> keys) { return Ps3::press(keys), *this; }
    Crowded& download() { return Ps3::download(), *this; }
    Crowded& go_to(const std::string& text) { return Ps3::go_to(text), *this; }
    void put(const std::string& path, const std::string& content) { files.files[path] = {content, content.size(), true}; }
    bool holds(const std::string& path) const { return files.files.contains(path); }
    bool all_there() const { return holds(stone) && holds(river) && holds(brick) && holds(lost) && holds(cloud); }
    // From Home: the game's own page.
    Crowded& to_page(const std::string& console = "PlayStation 3", const std::string& name = "Iron Tide") {
        open_platform(console);
        for (int i = 0; i < 20 && view().cells.at(static_cast<size_t>(view().cursor)).name != name; ++i) press(Key::Right);
        press(Key::Ok);
        CHECK(view().kind == Kind::Game && view().title == name);
        return *this;
    }
    // The page that Download opens.
    Crowded& to_room() {
        to_page().press(Key::Ok);
        CHECK(view().kind == Kind::Room);
        return *this;
    }
    Crowded& tick(std::initializer_list<std::string> paths) {
        for (const std::string& path : paths) go_to(path.substr(path.rfind('/') + 1)).press(Key::Ok);
        return *this;
    }
    std::vector<std::string> ticked() const {
        std::vector<std::string> names;
        for (const Row& row : view().rows)
            if (row.tick == rb::Tick::On) names.push_back(row.text);
        return names;
    }
    // What downloads of so many bytes need besides what is free, with some for what the app writes itself.
    std::string more(uint64_t bytes) const { return rb::size_text(rb::spareBytes + rb::ownFileBytes + bytes - files.space); }
    // Yes to the open question.
    Crowded& agree() {
        go_to("Delete and download").press(Key::Ok);
        return *this;
    }
    std::string text(const std::string& path) const { return row(view(), path.substr(path.rfind('/') + 1)).note; }
    // What the queue may delete, as its file has it.
    bool in_queue(const std::string& path) const {
        const auto queue = files.files.find(queueFile);
        return queue != files.files.end() && has(queue->second.data, path);
    }
    std::string chosen() const { return view().cursor < 0 ? "" : view().rows.at(static_cast<size_t>(view().cursor)).text; }
};
std::string kb(uint64_t bytes) { return rb::size_text(bytes); }

}  // namespace

TEST(offered_when_it_doesnt_fit) {
    Crowded ps3;
    const View view = ps3.to_room().view();
    CHECK(view.title == "Make room" && view.detail == "Iron Tide needs " + ps3.more(6400000) + " more" && !view.waiting);
    CHECK(view.message == "Tick what may be deleted. It goes only when a download needs the space.");
    CHECK(view.rows.size() == 5 && view.rows.at(0).text == "Stone Valley.iso" && view.rows.at(0).detail == kb(3840000));
    CHECK(label(view, Key::Ok) == "Tick" && label(view, Key::Select) == "Continue" && label(view, Key::Back) == "Back" && view.keys.size() == 3);
    CHECK(view.bar == "1 GB free" && view.menu.size() == 3 && view.menu.at(static_cast<size_t>(view.place)).text == "Downloads");
    CHECK(ps3.downloads.fetches.empty() && !ps3.holds(queueFile));
    ps3.press(Key::Back);
    CHECK(ps3.view().title == "Iron Tide" && ps3.view().kind == Kind::Game && !ps3.holds(queueFile));
    // And not when it fits.
    ps3.files.space += 4800000;
    ps3.press(Key::Ok);
    CHECK(ps3.view().kind == Kind::Downloads && ps3.view().rows.size() == 1);
}

TEST(nothing_ticked_at_first) {
    Crowded ps3;
    ps3.to_room();
    for (const Row& row : ps3.view().rows) CHECK(row.tick == rb::Tick::Off);
    CHECK(ps3.view().space && ps3.view().space->percent == 0 && !ps3.view().space->enough);
    CHECK(ps3.view().space && ps3.view().space->ticked == "0 B ticked" && ps3.view().space->state == ps3.more(6400000) + " more needed");
    // Neither when it is opened again.
    ps3.tick({stone}).press({Key::Back, Key::Ok});
    CHECK(ps3.view().kind == Kind::Room && ps3.ticked().empty());
}

TEST(words) {
    Crowded ps3;
    ps3.put("/dev_hdd0/PSXISO/Old Fort.iso", a_disc(2240000));
    ps3.to_room();
    CHECK(ps3.text(brick) == "Package of an installed game. The game stays. The package isn't in RomM.");
    CHECK(ps3.text(lost) == "Package, not installed. " + again);
    CHECK(ps3.text(stone) == "PlayStation 3 disc image. " + again);
    CHECK(ps3.text(river) == "PSP disc image. " + goneForGood);
    CHECK(ps3.text("Old Fort.iso") == "PlayStation disc image. " + goneForGood);
    CHECK(ps3.text(cloud) == "Nintendo DS game. " + again);
    CHECK(row(ps3.view(), "River").tone == rb::Tone::Warning && row(ps3.view(), "Stone").tone == rb::Tone::Plain);
    ps3.site.games.push_back({7, "Brick Harbor", "ps3", {{70, "Brick Harbor.pkg", 2048000}}});
    ps3.start().to_room();
    CHECK(ps3.text(brick) == "Package of an installed game. The game stays." && row(ps3.view(), "Brick").tone == rb::Tone::Plain);
}

TEST(continue_needs_enough) {
    Crowded ps3;
    ps3.to_room().press(Key::Select);
    CHECK(ps3.view().kind == Kind::Room && has(ps3.view().message, "Tick " + ps3.more(6400000) + " more to continue."));
    ps3.tick({stone});
    CHECK(!has(ps3.view().message, "to continue") && ps3.view().space->ticked == kb(3840000) + " ticked" && ps3.view().space->percent == 65);
    ps3.press(Key::Select);
    CHECK(ps3.view().kind == Kind::Room && has(ps3.view().message, "Tick " + ps3.more(2560000) + " more to continue."));
    CHECK(!ps3.holds(queueFile) && ps3.all_there());
    ps3.tick({river});
    CHECK(ps3.view().space->enough && ps3.view().space->state == "Enough space" && ps3.view().space->percent == 100);
    ps3.press(Key::Select);
    CHECK(ps3.view().title == "Delete 2 files?" && !ps3.holds(queueFile));
}

TEST(question_names_number_size_and_what_is_gone_for_good) {
    Crowded ps3;
    ps3.to_room().tick({stone, river, lost}).press(Key::Select);
    const View view = ps3.view();
    CHECK(view.title == "Delete 3 files?" && has(view.message, "3 files, " + kb(9440000)) && has(view.message, "can't be undone"));
    const std::string text = all_text(view);
    CHECK(has(text, "gone for good") && has(text, "River Kings.iso") && !has(text, "Stone Valley") && !has(text, "Lost Lake") && !has(text, "known"));
    CHECK(ps3.chosen() == "Go back" && view.rows.back().text == "Delete and download");
    // Without such a file it says nothing about it. One file has other words.
    ps3.press(Key::Ok).tick({river, lost, brick}).press(Key::Select);
    CHECK(ps3.view().title == "Delete 2 files?" && has(all_text(ps3.view()), "Brick Harbor.pkg"));
    Crowded other;
    other.files.space += 2560000;
    other.to_room().tick({stone}).press(Key::Select);
    CHECK(other.view().title == "Delete Stone Valley.iso?" && has(other.view().message, "1 file, " + kb(3840000)));
    CHECK(!has(all_text(other.view()), "gone for good") && other.view().rows.size() == 2);
}

TEST(the_first_view_of_a_question_warns) {
    // More files than fit below each other: the message says it, and both answers are there.
    for (const bool away : {false, true}) {
        Crowded ps3;
        for (int i = 10; i < 22; ++i) ps3.put("/dev_hdd0/PSPISO/Game " + std::to_string(i) + ".iso", a_disc(1600000));
        ps3.start().to_page();
        if (away) ps3.site.nets["https://"] = rb::Net::Offline;
        ps3.press(Key::Ok);
        for (int i = 10; i < 22; ++i) ps3.tick({"Game " + std::to_string(i)});
        const View view = ps3.press(Key::Select).view();
        CHECK(view.title == "Delete 12 files?");
        CHECK(has(view.message, away ? "12 aren't known to be in RomM and may be gone for good." : "12 aren't in RomM and would be gone for good."));
        CHECK(!has(view.message, away ? "would be gone" : "may be gone"));
        CHECK(ps3.chosen() == "Go back" && view.rows.back().text == "Delete and download");
    }
    const auto message = [](std::initializer_list<std::string> ticks) {
        Crowded ps3;
        ps3.files.space += 4480000;
        return ps3.to_room().tick(ticks).press(Key::Select).view().message;
    };
    CHECK(has(message({river}), " It isn't in RomM and would be gone for good."));
    CHECK(has(message({river, stone}), " 1 isn't in RomM and would be gone for good."));
    CHECK(!has(message({stone, lost}), "gone for good"));
    Crowded ps3;
    ps3.files.space += 4480000;
    ps3.start().to_page();
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.press(Key::Ok).tick({river}).press(Key::Select);
    CHECK(has(ps3.view().message, " It isn't known to be in RomM and may be gone for good."));
}

TEST(what_comes_while_the_question_is_open_changes_nothing) {
    const std::string other = "/dev_hdd0/PSPISO/New.iso";
    for (const auto& [server, looks] : {std::pair{true, false}, {true, true}, {false, false}, {false, true}}) {
        Crowded ps3;
        if (!server) {  // a download that ends meanwhile, so the drive is looked at again
            ps3.files.space += 3200000;
            ps3.start().to_page("Super Nintendo", "Amber Road").press(Key::Ok);
            CHECK(ps3.view().kind == Kind::Downloads);
            ps3.press({Key::Back, Key::Back, Key::Back}).to_page();
        } else {
            ps3.start().to_page();
        }
        if (server) ps3.site.nets["https://"] = rb::Net::Offline;
        ps3.press(Key::Ok).tick({stone, river}).press(Key::Select);
        const View asked = ps3.view();
        CHECK(asked.title == "Delete 2 files?");
        ps3.put(other, a_disc(1600000));
        ps3.site.nets.clear();
        if (server) ps3.pass(12);
        else ps3.download().pass(3);
        CHECK(ps3.view().title == asked.title && ps3.view().message == asked.message && ps3.view().rows == asked.rows && ps3.chosen() == "Go back");
        if (looks) {  // the page below has changed
            ps3.press(Key::Back);
            CHECK(ps3.view().kind == Kind::Room && has(all_text(ps3.view()), server ? again : "New.iso"));
            ps3.press(Key::Select);
        }
        ps3.agree().press(Key::Select).download();  // all paused, so that the ticks are only saved
        for (const std::string& path : {stone, river, brick, lost, cloud, other}) CHECK(ps3.in_queue(path) == (path == stone || path == river));
        CHECK(ps3.all_there());
    }
    // It comes, and yes follows without another look at the page. What was agreed to before stays agreed to.
    Crowded ps3;
    ps3.to_room().tick({stone, lost}).press(Key::Select).agree();
    ps3.press({Key::Downloads, Key::Back, Key::Back}).to_page("Super Nintendo", "Amber Road");
    ps3.clock += 4000;
    ps3.app->tick();
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.press(Key::Ok).tick({river, brick}).press(Key::Select);
    ps3.put(other, a_disc(1600000));
    ps3.site.nets.clear();
    ps3.pass(12);
    CHECK(ps3.view().title == "Delete 3 files?");
    ps3.agree().press(Key::Select).download();
    for (const std::string& path : {stone, river, brick, lost, cloud, other}) CHECK(ps3.in_queue(path) == (path != cloud && path != other));
}

TEST(enough_space_counts_the_queues_own_list) {
    // Hundreds of files, and just enough ticked.
    Crowded ps3;
    Game& game = ps3.site.games.at(0);
    game.files.clear();
    uint64_t bytes = 0;
    for (int i = 0; i < 500; ++i) {
        game.files.push_back({1000 + i, "Iron Tide, a part with a rather long name of its own, as sets of packages have, " + std::to_string(i) + ".pkg", 20000});
        bytes += 20000;
    }
    ps3.serve();
    ps3.files.space = rb::spareBytes + rb::ownFileBytes + bytes - 3840000 - 3520000;
    ps3.start().to_room().tick({stone, river});
    CHECK(ps3.view().space->enough);
    ps3.press(Key::Select).agree().download();
    CHECK(!ps3.holds(stone) && !ps3.holds(river) && !has(all_text(ps3.view()), "Not enough space"));
}

TEST(all_that_is_gone_for_good_can_be_read) {
    Crowded ps3;
    for (int i = 10; i < 40; ++i) ps3.put("/dev_hdd0/PSPISO/Game " + std::to_string(i) + ".iso", a_disc(1600000));
    ps3.to_room();
    for (int i = 10; i < 40; ++i) ps3.tick({"Game " + std::to_string(i)});
    ps3.press(Key::Select);
    CHECK(ps3.chosen() == "Go back" && has(ps3.view().message, "30 files"));
    std::set<std::string> seen;
    for (int i = 0; i < 40; ++i) {
        for (const Row& row : ps3.view().rows)
            if (has(row.text, "Game ")) seen.insert(row.text);
        ps3.press(Key::Up);
    }
    CHECK(seen.size() == 30 && has(all_text(ps3.view()), "gone for good"));
    ps3.press(Key::Ok);  // on a name
    CHECK(has(ps3.view().title, "Delete") && !ps3.holds(queueFile));
    // A held arrow and a page stop at the safe answer.
    for (int i = 0; i < 60; ++i) ps3.app->key(Key::Down, true);
    CHECK(ps3.chosen() == "Go back");
}

TEST(held_button_never_says_yes) {
    Crowded ps3;
    ps3.to_room().tick({stone, river});
    // Continue is still down, and so is an arrow from the list.
    ps3.app->key(Key::Select);
    for (const Key key : {Key::Select, Key::Down, Key::Next, Key::Ok, Key::Down, Key::Ok, Key::Right, Key::Ok}) {
        ps3.app->key(key, true);
        CHECK(ps3.chosen() == "Go back" && has(ps3.view().title, "Delete"));
    }
    ps3.press({Key::Next, Key::Next});  // a page isn't meant for one answer
    CHECK(ps3.chosen() == "Go back");
    // Nor does X, held since the tick.
    CHECK(!ps3.settle().holds(queueFile) && ps3.all_there());
    ps3.press(Key::Down);
    CHECK(ps3.chosen() == "Delete and download");
    ps3.app->key(Key::Ok, true);
    CHECK(!ps3.settle().holds(queueFile) && has(ps3.view().title, "Delete"));
    ps3.press(Key::Ok);
    CHECK(ps3.view().kind == Kind::Downloads && ps3.download().holds(ironTide) && !ps3.holds(stone));
}

TEST(these_fit_still_works) {
    const auto chosen = [](Crowded& ps3) {
        ps3.start().open_platform("PlayStation 3").select_games(3).press(Key::Downloads);
        CHECK(ps3.view().title == "Ready to download");
    };
    {
        Crowded ps3;
        ps3.files.files.erase(stone);
        ps3.files.files.erase(lost);
        ps3.files.space += 4480000;
        chosen(ps3);
        const std::string text = all_text(ps3.view());
        CHECK(text.find("Iron Tide", text.find("Not enough space")) < text.find("These fit"));
        CHECK(has(text, "These fit") && row(ps3.view(), "Make room").kind == RowKind::Plain);
        ps3.go_to("Download 2 games").press(Key::Ok);
        CHECK(ps3.view().kind == Kind::Downloads && ps3.view().rows.size() == 2 && ps3.holds(river));
        ps3.download().download();
        CHECK(ps3.holds(stone) && ps3.holds(lost) && !ps3.holds(ironTide) && ps3.holds(river) && ps3.holds(brick));
    }
    // All of them, with room made.
    Crowded ps3;
    ps3.files.files.erase(stone);
    ps3.files.files.erase(lost);
    ps3.files.space += 4480000;
    chosen(ps3);
    ps3.go_to("Make room").press(Key::Ok);
    CHECK(ps3.view().kind == Kind::Room && ps3.view().detail == "3 games need " + ps3.more(12320000) + " more");
    ps3.press(Key::Back);
    CHECK(ps3.view().title == "Ready to download");
    ps3.go_to("Make room").press(Key::Ok);
    ps3.put("/dev_hdd0/PSPISO/Big.iso", a_disc(4800000));
    ps3.press({Key::Back, Key::Ok}).tick({"Big.iso", river}).press(Key::Select).agree();
    CHECK(ps3.view().kind == Kind::Downloads && ps3.view().rows.size() == 3);
    ps3.download().download();
    CHECK(ps3.holds(stone) && ps3.holds(lost) && ps3.holds(ironTide) && !ps3.holds(river) && ps3.view().detail == "3 ready");
}

TEST(server_away_says_unknown) {
    Crowded ps3;
    ps3.start().to_page();
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.press(Key::Ok);
    CHECK(ps3.view().kind == Kind::Room && !has(all_text(ps3.view()), again) && !has(all_text(ps3.view()), "Lost Lake"));
    CHECK(ps3.text(stone) == "PlayStation 3 disc image. " + notKnown && ps3.text(river) == "PSP disc image. " + notKnown);
    CHECK(ps3.text(brick) == "Package of an installed game. The game stays. " + notKnown);
    ps3.tick({stone, river}).press(Key::Select);
    const std::string text = all_text(ps3.view());
    CHECK(has(text, "It isn't known whether RomM has") && has(text, "Stone Valley.iso") && has(text, "River Kings.iso") && !has(text, "again"));
    ps3.press(Key::Back);
    // It is asked again by itself, and what is ticked stays so.
    ps3.site.nets.clear();
    ps3.pass(12);
    CHECK(ps3.text(stone) == "PlayStation 3 disc image. " + again && ps3.text(river) == "PSP disc image. " + goneForGood);
    CHECK((ps3.ticked() == std::vector<std::string>{"Stone Valley.iso", "River Kings.iso"}) && has(all_text(ps3.view()), "Lost Lake"));
    const int asked = ps3.site.count("/api/roms?");
    CHECK(ps3.pass(30).site.count("/api/roms?") == asked);
}

TEST(what_is_ticked_goes_after_yes_only) {
    // The third one isn't needed.
    Crowded ps3;
    ps3.to_room().tick({stone, river, lost}).press(Key::Select).agree();
    CHECK(ps3.view().kind == Kind::Downloads && ps3.view().title == "Downloads" && ps3.all_there());
    ps3.download();
    CHECK(ps3.holds(ironTide) && !ps3.holds(stone) && !ps3.holds(river) && ps3.holds(lost) && ps3.holds(brick) && ps3.holds(cloud));
    CHECK(ps3.view().detail == "1 ready" && !ps3.in_queue(lost));
    // After "Go back", Circle in the question and leaving the page.
    for (const std::initializer_list<Key> keys : {std::initializer_list<Key>{Key::Ok}, {Key::Back}, {Key::Ok, Key::Back}, {Key::Back, Key::Back, Key::Downloads}}) {
        Crowded other;
        other.to_room().tick({stone, river}).press(Key::Select);
        CHECK(other.view().title == "Delete 2 files?");
        other.press(keys);
        other.download().download();
        CHECK(other.all_there() && !other.holds(ironTide) && !other.in_queue(stone));
    }
}

TEST(a_file_that_was_replaced_meanwhile_stays) {
    Crowded ps3;
    ps3.to_room().tick({stone, river}).press(Key::Select);
    ps3.put(stone, a_disc(3840001));
    ps3.agree().download();
    CHECK(ps3.all_there() && !ps3.holds(ironTide) && has(all_text(ps3.view()), "Not enough space"));
}

TEST(a_package_goes_and_its_game_stays) {
    Crowded ps3;
    ps3.files.space += 4160000;
    ps3.to_room().tick({brick}).press(Key::Select).agree().download();
    CHECK(ps3.holds(ironTide) && !ps3.holds(brick) && ps3.holds("/dev_hdd0/game/BLUS00001/USRDIR/EBOOT.BIN"));
}

TEST(the_page_is_there_at_once_and_leaving_it_stops_the_look) {
    Crowded ps3;
    for (int i = 10; i < 60; ++i) ps3.put("/dev_hdd0/PSPISO/Game " + std::to_string(i) + ".iso", a_disc(1280000));
    ps3.start().to_page();
    int looks = 0;
    ps3.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "read" || !has(path, "/PSPISO/Game ")) return;
        if (++looks != 3) return;
        const View view = ps3.view();
        CHECK(view.kind == Kind::Room && view.title == "Make room" && view.waiting && view.message == "Looking at the PS3's drive");
        CHECK(view.rows.empty() && !view.space && view.keys.size() == 1 && label(view, Key::Back) == "Back");
        for (const Key key : {Key::Ok, Key::Select, Key::Downloads}) ps3.app->key(key);  // nothing to tick yet
        CHECK(ps3.view().kind == Kind::Room);
        ps3.app->key(Key::Back);
        CHECK(ps3.view().title == "Iron Tide");
    };
    ps3.press(Key::Ok);
    CHECK(looks >= 3 && looks < 7 && ps3.view().title == "Iron Tide" && ps3.view().kind == Kind::Game);
    ps3.files.before = nullptr;
    CHECK(ps3.press(Key::Ok).view().rows.size() == 12 && ps3.view().total == 55);
}

TEST(keys_never_touch_the_drive_or_the_server) {
    Crowded ps3;
    ps3.to_room();
    const int calls = ps3.files.calls;
    const size_t asked = ps3.site.asked.size();
    for (const Key key : {Key::Ok, Key::Down, Key::Ok, Key::Select, Key::Back, Key::Up, Key::Ok, Key::Next, Key::Back}) ps3.app->key(key);
    ps3.app->tick();
    CHECK(ps3.files.calls == calls && ps3.site.asked.size() == asked);
}

TEST(nothing_is_written_while_the_list_is_worked_through) {
    Crowded ps3;
    ps3.start().to_page();
    std::vector<std::string> written;
    ps3.files.before = [&](std::string_view call, const std::string& path) {
        if (call != "read" && call != "size" && call != "exists" && !call.starts_with("list") && call != "free_bytes") written.push_back(path);
    };
    ps3.press(Key::Ok).pass(3);
    ps3.tick({stone, river, brick, brick}).press(Key::Select).press(Key::Back).pass(15);
    CHECK(ps3.ticked().size() == 2 && written.empty());
}

TEST(a_folder_that_cant_be_read_is_told) {
    Crowded ps3;
    ps3.start().to_page();
    ps3.files.before = [&](std::string_view call, const std::string& path) {
        if (call == "list" && has(path, "PSPISO")) ps3.files.failAt = ps3.files.calls + 1;
    };
    ps3.press(Key::Ok);
    CHECK(has(ps3.view().message, "couldn't be read") && ps3.view().rows.size() == 4 && !has(all_text(ps3.view()), "River"));
}

TEST(an_empty_list_says_why) {
    Crowded ps3;
    for (const std::string& path : {stone, river, brick, cloud}) ps3.files.files.erase(path);
    ps3.start().to_page();
    ps3.site.nets["https://"] = rb::Net::Offline;
    ps3.press(Key::Ok);
    CHECK(ps3.view().rows.empty() && has(ps3.view().message, "Nothing on this PS3 can go") && has(ps3.view().message, "RomM hasn't answered") && !ps3.view().waiting);
    CHECK(!ps3.view().space && label(ps3.view(), Key::Ok).empty() && label(ps3.view(), Key::Select).empty() && label(ps3.view(), Key::Back) == "Back");
    ps3.press({Key::Ok, Key::Select});
    CHECK(ps3.view().kind == Kind::Room && !ps3.holds(queueFile));
    ps3.files.files.erase(lost);
    ps3.site.nets.clear();
    ps3.pass(12);
    CHECK(ps3.press({Key::Back, Key::Ok}).view().rows.empty() && !has(ps3.view().message, "answered"));
}

TEST(earlier_ticks_are_shown_and_counted_once) {
    Crowded ps3;
    ps3.to_room().tick({stone, lost}).press(Key::Select).agree();
    ps3.press({Key::Downloads, Key::Back, Key::Back}).to_page("Super Nintendo", "Amber Road").press(Key::Ok);
    // Both downloads: 9600000, and 1600000 are free.
    CHECK(ps3.view().kind == Kind::Room && ps3.view().detail == "Your downloads need " + ps3.more(9600000) + " more");
    CHECK((ps3.ticked() == std::vector<std::string>{"Stone Valley.iso", "Lost Lake.pkg"}));
    CHECK(ps3.view().space->ticked == kb(5920000) + " ticked" && !ps3.view().space->enough);
    ps3.tick({river}).press(Key::Select).agree().download().download();
    CHECK(ps3.view().detail == "2 ready" && !ps3.holds(stone) && !ps3.holds(lost) && !ps3.holds(river) && ps3.holds(brick));
}

// Until the server has answered, a package that isn't installed can't be in the list, but it was agreed to before.
TEST(an_earlier_tick_waits_for_the_server) {
    for (const bool answers : {true, false}) {
        Crowded ps3;
        ps3.to_room().tick({stone, lost}).press(Key::Select).agree();
        ps3.press({Key::Downloads, Key::Back, Key::Back}).to_page("Super Nintendo", "Amber Road");
        ps3.clock += 4000;  // what is known about the server is too old by then
        ps3.app->tick();
        ps3.site.nets["https://"] = rb::Net::Offline;
        ps3.press(Key::Ok);
        CHECK(ps3.ticked() == std::vector<std::string>{"Stone Valley.iso"} && !has(all_text(ps3.view()), "Lost Lake"));
        ps3.tick({river, brick});
        if (answers) {
            ps3.site.nets.clear();
            ps3.pass(12);
            CHECK(ps3.ticked().size() == 4);
            ps3.tick({lost, brick});  // no longer
        }
        ps3.site.nets["https://"] = rb::Net::Offline;
        if (answers) {
            CHECK(ps3.press(Key::Select).view().kind == Kind::Room);  // not enough now
            continue;
        }
        ps3.press(Key::Select).agree();
        ps3.site.nets.clear();
        ps3.download().download();
        CHECK(ps3.view().detail == "2 ready");
    }
}

TEST(a_download_deletes_while_the_page_is_open) {
    Crowded ps3;
    ps3.to_room().tick({stone, river}).press(Key::Select).agree();
    ps3.press({Key::Downloads, Key::Back, Key::Back}).to_page("Super Nintendo", "Amber Road").press(Key::Ok);
    CHECK(ps3.ticked().size() == 2);
    ps3.download().pass(3);
    CHECK(ps3.view().kind == Kind::Room && !has(all_text(ps3.view()), "Stone Valley") && ps3.ticked().empty());
    CHECK(ps3.view().detail == "Amber Road needs " + ps3.more(3200000) + " more");
}

// What the server had when it was ticked can be gone from there by now, so that tick ends with the app.
TEST(back_to_the_page_after_a_restart) {
    for (const bool card : {false, true}) {
        Crowded ps3;
        ps3.files.space += 4160000;
        ps3.to_room().tick({lost}).press(Key::Select).agree();
        ps3.press(Key::Ok).download();  // paused, and saved
        CHECK(ps3.in_queue(lost));
        ps3.start().press({Key::Left, Key::Downloads, Key::Ok}).download();
        CHECK(ps3.holds(lost) && !ps3.holds(ironTide));
        CHECK(ps3.view().kind == Kind::Downloads && has(all_text(ps3.view()), "Not enough space"));
        if (card) ps3.press(Key::Search).go_to("Try again").press(Key::Ok);
        else ps3.press(Key::Ok);
        CHECK(ps3.view().kind == Kind::Room && ps3.view().detail == "Iron Tide needs " + ps3.more(6400000) + " more" && ps3.ticked().empty());
        ps3.tick({lost}).press(Key::Select).agree();
        CHECK(ps3.view().kind == Kind::Downloads && ps3.view().rows.size() == 1);
        ps3.download();
        CHECK(ps3.holds(ironTide) && !ps3.holds(lost) && ps3.view().detail == "1 ready");
    }
}

TEST(what_is_in_a_zip_counts) {
    Crowded ps3;
    const std::string zip = zip_of({{"Amber Road.sfc", std::string(6400000, 'g'), 8}});
    ps3.site.games.at(5).files = {{60, "Amber Road.zip", zip.size()}};
    ps3.serve_as(ps3.site.games.at(5), zip);
    ps3.files.space = rb::spareBytes + zip.size() - 1;
    ps3.start().to_page("Super Nintendo", "Amber Road").press(Key::Ok);
    // It isn't here yet, so nobody knows.
    CHECK(ps3.view().kind == Kind::Room && has(ps3.view().message, "estimated"));
    CHECK(ps3.view().detail == "Amber Road needs " + ps3.more(3 * zip.size()) + " more");
    ps3.press(Key::Back);
    // So it is never sure that a tick is enough, and the question says so too.
    ps3.press(Key::Ok);
    ps3.tick({stone});
    CHECK(ps3.view().space->state == "Probably enough space" && !ps3.view().space->enough && !has(all_text(ps3.view()), "Enough space"));
    ps3.press(Key::Select);
    CHECK(ps3.view().title == "Delete Stone Valley.iso?" && has(ps3.view().message, "only an estimate") && has(ps3.view().message, "tick more later"));
    ps3.press({Key::Back, Key::Back});
    // Once it is here its list says how much.
    ps3.files.space = rb::spareBytes + 1600000 + zip.size();
    ps3.press(Key::Ok).download();
    CHECK(has(all_text(ps3.view()), "Not enough space"));
    ps3.press(Key::Ok);
    CHECK(ps3.view().kind == Kind::Room && ps3.view().detail == "Amber Road needs " + ps3.more(6400000) + " more" && !has(ps3.view().message, "estimated"));
    ps3.tick({stone}).press(Key::Select);
    CHECK(ps3.view().kind == Kind::Room);
    ps3.tick({river});
    CHECK(ps3.view().space->state == "Enough space" && ps3.view().space->enough);
    CHECK(!has(ps3.press(Key::Select).view().message, "estimate"));
    ps3.agree().download();
    CHECK(ps3.view().detail == "1 ready" && ps3.holds("/dev_hdd0/ROMS/snes/Amber Road.sfc") && !ps3.holds(stone) && !ps3.holds(river));
}

TEST(the_reminder_comes_before_making_room) {
    Crowded ps3;
    ps3.files.files.erase(data + "/reminded.txt");
    ps3.start().to_page().press(Key::Ok);
    CHECK(has(ps3.view().message, "automatic power-off") && ps3.chosen() == "Make room");
    ps3.press(Key::Ok).tick({stone, river}).press(Key::Select).agree();
    CHECK(ps3.view().kind == Kind::Downloads && ps3.view().rows.size() == 1 && ps3.holds(data + "/reminded.txt"));
}

TEST(short_memory_while_making_room) {
    // Each step with the memory ending after each allocation: opening the page, a tick, Continue, and yes.
    for (int step = 0; step < 4; ++step) {
        bool done = false;
        int failures = 0;
        for (int good = 0; good < 6000 && !done; good += good < 300 ? 1 : 7) {
            Crowded ps3(true);
            ps3.start().to_page();
            if (step > 0) ps3.press(Key::Ok);
            if (step > 1) ps3.tick({stone, river});
            if (step == 2) CHECK(ps3.ticked().size() == 2);
            if (step == 3) ps3.press({Key::Select, Key::Down});
            {
                const ShortMemory memory(good);
                try {
                    ps3.app->key(step == 2 ? Key::Select : Key::Ok);
                    while (ps3.app->work(Worker::Jobs)) {}
                } catch (const std::exception&) {
                }
            }
            done = !ShortMemory::failed();
            failures += !done;
            ps3.settle();
            CHECK(ps3.all_there());
            if (step == 0) CHECK(ps3.ticked().empty() && !ps3.holds(queueFile));
            if (step == 1 && ps3.view().kind == Kind::Room) {
                // What is ticked is what the player sees.
                const bool ticked = !ps3.ticked().empty();
                CHECK(ps3.view().space->ticked == kb(ticked ? 640000 : 0) + " ticked");
            }
            if (step < 3) {
                ps3.download();
                CHECK(ps3.all_there() && !ps3.holds(ironTide) && !ps3.in_queue(stone));
                if (step == 0 && ps3.view().kind == Kind::Room) ps3.press(Key::Back);
            } else {
                // One disc is enough for the queue. The game and the ticks came to the queue together, or not at all.
                ps3.download();
                CHECK(ps3.holds(ironTide) ? !ps3.holds(stone) && ps3.holds(river) && ps3.holds(brick) : ps3.all_there());
                CHECK(ps3.holds(ironTide) || !ps3.in_queue(stone));
            }
            if (check::failed) {
                std::printf("  step %d, allocation %d\n", step, good);
                return;
            }
        }
        CHECK(done && failures > 0);
    }
}

// ---- With nothing to do

TEST(an_idle_app_leaves_the_drive_alone) {
    // All of the workers, for ten minutes: without downloads, with a finished one, with all paused, signed out by the server.
    for (int scene = 0; scene < 4; ++scene) {
        Ps3 ps3;
        ps3.start();
        if (scene > 0) start_alpha(ps3);
        if (scene == 2) ps3.press(Key::Select);
        if (scene == 3) ps3.downloads.next = {FetchEnd::Unauthorized};
        ps3.download().download();
        CHECK(ps3.downloads.fetches.size() == (scene % 2 == 1 ? 1u : 0u));
        const int calls = ps3.files.calls;
        for (int second = 0; second < 600; ++second) ps3.download();
        CHECK(ps3.files.calls == calls);
        if (check::failed) {
            std::printf("  scene %d\n", scene);
            break;
        }
    }
}

TEST_MAIN

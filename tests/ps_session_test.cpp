#include "ps_session_fixture.hpp"

TEST(native_tv_version_check_without_pairing) {
    fixture = {};
    rb::preview::Screens screens(true, false);
    for (auto k : {Button::Circle, Button::Down, Button::Down, Button::Down, Button::Cross, Button::Cross})
        screens.press(k);
    enter_address(screens, host());
    screens.press(Button::Options);
    rb::preview::ServerAddress server;
    CHECK(screens.take_check(server));
    screens.checked(rb::preview::heartbeat(server));
    CHECK(screens.check().state == rb::preview::CheckState::Ready && !screens.can_pair());
    rb::tv::Browser browser;
    rb::tv::Request job;
    CHECK(!browser.start(screens) && !browser.take(job, 100));
    CHECK(fixture.sends == 1);
}

TEST(native_tv_pair_browse_and_disconnect) {
    Trip t;
    t.pair();
    CHECK(t.v.tiles.size() == 2 && std::string_view(t.v.tiles[0].name) == "PS4 shelf");
    t.press(Button::Right);
    t.press(Button::Square);
    fixture.substitute(503);
    t.step(Action::Shelves);
    CHECK(t.v.cursor == 1 && !t.v.message.empty() && t.v.tiles.size() == 2);
    t.press(Button::Square);
    t.step(Action::Shelves);
    CHECK(t.v.cursor == 1 && t.v.message.empty() && t.v.tiles.size() == 2);
    t.press(Button::Cross);
    t.step(Action::List);
    CHECK(t.v.cells.size() == 1 && std::string_view(t.v.cells[0].size) == "13 GB");
    t.press(Button::Cross);
    t.step(Action::Details);
    CHECK(t.v.kind == Kind::Game && t.v.rows.size() == 4);
    CHECK(std::string_view(t.v.rows[2].detail) == "Missing" && std::string_view(t.v.rows[3].detail) == "Other file");
    t.press(Button::Circle);
    t.press(Button::Circle);
    CHECK(t.v.cursor == 1);
    t.press(Button::Circle);
    t.press(Button::Circle);
    CHECK(t.v.kind == Kind::Home && !fixture.revoked);
    t.disconnect();
}

TEST(native_tv_home_shortcuts) {
    for (bool ps5 : {false, true}) {
        Trip t(ps5);
        t.pair();
        t.press(Button::Down);
        t.press(Button::Cross);
        t.step(Action::List);
        CHECK(t.v.total == 10 + ps5 && t.v.order == rb::tv::newestOrder);
        CHECK(std::string_view(t.v.title) == "Recently added");
        t.press(Button::R1);
        t.step(Action::List);
        CHECK(t.v.first == 8 && t.v.cells.size() == 2 + ps5);
        t.press(Button::Square);
        CHECK(t.v.selected == 1);
        t.press(Button::Circle);
        t.press(Button::Down);
        t.press(Button::Cross);
        CHECK(t.v.kind == Kind::Downloads && t.v.total == 1);
        t.press(Button::Square);
        t.press(Button::Circle);
        CHECK(t.v.kind == Kind::Home && !t.v.selected);
        t.press(Button::Up);
        t.press(Button::Up);
        t.press(Button::Cross);
        t.step(Action::List);
        CHECK(t.v.order == 0 && std::string_view(t.v.title) == "PS4 shelf");
        t.press(Button::Circle);
        t.disconnect();
    }
}

TEST(native_tv_local_favorites) {
    Trip t;
    t.pair();
    t.press(Button::Cross);
    t.step(Action::List);
    t.press(Button::Cross);
    t.step(Action::Details);
    const auto sends = fixture.sends;
    t.press(Button::Triangle);
    CHECK(t.v.favorite && t.v.favorites == 1 && fixture.sends == sends);
    t.press(Button::Circle);
    t.press(Button::Circle);
    for (int i = 0; i < 3; ++i) t.press(Button::Down);
    t.press(Button::Cross);
    t.step(Action::List);
    CHECK(t.v.favoritesPage && t.v.cells.size() == 1 && t.v.cells[0].id == 400);
    t.press(Button::Cross);
    t.step(Action::Details);
    CHECK(t.v.favorite);
    t.press(Button::Triangle);
    t.press(Button::Circle);
    CHECK(t.v.favoritesPage && !t.v.total && t.v.cursor == -1);
    t.press(Button::Circle);
    t.disconnect();
    CHECK(!t.v.favorites);
}

TEST(native_tv_paging_and_search) {
    for (bool ps5 : {false, true}) {
        Trip t(ps5);
        t.pair();
        CHECK(t.v.tiles.size() == 1 + ps5);
        t.press(Button::Cross);
        t.step(Action::List);
        CHECK(t.v.total == 10 && t.v.cells.size() == 8);
        t.press(Button::R1);
        t.step(Action::List);
        CHECK(t.v.first == 8 && t.v.cells.size() == 2);
        t.press(Button::Down);
        t.press(Button::Cross);
        t.step(Action::Details);
        CHECK(std::string_view(t.v.title) == "Winter Hill");
        t.press(Button::Circle);
        CHECK(t.v.cursor == 1 && t.v.first == 8);
        t.press(Button::L1);
        t.step(Action::List);
        CHECK(!t.v.first);
        CHECK(t.v.starts.size() > 1);
        t.press(Button::R2);
        CHECK(t.v.cursor == t.v.starts[1]);
        t.press(Button::L2);
        CHECK(t.v.cursor == 0);
        t.press(Button::View);
        t.press(Button::Down);
        CHECK(t.v.grid && t.v.cursor == 4);
        t.press(Button::Down);
        t.step(Action::List);
        CHECK(t.v.grid && t.v.first == 8);
        t.press(Button::View);
        t.press(Button::Up);
        t.step(Action::List);
        CHECK(!t.v.grid && t.v.cursor == 7);
        t.press(Button::Sort);
        t.press(Button::Down);
        t.press(Button::Circle);
        CHECK(t.v.sorting == -1 && t.v.order == 0 && !t.browser.busy());
        for (int i = 1; i <= 6; ++i) {
            t.press(Button::Sort);
            if (i == 6) for (int j = 0; j < 5; ++j) t.press(Button::Up);
            else t.press(Button::Down);
            t.press(Button::Cross);
            t.step(Action::List);
            CHECK(t.v.order == i % 6 && t.v.cursor == 0);
            CHECK(fixture.url.find(std::string("order_by=") + rb::tv::orders[i % 6].field) != fixture.url.npos);
            CHECK(t.v.starts.empty() == (i >= 2 && i <= 5));
        }
        for (auto k : {Button::Triangle, Button::Cross, Button::Down, Button::Right, Button::Right,
                       Button::Right, Button::Cross, Button::Options}) t.press(k);
        t.step(Action::List);
        CHECK(t.v.total == 1 && std::string_view(t.v.cells[0].name) == "Amber Sky");
        t.press(Button::Circle);
        for (auto k : {Button::Triangle, Button::Cross, Button::Down, Button::Right, Button::Right,
                       Button::Right, Button::Cross, Button::Options}) t.press(k);
        t.step(Action::List);
        CHECK(t.v.total == 1 + ps5);
        CHECK((fixture.url.find("platform_ids=45") != fixture.url.npos) == ps5);
        t.press(Button::Sort);
        t.press(Button::Down);
        t.press(Button::Cross);
        t.step(Action::List);
        CHECK(std::string_view(t.v.cells[0].name) == "Amber Sky");
        t.press(Button::Circle);
        t.disconnect();
    }
}

TEST(native_tv_refresh_selected_files) {
    Trip t;
    t.pair();
    t.press(Button::Right);
    t.press(Button::Cross);
    t.step(Action::List);
    t.press(Button::Square);
    t.press(Button::Options);
    t.press(Button::Cross);
    t.press(Button::Circle);
    t.step(Action::CheckFile);
    CHECK(!t.browser.busy() && std::string_view(t.v.rows[0].text) == "Base.PKG");
    t.press(Button::Cross);
    fixture.substitute(503);
    t.step(Action::CheckFile);
    CHECK(std::string_view(t.v.rows[0].detail).find("Retry") != std::string_view::npos);
    fixture.substitute(200, R"({"id":501,"name":"Changed","platform_id":45,"platform_slug":"ps5","missing_from_fs":false,
        "files":[{"id":902,"file_name":"Update.pkg","missing_from_fs":false,"file_size_bytes":1234}]})");
    t.step(Action::CheckFile);
    CHECK(std::string_view(t.v.message).starts_with("0 of 2"));
    t.press(Button::Cross);
    t.step(Action::CheckFile);
    t.step(Action::CheckFile);
    CHECK(std::string_view(t.v.message).starts_with("2 of 2"));
    t.press(Button::Circle);
    t.press(Button::Circle);
    t.disconnect();
}

TEST(native_tv_recent_pages) {
    Trip t;
    static rb::tv::PageCache pages;
    t.browser.cache(pages);
    t.pair();
    t.press(Button::View);
    t.press(Button::Down);
    t.press(Button::Cross);
    t.step(Action::List);
    CHECK(t.v.kind == Kind::Card && t.browser.busy());
    t.press(Button::Circle);
    t.step(Action::List);
    CHECK(!t.browser.busy() && pages.count == 1);
    t.press(Button::Cross);
    t.step(Action::List);
    t.step(Action::List);
    CHECK(pages.count == 2);
    t.press(Button::Circle);
    t.press(Button::Cross);
    CHECK(t.v.kind == Kind::Library && t.v.total == 10 && t.browser.busy());
    fixture.substitute(503);
    t.step(Action::List);
    CHECK(t.v.cells.size() == 8 && !t.v.message.empty());
    t.press(Button::Cross);
    t.step(Action::Details);
    t.press(Button::Circle);
    t.press(Button::Cross);
    CHECK(t.v.kind == Kind::Game && t.browser.busy());
    t.step(Action::Details);
    t.press(Button::Circle);
    t.press(Button::Circle);
    t.press(Button::View);
    for (int i = 0; i < 3; ++i) t.press(Button::Down);
    t.press(Button::Cross);
    t.press(Button::Circle);
    CHECK(pages.count == 3);
    t.press(Button::Cross);
    t.press(Button::Square);
    CHECK(!pages.count);
    t.press(Button::Circle);
    t.press(Button::Cross);
    t.step(Action::List);
    CHECK(pages.count == 1);
    t.press(Button::Circle);
    t.disconnect();
    CHECK(!pages.count);
}

TEST(native_tv_cross_page_selection) {
    Trip t;
    t.pair();
    t.press(Button::Cross);
    t.step(Action::List);
    t.press(Button::Square);
    CHECK(t.v.selected == 1 && t.v.cells[0].chosen == 1);
    t.press(Button::R1);
    t.step(Action::List);
    t.press(Button::Square);
    t.press(Button::Circle);
    t.press(Button::Right);
    t.press(Button::Cross);
    t.step(Action::List);
    t.press(Button::Square);
    CHECK(t.v.selected == 4 && t.v.cells[0].chosen == 2);
    t.press(Button::Cross);
    t.step(Action::Details);
    CHECK(t.v.rows[0].chosen && t.v.rows[1].chosen && !t.v.rows[2].chosen);
    t.press(Button::Square);
    t.press(Button::Down);
    t.press(Button::Down);
    t.press(Button::Square);
    CHECK(t.v.selected == 3 && !t.v.rows[2].chosen);
    t.press(Button::Options);
    CHECK(t.v.kind == Kind::Downloads && t.v.total == 3);
    CHECK(std::string_view(t.v.detail) == "3 selected   /   11 GB");
    t.press(Button::Down);
    t.press(Button::Square);
    CHECK(t.v.total == 2);
    t.press(Button::Circle);
    t.press(Button::Circle);
    CHECK(t.v.selected == 2 && t.v.cells[0].chosen == 1);
    t.press(Button::Circle);
    t.disconnect();
}

TEST(native_tv_cancel_while_approval_arrives) {
    Trip t;
    t.step(Action::Start);
    t.now = 105;
    CHECK(t.browser.tick(t.now));
    t.step(Action::Poll);
    rb::tv::Request job;
    CHECK(t.browser.tick(110) && t.browser.take(job, 110));
    t.press(Button::Circle);
    CHECK(t.v.qr.empty() && t.v.rows.empty());
    auto approved = t.session.perform(job);
    CHECK(approved.result == Result::Ok);
    t.browser.accept(approved, 110);
    t.disconnect();
}

TEST(native_tv_expiry_backoff_and_rejection) {
    Trip t;
    t.step(Action::Start);
    CHECK(t.browser.tick(105));
    t.now = 105;
    fixture.substitute(429);
    t.step(Action::Poll);
    CHECK(!t.browser.tick(114) && t.browser.tick(115));
    t.now = 115;
    fixture.substitute(-1);
    t.step(Action::Poll);
    CHECK(t.v.kind == Kind::Pairing && !t.browser.tick(124));
    CHECK(t.browser.tick(700) && t.v.qr.empty());
    t.step(Action::Disconnect);
    CHECK(!fixture.revoked && t.v.kind == Kind::Rows && !t.v.message.empty());
    t.press(Button::Circle);
    CHECK(!t.browser.active());
    Trip denied;
    denied.step(Action::Start);
    CHECK(denied.browser.tick(105));
    fixture.substitute(400, R"({"detail":"access_denied"})");
    denied.step(Action::Poll);
    CHECK(denied.v.qr.empty() && denied.v.rows.empty() && !denied.browser.tick(130));
}

TEST(native_tv_invalid_pairing_and_rng_failure) {
    Trip t;
    fixture.randomFails = true;
    const int before = fixture.sends;
    t.step(Action::Start);
    CHECK(t.v.qr.empty() && fixture.sends == before);
    Trip bad;
    fixture.substitute(201, R"({"device_code":"private_device_code_1234567890123456789","user_code":"ABCD2345",
        "verification_path":"/pair/device","verification_path_complete":"https://other.example/pair/device?user_code=ABCD2345",
        "expires_in":600,"interval":5})");
    bad.step(Action::Start);
    CHECK(bad.v.qr.empty() && !bad.v.message.empty() && !bad.browser.tick(200));
}

TEST(native_tv_rejects_extra_permissions) {
    Trip t;
    t.step(Action::Start);
    CHECK(t.browser.tick(105));
    fixture.substitute(200, R"({"id":41,"access_token":"rmm_made-up","device_id":"device-7",
        "scopes":["platforms.read","roms.read","roms.write"]})");
    t.step(Action::Poll);
    CHECK(fixture.revoked == 1 && t.v.qr.empty() && !t.browser.busy());
}

TEST(native_tv_invalid_game_and_revoked_token) {
    Trip t(false);
    t.pair();
    t.press(Button::Cross);
    t.step(Action::List);
    t.press(Button::Down);
    t.press(Button::Cross);
    fixture.substitute(200, R"({"id":401,"name":"Foreign","platform_id":45,"platform_slug":"ps5","missing_from_fs":false,"files":[]})");
    t.step(Action::Details);
    CHECK(t.v.kind == Kind::Library && t.v.cursor == 1 && !t.v.message.empty());
    t.press(Button::R1);
    fixture.substitute(503);
    t.step(Action::List);
    CHECK(t.v.cursor == 1 && !t.v.first);
    t.press(Button::Cross);
    fixture.substitute(401);
    t.step(Action::Details);
    CHECK(t.v.cells.empty() && t.v.who.empty() && t.v.qr.empty() && !t.v.message.empty());
    t.press(Button::Circle);
    CHECK(!t.browser.active());
}

TEST(native_tv_disconnect_failure_clears_session) {
    Trip t;
    t.pair();
    t.press(Button::Circle);
    t.press(Button::Square);
    fixture.substitute(503);
    t.step(Action::Disconnect);
    CHECK(t.v.who.empty() && fixture.revoked == 1 && !t.v.message.empty());
    CHECK(t.session.perform({Action::Shelves}).result == Result::SignedOut);
    t.press(Button::Circle);
    CHECK(!t.browser.active());
}

TEST(native_tv_file_pages_and_no_package) {
    Trip t;
    t.pair();
    t.press(Button::Cross);
    t.step(Action::List);
    t.press(Button::Cross);
    std::string body = R"({"id":400,"name":"Alpine Lake","platform_id":44,"platform_slug":"ps4","missing_from_fs":true,"files":[)";
    for (int i = 0; i < 9; ++i) {
        if (i) body += ",";
        body += R"({"file_name":"Part.pkg","file_size_bytes":123,"missing_from_fs":false})";
    }
    body += "]}";
    fixture.substitute(200, body);
    t.step(Action::Details);
    CHECK(t.v.total == 9 && t.v.rows.size() == 8 && std::string_view(t.v.detail) == "Game missing");
    t.press(Button::R1);
    fixture.substitute(200, body);
    t.step(Action::Details);
    CHECK(t.v.first == 8 && t.v.rows.size() == 1 && std::string_view(t.v.rows[0].detail) == "Missing");
    t.press(Button::L1);
    fixture.substitute(200, body);
    t.step(Action::Details);
    CHECK(t.v.first == 0 && t.v.cursor == 0);
    t.press(Button::Circle);
    t.press(Button::Circle);
    t.disconnect();
}

TEST(native_tv_expired_in_flight_and_disconnect_retry) {
    Trip t;
    t.step(Action::Start);
    t.now = 105;
    CHECK(t.browser.tick(t.now));
    t.step(Action::Poll);
    rb::tv::Request job;
    CHECK(t.browser.tick(110) && t.browser.take(job, 110));
    CHECK(t.browser.tick(700));
    CHECK(t.v.qr.empty() && t.v.rows.empty());
    t.browser.accept(t.session.perform(job), 701);
    CHECK(t.browser.take(job, 701) && job.action == Action::Disconnect);
    t.browser.worker_failed();
    CHECK(!t.v.message.empty());
    t.press(Button::Cross);
    t.step(Action::Disconnect);
    CHECK(fixture.revoked == 1 && !t.v.message.empty());
    t.press(Button::Circle);
    CHECK(!t.browser.active());
}

TEST(native_tv_rejects_incomplete_and_oversized_responses) {
    Trip t;
    t.pair();
    for (const auto& bad : {std::string(R"({"items":[],"total":0} trailing)"), std::string(2097153, ' ')}) {
        t.press(Button::Cross);
        fixture.substitute(200, bad);
        t.step(Action::List);
        CHECK(t.v.kind == Kind::Home && !t.v.message.empty());
    }
    t.disconnect();
}

TEST(native_tv_package_statuses) {
    Trip t;
    t.pair();
    t.press(Button::Cross);
    fixture.substitute(200, R"({"total":5,"items":[
        {"id":1,"platform_id":44,"platform_slug":"ps4","name":"None","missing_from_fs":false,"files":[]},
        {"id":2,"platform_id":44,"platform_slug":"ps4","name":"Manual","missing_from_fs":false,
         "files":[{"file_name":"guide.pdf","file_size_bytes":42,"missing_from_fs":false}]},
        {"id":3,"platform_id":44,"platform_slug":"ps4","name":"Missing","missing_from_fs":false,
         "files":[{"file_name":"disc.PKG","file_size_bytes":42,"missing_from_fs":true}]},
        {"id":4,"platform_id":44,"platform_slug":"ps4","name":"Empty","missing_from_fs":false,
         "files":[{"file_name":"empty.pkg","file_size_bytes":0,"missing_from_fs":false}]},
        {"id":5,"platform_id":44,"platform_slug":"ps4","name":"Mixed","missing_from_fs":false,
         "files":[{"file_name":"disc.PkG","file_size_bytes":1024,"missing_from_fs":false},
                  {"file_name":"bonus.pkg","file_size_bytes":200,"missing_from_fs":true}]}
    ]})");
    t.step(Action::List);
    CHECK(t.v.cells.size() == 5);
    CHECK(std::string_view(t.v.cells[0].size) == "No files listed");
    CHECK(std::string_view(t.v.cells[1].size) == "No .pkg listed");
    CHECK(std::string_view(t.v.cells[2].size) == "Package missing");
    CHECK(std::string_view(t.v.cells[3].size) == "Empty package");
    CHECK(std::string_view(t.v.cells[4].size) == "1 KB");
    t.press(Button::Circle);
    t.disconnect();
}

TEST_MAIN

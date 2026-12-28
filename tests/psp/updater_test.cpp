// The updater on a real folder: with the real Http and a local server with TLS, everything that is refused, and what the player hears.
#include "../../core/source/gives_way.hpp"
#include "../../core/source/updater.hpp"
#include "rb/http.hpp"
#include "update_stick.hpp"

#include <cstdlib>
#include <stdexcept>

using rb::Updater;
using Stage = Updater::Stage;

namespace {

std::string port(const char* server) {
    const char* value = std::getenv((std::string("RB_PORT_") + server).c_str());
    if (!value) throw std::runtime_error("run the tests with tests/run.sh");
    return value;
}
std::string certificate(const std::string& name) { return std::string(std::getenv("RB_CERTIFICATES")) + "/" + name + ".pem"; }

// An app that updates itself from a local server. Each has a place of its own there.
struct Updating : Stick {
    static inline int number = 0;
    const std::string at = "update" + std::to_string(++number);
    rb::Updates setting;
    std::unique_ptr<rb::Http> real = rb::curl_http(certificate("tls_good"));
    std::unique_ptr<Updater> updater;
    std::atomic<bool> hold = false;
    std::string held;
    uint64_t clock = 1000;
    bool batteryLow = false;
    rb::UsbNow usb = rb::UsbNow::Off;

    // faults: see fake_romm.py, such as "/drop/40000".
    explicit Updating(const std::string& faults = "", const char* tls = "TLS_GOOD") {
        setting = {.url = "https://localhost:" + port(tls) + faults + "/kept/" + at, .channel = "stable", .key = Signer().key(),
                   .place = {appFolder, spareFolder, false}, .batteryLow = [this] { return batteryLow; }, .usb = [this] { return usb; }};
        make();
    }
    void make() { updater = std::make_unique<Updater>(*files, setting, "0.1", [this] { return clock; }, nullptr); }
    rb::updates::Feed feed() const { return {.base = setting.url, .channel = setting.channel, .key = setting.key, .current = "0.1"}; }
    Release a_release(const std::string& version = "0.2.0", const std::string& file = newProgram) const { return {feed(), version, file}; }

    void upload(const std::string& path, const std::string& content) {
        rb::Reply reply;
        CHECK(rb::curl_http("")->send({"POST", "http://127.0.0.1:" + port("MAIN") + "/put/" + at + "/" + path, content, ""}, reply) == rb::Net::Ok && reply.status == 200);
    }
    void put_file(const Release& release, const std::string& content) {
        upload("stable/" + release.version + "/" + release.feed.filename(release.version), content);
    }
    void publish(const Release& release) {
        upload("stable/psp.json", release.envelope());
        put_file(release, release.file);
    }
    Updater::State check() {
        updater->check(false);
        CHECK(updater->state().stage == Stage::Checking);
        CHECK(updater->ask_server(*real));
        return updater->state();
    }
    Updater::State install() {
        updater->install();
        CHECK(updater->state().stage == Stage::Working && updater->state().canStop);
        (void)updater->work(*real, hold, [this] { return held; });
        return updater->state();
    }
    bool untouched() const { return clean() && disk.content(appProgram) == oldProgram && data_is_untouched(); }
    // The feed is refused with this text, and nothing on the stick changes.
    bool refused(const std::string& text) {
        const Updater::State state = check();
        updater->install();
        if (state.message != text) std::printf("  %s\n", state.message.c_str());
        return state.stage == Stage::Idle && state.message == text && state.warns && !state.newest && updater->state().stage == Stage::Idle && untouched();
    }
    // The same for the file.
    bool file_refused(const std::string& text) {
        CHECK(check().stage == Stage::Available);
        const Updater::State state = install();
        if (state.message != text) std::printf("  %s\n", state.message.c_str());
        return state.stage == Stage::Available && state.message == text && state.warns && untouched();
    }
};

const std::string wrongAnswer = "The update server's answer can't be used. Try again later.", notTrusted = "The update server's answer can't be trusted. Nothing was changed.",
                  wrongFile = "The update's file isn't right. Nothing was changed. Try again later.", cutOff = "The download was cut off. Try again.",
                  wrongCertificate = "The update server's certificate isn't right. Check the PSP's date and time.",
                  noAnswer = "The update server doesn't answer. Try again later.";

}  // namespace

TEST(an_update_from_the_question_to_the_next_start) {
    Updating one;
    one.publish(one.a_release());
    CHECK(one.updater->on() && one.updater->state() == Updater::State{});
    const Updater::State found = one.check();
    CHECK(found.stage == Stage::Available && found.version == "0.2.0" && found.notes == "Games start faster." && found.size == newProgram.size() && found.message.empty());
    CHECK(one.untouched());
    CHECK(one.install().stage == Stage::Installed && one.updater->state().message.empty());
    CHECK(one.disk.content(appProgram) == newProgram && one.disk.content(spareProgram) == oldProgram && one.data_is_untouched());
    // The one that runs is still the old one, so its copy stays.
    one.updater->tidy();
    CHECK(one.disk.content(spareProgram) == oldProgram);
    one.updater->check(false);
    CHECK(one.updater->state().stage == Stage::Installed);
    one.restart();
    one.make();
    CHECK(!one.updater->work(*one.real, one.hold, nullptr) && one.updater->state().stage == Stage::Idle);
    CHECK(one.disk.content(spareProgram) == oldProgram);  // until it has run for a while
    one.updater->tidy();
    CHECK(one.clean() && one.disk.content(appProgram) == newProgram && one.data_is_untouched());
}

TEST(without_the_setting_nothing_happens) {
    Updating one;
    one.publish(one.a_release());
    const auto off = [&] {
        one.make();
        one.updater->check(false);
        const int calls = one.disk.calls;
        CHECK(!one.updater->on() && !one.updater->ask_server(*one.real) && !one.updater->work(*one.real, one.hold, nullptr));
        one.updater->tidy();
        CHECK(one.updater->state().stage == Stage::Idle && one.disk.calls == calls);
    };
    const rb::Updates whole = one.setting;
    one.setting = {};
    off();
    one.setting = whole;
    one.setting.key.clear();
    off();
    one.setting = whole;
    one.setting.place = {};
    off();
}

TEST(nothing_newer) {
    for (const char* version : {"0.1.0", "0.0.9"}) {
        Updating one;
        one.publish(one.a_release(version));
        const Updater::State state = one.check();
        CHECK(state.stage == Stage::Idle && state.newest && state.message.empty() && !state.warns && one.untouched());
    }
}

TEST(feeds_that_are_refused) {
    const auto feed = [](const std::string& text, auto change) {
        Updating one;
        const std::string envelope = change(one);
        one.upload("stable/psp.json", envelope);
        return one.refused(text);
    };
    CHECK(feed(notTrusted, [](Updating& one) { return Release(one.feed(), "0.2.0", newProgram, Signer(2)).envelope(); }));
    CHECK(feed(notTrusted, [](Updating& one) { return one.a_release().with("target", in_quotes("ps3")).envelope(); }));
    CHECK(feed(notTrusted, [](Updating& one) { return one.a_release().with("channel", in_quotes("beta")).envelope(); }));
    CHECK(feed(notTrusted, [](Updating& one) { return one.a_release().with("product", in_quotes("savebridge")).envelope(); }));
    CHECK(feed(notTrusted, [](Updating& one) { return one.a_release().with("layout", in_quotes("psp-eboot-2")).envelope(); }));
    CHECK(feed(notTrusted, [](Updating& one) { return one.a_release("0.2.0-beta.1").envelope(); }));
    CHECK(feed(notTrusted, [](Updating& one) { return one.a_release().envelope().replace(40, 1, "~"); }));
    CHECK(feed(notTrusted, [](Updating& one) { return one.a_release().envelope().substr(0, 900); }));
    CHECK(feed(notTrusted, [](Updating&) { return std::string("<html>Sign in</html>"); }));
    CHECK(feed(notTrusted, [](Updating&) { return std::string(); }));
    CHECK(feed(wrongAnswer, [](Updating&) { return std::string(rb::updates::maxFeedBytes + 1, ' '); }));
    CHECK(feed(wrongAnswer, [](Updating&) { return std::string("redirect"); }));
}

TEST(servers_that_are_refused) {
    CHECK(Updating().refused(wrongAnswer));  // it has nothing there
    for (const char* faults : {"/away", "/status/500", "/busy"}) {
        Updating one(faults);
        one.publish(one.a_release());
        CHECK(one.refused(wrongAnswer));
    }
    Updating cut("/drop/300");
    cut.publish(cut.a_release());
    CHECK(cut.refused(noAnswer));
    // Another certificate than the one that the app knows.
    Updating other("", "TLS_OTHER_HOST");
    CHECK(other.refused(wrongCertificate));
    Updating expired("", "TLS_EXPIRED");
    expired.real = rb::curl_http(certificate("tls_expired"));
    CHECK(expired.refused(wrongCertificate));
    Updating away;
    away.setting.url = "https://localhost:1/nobody";
    away.make();
    CHECK(away.refused(noAnswer));
}

TEST(files_that_are_refused) {
    const auto file = [](const std::string& text, const std::string& content, const std::string& faults = "") {
        Updating one(faults);
        const Release release = one.a_release();
        one.publish(release);
        one.put_file(release, content);
        return one.file_refused(text);
    };
    std::string changed = newProgram;
    changed[50'000] ^= 1;
    CHECK(file(wrongFile, changed));
    CHECK(file(wrongFile, newProgram.substr(0, 70'000)));
    CHECK(file(wrongFile, newProgram + "more"));
    CHECK(file(wrongAnswer, "redirect"));
    CHECK(file(cutOff, newProgram, "/drop/40000"));
    CHECK(file(wrongAnswer, "busy"));
    Updating missing;
    missing.upload("stable/psp.json", missing.a_release().envelope());
    CHECK(missing.file_refused(wrongAnswer));
    // Signed, but nothing that a PSP starts.
    Updating text;
    text.publish(text.a_release("0.2.0", "not a program"));
    CHECK(text.file_refused(wrongFile));
}

TEST(another_update_than_the_one_that_was_shown) {
    Updating one;
    one.publish(one.a_release());
    CHECK(one.check().stage == Stage::Available);
    one.publish(one.a_release("0.3.0"));
    const Updater::State state = one.install();
    CHECK(state.stage == Stage::Idle && state.message == "The update has changed on the server. Check again." && one.untouched());
    CHECK(one.check().version == "0.3.0" && one.install().stage == Stage::Installed);
}

TEST(battery_usb_and_a_hold_stop_it) {
    Updating one;
    one.publish(one.a_release());
    CHECK(one.updater->why_not().empty() && one.check().stage == Stage::Available);
    one.batteryLow = true;
    CHECK(one.updater->why_not() == "Battery is low. Connect the charger.");
    CHECK(one.install().message == "Battery is low. Connect the charger." && one.untouched());
    one.batteryLow = false;
    one.usb = rb::UsbNow::On;
    CHECK(one.install().message == "Turn off the USB connection first." && one.untouched());
    one.usb = rb::UsbNow::Off;
    one.hold = true;
    one.held = "The PSP is going to sleep.";
    CHECK(one.install().message == "The update was stopped. The PSP is going to sleep." && one.updater->state().stage == Stage::Available && one.untouched());
    one.hold = false;
    CHECK(one.install().stage == Stage::Installed);
}

TEST(the_player_stops_it) {
    Updating one("/pause/40000/300");
    one.publish(one.a_release());
    CHECK(one.check().stage == Stage::Available);
    one.updater->install();
    one.disk.before = [&](const char* call) {
        if (std::string_view(call) == "write") one.updater->cancel();
    };
    (void)one.updater->work(*one.real, one.hold, [] { return std::string("not this"); });
    one.disk.before = {};
    const Updater::State state = one.updater->state();
    CHECK(state.stage == Stage::Available && state.message == "The update was stopped." && !state.warns && one.untouched());
    CHECK(one.install().stage == Stage::Installed);
}

TEST(room_and_the_players_own_folder) {
    Updating one;
    one.publish(one.a_release());
    one.disk.space = 4 << 20;
    CHECK(one.file_refused("There isn't enough room on the memory stick. Nothing was changed."));
    one.disk.space = 1 << 30;
    one.disk.put(spareFolder + "/notes.txt", "mine");
    CHECK(one.install().message == "The old version can't be kept: rename or move the folder ROMMBRIDGE-SPARE." && one.disk.content(appProgram) == oldProgram);
}

TEST(a_quiet_check_says_nothing_when_it_fails) {
    Updating one;
    one.updater->check(true);
    CHECK(one.updater->ask_server(*one.real) && one.updater->state().stage == Stage::Idle && one.updater->state().message.empty());
    // The player opens the page while it goes on.
    one.updater->check(true);
    one.updater->check(false);
    CHECK(one.updater->ask_server(*one.real) && one.updater->state().message == wrongAnswer);
    one.publish(one.a_release());
    one.updater->check(true);
    CHECK(one.updater->ask_server(*one.real) && one.updater->state().stage == Stage::Available);
    // Nobody asked for it, so a silent server doesn't hold up the Jobs thread.
    Updating silent;
    std::function<bool()> goesOn;
    FakeHttp nobody;
    nobody.onSend = [&](const rb::Request& request, rb::Reply&) {
        CHECK(request.keepGoing() && request.bearer.empty() && request.maxBytes == rb::updates::maxFeedBytes);
        silent.clock += 10;
        return request.keepGoing() ? rb::Net::Offline : rb::Net::Stopped;
    };
    silent.updater->check(true);
    CHECK(silent.updater->ask_server(nobody) && silent.updater->state().stage == Stage::Idle);
}

TEST(the_stick_comes_out_during_the_last_step) {
    for (const bool other : {false, true}) {
        Updating one;
        one.publish(one.a_release());
        CHECK(one.check().stage == Stage::Available);
        one.updater->install();
        one.disk.before = [&](const char* call) {
            if (std::string_view(call) == "rename" && one.disk.content(appProgram) == "nothing there" && one.disk.powered()) one.disk.take_out();
        };
        CHECK(one.updater->work(*one.real, one.hold, nullptr));  // the queue waits
        CHECK(one.updater->state().stage == Stage::Unfinished && one.updater->state().warns);
        CHECK(one.updater->work(*one.real, one.hold, nullptr) && one.updater->state().stage == Stage::Unfinished);
        one.disk.before = {};
        if (other) {
            one.disk.exchange("other");
            CHECK(one.updater->work(*one.real, one.hold, nullptr) && !one.disk.has(appFolder));
        }
        one.other_stick_with_the_app();
        CHECK(one.updater->work(*one.real, one.hold, nullptr) && one.updater->state().stage == Stage::Unfinished && one.disk.content(appProgram) == oldProgram);
        one.disk.exchange("own");
        CHECK(!one.updater->work(*one.real, one.hold, nullptr) && one.updater->state().stage == Stage::Installed);
        CHECK(one.disk.content(appProgram) == newProgram && one.data_is_untouched());
    }
}

TEST(a_program_that_was_cut_off_is_repaired_by_the_older_one) {
    for (const bool ready : {true, false}) {
        Updating one;
        one.put_spare();
        if (ready) one.disk.put(appProgram + ".update-new", newProgram);
        std::filesystem::remove(one.disk.real(appProgram));
        one.restart();
        one.setting.place.fromSpare = true;
        one.make();
        one.disk.failAt = 3;  // the first try doesn't work
        CHECK(!one.updater->work(*one.real, one.hold, nullptr) && one.updater->state().stage == Stage::Idle);
        CHECK(!one.updater->work(*one.real, one.hold, nullptr) && one.updater->state().stage == Stage::Installed);
        CHECK(one.updater->state().message == "An update was cut off, and is repaired now." && one.data_is_untouched());
        CHECK(one.disk.content(appProgram) == (ready ? newProgram : oldProgram) && one.disk.content(spareProgram) == oldProgram);
    }
}

const std::string stoppedByUsb = "The update was stopped. Turn off the USB connection first.",
                  unfinishedByUsb = "The update isn't finished. Turn off the USB connection.";

TEST(usb_comes_on_during_the_update) {
    // At the first piece of the download, at the copy of the old version, and right before the last step.
    for (const char* moment : {"write", "make_folder", "last"}) {
        Updating one;
        one.publish(one.a_release());
        CHECK(one.check().stage == Stage::Available);
        one.updater->install();
        one.disk.before = [&](const char* name) {
            const std::string_view call = name;
            if (call == moment && one.disk.has(appProgram)) one.usb = rb::UsbNow::On;
            // The copy is there with its name, and was read back.
            if (std::string_view(moment) == "last" && one.disk.content(spareProgram) == oldProgram) one.usb = rb::UsbNow::On;
        };
        CHECK(!one.updater->work(*one.real, one.hold, [] { return std::string(); }));
        one.disk.before = {};
        const Updater::State state = one.updater->state();
        if (state.message != stoppedByUsb) std::printf("  %s: %s\n", moment, state.message.c_str());
        CHECK(state.stage == Stage::Available && state.message == stoppedByUsb && state.warns);
        CHECK(one.disk.content(appProgram) == oldProgram && one.data_is_untouched());
        one.usb = rb::UsbNow::Off;
        CHECK(one.install().stage == Stage::Installed && one.disk.content(appProgram) == newProgram);
    }
}

TEST(usb_waits_for_the_rest) {
    // Between the two halves of the last step.
    Updating one;
    one.publish(one.a_release());
    CHECK(one.check().stage == Stage::Available);
    one.updater->install();
    one.disk.before = [&](const char* call) {
        if (std::string_view(call) == "sync" && !one.disk.has(appProgram)) one.usb = rb::UsbNow::On;
    };
    CHECK(one.updater->work(*one.real, one.hold, nullptr) && one.updater->state().stage == Stage::Unfinished && one.updater->state().message == unfinishedByUsb);
    one.disk.before = {};
    const int synced = one.disk.synced;
    CHECK(one.updater->work(*one.real, one.hold, nullptr) && one.updater->state().message == unfinishedByUsb && one.disk.synced == synced);
    one.usb = rb::UsbNow::Off;
    CHECK(!one.updater->work(*one.real, one.hold, nullptr) && one.updater->state().stage == Stage::Installed && one.disk.content(appProgram) == newProgram);

    // What the new version clears away, and the repair.
    one.restart();
    one.make();
    one.usb = rb::UsbNow::On;
    one.updater->tidy();
    CHECK(one.disk.content(spareProgram) == oldProgram);
    one.usb = rb::UsbNow::Off;
    one.updater->tidy();
    CHECK(one.clean());
    one.put_spare();
    std::filesystem::remove(one.disk.real(appProgram));
    one.setting.place.fromSpare = true;
    one.restart();
    one.make();
    one.usb = rb::UsbNow::Unknown;
    CHECK(!one.updater->work(*one.real, one.hold, nullptr) && !one.disk.has(appProgram));
    one.usb = rb::UsbNow::Off;
    CHECK(!one.updater->work(*one.real, one.hold, nullptr) && one.disk.content(appProgram) == oldProgram);
}

TEST(usb_that_isnt_known) {
    Updating one;
    one.publish(one.a_release());
    one.usb = rb::UsbNow::Unknown;
    const std::string text = "The PSP doesn't say whether USB is on. Until it does, the app can't update itself.";
    CHECK(one.updater->why_not() == text && one.check().stage == Stage::Available && one.install().message == text && one.untouched());
}

// It sends a little all the time, so the connection itself never ends.
struct SlowServer {
    Updating& app;
    int seconds = 0;
    std::function<void()> each;
    FakeHttp http;
    explicit SlowServer(Updating& of) : app(of) {
        http.onSend = [this](const rb::Request& request, rb::Reply&) {
            for (seconds = 0; seconds < 1000; ++seconds) {
                if (!request.keepGoing()) return rb::Net::Stopped;
                ++app.clock;
                if (each) each();
            }
            return rb::Net::Offline;
        };
    }
};

TEST(a_slow_server_doesnt_hold_the_app) {
    Updating one;
    SlowServer slow(one);
    one.updater->check(false);
    CHECK(one.updater->ask_server(slow.http) && slow.seconds == 30 && one.updater->state().message == noAnswer);
    one.updater->check(true);
    CHECK(one.updater->ask_server(slow.http) && slow.seconds == 10 && one.updater->state().message.empty());
    // The player opens the page meanwhile: the time counts from the start.
    one.updater->check(true);
    slow.each = [&] { one.updater->check(false); };
    CHECK(one.updater->ask_server(slow.http) && slow.seconds == 30 && one.updater->state().message == noAnswer);
    slow.each = {};
    // The second time, right before the download.
    one.publish(one.a_release());
    CHECK(one.check().stage == Stage::Available);
    one.updater->install();
    CHECK(!one.updater->work(slow.http, one.hold, nullptr) && slow.seconds == 30 && one.updater->state().stage == Stage::Available && one.updater->state().message == noAnswer);
}

TEST(a_check_can_be_stopped) {
    Updating one;
    SlowServer slow(one);
    slow.each = [&] {
        if (slow.seconds == 4) one.updater->stop_check();
    };
    one.updater->check(false);
    CHECK(one.updater->ask_server(slow.http) && slow.seconds == 5);
    CHECK(one.updater->state().stage == Stage::Idle && one.updater->state().message.empty() && !one.updater->state().warns);
    // Before it began: nobody is asked.
    one.updater->check(false);
    one.updater->stop_check();
    slow.seconds = -1;
    CHECK(one.updater->ask_server(slow.http) && slow.seconds == -1 && one.updater->state().stage == Stage::Idle && !one.updater->ask_server(slow.http));
    // The page is left and opened again before the first check has seen that: it asks once more.
    one.publish(one.a_release());
    one.updater->check(false);
    slow.each = [&] {
        if (slow.seconds != 4) return;
        one.updater->stop_check();
        one.updater->check(false);
    };
    CHECK(one.updater->ask_server(slow.http) && slow.seconds == 5 && one.updater->state().stage == Stage::Checking);
    CHECK(one.updater->ask_server(*one.real) && one.updater->state().stage == Stage::Available);
}

// Play comes in between, see gives_way.hpp: the request is stopped, or its lookup of the name ends as if there were no server.
TEST(a_check_that_gives_way_isnt_a_failed_one) {
    for (const rb::Net end : {rb::Net::Stopped, rb::Net::Offline})
        for (const bool quiet : {true, false}) {
            Updating one;
            one.publish(one.a_release());
            std::atomic<bool> wanted = false;
            int asked = 0, played = 0;
            auto http = std::make_unique<FakeHttp>();
            http->onSend = [&](const rb::Request& request, rb::Reply& reply) {
                one.clock += quiet ? 8 : 25;
                CHECK(request.keepGoing());
                if (++asked > 2) return one.real->send({.method = "GET", .url = request.url, .body = "", .bearer = "", .maxBytes = request.maxBytes}, reply);
                wanted = true;
                CHECK(!request.keepGoing());
                return end;
            };
            rb::GivesWay gives(std::move(http), wanted, [&] {
                ++played;
                one.clock += 60;
                wanted = false;
                one.updater->asked_again();
                return true;
            });
            one.updater->check(quiet);
            CHECK(one.updater->ask_server(gives) && asked == 3 && played == 2);
            CHECK(one.updater->state().stage == Stage::Available && one.updater->state().message.empty());
        }
}

// What gave way was a question of the Jobs thread, not the update's.
TEST(an_update_that_asks_again_has_its_own_time) {
    Updating one;
    one.publish(one.a_release());
    CHECK(one.check().stage == Stage::Available);
    one.updater->install();
    FakeHttp slow;
    slow.onSend = [&](const rb::Request& request, rb::Reply&) {
        one.clock += 25;
        one.updater->asked_again();
        CHECK(request.keepGoing());
        one.clock += 6;
        CHECK(!request.keepGoing());
        return rb::Net::Stopped;
    };
    (void)one.updater->work(slow, one.hold, nullptr);
    CHECK(one.updater->state().stage == Stage::Available && one.untouched());
}

TEST(walks_and_starts_beside_an_update) {
    Updating one;
    one.publish(one.a_release());
    CHECK(one.check().stage == Stage::Available && !one.updater->writes());
    // It waits for both walks, and then no new one begins.
    CHECK(one.updater->begin_walk());
    one.updater->install();
    CHECK(one.updater->writes() && one.updater->begin_walk());
    CHECK(one.updater->work(*one.real, one.hold, nullptr) && one.untouched());
    one.updater->end_walk();
    CHECK(one.updater->work(*one.real, one.hold, nullptr) && one.untouched());
    one.updater->end_walk();
    CHECK(!one.updater->begin_walk() && one.updater->start_waits().empty());
    // A game that starts ends it, and one that doesn't start after all lets it go on.
    CHECK(one.updater->begin_start().empty());
    CHECK(one.updater->work(*one.real, one.hold, nullptr) && one.untouched());
    one.updater->end_start();
    CHECK(!one.updater->work(*one.real, one.hold, nullptr) && one.updater->state().stage == Stage::Installed);
    CHECK(one.updater->begin_walk() && one.updater->begin_start().empty());
}

TEST(a_quiet_check_goes_on_when_a_page_is_closed) {
    Updating quiet;
    quiet.publish(quiet.a_release());
    quiet.updater->check(true);
    quiet.updater->stop_check();
    CHECK(quiet.updater->ask_server(*quiet.real) && quiet.updater->state().stage == Stage::Available);
}

TEST(a_check_doesnt_hide_a_repair) {
    Updating one;
    one.publish(one.a_release());
    one.put_spare();
    std::filesystem::remove(one.disk.real(appProgram));
    one.setting.place.fromSpare = true;
    one.make();
    one.updater->check(false);
    FakeHttp slow;
    slow.onSend = [&](const rb::Request& request, rb::Reply& reply) {
        (void)one.updater->work(*one.real, one.hold, nullptr);
        CHECK(one.updater->state().stage == Stage::Installed);
        return one.real->send(request, reply);
    };
    CHECK(one.updater->ask_server(slow) && one.updater->state().stage == Stage::Installed && one.updater->state().message == "An update was cut off, and is repaired now.");
}

TEST(a_hold_ends_the_files_too) {
    // The rest of the last step waits.
    Updating one;
    one.publish(one.a_release());
    CHECK(one.check().stage == Stage::Available);
    one.updater->install();
    one.disk.before = [&](const char* call) {
        if (std::string_view(call) == "sync" && !one.disk.has(appProgram) && one.disk.powered()) one.disk.take_out();
    };
    CHECK(one.updater->work(*one.real, one.hold, nullptr) && one.updater->state().stage == Stage::Unfinished);
    one.disk.before = {};
    one.disk.put_in();
    one.hold = true;
    const int calls = one.disk.calls;
    CHECK(one.updater->work(*one.real, one.hold, nullptr) && one.disk.calls == calls && one.updater->state().stage == Stage::Unfinished);
    one.hold = false;
    CHECK(!one.updater->work(*one.real, one.hold, nullptr) && one.updater->state().stage == Stage::Installed);
}

TEST(a_hold_stops_the_repair) {
    Updating one;
    one.put_spare();
    std::filesystem::remove(one.disk.real(appProgram));
    one.setting.place.fromSpare = true;
    one.make();
    one.disk.before = [&](const char* call) { one.hold = one.hold || std::string_view(call) == "write"; };
    CHECK(!one.updater->work(*one.real, one.hold, nullptr) && !one.disk.has(appProgram));
    const int before = one.disk.calls;
    CHECK(!one.updater->work(*one.real, one.hold, nullptr) && one.disk.calls == before);
    one.disk.before = {};
    one.hold = false;
    CHECK(!one.updater->work(*one.real, one.hold, nullptr) && one.disk.content(appProgram) == oldProgram);
}

TEST(which_version_the_other_folder_has) {
    // A newer one is there; and the same one, when the update was cut off before the two changed places.
    for (const bool same : {false, true}) {
        Updating one;
        one.put_spare();
        one.disk.put(appProgram, same ? oldProgram : newProgram);
        if (same) one.disk.put(appProgram + ".update-new", newProgram);
        one.setting.place.fromSpare = true;
        one.make();
        (void)one.updater->work(*one.real, one.hold, nullptr);
        CHECK(one.updater->state().fromSpare == !same && one.updater->state().stage == Stage::Idle);
    }
}

TEST_MAIN

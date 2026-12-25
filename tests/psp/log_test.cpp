#include "log.hpp"

#include "check.hpp"
#include "test_disk.hpp"

#include <algorithm>
#include <string>

namespace {

const std::string path = "ms0:/PSP/GAME/ROMMBRIDGE/app.log", old = "ms0:/PSP/GAME/ROMMBRIDGE/app.old.log";

struct Stick {
    TestDisk disk;
    int64_t ms = 0;
    std::unique_ptr<Log> log = std::make_unique<Log>(path, old, [this] { return ms; });

    void restart() { log = std::make_unique<Log>(path, old, [this] { return ms; }); }
    std::string now() const { return disk.has(path) ? disk.content(path) : "none"; }
    std::string before() const { return disk.has(old) ? disk.content(old) : "none"; }
};

}  // namespace

TEST(lines_have_a_time_and_a_number) {
    Stick stick;
    stick.log->add("free memory in KB:", 12345);
    stick.ms = 61'007;
    stick.log->add("Wi-Fi joined after ms:", -7);
    CHECK(stick.now() == "none");
    stick.log->write();
    CHECK(stick.now() == "      0.000  free memory in KB: 12345\n     61.007  Wi-Fi joined after ms: -7\n");
    const int calls = stick.disk.calls;
    stick.log->write();
    CHECK(stick.disk.calls == calls);  // nothing new: the stick is left alone
    stick.log->add("more:", 1);
    stick.log->write();
    CHECK(stick.now().ends_with("more: 1\n") && std::ranges::count(stick.now(), '\n') == 3 && stick.disk.handles.empty());
}

// A step that hangs is the last line, also after the program was ended by force.
TEST(each_step_of_the_start_is_on_the_stick_before_it_begins) {
    Stick stick;
    stick.log->add("free memory in KB:", 1);
    stick.log->step("start, next is one:");
    CHECK(stick.now().ends_with("free memory in KB: 1\n      0.000  start, next is one: 1\n") && stick.disk.handles.empty());
    stick.log->add("one says:", 5);
    stick.log->step("start, next is two:");
    CHECK(stick.now().ends_with("one says: 5\n      0.000  start, next is two: 2\n"));
}

TEST(the_log_of_the_run_before_is_kept) {
    Stick stick;
    for (const char* run : {"first:", "second:", "third:"}) {
        stick.restart();
        stick.log->add(run, 1);
        stick.log->write();
    }
    CHECK(stick.now().ends_with("third: 1\n") && stick.now().find("second") == std::string::npos);
    CHECK(stick.before().ends_with("second: 1\n") && stick.before().find("first") == std::string::npos);
}

TEST(a_long_night_does_not_fill_the_stick) {
    Stick stick;
    for (int i = 0; i < 20'000; ++i) {
        stick.log->add("a line of the night, number:", i);
        if (i % 50 == 0) stick.log->write();
    }
    stick.log->write();
    CHECK(stick.now().size() < longestLog + longestWaiting && stick.before().size() < longestLog + longestWaiting);
    CHECK(stick.now().ends_with("number: 19999\n") && stick.before().size() >= longestLog);
}

TEST(a_stick_that_is_out_gets_it_later) {
    Stick stick;
    stick.log->add("before:", 1);
    stick.log->write();
    stick.disk.eject();
    stick.log->add("out:", 2);
    stick.log->write();
    stick.log->write();
    stick.log->add("still out:", 3);
    stick.disk.insert();
    stick.log->write();
    const std::string text = stick.now();
    CHECK(text.find("before: 1\n") < text.find(" out: 2\n") && text.ends_with("still out: 3\n") && std::ranges::count(text, '\n') == 3);
}

TEST(what_waits_has_a_limit) {
    Stick stick;
    stick.disk.eject();
    for (int i = 0; i < 5000; ++i) {
        stick.log->add("while the stick is out, number:", i);
        if (i % 100 == 0) stick.log->write();
    }
    stick.disk.insert();
    stick.log->write();
    const std::string text = stick.now();
    CHECK(text.size() <= longestWaiting + 40 && text.find("number: 0\n") != std::string::npos);
    const size_t at = text.find("lines left out: ");
    CHECK(at != std::string::npos && std::stoi(text.substr(at + 16)) + std::ranges::count(text, '\n') - 1 == 5000);
}

TEST(short_memory_leaves_lines_out) {
    Stick stick;
    const std::string text(120, 'x');
    {
        const ShortMemory memory(0);
        stick.log->add(text.c_str(), 1);
    }
    stick.log->add("later:", 2);
    stick.log->write();
    CHECK(stick.now().find("later: 2\n") != std::string::npos && stick.now().find("lines left out: 1\n") != std::string::npos);
}

TEST(a_long_text_stays_one_line) {
    Stick stick;
    stick.log->add(std::string(500, 'x').c_str(), 1);
    stick.log->add("next:", 2);
    stick.log->write();
    CHECK(std::ranges::count(stick.now(), '\n') == 2 && stick.now().size() < 250);
}

TEST(before_sleep_it_leaves_the_stick_alone) {
    Stick stick;
    stick.log->add("going to sleep:", 1);
    stick.log->pause();
    CHECK(stick.now().ends_with("going to sleep: 1\n"));
    const int calls = stick.disk.calls;
    stick.log->add("meanwhile:", 2);
    stick.log->write();
    stick.log->pause();
    CHECK(stick.disk.calls == calls);
    stick.log->resume();
    stick.log->write();
    CHECK(stick.now().ends_with("meanwhile: 2\n"));
}

// Whatever call fails, the next ones go on.
TEST(each_call_fails_once) {
    for (int at = 1; at < 12; ++at) {
        Stick stick;
        stick.disk.put(path, "the run before\n");
        stick.disk.put(old, "the one before that\n");
        stick.disk.failAt = stick.disk.calls + at;
        stick.log->add("first:", 1);
        for (int i = 0; i < 3; ++i) stick.log->write();
        stick.log->add("last:", 2);
        for (int i = 0; i < 2; ++i) stick.log->write();
        CHECK(stick.now().find("first: 1\n") != std::string::npos && stick.now().ends_with("last: 2\n"));
        CHECK(stick.now().find("the run before") == std::string::npos && stick.disk.handles.empty());
    }
}

TEST_MAIN

#include "check.hpp"
#include "log.hpp"
#include "test_disk.hpp"

#include <thread>

namespace {

const std::string path = "/dev_hdd0/game/RMBR00001/USRDIR/app.log", old = "/dev_hdd0/game/RMBR00001/USRDIR/app.old.log";

// The PS3 is switched off now.
void lose_power(TestDisk& disk) {
    disk.losePowerAt = disk.calls + 1;
    disk::Info info;
    disk::info(path, info);
    disk.restart();
}

}  // namespace

TEST(each_step_is_on_the_drive_before_it_begins) {
    TestDisk disk;
    Log log(path, old);
    log.step("start, next is one:");
    lose_power(disk);
    CHECK(disk.content(path).ends_with(" ms  start, next is one: 1\n"));

    disk.put(path, "");
    Log second(path, old);
    second.step("start, next is one:");
    second.add("a number:", -7);
    second.step("start, next is two:");
    second.add("never flushed:", 1);
    lose_power(disk);
    const std::string text = disk.content(path);
    CHECK(text.find("one: 1\n") < text.find("a number: -7\n") && text.ends_with("start, next is two: 2\n"));
}

TEST(the_start_opens_its_file_once) {
    TestDisk disk;
    Log log(path, old);
    for (int i = 0; i < 5; ++i) log.step("step:");
    CHECK(disk.opened == 1 && disk.handles.size() == 1);
    log.started();
    log.add("after it:", 1);
    log.write();
    CHECK(disk.opened == 1 && disk.handles.empty());
    log.add("later:", 2);
    log.write();
    CHECK(disk.opened == 2 && disk.handles.empty());
    const std::string text = disk.content(path);
    CHECK(std::ranges::count(text, '\n') == 7 && text.find("step: 5\n") != text.npos && text.ends_with("later: 2\n"));
}

TEST(the_log_before_is_kept_exactly_once) {
    TestDisk disk;
    disk.put(path, "the run before");
    disk.put(old, "an older one");
    {
        Log log(path, old);
        CHECK(disk.content(path) == "the run before");
        log.step("step:");
        CHECK(disk.content(old) == "the run before");
        log.step("step:");
        log.started();
        log.add("after it:", 1);
        log.write();
        CHECK(disk.content(old) == "the run before" && disk.content(path).ends_with("after it: 1\n"));
    }
    CHECK(disk.handles.empty());
    disk.put(path, "a hang");
    Log next(path, old);
    next.step("step:");
    CHECK(disk.content(old) == "a hang");
}

TEST(a_drive_that_refuses_is_tried_again) {
    TestDisk disk;
    Log log(path, old);
    log.step("lost or not:");
    disk.space = 0;
    log.step("no room:");
    CHECK(disk.handles.empty());
    disk.space = 1000;
    log.step("room:");
    CHECK(disk.content(path).ends_with("room: 3\n") && disk.content(path).find("lost or not: 1\n") != std::string::npos);
}

TEST(a_log_without_a_file_writes_nothing) {
    TestDisk disk;
    Log log;
    log.step("step:");
    log.event("event:", 1);
    log.write();
    CHECK(disk.calls == 0);
}

TEST(a_text_with_its_number_at_the_end) {
    TestDisk disk;
    Log log(path, old);
    log.add("the keyboard said 12");
    log.add("nonumber");
    log.write();
    CHECK(disk.content(path).ends_with(" ms  the keyboard said 12\n"));
}

TEST_MAIN

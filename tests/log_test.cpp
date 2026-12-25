#include "check.hpp"
#include "log.hpp"
#include "test_disk.hpp"

#include <thread>

namespace {

const std::string path = "/dev_hdd0/game/RMBR00001/USRDIR/app.log", old = "/dev_hdd0/game/RMBR00001/USRDIR/app.old.log",
                  older = "/dev_hdd0/game/RMBR00001/USRDIR/app.old2.log";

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
    Log log(path, old, older);
    log.step("start, next is one:");
    lose_power(disk);
    CHECK(disk.content(path).ends_with(" ms  start, next is one: 1\n"));

    disk.put(path, "");
    Log second(path, old, older);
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
    Log log(path, old, older);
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
        Log log(path, old, older);
        CHECK(disk.content(path) == "the run before");
        log.step("step:");
        CHECK(disk.content(old) == "the run before" && disk.content(older) == "an older one");
        log.step("step:");
        log.started();
        log.add("after it:", 1);
        log.write();
        CHECK(disk.content(old) == "the run before" && disk.content(path).ends_with("after it: 1\n"));
    }
    CHECK(disk.handles.empty());
    disk.put(path, "a hang");
    Log next(path, old, older);
    next.step("step:");
    CHECK(disk.content(old) == "a hang" && disk.content(older) == "the run before");
}

TEST(a_drive_that_refuses_is_tried_again) {
    TestDisk disk;
    Log log(path, old, older);
    log.step("lost or not:");
    disk.space = 0;
    log.step("no room:");
    CHECK(disk.handles.empty() && disk.content(path).ends_with("lost or not: 1\n"));
    disk.space = 1000;
    log.step("room:");
    CHECK(disk.content(path).ends_with("room: 3\n") && disk.content(path).find("no room: 2\n") != std::string::npos);
}

TEST(an_empty_log_never_replaces_a_full_one) {
    TestDisk disk;
    disk.put(path, "a hang");
    disk.put(old, "before it");
    {
        Log log(path, old, older);
        log.step("step:");
    }
    CHECK(disk.content(old) == "a hang" && disk.content(older) == "before it");
    // Starts that ended before their first line was in the file.
    for (int i = 0; i < 3; ++i) {
        disk.put(path, "");
        Log log(path, old, older);
        log.step("step:");
        CHECK(disk.content(old) == "a hang" && disk.content(older) == "before it" && disk.content(path).ends_with("step: 1\n"));
    }
    disk.put(path, "next");
    disk.put(old, "");
    disk.put(older, "a hang");
    Log log(path, old, older);
    log.step("step:");
    CHECK(disk.content(old) == "next" && disk.content(older) == "a hang");
}

TEST(a_cut_at_any_call_keeps_the_log_of_the_hang) {
    for (const bool done : {false, true})
        for (const bool vanish : {false, true})
            for (const uint64_t kept : {uint64_t{0}, uint64_t{9}})
                for (int cut = 1;; ++cut) {
                    TestDisk disk;
                    disk.put(path, "a hang");
                    disk.put(old, "before it");
                    disk.put(older, "the oldest");
                    disk.lastCallDone = done;
                    disk.newFilesVanish = vanish;
                    disk.unsyncedKept = kept;
                    disk.losePowerAt = cut;
                    {
                        Log log(path, old, older);
                        for (int i = 0; i < 3; ++i) log.step("cut:");
                    }
                    const bool all = disk.calls < cut;
                    disk.restart();
                    disk.losePowerAt = 0;
                    Log next(path, old, older);
                    next.step("next:");
                    CHECK(disk.content(old) == "a hang" || disk.content(older) == "a hang");
                    CHECK(disk.content(path).ends_with("next: 1\n"));
                    CHECK(!disk.has(old) || !disk.content(old).empty());
                    if (all) break;
                }
}

// A drive that refuses one call, and goes on.
TEST(a_failure_at_any_call_keeps_the_log_of_the_hang) {
    for (int fail = 1;; ++fail) {
        TestDisk disk;
        disk.put(path, "a hang");
        disk.put(old, "before it");
        disk.failAt = fail;
        {
            Log log(path, old, older);
            for (int i = 0; i < 3; ++i) log.step("step:");
            log.add("end:", 1);
            log.write();
        }
        const std::string text = disk.content(path);
        CHECK(disk.content(old) == "a hang" || text.starts_with("a hang"));
        for (const char* line : {"step: 1\n", "step: 2\n", "step: 3\n"}) CHECK(text.find(line) != text.npos);
        if (disk.calls < fail) break;
    }
}

TEST(what_could_not_be_written_waits_but_not_without_a_limit) {
    TestDisk disk;
    Log log(path, old, older);
    log.step("first:");
    disk.space = 0;
    log.add("kept:", 1);
    log.write();
    const int calls = disk.calls;
    log.write();  // nothing new: the drive isn't asked again and again
    CHECK(disk.calls == calls);
    for (int i = 0; i < 2000; ++i) {
        log.add("many:", i);
        if (i % 100 == 0) log.write();
    }
    disk.space = 1 << 20;
    CHECK(!log.add("too many:", 1));
    log.write();
    const std::string text = disk.content(path);
    CHECK(text.find("kept: 1\n") != text.npos && text.find("many: 0\n") != text.npos && text.size() < (20 << 10));
    CHECK(text.ends_with("\n"));
    CHECK(log.add("again:", 1));
    log.write();
    CHECK(disk.content(path).ends_with("again: 1\n"));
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
    Log log(path, old, older);
    log.add("the keyboard said 12");
    log.add("nonumber");
    log.write();
    CHECK(disk.content(path).ends_with(" ms  the keyboard said 12\n"));
}

TEST_MAIN

// MemoryFiles has to be right, because the queue's power-loss tests rely on it.
#include "check.hpp"
#include "memory_files.hpp"

using rb::FileResult;

namespace {
std::string content(MemoryFiles& files, const std::string& path) {
    char buffer[64];
    size_t got = 0;
    return files.read(path, 0, buffer, sizeof(buffer), got) == FileResult::Ok ? std::string(buffer, got) : "unreadable";
}
}  // namespace

TEST(read_parts_and_end) {
    MemoryFiles files;
    CHECK(files.append("/d/a", "0123456789"));
    char buffer[4];
    size_t got = 99;
    CHECK(files.read("/d/a", 3, buffer, 4, got) == FileResult::Ok && std::string(buffer, got) == "3456");
    CHECK(files.read("/d/a", 8, buffer, 4, got) == FileResult::Ok && std::string(buffer, got) == "89");
    CHECK(files.read("/d/a", 10, buffer, 4, got) == FileResult::Ok && got == 0);
    CHECK(files.read("/d/a", 5ull << 32, buffer, 4, got) == FileResult::Ok && got == 0);
    CHECK(files.read("/d/b", 0, buffer, 4, got) == FileResult::Missing && got == 0);
    CHECK(files.read("/d", 0, buffer, 4, got) == FileResult::Failed);
}

TEST(sizes_names_and_folders) {
    MemoryFiles files;
    CHECK(files.write_atomic("/d/a", "abc"));
    CHECK(files.write_atomic("/d/e/b", "x"));
    CHECK(files.write_atomic("/d/e/c", "x"));
    CHECK(files.write_atomic("/dd", "x"));
    uint64_t bytes = 0;
    CHECK(files.size("/d/a", bytes) == FileResult::Ok && bytes == 3);
    CHECK(files.size("/d/x", bytes) == FileResult::Missing && bytes == 0);
    CHECK(files.size("/d", bytes) == FileResult::Failed && bytes == 0);
    std::vector<std::string> names;
    CHECK(files.list("/d", names) == FileResult::Ok && names == std::vector<std::string>{"a", "e"});
    CHECK(files.list("/x", names) == FileResult::Missing && names.empty());
    CHECK(files.exists("/d/a") && files.exists("/d/e") && !files.exists("/d/x"));
}

TEST(rename_never_replaces) {
    MemoryFiles files;
    files.write_atomic("/a", "1");
    files.write_atomic("/b", "2");
    CHECK(!files.rename("/a", "/b"));
    CHECK(content(files, "/a") == "1" && content(files, "/b") == "2");
    CHECK(files.rename("/a", "/d/c"));
    CHECK(!files.exists("/a") && content(files, "/d/c") == "1");
    CHECK(!files.rename("/a", "/x"));
}

TEST(remove_and_truncate) {
    MemoryFiles files;
    files.append("/a", "12345");
    CHECK(!files.truncate("/a", 6));
    CHECK(files.truncate("/a", 2) && content(files, "/a") == "12");
    CHECK(files.remove("/a") && !files.exists("/a"));
    CHECK(files.remove("/a"));
    CHECK(!files.truncate("/a", 0));
    CHECK(!files.flush("/a"));
}

TEST(only_an_empty_folder_is_removed) {
    MemoryFiles files;
    files.files["/d/a"].data = "a";
    CHECK(!files.remove_folder("/d") && !files.remove_folder("/d/a") && files.files.size() == 1);
    CHECK(files.remove("/d/a") && files.remove_folder("/d"));
    files.failAt = files.calls + 1;
    CHECK(!files.remove_folder("/d"));
}

TEST(free_space) {
    MemoryFiles files;
    files.space = 10;
    CHECK(files.append("/a", "1234567"));
    uint64_t bytes = 0;
    CHECK(files.free_bytes("/new", bytes) == FileResult::Ok && bytes == 3);
    CHECK(!files.append("/a", "abcdef"));
    CHECK(content(files, "/a") == "1234567abc");
    CHECK(!files.write_atomic("/b", "x") && !files.exists("/b"));
    CHECK(files.truncate("/a", 4) && files.space == 6);
    CHECK(files.write_atomic("/b", "123456") && files.space == 0);
    CHECK(files.remove("/a") && files.space == 4);
    CHECK(files.write_atomic("/b", "1") && files.space == 9);
}

TEST(one_call_fails) {
    MemoryFiles files;
    files.write_atomic("/a", "old");
    files.failAt = 2;
    CHECK(!files.write_atomic("/a", "new"));
    CHECK(content(files, "/a") == "old");
    CHECK(files.calls == 3);
    files.failAt = 4;
    CHECK(!files.append("/a", "1234"));
    CHECK(content(files, "/a") == "old12");
    files.failAt = 6;
    char buffer[1];
    size_t got = 9;
    CHECK(files.read("/a", 0, buffer, 1, got) == FileResult::Failed && got == 0);
    files.failAt = 7;
    CHECK(files.exists("/nothing"));
    CHECK(!files.exists("/nothing"));
}

TEST(power_loss_takes_unflushed_bytes) {
    for (const uint64_t kept : {0u, 2u, 99u}) {
        MemoryFiles files;
        files.append("/a", "safe");
        files.flush("/a");
        files.append("/a", "later");
        files.unflushedKept = kept;
        files.losePowerAt = 4;
        CHECK(!files.flush("/a"));
        CHECK(!files.append("/a", "x") && !files.remove("/a") && content(files, "/a") == "unreadable");
        CHECK(files.calls == 7);
        files.restart();
        CHECK(content(files, "/a") == "safe" + std::string("later").substr(0, kept));
        CHECK(files.space == (1ull << 40) - files.files["/a"].data.size());
    }
}

TEST(power_loss_during_append) {
    for (const bool done : {false, true}) {
        MemoryFiles files;
        files.lastCallDone = done;
        files.unflushedKept = 3;
        files.losePowerAt = 1;
        CHECK(!files.append("/a", "12345"));
        files.restart();
        CHECK(files.exists("/a") == done);
        CHECK(!done || content(files, "/a") == "123");
    }
}

TEST(new_file_can_vanish) {
    MemoryFiles files;
    files.newFilesVanish = true;
    files.unflushedKept = 99;
    files.append("/new", "12345");
    files.append("/moved", "12345");
    files.rename("/moved", "/renamed");
    files.append("/flushed", "123");
    files.flush("/flushed");
    files.append("/flushed", "45");
    files.write_atomic("/written", "1");
    files.append("/written", "2");
    files.losePowerAt = files.calls + 1;
    files.exists("/new");
    files.restart();
    CHECK(files.files.size() == 2);
    CHECK(content(files, "/flushed") == "12345" && content(files, "/written") == "12");
    CHECK(files.space == (1ull << 40) - 7);

    // What a power loss left is on the disk, so the next one can't take it.
    files.newFilesVanish = false;
    files.append("/new", "1");
    files.losePowerAt = files.calls + 1;
    files.exists("/new");
    files.restart();
    files.newFilesVanish = true;
    files.losePowerAt = files.calls + 1;
    files.exists("/new");
    files.restart();
    CHECK(files.exists("/new"));
}

TEST(power_loss_during_flush) {
    for (const bool done : {false, true}) {
        MemoryFiles files;
        files.lastCallDone = done;
        files.append("/a", "12345");
        files.losePowerAt = 2;
        CHECK(!files.flush("/a"));
        files.restart();
        CHECK(content(files, "/a") == (done ? "12345" : ""));
    }
}

TEST(power_loss_is_all_or_nothing) {
    for (const bool done : {false, true}) {
        MemoryFiles files;
        files.lastCallDone = done;
        files.write_atomic("/a", "old");
        files.losePowerAt = 2;
        CHECK(!files.write_atomic("/a", "newer"));
        files.restart();
        CHECK(content(files, "/a") == (done ? "newer" : "old"));

        files.losePowerAt = files.calls + 1;
        CHECK(!files.rename("/a", "/b"));
        files.restart();
        CHECK(files.files.size() == 1 && files.files.contains(done ? "/b" : "/a"));
    }
}

TEST(rename_does_not_flush) {
    MemoryFiles files;
    files.append("/a", "12345");
    files.rename("/a", "/b");
    files.losePowerAt = 3;
    files.exists("/b");
    files.restart();
    CHECK(content(files, "/b") == "");
}

TEST_MAIN

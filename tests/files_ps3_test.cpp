// The PS3's Files on a real folder, alone and under the queue, with a power loss at every single call to the drive.
#include "files_ps3.hpp"
#include "queue_tools.hpp"
#include "short_memory.hpp"
#include "test_disk.hpp"

#include <thread>

using rb::FileResult;

namespace {

const std::string queuePath = data + "/queue.tsv";

struct Ps3 {
    TestDisk disk;
    std::unique_ptr<Ps3Files> files = std::make_unique<Ps3Files>();

    void restart() {
        files = nullptr;
        disk.restart();
        files = std::make_unique<Ps3Files>();
    }
    std::string content(const std::string& path) {
        std::string text(100'000, '\0');
        size_t got = 0;
        const FileResult result = files->read(path, 0, text.data(), text.size(), got);
        if (result == FileResult::Missing) return "missing";
        return result == FileResult::Ok ? text.substr(0, got) : "failed";
    }
};

void lose_power(TestDisk& disk, int at, int variant) {
    disk.losePowerAt = at;
    disk.lastCallDone = variant & 1;
    disk.newFilesVanish = variant & 2;
    disk.unsyncedKept = variant & 4 ? 7 : 0;
}

}  // namespace

TEST(reads_parts_and_the_end) {
    Ps3 ps3;
    ps3.disk.put("/dev_hdd0/d/a", "0123456789");
    char buffer[4];
    size_t got = 99;
    CHECK(ps3.files->read("/dev_hdd0/d/a", 3, buffer, 4, got) == FileResult::Ok && std::string(buffer, got) == "3456");
    CHECK(ps3.files->read("/dev_hdd0/d/a", 8, buffer, 4, got) == FileResult::Ok && std::string(buffer, got) == "89");
    CHECK(ps3.files->read("/dev_hdd0/d/a", 10, buffer, 4, got) == FileResult::Ok && got == 0);
    CHECK(ps3.files->read("/dev_hdd0/d/a", 5ull << 32, buffer, 4, got) == FileResult::Ok && got == 0);
    CHECK(ps3.files->read("/dev_hdd0/d/b", 0, buffer, 4, got) == FileResult::Missing && got == 0);
    CHECK(ps3.files->read("/dev_hdd0/d", 0, buffer, 4, got) == FileResult::Failed && got == 0);
}

TEST(sizes_folders_and_names) {
    Ps3 ps3;
    ps3.disk.put("/dev_hdd0/d/a", "abc");
    ps3.disk.put("/dev_hdd0/d/e/b", "x");
    uint64_t bytes = 9;
    CHECK(ps3.files->size("/dev_hdd0/d/a", bytes) == FileResult::Ok && bytes == 3);
    CHECK(ps3.files->size("/dev_hdd0/d/x", bytes) == FileResult::Missing && bytes == 0);
    CHECK(ps3.files->size("/dev_hdd0/d", bytes) == FileResult::Failed && bytes == 0);
    CHECK(ps3.files->exists("/dev_hdd0/d/a") && ps3.files->exists("/dev_hdd0/d") && !ps3.files->exists("/dev_hdd0/x/y"));
    std::vector<std::string> names = {"old"};
    CHECK(ps3.files->list("/dev_hdd0/d", names) == FileResult::Ok);
    std::ranges::sort(names);
    CHECK(names == std::vector<std::string>{"a", "e"});
    CHECK(ps3.files->list("/dev_hdd0/x", names) == FileResult::Missing && names.empty());
}

TEST(links_are_no_files) {
    Ps3 ps3;
    ps3.disk.put("/dev_hdd0/d/a", "abc");
    ps3.disk.put("/dev_hdd0/d/e/b", "x");
    std::filesystem::create_symlink(ps3.disk.root + "/dev_hdd0/d/a", ps3.disk.root + "/dev_hdd0/d/link");
    std::filesystem::create_directory_symlink(ps3.disk.root + "/dev_hdd0/d/e", ps3.disk.root + "/dev_hdd0/d/way");
    std::vector<rb::Listed> found = {{"old", rb::FileKind::File}};
    CHECK(ps3.files->list_kinds("/dev_hdd0/d", found) == FileResult::Ok && found.size() == 4);
    for (const rb::Listed& one : found) CHECK(one.kind == (one.name == "a" ? rb::FileKind::File : one.name == "e" ? rb::FileKind::Folder : rb::FileKind::Other));
    CHECK(ps3.files->list_kinds("/dev_hdd0/x", found) == FileResult::Missing && found.empty());
    CHECK(ps3.files->list_kinds("/dev_usb000/d", found) == FileResult::Failed && found.empty());
}

TEST(a_file_over_4_gb) {
    Ps3 ps3;
    ps3.disk.put("/dev_hdd0/d/big", "");
    constexpr uint64_t size = (5ull << 30) + 3;
    std::filesystem::resize_file(ps3.disk.root + "/dev_hdd0/d/big", size);
    CHECK(ps3.files->append("/dev_hdd0/d/big", "end") && ps3.files->flush("/dev_hdd0/d/big"));
    uint64_t bytes = 0;
    CHECK(ps3.files->size("/dev_hdd0/d/big", bytes) == FileResult::Ok && bytes == size + 3);
    char buffer[8];
    size_t got = 0;
    CHECK(ps3.files->read("/dev_hdd0/d/big", size, buffer, 8, got) == FileResult::Ok && std::string(buffer, got) == "end");
    CHECK(ps3.files->truncate("/dev_hdd0/d/big", size + 1));
    CHECK(ps3.files->size("/dev_hdd0/d/big", bytes) == FileResult::Ok && bytes == size + 1);
}

TEST(a_drive_that_is_not_there) {
    Ps3 ps3;
    const std::string path = "/dev_usb000/d/a";
    uint64_t bytes = 9;
    size_t got = 9;
    char buffer[4];
    std::vector<std::string> names;
    CHECK(ps3.files->size(path, bytes) == FileResult::Failed && bytes == 0);
    CHECK(ps3.files->read(path, 0, buffer, 4, got) == FileResult::Failed && got == 0);
    CHECK(ps3.files->free_bytes(path, bytes) == FileResult::Failed && bytes == 0);
    CHECK(ps3.files->list("/dev_usb000/d", names) == FileResult::Failed);
    CHECK(ps3.files->exists(path));  // nobody can say that it isn't
    CHECK(!ps3.files->append(path, "x") && !ps3.files->write_atomic(path, "x") && !ps3.files->remove(path));
}

TEST(free_space_of_a_folder_to_come) {
    Ps3 ps3;
    ps3.disk.space = 6ull << 30;
    uint64_t bytes = 0;
    CHECK(ps3.files->free_bytes("/dev_hdd0/ROMS/snes/a.sfc", bytes) == FileResult::Ok && bytes == 6ull << 30);
}

TEST(appends_keep_the_file_open) {
    Ps3 ps3;
    const std::string path = "/dev_hdd0/ROMS/snes/a.part";
    std::string whole;
    for (int i = 0; i < 300; ++i) {
        const std::string piece = bytes(16'000, i);
        CHECK(ps3.files->append(path, piece));
        whole += piece;
        if (i % 100 == 50) CHECK(ps3.files->flush(path) && ps3.disk.content(path) == whole);
    }
    CHECK(ps3.disk.opened == 1);
    CHECK(ps3.files->flush(path) && ps3.disk.content(path) == whole);

    std::string found, buffer(65536, '\0');
    for (size_t got = 1; got > 0; found.append(buffer, 0, got))
        CHECK(ps3.files->read(path, found.size(), buffer.data(), buffer.size(), got) == FileResult::Ok);
    CHECK(found == whole);
    CHECK(ps3.disk.opened <= 3);
}

// During a download on a PS3, writing 1 MB at a time took 45 to 50 ms for each MB, and 256 KB at a time 10 to 18. With the drive
// alone there was almost no difference: 78.8 and 76.0 ms.
TEST(appended_data_is_written_256_kb_at_a_time) {
    Ps3 ps3;
    const std::string path = "/dev_hdd0/ROMS/snes/a.part";
    constexpr size_t piece = 2150, each = 256 << 10;
    std::string whole;
    CHECK(ps3.files->append(path, ""));
    const int before = ps3.disk.calls;
    while (whole.size() < 1'200'000) {
        const std::string part = bytes(piece, static_cast<int>(whole.size() / piece));
        CHECK(ps3.files->append(path, part));
        whole += part;
        CHECK(std::filesystem::file_size(ps3.disk.root + path) == whole.size() / each * each);
        CHECK(ps3.disk.calls - before == static_cast<int>(whole.size() / each));
    }
    CHECK(ps3.disk.unsynced.contains(path));  // only a flush puts it there for sure
    CHECK(ps3.files->flush(path) && ps3.disk.content(path) == whole && !ps3.disk.unsynced.contains(path));
    // One that is larger than the buffer.
    const std::string large = bytes(700'000, 5);
    CHECK(ps3.files->append(path, large) && ps3.files->flush(path) && ps3.disk.content(path) == whole + large);
}

TEST(appended_data_is_seen_at_once) {
    Ps3 ps3;
    const std::string path = "/dev_hdd0/d/a";
    uint64_t size = 0;
    CHECK(ps3.files->append(path, "abc"));
    CHECK(ps3.files->size(path, size) == FileResult::Ok && size == 3);
    CHECK(ps3.files->append(path, "def"));
    CHECK(ps3.content(path) == "abcdef");
    CHECK(ps3.files->append(path, "") && ps3.files->append("/dev_hdd0/d/empty", ""));
    CHECK(ps3.content("/dev_hdd0/d/empty").empty());
    CHECK(ps3.files->append(path, "ghi") && ps3.files->rename(path, "/dev_hdd0/d/b"));
    CHECK(ps3.content("/dev_hdd0/d/b") == "abcdefghi" && ps3.content(path) == "missing");
    CHECK(ps3.files->append("/dev_hdd0/d/b", "jkl") && ps3.files->truncate("/dev_hdd0/d/b", 10));
    CHECK(ps3.content("/dev_hdd0/d/b") == "abcdefghij");
    CHECK(!ps3.files->truncate("/dev_hdd0/d/b", 11) && !ps3.files->truncate("/dev_hdd0/d/x", 0));
    CHECK(ps3.files->append("/dev_hdd0/d/b", "k") && ps3.files->remove("/dev_hdd0/d/b"));
    CHECK(ps3.content("/dev_hdd0/d/b") == "missing");
}

// Appended data can wait in memory, so a full drive may only be noticed later. A flush must then not say that all is well.
TEST(flush_tells_when_appended_data_was_lost) {
    for (const bool otherFile : {false, true}) {
        Ps3 ps3;
        ps3.disk.space = 4;
        const std::string path = "/dev_hdd0/d/a";
        ps3.files->append(path, "12345");
        if (otherFile) ps3.files->append("/dev_hdd0/d/b", "x");
        CHECK(!ps3.files->flush(path));
        ps3.disk.space = 100;
        CHECK(ps3.files->truncate(path, 0) && ps3.files->append(path, "12345") && ps3.files->flush(path));
        CHECK(ps3.content(path) == "12345");
    }
    Ps3 ps3;
    CHECK(!ps3.files->flush("/dev_hdd0/d/none"));
}

TEST(lost_data_of_two_files) {
    Ps3 ps3;
    ps3.disk.space = 4;
    const std::string a = "/dev_hdd0/d/a", b = "/dev_hdd0/d/b";
    ps3.files->append(a, "12345");
    ps3.files->append(b, "12345");
    CHECK(!ps3.files->flush(b) && !ps3.files->flush(a));
    CHECK(!ps3.files->rename(a, a + "2") && !ps3.files->rename(b, b + "2"));
    ps3.disk.space = 100;
    CHECK(!ps3.files->flush(a));  // more space doesn't bring it back
    CHECK(ps3.files->truncate(a, 0) && ps3.files->append(a, "12345") && ps3.files->flush(a) && ps3.files->rename(a, a + "2"));
    CHECK(ps3.content(a + "2") == "12345");
    CHECK(!ps3.files->rename(b, b + "2") && ps3.files->remove(b) && ps3.files->append(b, "x") && ps3.files->flush(b));
}

TEST(short_memory_is_no_failure_of_the_drive) {
    // Each allocation of the first append in turn, among them the buffer.
    const std::string path = "/dev_hdd0/ROMS/snes/a_name_that_needs_memory.part";
    bool worked = false;
    for (int good = 0; good < 100 && !worked; ++good) {
        Ps3 ps3;
        bool threw = false;
        try {
            const ShortMemory memory(good);
            worked = ps3.files->append(path, "abc");
        } catch (const std::bad_alloc&) {
            threw = true;
        }
        CHECK(threw != worked);
        if (threw) CHECK(ps3.disk.handles.empty() && ps3.files->append(path, "abc"));
        CHECK(ps3.files->flush(path) && ps3.disk.content(path) == "abc");
    }
    CHECK(worked);
}

TEST(lost_data_is_known_without_memory) {
    Ps3 ps3;
    const std::string path = "/dev_hdd0/ROMS/snes/a_name_that_needs_memory.part";
    CHECK(ps3.files->append(path, "abc"));
    ps3.disk.space = 0;
    {
        const ShortMemory memory(0);
        try {
            CHECK(!ps3.files->flush(path));
        } catch (const std::bad_alloc&) {
        }
    }
    ps3.disk.space = 1 << 20;
    CHECK(!ps3.files->flush(path));
    CHECK(ps3.files->truncate(path, 0) && ps3.files->append(path, "abc") && ps3.files->flush(path));
}

TEST(rename_and_remove) {
    Ps3 ps3;
    ps3.disk.put("/dev_hdd0/d/a", "a");
    ps3.disk.put("/dev_hdd0/d/b", "b");
    CHECK(!ps3.files->rename("/dev_hdd0/d/a", "/dev_hdd0/d/b"));
    CHECK(!ps3.files->rename("/dev_hdd0/d/x", "/dev_hdd0/d/y"));
    CHECK(ps3.content("/dev_hdd0/d/a") == "a" && ps3.content("/dev_hdd0/d/b") == "b");
    CHECK(ps3.files->rename("/dev_hdd0/d/a", "/dev_hdd0/d/c") && ps3.content("/dev_hdd0/d/c") == "a");
    CHECK(ps3.files->remove("/dev_hdd0/d/c") && ps3.files->remove("/dev_hdd0/d/c"));
    CHECK(!ps3.files->remove("/dev_hdd0/d"));
}

TEST(only_an_empty_folder_is_removed) {
    Ps3 ps3;
    ps3.disk.put("/dev_hdd0/d/a", "a");
    CHECK(!ps3.files->remove_folder("/dev_hdd0/d") && !ps3.files->remove_folder("/dev_hdd0/d/a"));
    CHECK(ps3.content("/dev_hdd0/d/a") == "a");
    CHECK(ps3.files->remove("/dev_hdd0/d/a") && ps3.files->remove_folder("/dev_hdd0/d") && !ps3.disk.has("/dev_hdd0/d"));
    CHECK(ps3.files->remove_folder("/dev_hdd0/d") && !ps3.files->remove_folder("/dev_usb000/d"));
}

TEST(write_atomic_replaces_and_leaves_nothing_else) {
    Ps3 ps3;
    CHECK(ps3.files->write_atomic(queuePath, "one") && ps3.content(queuePath) == "one");
    CHECK(ps3.files->write_atomic(queuePath, "two") && ps3.content(queuePath) == "two");
    CHECK(ps3.files->write_atomic(queuePath, "") && ps3.content(queuePath).empty());
    std::vector<std::string> names;
    CHECK(ps3.files->list(data, names) == FileResult::Ok && names == std::vector<std::string>{"queue.tsv"});
    CHECK(!ps3.files->write_atomic(data, "x"));
}

// The next thing the app does with the file, after switching the PS3 on again.
TEST(write_atomic_and_a_power_loss_at_each_call) {
    const std::vector<std::string> texts = {"the old content", "the new content, a little longer"};
    for (const bool hadOne : {false, true})
        for (int variant = 0; variant < 8; ++variant)
            for (int at = 1;; ++at) {
                Ps3 ps3;
                if (hadOne) CHECK(ps3.files->write_atomic(queuePath, texts[0]));
                ps3.disk.calls = 0;
                lose_power(ps3.disk, at, variant);
                const bool done = ps3.files->write_atomic(queuePath, texts[1]);
                const bool lost = ps3.disk.calls >= at;
                ps3.restart();
                const std::string before = hadOne ? texts[0] : "missing", now = ps3.content(queuePath);
                CHECK(now == texts[1] || (!done && now == before));
                switch (at % 4) {
                    case 0: CHECK(ps3.files->remove(queuePath) && ps3.content(queuePath) == "missing"); break;
                    case 1: CHECK(ps3.files->write_atomic(queuePath, "third") && ps3.content(queuePath) == "third"); break;
                    case 2:
                        if (now == "missing") break;
                        CHECK(ps3.files->rename(queuePath, data + "/queue.bad") && ps3.content(queuePath) == "missing");
                        CHECK(ps3.content(data + "/queue.bad") == now);
                        break;
                    default: CHECK(ps3.files->exists(queuePath) == (now != "missing"));
                }
                if (!lost) break;
            }
}

// The same without reading the file in between, so that what was left behind meets the next change.
TEST(changes_right_after_a_power_loss) {
    for (int variant = 0; variant < 8; ++variant)
        for (int at = 1;; ++at) {
            bool lost = false;
            for (const bool removes : {false, true}) {
                Ps3 ps3;
                CHECK(ps3.files->write_atomic(queuePath, "old"));
                ps3.disk.calls = 0;
                lose_power(ps3.disk, at, variant);
                ps3.files->write_atomic(queuePath, "new");
                lost = ps3.disk.calls >= at;
                ps3.restart();
                if (removes) CHECK(ps3.files->remove(queuePath));
                else CHECK(ps3.files->write_atomic(queuePath, "third"));
                ps3.restart();
                CHECK(ps3.content(queuePath) == (removes ? "missing" : "third"));
            }
            if (!lost) break;
        }
}

namespace {

// Looks at the folder itself, not through Ps3Files.
bool token_left(const TestDisk& disk) {
    for (const auto& entry : std::filesystem::directory_iterator(disk.root + data))
        if (disk.content(data + "/" + entry.path().filename().string()).find("rmm_new") != std::string::npos) return true;
    return false;
}

}  // namespace

TEST(no_token_is_left_after_a_remove) {
    const std::string account = data + "/account.txt";
    for (const bool hadOne : {false, true})
        for (const bool powerLoss : {false, true})
            for (int variant = 0; variant < (powerLoss ? 8 : 1); ++variant)
                for (int at = 1;; ++at) {
                    Ps3 ps3;
                    if (hadOne) CHECK(ps3.files->write_atomic(account, "old"));
                    std::filesystem::create_directories(ps3.disk.root + data);
                    ps3.disk.calls = 0;
                    if (powerLoss) lose_power(ps3.disk, at, variant);
                    else ps3.disk.failAt = at;
                    ps3.files->write_atomic(account, "rmm_new");
                    const bool reached = ps3.disk.calls >= at;
                    ps3.disk.failAt = 0;
                    if (powerLoss) ps3.restart();
                    CHECK(ps3.files->remove(account));
                    CHECK(!token_left(ps3.disk));
                    if (!reached) break;
                }
}

TEST(next_use_clears_what_a_power_loss_left) {
    Ps3 ps3;
    ps3.disk.put(data + "/account.txt.tmp", "rmm_new");
    CHECK(ps3.content(data + "/account.txt") == "missing" && !token_left(ps3.disk));
}

TEST(a_failed_rename_leaves_no_copy) {
    Ps3 ps3;
    ps3.files->write_atomic(queuePath, "old");
    for (int at = 1; at < 12; ++at) {
        ps3.disk.failAt = ps3.disk.calls + at;
        if (ps3.files->write_atomic(queuePath, "new")) ps3.files->write_atomic(queuePath, "old");
        ps3.disk.failAt = 0;
        CHECK(!ps3.disk.has(queuePath + ".tmp"));
    }
}

TEST(one_failed_call_never_looks_like_a_missing_file) {
    for (int at = 1; at < 30; ++at) {
        Ps3 ps3;
        CHECK(ps3.files->write_atomic(queuePath, "old"));
        ps3.disk.failAt = ps3.disk.calls + at;
        const bool done = ps3.files->write_atomic(queuePath, "new");
        const std::string now = ps3.content(queuePath);
        CHECK(now == "new" || now == "failed" || (!done && now == "old"));
        ps3.disk.failAt = 0;
        CHECK(ps3.content(queuePath) == "new" || (!done && ps3.content(queuePath) == "old"));
    }
}

TEST(threads_use_it_together) {
    Ps3 ps3;
    std::string whole;
    std::thread other([&] {
        for (int i = 0; i < 200; ++i) {
            ps3.files->write_atomic(data + "/lease", std::to_string(i));
            CHECK(ps3.content(data + "/lease") == std::to_string(i));
        }
    });
    for (int i = 0; i < 400; ++i) {
        const std::string piece = bytes(3000, i);
        CHECK(ps3.files->append("/dev_hdd0/d/a", piece));
        whole += piece;
        if (i % 50 == 0) CHECK(ps3.files->flush("/dev_hdd0/d/a"));
    }
    other.join();
    CHECK(ps3.files->flush("/dev_hdd0/d/a") && ps3.disk.content("/dev_hdd0/d/a") == whole);
}

namespace {

const std::string cueText = "FILE \"a.bin\" BINARY\n  TRACK 01 MODE2/2352\n";

// The queue on these files, as in queue_power_test.cpp.
struct Download {
    Ps3 ps3;
    FakeHttp http;
    uint64_t clock = 1000;
    std::unique_ptr<Console> console;
    const bool replace;
    Item item;

    explicit Download(bool replaces)
        : replace(replaces), item(game(http, 1, {{"a.bin", bytes(330, 1)}, {"a.cue", cueText}})) {
        item.replace = replace;
        if (replace) {
            ps3.disk.put(roms + "a.bin", "the old track");
            ps3.disk.put(roms + "a.cue", "the old cue");
        }
        start();
    }
    void start() { console = std::make_unique<Console>(*ps3.files, http, clock); }
    void restart() {
        console = nullptr;
        ps3.restart();
        clock += 60;
        start();
    }
    void run() {
        if (console->queue.items().empty()) console->queue.add({item});
        for (int i = 0; i < 4 && !console->all_ready(); ++i) console->run();
        console->run();
    }
    // Never a wrong or half file under a game's name.
    bool names_are_right() const {
        const std::string bin = ps3.disk.content(roms + "a.bin"), cue = ps3.disk.content(roms + "a.cue");
        const std::string oldBin = replace ? "the old track" : "nothing there";
        const std::string oldCue = replace ? "the old cue" : "nothing there";
        return (bin == bytes(330, 1) || bin == oldBin || bin == "nothing there") &&
               (cue == cueText || cue == oldCue || cue == "nothing there") && (cue != cueText || bin == bytes(330, 1));
    }
    bool finished() const {
        std::vector<std::string> names;
        for (const auto& entry : std::filesystem::directory_iterator(ps3.disk.root + roms))
            names.push_back(entry.path().filename());
        std::ranges::sort(names);
        return console->all_ready() && ps3.disk.content(roms + "a.bin") == bytes(330, 1) &&
               ps3.disk.content(roms + "a.cue") == cueText && names == std::vector<std::string>{"a.bin", "a.cue"};
    }
};

void download_with_a_power_loss_at_each_call(bool replace) {
    int calls = 0;
    {
        Download whole(replace);
        whole.run();
        CHECK(whole.finished());
        calls = whole.ps3.disk.calls;
    }
    CHECK(calls > 50);
    int wrong = 0;
    for (const int variant : {0, 3, 5, 6})  // each kind of loss with and without each other one
        for (int at = 1; at <= calls; ++at) {
            Download download(replace);
            lose_power(download.ps3.disk, at, variant);
            download.run();
            const bool right = download.names_are_right();
            download.restart();
            download.run();
            if (right && download.finished()) continue;
            if (++wrong < 5) std::printf("  call %d, variant %d: %s\n", at, variant, download.console->reason("1").c_str());
        }
    CHECK(wrong == 0);
}

}  // namespace

TEST(no_late_bytes_after_a_lost_lease) {
    Download one(false);
    one.console->queue.add({one.item});
    const std::string part = roms + "a.bin.part";
    one.http.onChunk = [&](size_t sent) {
        if (sent != 80) return;
        one.clock += 10;  // blocked for so long that the other program could take it
        one.ps3.disk.put(leaseFile, "helper\t" + std::to_string(one.clock) + "\t99\theld\n");
    };
    one.console->run();
    CHECK(one.console->state("1") == State::Waiting && one.ps3.disk.handles.empty());
    // The other program goes on with the file.
    one.ps3.disk.put(part, "of the helper");
    uint64_t size = 0;
    CHECK(one.ps3.files->append("/dev_hdd0/other", "x") && one.ps3.files->flush("/dev_hdd0/other"));
    CHECK(one.ps3.files->size(part, size) == FileResult::Ok);
    CHECK(one.ps3.disk.content(part) == "of the helper");
}

TEST(download_and_a_power_loss_at_each_call) { download_with_a_power_loss_at_each_call(false); }
TEST(replacement_and_a_power_loss_at_each_call) { download_with_a_power_loss_at_each_call(true); }

TEST_MAIN

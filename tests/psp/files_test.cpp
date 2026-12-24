// The PSP's Files on a real folder, alone and under the queue: with a power loss at every single call to the memory stick, and
// with a stick that is taken out, put back or exchanged.
#include "files_psp.hpp"
#include "games.hpp"
#include "queue_tools.hpp"
#include "rb/room.hpp"
#include "short_memory.hpp"
#include "test_disk.hpp"
#include "zips.hpp"

#include <chrono>
#include <thread>

using rb::FileResult;

namespace {

const std::string queuePath = data + "/queue.tsv", games = "ms0:/ROMs/snes/", awayText = "The memory stick isn't there";

struct Psp {
    TestDisk disk;
    std::unique_ptr<PspFiles> files = std::make_unique<PspFiles>();

    void restart() {
        files = nullptr;
        disk.restart();
        files = std::make_unique<PspFiles>();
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
    disk.changesVanish = variant & 8;
}

}  // namespace

TEST(reads_parts_and_the_end) {
    Psp psp;
    psp.disk.put("ms0:/d/a", "0123456789");
    char buffer[4];
    size_t got = 99;
    CHECK(psp.files->read("ms0:/d/a", 3, buffer, 4, got) == FileResult::Ok && std::string(buffer, got) == "3456");
    CHECK(psp.files->read("ms0:/d/a", 8, buffer, 4, got) == FileResult::Ok && std::string(buffer, got) == "89");
    CHECK(psp.files->read("ms0:/d/a", 10, buffer, 4, got) == FileResult::Ok && got == 0);
    CHECK(psp.files->read("ms0:/d/a", 5ull << 32, buffer, 4, got) == FileResult::Ok && got == 0);
    CHECK(psp.files->read("ms0:/d/b", 0, buffer, 4, got) == FileResult::Missing && got == 0);
    CHECK(psp.files->read("ms0:/d", 0, buffer, 4, got) == FileResult::Failed && got == 0);
}

TEST(sizes_folders_and_names) {
    Psp psp;
    psp.disk.put("ms0:/d/a", "abc");
    psp.disk.put("ms0:/d/e/b", "x");
    uint64_t bytes = 9;
    CHECK(psp.files->size("ms0:/d/a", bytes) == FileResult::Ok && bytes == 3);
    CHECK(psp.files->size("ms0:/d/x", bytes) == FileResult::Missing && bytes == 0);
    CHECK(psp.files->size("ms0:/d", bytes) == FileResult::Failed && bytes == 0);
    CHECK(psp.files->exists("ms0:/d/a") && psp.files->exists("ms0:/d") && !psp.files->exists("ms0:/x/y"));
    std::vector<std::string> names = {"old"};
    CHECK(psp.files->list("ms0:/d", names) == FileResult::Ok);
    std::ranges::sort(names);
    CHECK(names == std::vector<std::string>{"a", "e"});
    CHECK(psp.files->list("ms0:/x", names) == FileResult::Missing && names.empty());
    CHECK(psp.files->list("ms0:/d/a", names) == FileResult::Failed && psp.files->list("ms0:/d/x", names) == FileResult::Missing);
}

TEST(a_file_of_nearly_4_gb) {
    Psp psp;
    psp.disk.put("ms0:/d/big", "");
    constexpr uint64_t size = (4ull << 30) - 10;
    std::filesystem::resize_file(psp.disk.real("ms0:/d/big"), size);
    CHECK(psp.files->append("ms0:/d/big", "end") && psp.files->flush("ms0:/d/big"));
    uint64_t bytes = 0;
    CHECK(psp.files->size("ms0:/d/big", bytes) == FileResult::Ok && bytes == size + 3);
    char buffer[8];
    size_t got = 0;
    CHECK(psp.files->read("ms0:/d/big", size, buffer, 8, got) == FileResult::Ok && std::string(buffer, got) == "end");
    CHECK(psp.files->truncate("ms0:/d/big", size + 1));
    CHECK(psp.files->size("ms0:/d/big", bytes) == FileResult::Ok && bytes == size + 1);
}

TEST(a_drive_that_is_not_there) {
    Psp psp;
    const std::string path = "ef0:/d/a";
    uint64_t bytes = 9;
    size_t got = 9;
    char buffer[4];
    std::vector<std::string> names;
    CHECK(psp.files->size(path, bytes) == FileResult::Failed && bytes == 0);
    CHECK(psp.files->read(path, 0, buffer, 4, got) == FileResult::Failed && got == 0);
    CHECK(psp.files->free_bytes(path, bytes) == FileResult::Failed && bytes == 0);
    CHECK(psp.files->list("ef0:/d", names) == FileResult::Failed);
    CHECK(psp.files->exists(path));  // nobody can say that it isn't
    CHECK(!psp.files->append(path, "x") && !psp.files->write_atomic(path, "x") && !psp.files->remove(path));
}

TEST(free_space_of_a_folder_to_come) {
    Psp psp;
    psp.disk.space = 6ull << 30;
    uint64_t bytes = 0;
    CHECK(psp.files->free_bytes("ms0:/ROMs/snes/a.sfc", bytes) == FileResult::Ok && bytes == 6ull << 30);
}

TEST(appends_keep_the_file_open) {
    Psp psp;
    const std::string path = "ms0:/ROMs/snes/a.part";
    std::string whole;
    for (int i = 0; i < 300; ++i) {
        const std::string piece = bytes(16'000, i);
        CHECK(psp.files->append(path, piece));
        whole += piece;
        if (i % 100 == 50) CHECK(psp.files->flush(path) && psp.disk.content(path) == whole);
    }
    CHECK(psp.disk.opened == 4);  // again after each flush, because only close writes the size
    CHECK(psp.files->flush(path) && psp.disk.content(path) == whole);

    std::string found, buffer(65536, '\0');
    for (size_t got = 1; got > 0; found.append(buffer, 0, got))
        CHECK(psp.files->read(path, found.size(), buffer.data(), buffer.size(), got) == FileResult::Ok);
    CHECK(found == whole);
    CHECK(psp.disk.opened <= 6);
}

TEST(appended_data_is_seen_at_once) {
    Psp psp;
    const std::string path = "ms0:/d/a";
    uint64_t size = 0;
    CHECK(psp.files->append(path, "abc"));
    CHECK(psp.files->size(path, size) == FileResult::Ok && size == 3);
    CHECK(psp.files->append(path, "def"));
    CHECK(psp.content(path) == "abcdef");
    CHECK(psp.files->append(path, "") && psp.files->append("ms0:/d/empty", ""));
    CHECK(psp.content("ms0:/d/empty").empty());
    CHECK(psp.files->append(path, "ghi") && psp.files->rename(path, "ms0:/d/b"));
    CHECK(psp.content("ms0:/d/b") == "abcdefghi" && psp.content(path) == "missing");
    CHECK(psp.files->append("ms0:/d/b", "jkl") && psp.files->truncate("ms0:/d/b", 10));
    CHECK(psp.content("ms0:/d/b") == "abcdefghij");
    CHECK(!psp.files->truncate("ms0:/d/b", 11) && !psp.files->truncate("ms0:/d/x", 0));
    CHECK(psp.files->append("ms0:/d/b", "k") && psp.files->remove("ms0:/d/b"));
    CHECK(psp.content("ms0:/d/b") == "missing");
}

// Appended data can wait in memory, so a full drive may only be noticed later. A flush must then not say that all is well.
TEST(flush_tells_when_appended_data_was_lost) {
    for (const bool otherFile : {false, true}) {
        Psp psp;
        psp.disk.space = 4;
        const std::string path = "ms0:/d/a";
        psp.files->append(path, "12345");
        if (otherFile) psp.files->append("ms0:/d/b", "x");
        CHECK(!psp.files->flush(path));
        psp.disk.space = 100;
        CHECK(psp.files->truncate(path, 0) && psp.files->append(path, "12345") && psp.files->flush(path));
        CHECK(psp.content(path) == "12345");
    }
    Psp psp;
    CHECK(!psp.files->flush("ms0:/d/none"));
}

TEST(lost_data_of_two_files) {
    Psp psp;
    psp.disk.space = 4;
    const std::string a = "ms0:/d/a", b = "ms0:/d/b";
    psp.files->append(a, "12345");
    psp.files->append(b, "12345");
    CHECK(!psp.files->flush(b) && !psp.files->flush(a));
    CHECK(!psp.files->rename(a, a + "2") && !psp.files->rename(b, b + "2"));
    psp.disk.space = 100;
    CHECK(!psp.files->flush(a));  // more space doesn't bring it back
    CHECK(psp.files->truncate(a, 0) && psp.files->append(a, "12345") && psp.files->flush(a) && psp.files->rename(a, a + "2"));
    CHECK(psp.content(a + "2") == "12345");
    CHECK(!psp.files->rename(b, b + "2") && psp.files->remove(b) && psp.files->append(b, "x") && psp.files->flush(b));
}

TEST(short_memory_is_no_failure_of_the_drive) {
    // Each allocation of the first append in turn, among them the buffer.
    const std::string path = "ms0:/ROMs/snes/a_name_that_needs_memory.part";
    bool worked = false;
    for (int good = 0; good < 100 && !worked; ++good) {
        Psp psp;
        bool threw = false;
        try {
            const ShortMemory memory(good);
            worked = psp.files->append(path, "abc");
        } catch (const std::bad_alloc&) {
            threw = true;
        }
        CHECK(threw != worked);
        if (threw) CHECK(psp.disk.handles.empty() && psp.files->append(path, "abc"));
        CHECK(psp.files->flush(path) && psp.disk.content(path) == "abc");
    }
    CHECK(worked);
}

TEST(lost_data_is_known_without_memory) {
    Psp psp;
    const std::string path = "ms0:/ROMs/snes/a_name_that_needs_memory.part";
    CHECK(psp.files->append(path, "abc"));
    psp.disk.space = 0;
    {
        const ShortMemory memory(0);
        try {
            CHECK(!psp.files->flush(path));
        } catch (const std::bad_alloc&) {
        }
    }
    psp.disk.space = 1 << 20;
    CHECK(!psp.files->flush(path));
    CHECK(psp.files->truncate(path, 0) && psp.files->append(path, "abc") && psp.files->flush(path));
}

TEST(rename_and_remove) {
    Psp psp;
    psp.disk.put("ms0:/d/a", "a");
    psp.disk.put("ms0:/d/b", "b");
    CHECK(!psp.files->rename("ms0:/d/a", "ms0:/d/b"));
    CHECK(!psp.files->rename("ms0:/d/x", "ms0:/d/y"));
    CHECK(psp.content("ms0:/d/a") == "a" && psp.content("ms0:/d/b") == "b");
    CHECK(psp.files->rename("ms0:/d/a", "ms0:/d/c") && psp.content("ms0:/d/c") == "a");
    CHECK(psp.files->remove("ms0:/d/c") && psp.files->remove("ms0:/d/c"));
    CHECK(!psp.files->remove("ms0:/d"));
}

TEST(only_an_empty_folder_is_removed) {
    Psp psp;
    psp.disk.put("ms0:/d/a", "a");
    CHECK(!psp.files->remove_folder("ms0:/d") && !psp.files->remove_folder("ms0:/d/a"));
    CHECK(psp.content("ms0:/d/a") == "a");
    CHECK(psp.files->remove("ms0:/d/a") && psp.files->remove_folder("ms0:/d") && !psp.disk.has("ms0:/d"));
    CHECK(psp.files->remove_folder("ms0:/d") && !psp.files->remove_folder("ef0:/d"));
}

TEST(write_atomic_replaces_and_leaves_nothing_else) {
    Psp psp;
    CHECK(psp.files->write_atomic(queuePath, "one") && psp.content(queuePath) == "one");
    CHECK(psp.files->write_atomic(queuePath, "two") && psp.content(queuePath) == "two");
    CHECK(psp.files->write_atomic(queuePath, "") && psp.content(queuePath).empty());
    std::vector<std::string> names;
    CHECK(psp.files->list(data, names) == FileResult::Ok && names == std::vector<std::string>{"queue.tsv"});
    CHECK(!psp.files->write_atomic(data, "x"));
}

// The next thing the app does with the file, after switching the PSP on again.
TEST(write_atomic_and_a_power_loss_at_each_call) {
    const std::vector<std::string> texts = {"the old content", "the new content, a little longer"};
    for (const bool hadOne : {false, true})
        for (int variant = 0; variant < 16; ++variant)
            for (int at = 1;; ++at) {
                Psp psp;
                if (hadOne) CHECK(psp.files->write_atomic(queuePath, texts[0]));
                psp.disk.calls = 0;
                lose_power(psp.disk, at, variant);
                const bool done = psp.files->write_atomic(queuePath, texts[1]);
                const bool lost = psp.disk.calls >= at;
                psp.restart();
                const std::string before = hadOne ? texts[0] : "missing", now = psp.content(queuePath);
                CHECK(now == texts[1] || (!done && now == before));
                switch (at % 4) {
                    case 0: CHECK(psp.files->remove(queuePath) && psp.content(queuePath) == "missing"); break;
                    case 1: CHECK(psp.files->write_atomic(queuePath, "third") && psp.content(queuePath) == "third"); break;
                    case 2:
                        if (now == "missing") break;
                        CHECK(psp.files->rename(queuePath, data + "/queue.bad") && psp.content(queuePath) == "missing");
                        CHECK(psp.content(data + "/queue.bad") == now);
                        break;
                    default: CHECK(psp.files->exists(queuePath) == (now != "missing"));
                }
                if (!lost) break;
            }
}

// The same without reading the file in between, so that what was left behind meets the next change.
TEST(changes_right_after_a_power_loss) {
    for (int variant = 0; variant < 16; ++variant)
        for (int at = 1;; ++at) {
            bool lost = false;
            for (const bool removes : {false, true}) {
                Psp psp;
                CHECK(psp.files->write_atomic(queuePath, "old"));
                psp.disk.calls = 0;
                lose_power(psp.disk, at, variant);
                psp.files->write_atomic(queuePath, "new");
                lost = psp.disk.calls >= at;
                psp.restart();
                if (removes) CHECK(psp.files->remove(queuePath));
                else CHECK(psp.files->write_atomic(queuePath, "third"));
                psp.restart();
                CHECK(psp.content(queuePath) == (removes ? "missing" : "third"));
            }
            if (!lost) break;
        }
}

namespace {

// Looks at the folder itself, not through PspFiles.
bool token_left(const TestDisk& disk) {
    for (const auto& entry : std::filesystem::directory_iterator(disk.real(data)))
        if (disk.content(data + "/" + entry.path().filename().string()).find("rmm_new") != std::string::npos) return true;
    return false;
}

}  // namespace

TEST(no_token_is_left_after_a_remove) {
    const std::string account = data + "/account.txt";
    for (const bool hadOne : {false, true})
        for (const bool powerLoss : {false, true})
            for (int variant = 0; variant < (powerLoss ? 16 : 1); ++variant)
                for (int at = 1;; ++at) {
                    Psp psp;
                    if (hadOne) CHECK(psp.files->write_atomic(account, "old"));
                    std::filesystem::create_directories(psp.disk.real(data));
                    psp.disk.calls = 0;
                    if (powerLoss) lose_power(psp.disk, at, variant);
                    else psp.disk.failAt = at;
                    psp.files->write_atomic(account, "rmm_new");
                    const bool reached = psp.disk.calls >= at;
                    psp.disk.failAt = 0;
                    if (powerLoss) psp.restart();
                    CHECK(psp.files->remove(account));
                    CHECK(!token_left(psp.disk));
                    if (!reached) break;
                }
}

TEST(next_use_clears_what_a_power_loss_left) {
    Psp psp;
    psp.disk.put(data + "/account.txt.tmp", "rmm_new");
    CHECK(psp.content(data + "/account.txt") == "missing" && !token_left(psp.disk));
}

TEST(a_failed_rename_leaves_no_copy) {
    Psp psp;
    psp.files->write_atomic(queuePath, "old");
    for (int at = 1; at < 12; ++at) {
        psp.disk.failAt = psp.disk.calls + at;
        if (psp.files->write_atomic(queuePath, "new")) psp.files->write_atomic(queuePath, "old");
        psp.disk.failAt = 0;
        CHECK(!psp.disk.has(queuePath + ".tmp"));
    }
}

TEST(one_failed_call_never_looks_like_a_missing_file) {
    for (int at = 1; at < 30; ++at) {
        Psp psp;
        CHECK(psp.files->write_atomic(queuePath, "old"));
        psp.disk.failAt = psp.disk.calls + at;
        const bool done = psp.files->write_atomic(queuePath, "new");
        const std::string now = psp.content(queuePath);
        CHECK(now == "new" || now == "failed" || (!done && now == "old"));
        psp.disk.failAt = 0;
        CHECK(psp.content(queuePath) == "new" || (!done && psp.content(queuePath) == "old"));
    }
}

TEST(threads_use_it_together) {
    Psp psp;
    std::string whole;
    std::thread other([&] {
        for (int i = 0; i < 200; ++i) {
            psp.files->write_atomic(data + "/lease", std::to_string(i));
            CHECK(psp.content(data + "/lease") == std::to_string(i));
        }
    });
    for (int i = 0; i < 400; ++i) {
        const std::string piece = bytes(3000, i);
        CHECK(psp.files->append("ms0:/d/a", piece));
        whole += piece;
        if (i % 50 == 0) CHECK(psp.files->flush("ms0:/d/a"));
    }
    other.join();
    CHECK(psp.files->flush("ms0:/d/a") && psp.disk.content("ms0:/d/a") == whole);
}

// ---- What only a memory stick does

TEST(capitals_make_no_other_name) {
    Psp psp;
    psp.disk.put("ms0:/d/Alpha.iso", "old");
    psp.disk.put("ms0:/d/new.part", "new");
    CHECK(!psp.files->rename("ms0:/d/new.part", "ms0:/d/ALPHA.ISO") && !psp.files->rename("ms0:/d/new.part", "ms0:/D/alpha.iso"));
    CHECK(psp.content("ms0:/d/alpha.iso") == "old" && psp.content("ms0:/d/new.part") == "new");
    CHECK(!psp.files->rename("ms0:/d/Alpha.iso", "ms0:/d/ALPHA.iso"));  // the same file: not known what the PSP does
    CHECK(psp.content("ms0:/d/Alpha.iso") == "old" && psp.files->exists("MS0:/D/ALPHA.ISO"));
    // One file under two spellings, while it is open.
    CHECK(psp.files->append("ms0:/d/New.part", "+1") && psp.files->append("ms0:/d/new.PART", "+2"));
    CHECK(psp.content("ms0:/D/new.part") == "new+1+2" && psp.files->flush("ms0:/d/NEW.part"));
    CHECK(psp.files->rename("ms0:/D/NEW.part", "ms0:/d/b") && psp.content("ms0:/d/b") == "new+1+2");
}

// The PSP would leave the file in its own folder.
TEST(rename_to_another_folder_is_refused) {
    Psp psp;
    psp.disk.put("ms0:/d/a", "a");
    psp.disk.put("ms0:/e/b", "b");
    CHECK(!psp.files->rename("ms0:/d/a", "ms0:/e/a") && psp.content("ms0:/d/a") == "a" && psp.content("ms0:/e/a") == "missing");
}

TEST(a_write_of_three_seconds_loses_nothing) {
    Psp psp;
    using namespace std::chrono;
    const std::string path = "ms0:/d/a", whole = bytes(200'000, 1);
    std::atomic<bool> writing = false;
    bool slow = true;
    psp.disk.before = [&](std::string_view call) {
        if (call != "write" || !std::exchange(slow, false)) return;
        writing = true;
        std::this_thread::sleep_for(seconds(3));
        writing = false;
    };
    std::thread other([&] {
        while (!writing) std::this_thread::yield();
        for (int i = 0; i < 10; ++i) {
            const auto start = steady_clock::now();
            CHECK(psp.files->present() && steady_clock::now() - start < milliseconds(500));
        }
        CHECK(writing);
        CHECK(psp.files->write_atomic(data + "/lease", "x") && psp.content(data + "/lease") == "x");
    });
    for (size_t at = 0; at < whole.size(); at += 1000) CHECK(psp.files->append(path, std::string_view(whole).substr(at, 1000)));
    CHECK(psp.files->flush(path));
    other.join();
    CHECK(psp.disk.content(path) == whole);
}

TEST(nothing_is_missing_while_the_stick_is_out) {
    for (const bool looksMissing : {false, true}) {
        Psp psp;
        psp.disk.goneLooksMissing = looksMissing;
        psp.disk.put("ms0:/d/a", "abc");
        CHECK(psp.files->write_atomic(queuePath, "old") && psp.files->present() && psp.content("ms0:/d/a") == "abc");
        psp.disk.take_out();
        CHECK(!psp.files->present());
        for (const std::string& path : {std::string("ms0:/d/a"), std::string("ms0:/d"), std::string("ms0:/never/b"), queuePath}) {
            uint64_t size = 9;
            size_t got = 9;
            char buffer[4];
            std::vector<std::string> names = {"x"};
            CHECK(psp.files->exists(path));
            CHECK(psp.files->size(path, size) == FileResult::Failed && size == 0);
            CHECK(psp.files->read(path, 0, buffer, 4, got) == FileResult::Failed && got == 0);
            CHECK(psp.files->list(path, names) == FileResult::Failed && names.empty());
            CHECK(psp.files->free_bytes(path, size) == FileResult::Failed);
            CHECK(!psp.files->remove(path) && !psp.files->remove_folder(path) && !psp.files->truncate(path, 0));
            CHECK(!psp.files->append(path, "x") && !psp.files->flush(path) && !psp.files->write_atomic(path, "x"));
            CHECK(!psp.files->rename(path, path + "2"));
        }
        psp.disk.put_in();
        CHECK(psp.files->present() && psp.content("ms0:/d/a") == "abc" && psp.content(queuePath) == "old");
        CHECK(psp.content("ms0:/never/b") == "missing");
    }
}

// The stick comes back between two calls, so one can say that there is no such file although there is.
TEST(a_stick_that_comes_back_during_a_call) {
    const auto once = [](int at, auto act) {
        Psp psp;
        psp.disk.goneLooksMissing = true;
        psp.disk.put("ms0:/d/a", "abc");
        CHECK(psp.files->write_atomic(queuePath, "old"));
        psp.disk.take_out();
        int calls = 0;
        psp.disk.before = [&](std::string_view) {
            if (++calls == at) psp.disk.put_in();
        };
        act(psp);
    };
    for (int at = 1; at < 12; ++at)
        for (const std::string& path : {std::string("ms0:/d/a"), queuePath}) {
            once(at, [&](Psp& psp) { CHECK(psp.files->exists(path)); });
            once(at, [&](Psp& psp) { CHECK(psp.content(path) != "missing"); });
            once(at, [&](Psp& psp) {
                uint64_t size = 0;
                std::vector<std::string> names;
                CHECK(psp.files->size(path, size) != FileResult::Missing && psp.files->list("ms0:/d", names) != FileResult::Missing);
            });
            once(at, [&](Psp& psp) {
                const bool gone = psp.files->remove(path);
                psp.disk.before = {};
                psp.disk.put_in();
                CHECK(psp.content(path) == (gone ? "missing" : path == queuePath ? "old" : "abc"));
            });
        }
}

TEST(an_open_file_after_sleep) {
    for (const bool sized : {false, true}) {
        Psp psp;
        const std::string path = "ms0:/d/a", whole = bytes(300'000, 1);
        CHECK(psp.files->append(path, whole.substr(0, 100'000)) && psp.files->flush(path));
        CHECK(psp.files->append(path, whole.substr(100'000, 50'000)));  // nothing of it is written yet
        std::string start(100, '\0');
        size_t got = 0;
        psp.disk.put("ms0:/d/b", whole);
        CHECK(psp.files->read("ms0:/d/b", 0, start.data(), 100, got) == FileResult::Ok);
        psp.disk.sleep(sized);
        CHECK(psp.files->read("ms0:/d/b", 100, start.data(), 100, got) == FileResult::Ok && start == whole.substr(100, 100));
        CHECK(psp.files->append(path, whole.substr(150'000, 100'000)));
        psp.disk.sleep(sized);
        const bool rest = psp.files->append(path, whole.substr(250'000)) && psp.files->flush(path);
        // What was written just before is only there when the PSP put the size on the stick. Else flush says that it is lost.
        CHECK(rest == sized);
        if (!rest) {
            CHECK(!psp.files->flush(path) && !psp.files->rename(path, path + "2") && psp.files->truncate(path, 100'000));
            CHECK(psp.files->append(path, whole.substr(100'000)) && psp.files->flush(path));
        }
        CHECK(psp.disk.content(path) == whole);
    }
}

// Closed because another file was appended to, and then taken with the stick.
TEST(flush_after_the_stick_was_out_tells_what_was_lost) {
    for (const bool more : {false, true}) {
        Psp psp;
        const std::string path = "ms0:/d/a";
        CHECK(psp.files->append(path, "abc") && psp.files->flush(path));
        CHECK(psp.files->append(path, "def") && psp.files->append("ms0:/d/b", "x"));
        psp.disk.take_out();
        psp.disk.put_in();
        if (more) psp.files->append(path, "ghi");
        CHECK(!psp.files->flush(path) && !psp.files->flush(path));
        CHECK(!psp.files->rename(path, path + "2") && psp.files->truncate(path, 3) && psp.files->flush(path) && psp.content(path) == "abc");
    }
}

// After true, a power loss takes nothing back, not even the change of a name.
TEST(what_returned_true_stays) {
    for (int act = 0; act < 5; ++act) {
        Psp psp;
        psp.disk.changesVanish = true;
        psp.disk.put("ms0:/d/a", "abcdef");
        std::filesystem::create_directories(psp.disk.real("ms0:/d") + "/empty");
        switch (act) {
            case 0: CHECK(psp.files->rename("ms0:/d/a", "ms0:/d/b")); break;
            case 1: CHECK(psp.files->remove("ms0:/d/a")); break;
            case 2: CHECK(psp.files->truncate("ms0:/d/a", 3)); break;
            case 3: CHECK(psp.files->remove_folder("ms0:/d/empty")); break;
            default: CHECK(psp.files->write_atomic(queuePath, "one") && psp.files->write_atomic(queuePath, "two"));
        }
        psp.disk.take_out();
        psp.restart();
        CHECK(psp.content("ms0:/d/a") == (act < 2 ? "missing" : act == 2 ? "abc" : "abcdef"));
        CHECK(act != 0 || psp.content("ms0:/d/b") == "abcdef");
        CHECK(psp.disk.has("ms0:/d/empty") == (act != 3) && (act != 4 || psp.content(queuePath) == "two"));
    }
}

// A remove whose sync failed can be undone later, so asking again has to sync too.
TEST(a_second_remove_makes_the_first_one_sure) {
    Psp psp;
    psp.disk.changesVanish = true;
    psp.disk.put("ms0:/d/a", "a");
    bool fail = true;
    psp.disk.before = [&](std::string_view call) {
        if (call == "sync" && std::exchange(fail, false)) psp.disk.failAt = psp.disk.calls + 1;
    };
    CHECK(!psp.files->remove("ms0:/d/a") && psp.files->remove("ms0:/d/a"));
    psp.disk.take_out();
    psp.disk.put_in();
    CHECK(psp.content("ms0:/d/a") == "missing");
}

namespace {

const std::string cueText = "FILE \"a.bin\" BINARY\n  TRACK 01 MODE2/2352\n";

// The queue on these files, as in queue_power_test.cpp.
struct Download {
    Psp psp;
    FakeHttp http;
    uint64_t clock = 1000;
    std::unique_ptr<Console> console;
    const bool replace;
    Item item;

    explicit Download(bool replaces)
        : replace(replaces), item(game(http, 1, {{"a.bin", bytes(330, 1)}, {"a.cue", cueText}}, games)) {
        item.replace = replace;
        psp.disk.put(data + "/install-id.txt", std::string(32, 'a'));
        if (replace) {
            psp.disk.put(games + "a.bin", "the old track");
            psp.disk.put(games + "a.cue", "the old cue");
        }
        start();
    }
    void start() { console = std::make_unique<Console>(*psp.files, http, clock); }
    void restart() {
        console = nullptr;
        psp.restart();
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
        const std::string bin = psp.disk.content(games + "a.bin"), cue = psp.disk.content(games + "a.cue");
        const std::string oldBin = replace ? "the old track" : "nothing there";
        const std::string oldCue = replace ? "the old cue" : "nothing there";
        return (bin == bytes(330, 1) || bin == oldBin || bin == "nothing there") &&
               (cue == cueText || cue == oldCue || cue == "nothing there") && (cue != cueText || bin == bytes(330, 1));
    }
    bool finished() const {
        std::vector<std::string> names;
        for (const auto& entry : std::filesystem::directory_iterator(psp.disk.real(games)))
            names.push_back(entry.path().filename());
        std::ranges::sort(names);
        return console->all_ready() && psp.disk.content(games + "a.bin") == bytes(330, 1) &&
               psp.disk.content(games + "a.cue") == cueText && names == std::vector<std::string>{"a.bin", "a.cue"};
    }
};

void download_with_a_power_loss_at_each_call(bool replace) {
    int calls = 0;
    {
        Download whole(replace);
        whole.run();
        CHECK(whole.finished());
        calls = whole.psp.disk.calls;
    }
    CHECK(calls > 50);
    int wrong = 0;
    constexpr int variants[] = {0, 7, 11, 13, 14};  // each kind of loss with and without each other one
    for (int at = 1; at <= calls; ++at) {
        const int variant = variants[at % 5];
        Download download(replace);
        lose_power(download.psp.disk, at, variant);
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
    const std::string part = games + "a.bin.part";
    one.http.onChunk = [&](size_t sent) {
        if (sent != 80) return;
        one.clock += 10;  // blocked for so long that the other program could take it
        one.psp.disk.put(leaseFile, "helper\t" + std::to_string(one.clock) + "\t99\theld\n");
    };
    one.console->run();
    CHECK(one.console->state("1") == State::Waiting && one.psp.disk.handles.empty());
    // The other program goes on with the file.
    one.psp.disk.put(part, "of the helper");
    uint64_t size = 0;
    CHECK(one.psp.files->append("ms0:/other", "x") && one.psp.files->flush("ms0:/other"));
    CHECK(one.psp.files->size(part, size) == FileResult::Ok);
    CHECK(one.psp.disk.content(part) == "of the helper");
}

TEST(download_and_a_power_loss_at_each_call) { download_with_a_power_loss_at_each_call(false); }
TEST(replacement_and_a_power_loss_at_each_call) { download_with_a_power_loss_at_each_call(true); }

// ---- The queue while the stick is out

namespace {

// The app goes on running, and looks at the queue once a second.
struct Outside : Download {
    explicit Outside(bool replaces = false) : Download(replaces) {
        console->queue.add({item});
    }
    void seconds(int count) {
        for (int i = 0; i < count; ++i) {
            console->run();
            ++clock;
        }
    }
    bool waits_for_it() const { return console->state("1") == State::Waiting && console->reason("1") == awayText; }
    // Nothing of the queue is on the stick that is there now.
    bool untouched() const { return !psp.disk.has(games) && !psp.disk.has(leaseFile) && !psp.disk.has(queuePath + ".new"); }
};

}  // namespace

TEST(the_stick_is_out_in_the_middle_of_a_download) {
    for (const size_t chunk : {size_t{0}, size_t{200}}) {
        Outside one;
        one.http.onChunk = [&](size_t sent) {
            if (sent == chunk) one.psp.disk.take_out();
        };
        one.seconds(1);
        one.http.onChunk = {};
        const size_t fetches = one.http.fetches.size();
        CHECK(one.waits_for_it() && one.psp.disk.handles.empty());
        const int waited = one.console->waited, calls = one.psp.disk.calls;
        one.seconds(600);
        CHECK(one.waits_for_it() && one.http.fetches.size() == fetches && one.console->waited == waited);
        CHECK(one.psp.disk.calls - calls < 600 * 12);
        one.psp.disk.put_in();
        one.seconds(1);
        CHECK(one.finished());
        CHECK(one.http.fetches.at(fetches).offset == (chunk > 0 ? 120 : 0));  // from the last record
    }
}

// Out at every single call, for a while or only for a moment.
TEST(the_stick_is_out_at_each_call) {
    for (const bool replace : {false, true}) {
        int calls = 0;
        {
            Outside whole(replace);
            whole.psp.disk.calls = 0;
            whole.seconds(4);
            CHECK(whole.finished());
            calls = whole.psp.disk.calls;
        }
        int wrong = 0;
        for (const bool moment : {false, true})
            for (int at = 1; at <= calls; ++at) {
                constexpr int variants[] = {0, 7, 11, 13, 14};
                const int variant = variants[at % 5];
                Outside one(replace);
                one.psp.disk.goneLooksMissing = at % 2;
                one.psp.disk.calls = 0;
                lose_power(one.psp.disk, at, variant);
                if (moment)
                    one.psp.disk.before = [&](std::string_view) {
                        if (one.psp.disk.calls >= at + 2) one.psp.disk.put_in();
                    };
                one.seconds(4);
                const bool right = one.names_are_right() && (moment || one.waits_for_it() || one.console->state("1") == State::Ready);
                const State then = one.console->state("1");
                one.psp.disk.before = {};
                one.psp.disk.put_in();
                one.seconds(12);
                if (right && one.finished() && then != State::NeedsAttention) continue;
                if (++wrong < 5)
                    std::printf("  call %d, variant %d, moment %d, replace %d: %d %s\n", at, variant, moment, replace,
                                static_cast<int>(then), one.console->reason("1").c_str());
            }
        CHECK(wrong == 0);
    }
}

TEST(the_player_changes_things_while_the_stick_is_out) {
    Outside one;
    const Item second = game(one.http, 2, {{"b.sfc", bytes(200, 2)}}, games), third = game(one.http, 3, {{"c.sfc", bytes(200, 3)}}, games);
    one.console->queue.add({second});
    one.http.onChunk = [&](size_t sent) {
        if (sent == 200) one.psp.disk.take_out();
    };
    one.seconds(2);
    one.http.onChunk = {};
    one.console->queue.remove("2");
    one.console->queue.add({third});
    one.console->queue.pause("1");
    one.seconds(2);
    CHECK(one.console->state("1") == State::Paused && one.console->reason("1").empty());
    CHECK(one.console->item("2").id.empty() && one.console->state("3") == State::Waiting && one.console->reason("3") == awayText);
    one.console->queue.pause_all();
    one.seconds(1);
    CHECK(one.console->state("3") == State::Paused && one.console->reason("3").empty());
    one.console->queue.resume_all();
    one.psp.disk.put_in();
    one.seconds(2);
    CHECK(one.console->state("1") == State::Paused && one.console->state("3") == State::Ready && one.console->reason("1").empty());
    CHECK(one.console->item("2").id.empty() && one.psp.disk.content(games + "c.sfc") == bytes(200, 3));
    one.console->queue.resume("1");
    one.seconds(2);
    CHECK(one.console->all_ready() && one.psp.disk.content(games + "a.bin") == bytes(330, 1));
}

TEST(another_stick_is_left_alone) {
    // Empty, or with this app and a queue of its own.
    for (const bool hasApp : {false, true})
        for (const bool quick : {false, true}) {
            Outside one;
            one.http.onChunk = [&](size_t sent) {
                if (sent != 200) return;
                if (quick) one.psp.disk.exchange("other");
                else one.psp.disk.take_out();
            };
            const std::string otherQueue = "RomMBridge queue\t1\nnot this one";
            one.seconds(1);
            one.http.onChunk = {};
            if (!quick) one.psp.disk.exchange("other");
            if (hasApp) {
                one.psp.disk.put(data + "/install-id.txt", std::string(32, 'b'));
                one.psp.disk.put(queuePath, otherQueue);
            }
            one.console->queue.add({game(one.http, 2, {{"b.sfc", bytes(200, 2)}}, games)});
            one.seconds(100);
            CHECK(one.waits_for_it() && one.console->state("2") == State::Waiting && one.console->reason("2") == awayText);
            CHECK(one.untouched() && one.psp.disk.content(queuePath) == (hasApp ? otherQueue : "nothing there"));
            one.psp.disk.exchange("own");
            one.seconds(3);
            CHECK(one.console->all_ready() && one.console->queue.items().size() == 2);
            CHECK(one.psp.disk.content(games + "a.bin") == bytes(330, 1) && one.psp.disk.content(games + "b.sfc") == bytes(200, 2));
        }
}

// While the queue has nothing to do it doesn't look at the stick, and while it waits for the network it has no file open.
TEST(another_stick_comes_unnoticed) {
    Outside one;
    one.seconds(5);
    CHECK(one.finished());
    one.psp.disk.exchange("other");
    one.seconds(5);
    one.console->queue.add({game(one.http, 2, {{"b.sfc", bytes(200, 2)}}, games)});
    one.seconds(5);
    CHECK(one.console->state("1") == State::Ready && one.console->reason("2") == awayText && one.untouched());
    one.psp.disk.exchange("own");
    one.http.next = {3, FetchEnd::Offline};
    int waits = 0;
    one.console->onWait = [&] {
        if (++waits == 2) one.psp.disk.exchange("other");
    };
    one.seconds(1);
    CHECK(waits <= 4 && one.console->reason("2") == awayText && one.untouched());
    one.console->onWait = {};
    one.http.next.clear();
    one.psp.disk.exchange("own");
    one.seconds(2);
    CHECK(one.console->all_ready() && one.psp.disk.content(games + "b.sfc") == bytes(200, 2));
}

TEST(a_download_goes_on_after_sleep) {
    for (const bool sized : {false, true}) {
        Outside one;
        one.http.onChunk = [&](size_t sent) {
            if (sent == 200) one.psp.disk.sleep(sized);
        };
        one.seconds(5);
        CHECK(one.finished());
    }
}

// More than one block was written since the last record, so the PSP can have lost some of it.
TEST(a_download_whose_last_bytes_were_lost) {
    for (const bool out : {false, true}) {
        Psp psp;
        FakeHttp http;
        http.chunk = 16'000;
        psp.disk.put(data + "/install-id.txt", std::string(32, 'a'));
        uint64_t clock = 1000;
        Console console(*psp.files, http, clock, 400'000);
        const Item item = game(http, 1, {{"a.bin", bytes(700'000, 1)}}, games);
        console.queue.add({item});
        http.onChunk = [&](size_t sent) {
            if (sent != 560'000) return;
            if (out) {  // and back before anybody looks
                psp.disk.take_out();
                psp.disk.put_in();
            } else {
                psp.disk.sleep(false);
            }
        };
        console.run();
        CHECK(console.all_ready() && psp.disk.content(games + "a.bin") == bytes(700'000, 1));
        CHECK(http.fetches.size() == 2 && http.fetches.at(1).offset == 400'000);
    }
}

// A drive that is there and fails is something for the player to know about.
TEST(a_stick_that_keeps_failing_needs_attention) {
    Outside one;
    one.psp.disk.space = 1 << 20;
    one.psp.disk.before = [&](std::string_view call) {
        if (call == "write" && one.console->state("1") == State::Downloading) one.psp.disk.space = 0;
        else one.psp.disk.space = 1ull << 30;
    };
    one.seconds(3);
    CHECK(one.console->state("1") == State::NeedsAttention && one.console->reason("1") == "The memory stick couldn't save this game");
}

TEST(closing_the_app_while_the_stick_is_out) {
    Outside one;
    one.http.onChunk = [&](size_t sent) {
        if (sent == 200) one.psp.disk.take_out();
    };
    one.seconds(3);
    one.http.onChunk = {};
    const int calls = one.psp.disk.calls;
    one.console->stop = true;
    one.seconds(1);
    CHECK(one.psp.disk.calls == calls);
    one.restart();
    one.seconds(30);
    CHECK(one.finished());
}

// ---- When the PSP can't cut a file

namespace {

void never_cuts(Outside& one) {
    one.psp.disk.before = [&disk = one.psp.disk](std::string_view call) { disk.failAt = call == "cut" ? disk.calls + 1 : 0; };
}

}  // namespace

TEST(a_download_goes_on_without_cut) {
    Outside one;
    never_cuts(one);
    one.http.onChunk = [&, done = false](size_t sent) mutable {
        if (sent != 200 || std::exchange(done, true)) return;
        one.psp.disk.put(games + "a.bin.part", bytes(330, 1).substr(0, 160));
        one.psp.disk.sleep(true);
    };
    one.console->run();
    CHECK(one.finished());
    // From the last record at first, and the file in question again from its beginning.
    CHECK(one.http.fetches.size() == 3 && one.http.fetches.at(1).offset == 0 && one.http.fetches.at(1).url == address(one.item));
}

// The finished one of its files stays.
TEST(only_the_file_that_cannot_be_cut_starts_again) {
    Outside one;
    never_cuts(one);
    const Item two = game(one.http, 2, {{"b1.bin", bytes(330, 2)}, {"b2.bin", bytes(330, 3)}}, games);
    one.console->queue.add({two});
    one.http.onChunk = [&, done = false](size_t sent) mutable {
        if (one.http.fetches.back().url != address(two, 1) || sent != 200 || std::exchange(done, true)) return;
        one.psp.disk.put(games + "b2.bin.part", bytes(330, 3).substr(0, 160));
        one.psp.disk.sleep(true);
    };
    one.console->run();
    CHECK(one.console->all_ready() && one.psp.disk.content(games + "b2.bin") == bytes(330, 3));
    const auto times = [&](size_t file) {
        return std::ranges::count_if(one.http.fetches, [&](const auto& fetch) { return fetch.url == address(two, file); });
    };
    CHECK(times(0) == 1 && times(1) == 2);
}

TEST(starting_again_does_not_repeat_without_end) {
    Outside one;
    bool full = true;
    one.psp.disk.before = [&](std::string_view call) {
        const Item item = one.console->item("1");
        // Each time after the first record a part of the next bytes comes to the stick.
        const bool fails = full && call == "write" && item.state == State::Downloading && item.done >= 200;
        if (fails) one.psp.disk.put(games + "a.bin.part", bytes(330, 1).substr(0, 120) + "more");
        one.psp.disk.failAt = call == "cut" || fails ? one.psp.disk.calls + 1 : 0;
    };
    one.seconds(3);
    CHECK(one.console->state("1") == State::NeedsAttention && one.http.fetches.size() == 2);
    full = false;
    one.console->queue.resume("1");
    one.seconds(3);
    CHECK(one.finished());
}

// Out or failing for a moment is no reason to lose what is there.
TEST(a_cut_that_fails_once_costs_nothing) {
    for (const bool out : {false, true}) {
        Outside one;
        one.http.onChunk = [&](size_t sent) {
            if (sent == 200) one.console->stop = true;
        };
        one.console->run();
        one.http.onChunk = {};
        one.console->stop = false;
        one.psp.disk.put(games + "a.bin.part", bytes(330, 1).substr(0, 200) + "more");
        bool done = false;
        one.psp.disk.before = [&](std::string_view call) {
            if (call != "cut" || std::exchange(done, true)) return;
            if (out) one.psp.disk.take_out();
            else one.psp.disk.failAt = one.psp.disk.calls + 1;
        };
        one.seconds(3);
        if (out) CHECK(one.waits_for_it());
        one.psp.disk.put_in();
        one.seconds(2);
        CHECK(one.finished() && one.http.fetches.at(1).offset == 200);
    }
}

// It worked in between, so a later failure is a first one again.
TEST(a_cut_that_works_again_is_forgotten) {
    Outside one;
    one.http.onChunk = [&](size_t sent) {
        if (sent == 200) one.console->stop = true;
    };
    one.console->run();
    one.http.onChunk = {};
    one.console->stop = false;
    const std::string longer = bytes(330, 1).substr(0, 200) + "more";
    one.psp.disk.put(games + "a.bin.part", longer);
    int cuts = 0;
    bool wrote = false;
    one.psp.disk.before = [&](std::string_view call) {
        bool fails = false;
        if (call == "cut") fails = ++cuts != 2 && cuts < 6;  // 3 and 4 are after the failed write, 5 is the next attempt
        if (call == "write" && cuts == 2 && !wrote && one.console->state("1") == State::Downloading && one.http.fetches.size() == 2) {
            fails = wrote = true;
            one.psp.disk.put(games + "a.bin.part", longer);
        }
        one.psp.disk.failAt = fails ? one.psp.disk.calls + 1 : 0;
    };
    one.seconds(5);
    CHECK(wrote && cuts >= 6 && one.finished());
    CHECK(one.http.fetches.size() > 2 && one.http.fetches.at(1).offset == 200 && one.http.fetches.at(2).offset == 200);
}

TEST(starting_again_and_a_power_loss_at_each_call) {
    int calls = 0, wrong = 0;
    for (int at = 0; at <= calls; ++at) {
        Outside one;
        one.http.onChunk = [&](size_t sent) {
            if (sent == 200) one.console->stop = true;
        };
        one.console->run();
        one.http.onChunk = {};
        one.console->stop = false;
        one.psp.disk.put(games + "a.bin.part", bytes(330, 1).substr(0, 200) + "more");
        never_cuts(one);
        one.psp.disk.calls = 0;
        lose_power(one.psp.disk, at, at % 16);
        one.seconds(1);
        if (at == 0) calls = one.psp.disk.calls;
        const bool right = one.names_are_right();
        one.restart();
        one.seconds(5);
        if (right && one.finished()) continue;
        if (++wrong < 5) std::printf("  call %d: %s\n", at, one.console->reason("1").c_str());
    }
    CHECK(wrong == 0 && calls > 50);
}

// ---- The extra try

TEST(the_extra_try_waits_for_the_stick_and_not_for_other_games) {
    Outside one;
    one.console->queue.add({game(one.http, 2, {{"b.sfc", bytes(200, 2)}}, games)});
    uint64_t ready = 0;
    one.psp.disk.before = [&](std::string_view call) {
        // Files can't be written for 3 seconds after sleep.
        const bool working = one.console->state("1") == State::Downloading;
        if (call == "write" && working && one.http.fetches.size() == 1 && ready == 0) ready = one.clock + 3;
        one.psp.disk.failAt = call == "write" && working && one.clock < ready ? one.psp.disk.calls + 1 : 0;
    };
    one.console->run();
    CHECK(one.console->all_ready() && one.console->waited >= 3 && one.console->waited <= 6);
    CHECK(one.http.fetches.at(1).url.find("b.sfc") != std::string::npos);

    Outside stopped;
    stopped.psp.disk.before = [&](std::string_view call) {
        stopped.psp.disk.failAt = call == "write" && stopped.console->state("1") == State::Downloading ? stopped.psp.disk.calls + 1 : 0;
    };
    stopped.console->onWait = [&] { stopped.console->stop = true; };
    stopped.console->run();
    CHECK(stopped.console->waited == 1 && stopped.console->state("1") == State::Waiting);
}

// ---- Which stick it is

TEST(exchanged_before_the_first_run) {
    for (const bool hasApp : {false, true}) {
        Outside one;
        one.psp.disk.exchange("other");
        if (hasApp) one.psp.disk.put(data + "/install-id.txt", std::string(32, 'b'));
        one.seconds(3);
        CHECK(one.waits_for_it() && one.untouched() && !one.psp.disk.has(queuePath));
        one.psp.disk.exchange("own");
        one.seconds(2);
        CHECK(one.finished());
    }
}

// Without an id the queue works while the stick stays in. Once it was out, no stick is taken for it until the app starts again.
TEST(a_stick_without_an_id) {
    for (const int other : {0, 1, 2, 3}) {  // 3: exchanged between two looks
        Outside one;
        CHECK(one.psp.files->remove(data + "/install-id.txt"));
        one.start();
        one.console->queue.add({one.item});
        one.seconds(3);
        CHECK(one.finished());
        one.seconds(3);  // nothing to do
        if (other < 3) {
            one.psp.disk.take_out();
            one.seconds(1);
            one.psp.disk.put_in();
        }
        if (other > 0) one.psp.disk.exchange("other");
        if (other > 1) one.psp.disk.put(data + "/install-id.txt", std::string(32, 'b'));
        one.console->queue.add({game(one.http, 2, {{"b.sfc", bytes(200, 2)}}, games)});
        one.seconds(20);
        CHECK(one.console->reason("2") == awayText && !one.psp.disk.has(games + "b.sfc") && (other == 0 || one.untouched()));
        if (other > 0) one.psp.disk.exchange("own");
        one.restart();
        one.console->queue.add({game(one.http, 2, {{"b.sfc", bytes(200, 2)}}, games)});
        one.seconds(3);
        CHECK(one.psp.disk.content(games + "b.sfc") == bytes(200, 2) && one.console->state("1") == State::Ready);
    }
}

// ---- A PSP Go: the app on its own storage, and games on a stick

namespace {

struct Go {
    const std::string before = rb::data_folder();
    Psp psp;
    FakeHttp http;
    uint64_t clock = 1000;
    std::unique_ptr<Console> console;
    std::vector<std::string> marked;  // games that needed attention at some time

    Go() {
        rb::set_data_folder("ef0:/PSP/GAME/ROMMBRIDGE/data");
        psp.disk.put(rb::data_folder() + "/install-id.txt", std::string(32, 'a'));
        start();
    }
    ~Go() {
        console = nullptr;
        rb::set_data_folder(before);
    }
    void start() { console = std::make_unique<Console>(*psp.files, http, clock); }
    void seconds(int count) {
        for (int i = 0; i < count; ++i) {
            console->run();
            ++clock;
            for (const Item& item : console->queue.items())
                if (item.state == State::NeedsAttention) marked.push_back(item.reason);
        }
    }
    bool waits(const std::string& id) const { return console->state(id) == State::Waiting && console->reason(id) == awayText; }
    // On the call with this number the stick goes.
    void eject_at(int at) {
        psp.disk.calls = 0;
        psp.disk.before = [this, at, done = false](std::string_view) mutable {
            if (done || psp.disk.calls < at) return;
            done = true;
            psp.disk.eject();
        };
    }
    bool out() const { return !psp.disk.has("ms0:"); }
};
Item one_file(FakeHttp& http, int id, const std::string& folder) {
    return game(http, id, {{"g" + std::to_string(id) + ".sfc", bytes(330, id)}}, folder);
}

}  // namespace

TEST(games_on_the_other_drive_wait_for_it) {
    Go go;
    go.psp.disk.eject();
    go.console->queue.add({one_file(go.http, 1, games), one_file(go.http, 2, "ef0:/ROMs/snes/"), one_file(go.http, 3, games)});
    go.seconds(2);
    CHECK(go.waits("1") && go.waits("3") && go.console->state("2") == State::Ready && go.http.fetches.size() == 1);
    const int calls = go.psp.disk.calls, waited = go.console->waited;
    go.seconds(600);
    CHECK(go.waits("1") && go.waits("3") && go.psp.disk.calls - calls <= 600 * 2 && go.console->waited == waited);
    go.console->queue.pause("3");
    go.seconds(1);
    CHECK(go.console->state("3") == State::Paused && go.console->reason("3").empty());
    go.psp.disk.insert();
    go.seconds(2);
    CHECK(go.console->state("1") == State::Ready && go.psp.disk.content(games + "g1.sfc") == bytes(330, 1) && go.marked.empty());
}

// Back while another game is downloaded: the text goes at once.
TEST(the_other_drive_is_back_during_another_download) {
    Go go;
    go.psp.disk.eject();
    go.console->queue.add({one_file(go.http, 1, games), one_file(go.http, 2, "ef0:/ROMs/snes/")});
    go.http.onChunk = [&](size_t sent) {
        if (go.http.fetches.size() > 1) return;
        ++go.clock;
        if (sent == 80) CHECK(go.waits("1"));
        if (sent == 80) go.psp.disk.insert();
        if (sent == 200) CHECK(go.console->state("1") == State::Waiting && go.console->reason("1").empty());
    };
    go.console->run();
    CHECK(go.console->all_ready());
}

namespace {

// Three kinds of games: with two files, in a zip, and one that needs the space of a ticked one.
struct Kind {
    Item item;
    std::vector<std::pair<std::string, std::string>> right;  // the files in the end
};
Kind add_kind(Go& go, int kind) {
    Kind made;
    if (kind == 0) {
        made.item = game(go.http, 1, {{"a.bin", bytes(330, 1)}, {"a.cue", cueText}}, games);
        made.right = {{games + "a.bin", bytes(330, 1)}, {games + "a.cue", cueText}};
    } else {
        const std::string content = bytes(300, 7);
        made.item = game(go.http, 1, {{"a.zip", zip_of({{"a.sfc", content}})}}, games);
        made.item.place.files[0].second.gameFolder = games.substr(0, games.size() - 1);
        made.right = {{games + "a.sfc", content}};
    }
    go.console->queue.add({made.item});
    return made;
}

}  // namespace

TEST(the_other_drive_is_out_at_each_call) {
    for (const int kind : {0, 1}) {
        int calls = 0, wrong = 0;
        for (int at = 0; at <= calls; ++at) {
            Go go;
            const Kind made = add_kind(go, kind);
            go.psp.disk.calls = 0;
            if (at > 0) go.eject_at(at);
            go.seconds(4);
            if (at == 0) calls = go.psp.disk.calls;
            bool right = go.console->state("1") == State::Ready || go.waits("1");
            if (go.out()) go.psp.disk.insert();
            go.seconds(4);
            for (const auto& [path, content] : made.right) right = right && go.psp.disk.content(path) == content;
            if (right && go.console->all_ready() && go.marked.empty()) continue;
            if (++wrong < 5)
                std::printf("  kind %d, call %d: %d '%s'\n", kind, at, static_cast<int>(go.console->state("1")),
                            go.console->reason("1").c_str());
        }
        CHECK(wrong == 0 && calls > 50);
    }
}

// Nobody can tell the sticks apart. The other one has files with the same names and sizes, and the game may only be Ready when
// it is right on the stick that is there.
TEST(another_stick_in_the_other_drive_never_makes_a_wrong_game_ready) {
    for (const int kind : {0, 1})
        for (const bool named : {false, true}) {  // under the .part or the final name
            int calls = 0, wrong = 0;
            // Each has half of the calls: all of them take too long.
            for (int at = 0; at <= calls; at += at == 0 && named ? 1 : 2) {
                Go go;
                const Kind made = add_kind(go, kind);
                go.psp.disk.calls = 0;
                if (at > 0) go.eject_at(at);
                go.seconds(2);
                if (at == 0) calls = go.psp.disk.calls;
                if (at == 0 || !go.out() || go.console->state("1") == State::Ready) continue;
                go.psp.disk.insert("other");
                for (const auto& [path, content] : made.right)
                    go.psp.disk.put(path + (named ? "" : ".part"), std::string(content.size(), 'x'));
                go.seconds(5);
                bool whole = true, kept = true;
                for (const auto& [path, content] : made.right) {
                    whole = whole && go.psp.disk.content(path) == content;
                    kept = kept && go.psp.disk.content(path) == std::string(content.size(), 'x');
                }
                // A game that the other stick had stays as it is.
                if ((go.console->state("1") != State::Ready || whole) && (!named || kept)) continue;
                if (++wrong < 5)
                    std::printf("  kind %d, named %d, call %d: %d '%s'\n", kind, named, at, static_cast<int>(go.console->state("1")),
                                go.console->reason("1").c_str());
            }
            CHECK(wrong == 0 && calls > 50);
        }
}

// So fast that only the call that failed tells it: the first rename of the game's files.
TEST(another_stick_in_the_other_drive_during_a_rename) {
    Go go;
    const std::string part = games + "g1.sfc.part";
    go.console->queue.add({one_file(go.http, 1, games)});
    bool out = false, other = false;
    go.psp.disk.before = [&](std::string_view call) {
        if (out && !std::exchange(other, true)) {
            go.psp.disk.insert("other");
            go.psp.disk.put(part, std::string(330, 'x'));
        }
        bool saves = false;
        for (const auto& entry : std::filesystem::directory_iterator(go.psp.disk.real(rb::data_folder())))
            saves = saves || entry.path().extension() == ".tmp" || entry.path().extension() == ".new";
        if (call != "rename" || saves || out || !go.psp.disk.has(part)) return;
        out = true;
        go.psp.disk.eject();
    };
    go.seconds(10);
    CHECK(other);
    CHECK(go.console->state("1") != State::Ready && !go.psp.disk.has(games + "g1.sfc"));
}

namespace {

const std::string firstGame = "ms0:/ISO/first.iso", secondGame = "ms0:/ISO/second.iso";

// Two games on the stick, of which the first is ticked. The stick is full until that one is gone.
struct Ticked : Go {
    std::vector<rb::Deletion> ticked;
    std::function<void()> atCall;

    Ticked() {
        psp.disk.put(firstGame, an_iso("ULUS-00001", 50'000));
        psp.disk.put(secondGame, an_iso("ULUS-00002", 50'000));
        rb::Stick stick(*psp.files);
        const std::atomic<bool> never = false;
        CHECK(stick.scan({{}, "ms0:"}, never) && stick.games().size() == 2);
        for (const rb::Installed& one : stick.games())
            if (one.path == firstGame) ticked.push_back(rb::deletion_of(one));
        psp.disk.before = [this](std::string_view call) {
            if (call == "free_bytes") {
                // The other drive has enough.
                const bool full = (psp.disk.has(firstGame) || out()) && console->state("2") != State::Downloading;
                psp.disk.space = rb::spareBytes + (full ? 100 : 60'000);
            }
            if (atCall) atCall();
        };
        psp.disk.calls = 0;
    }
    void add(bool second) {
        std::vector<Item> items = {one_file(http, 1, games)};
        if (second) items.push_back(one_file(http, 2, "ef0:/ROMs/snes/"));
        console->queue.add(items, ticked);
    }
    // The stick comes back while the second one arrives.
    void insert_during_second() {
        http.onChunk = [this](size_t sent) {
            if (http.fetches.back().url.find("g2.sfc") == std::string::npos) return;
            ++clock;
            if (sent >= 200 && out()) psp.disk.insert();
        };
    }
    bool started() const {
        const std::string record = psp.disk.content(rb::data_folder() + "/queue.tsv");
        return record.find("first.iso") != std::string::npos && record.find("\tstarted\t") != std::string::npos;
    }
    bool right() const {
        return marked.empty() && console->all_ready() && !psp.disk.has(firstGame) && psp.disk.has(secondGame) &&
               psp.disk.content(games + "g1.sfc") == bytes(330, 1) && console->queue.deletions().empty();
    }
};

}  // namespace

// Half renamed: what has its final name is read before it goes, because it could be another stick's.
TEST(a_removal_while_a_file_is_read_again) {
    Go go;
    const std::string big = bytes(3'000'000, 5);
    go.console->queue.add({game(go.http, 1, {{"big.sfc", big}, {"small.sfc", bytes(330, 1)}}, games)});
    go.http.chunk = 1'000'000;
    bool out = false;
    int reads = 0;
    go.psp.disk.before = [&](std::string_view call) {
        if (!out && go.psp.disk.has(games + "big.sfc")) {
            out = true;
            go.psp.disk.eject();
        } else if (out && !go.out() && call == "read" && ++reads == 8) {
            go.console->queue.remove("1");
        }
    };
    go.seconds(1);
    CHECK(out && go.waits("1") && go.http.fetches.size() == 2);
    go.psp.disk.insert();
    go.seconds(3);
    CHECK(reads > 8 && go.console->queue.items().empty() && !go.psp.disk.has(games + "big.sfc") && !go.psp.disk.has(games + "big.sfc.part"));
    CHECK(!go.psp.disk.has(games + "small.sfc") && !go.psp.disk.has(games + "small.sfc.part"));
}

TEST(a_ticked_game_on_the_other_drive) {
    for (const bool second : {false, true}) {
        std::vector<int> outs = {0};  // the calls at which the stick goes; first a run in which it stays
        int wrong = 0;
        for (size_t run = 0; run < outs.size(); ++run) {
            const int at = outs[run];
            Ticked go;
            go.add(second);
            if (second) go.insert_during_second();
            go.atCall = [&, done = false]() mutable {
                // With a second game only while the deletion is on record: the rest is the same.
                if (at == 0 && go.clock < 1003 && (!second || go.started())) outs.push_back(go.psp.disk.calls);
                if (at == 0 || done || go.psp.disk.calls < at) return;
                done = true;
                go.psp.disk.eject();
            };
            go.seconds(3);
            const bool waited = go.console->state("1") == State::Ready || go.waits("1");
            if (go.out()) go.psp.disk.insert();
            go.seconds(5);
            if (waited && go.right()) continue;
            if (++wrong < 5)
                std::printf("  second %d, call %d: %d '%s'\n", second, at, static_cast<int>(go.console->state("1")),
                            go.console->reason("1").c_str());
        }
        CHECK(wrong == 0 && outs.size() > (second ? 10 : 50));
    }
}

// The app starts with a deletion that was started, and without the stick.
TEST(a_started_deletion_and_a_start_without_the_stick) {
    Ticked go;
    go.add(true);
    go.insert_during_second();
    go.atCall = [&] {
        if (!go.out() && go.started()) go.psp.disk.eject();
        if (go.out()) go.console->stop = true;
    };
    go.seconds(1);
    CHECK(go.out() && go.started());
    go.atCall = {};
    go.psp.restart();
    go.start();
    go.clock += 60;
    go.seconds(1);
    CHECK(!go.out() && go.right() && go.console->waited == 0);  // in the same run, and at once
}

// Out and back before the queue looks: only the failed calls tell it. A game that couldn't be deleted is ticked as before, and
// then the item can say that there isn't enough space. It is never left started, so resuming always works.
TEST(a_ticked_game_and_the_stick_out_for_a_moment) {
    std::vector<int> outs = {0};
    int wrong = 0;
    for (size_t run = 0; run < outs.size(); ++run)
        for (const int length : {1, 2, 3, 4}) {
            const int at = outs[run];
            Ticked go;
            go.add(false);
            go.atCall = [&, done = false]() mutable {
                const int call = go.psp.disk.calls;
                if (at == 0 && length == 1 && (go.started() || go.psp.disk.has(firstGame))) outs.push_back(call);
                if (go.out() && call >= at + length) go.psp.disk.insert();
                if (at == 0 || done || call < at) return;
                done = true;
                go.psp.disk.eject();
            };
            bool left = false;
            for (int i = 0; i < 8; ++i) {
                go.seconds(1);
                left = left || (go.console->state("1") == State::NeedsAttention && go.started());
            }
            if (go.console->reason("1") == "Not enough space" && go.psp.disk.has(firstGame) && !go.started() &&
                go.console->queue.deletions().size() == 1) {
                go.console->queue.resume("1");
                go.marked.clear();
                go.seconds(8);
            }
            if (!left && go.right()) continue;
            if (++wrong < 5)
                std::printf("  call %d, length %d: %d '%s'\n", at, length, static_cast<int>(go.console->state("1")),
                            go.console->reason("1").c_str());
        }
    CHECK(wrong == 0 && outs.size() > 10);
}

// A pause or removal while a file is read again after the stick was out.
TEST(reading_a_file_again_can_be_paused_and_removed) {
    for (const int how : {0, 1, 2}) {  // pause, pause all, remove
        Go go;
        const std::string big = bytes(3'000'000, 5);
        go.console->queue.add({game(go.http, 1, {{"big.sfc", big}}, games)});
        go.http.chunk = 1'000'000;
        bool out = false, pressed = false;
        int reads = 0;
        go.psp.disk.before = [&](std::string_view call) {
            // Out at the renaming, when the file has been checked.
            const std::string record = go.psp.disk.content(rb::data_folder() + "/queue.tsv");
            if (!out && call == "rename" && go.psp.disk.has(games + "big.sfc.part") && record.find("placing") != std::string::npos &&
                !go.psp.disk.has(rb::data_folder() + "/queue.tsv.tmp") && !go.psp.disk.has(rb::data_folder() + "/queue.tsv.new")) {
                out = true;
                go.psp.disk.eject();
                return;
            }
            if (!out || go.out() || call != "read") return;
            if (++reads != 8) return;
            pressed = true;
            if (how == 0) go.console->queue.pause("1");
            if (how == 1) go.console->queue.pause_all();
            if (how == 2) go.console->queue.remove("1");
        };
        go.seconds(1);
        CHECK(out && go.out() && go.waits("1"));
        go.psp.disk.insert();
        go.seconds(3);
        CHECK(pressed && reads < 8 + 20 && !go.psp.disk.has(games + "big.sfc"));
        if (how == 2) {
            CHECK(go.console->queue.items().empty() && !go.psp.disk.has(games + "big.sfc.part"));
            continue;
        }
        CHECK(go.console->state("1") == State::Paused && go.psp.disk.has(games + "big.sfc.part"));
        if (how == 0) go.console->queue.resume("1");
        else go.console->queue.resume_all();
        go.seconds(3);
        CHECK(go.console->all_ready() && go.psp.disk.content(games + "big.sfc") == big && go.http.fetches.size() == 1);
    }
}

TEST_MAIN

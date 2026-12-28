// The PSP's Files on a real folder, with a power loss at every single call to the memory stick.
#include "games.hpp"
#include "short_memory.hpp"
#include "stick_files.hpp"

#include <chrono>
#include <thread>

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
    std::vector<rb::Listed> found;
    CHECK(psp.files->list_kinds("ms0:/d", found) == FileResult::Ok && !found.empty());
    for (const rb::Listed& one : found) {
        uint64_t bytes = 0;
        const FileResult size = psp.files->size("ms0:/d/" + one.name, bytes);
        CHECK(one.kind == (size == FileResult::Ok ? rb::FileKind::File : rb::FileKind::Folder) && one.bytes == bytes);
    }
    CHECK(psp.files->list_kinds("ms0:/x", found) == FileResult::Missing && found.empty());
    CHECK(psp.files->list_kinds("ms0:/d/a", found) == FileResult::Failed && found.empty());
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
    CHECK(psp.files->append_at("ms0:/d/big", size + 1, "ND") && psp.files->flush("ms0:/d/big"));
    CHECK(psp.files->read("ms0:/d/big", size, buffer, 8, got) == FileResult::Ok && std::string(buffer, got) == "eND");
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
    CHECK(psp.files->append("ms0:/d/b", "jkl") && psp.content("ms0:/d/b") == "abcdefghijkl");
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
        CHECK(psp.files->append_at(path, 0, "12345") && psp.files->flush(path));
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
    CHECK(psp.files->append_at(a, 0, "12345") && psp.files->flush(a) && psp.files->rename(a, a + "2"));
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
    CHECK(psp.files->append_at(path, 0, "abc") && psp.files->flush(path));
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
            CHECK(!psp.files->remove(path) && !psp.files->remove_folder(path) && !psp.files->append_at(path, 0, "x"));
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
            CHECK(!psp.files->flush(path) && !psp.files->rename(path, path + "2") && psp.files->append_at(path, 100'000, whole.substr(100'000)));
            CHECK(psp.files->flush(path));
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
        CHECK(!psp.files->rename(path, path + "2") && psp.files->append_at(path, 3, "jkl") && psp.files->flush(path) && psp.content(path) == "abcjkl");
    }
}

// ---- Writing over what is there

TEST(append_at_writes_over_old_bytes) {
    Psp psp;
    const std::string path = "ms0:/d/a", whole = bytes(300'000, 1), old(250'000, 'x');
    psp.disk.put(path, whole.substr(0, 100'000) + old);
    for (size_t at = 100'000; at < whole.size(); at += 7'000) {
        CHECK(psp.files->append_at(path, at, std::string_view(whole).substr(at, 7'000)));
        const size_t end = std::min(at + 7'000, whole.size());
        // Another file in between, reading, and flush: each closes it.
        if (at % 3 == 0) CHECK(psp.files->append("ms0:/d/b", "x"));
        if (at % 5 == 0) CHECK(psp.files->flush(path));
        uint64_t size = 0;
        if (at % 11 == 0) CHECK(psp.files->size(path, size) == FileResult::Ok && size == std::max<size_t>(350'000, end));
    }
    CHECK(psp.files->flush(path) && psp.disk.content(path) == whole + old.substr(200'000));
    CHECK(psp.files->append_at(path, 350'000, "end") && psp.files->flush(path) && psp.disk.content(path).ends_with("xend"));
}

TEST(append_at_leaves_no_hole) {
    Psp psp;
    psp.disk.put("ms0:/d/a", "abc");
    CHECK(!psp.files->append_at("ms0:/d/a", 4, "x") && psp.files->flush("ms0:/d/a") && psp.content("ms0:/d/a") == "abc");
    CHECK(!psp.files->append_at("ms0:/d/b", 1, "x") && psp.content("ms0:/d/b") == "missing");
    CHECK(psp.files->append_at("ms0:/d/b", 0, "new") && psp.files->append_at("ms0:/d/b", 3, "er") && psp.files->flush("ms0:/d/b"));
    CHECK(psp.content("ms0:/d/b") == "newer");
    // Not where the last call ended, and not flushed up to there.
    CHECK(psp.files->append_at("ms0:/d/b", 5, "123") && !psp.files->append_at("ms0:/d/b", 7, "x"));
    CHECK(psp.files->append_at("ms0:/d/b", 8, "4") && psp.files->flush("ms0:/d/b") && psp.content("ms0:/d/b") == "newer1234");
}

// The size is right all the time, so only the calls that fail can tell it.
TEST(what_was_written_over_old_bytes_and_lost_is_known) {
    const std::string whole = bytes(300'000, 1), path = "ms0:/d/a";
    int wrong = 0, losses = 0;
    for (const bool other : {false, true})  // whether another file is written in between, as with a cover
        for (int how = 0; how < 3; ++how) {
            int calls = 0;
            for (int at = 0; at <= calls; ++at) {
                Psp psp;
                psp.disk.put(path, whole.substr(0, 50'000) + std::string(250'000, 'x'));
                psp.disk.calls = 0;
                psp.disk.before = [&, done = false](std::string_view) mutable {
                    if (at == 0 || psp.disk.calls + 1 < at || std::exchange(done, true)) return;
                    if (how < 2) return psp.disk.sleep(how == 1);
                    psp.disk.failAt = psp.disk.calls + 1;
                };
                bool good = true;
                for (size_t from = 50'000; good && from < whole.size(); from += 25'000) {
                    good = psp.files->append_at(path, from, std::string_view(whole).substr(from, 25'000));
                    if (other && from == 125'000) psp.files->append("ms0:/d/b", "x");
                }
                const bool flushed = psp.files->flush(path);
                if (at == 0) calls = psp.disk.calls;
                psp.disk.before = {};
                losses += !flushed;
                // A sync that failed can work later: then all is there. Without it, what is lost stays lost.
                const bool right = flushed ? !good || psp.disk.content(path) == whole
                                           : (psp.files->flush(path) && psp.disk.content(path) == whole) || !psp.files->rename(path, path + "2");
                // From the last flush it goes on, and all is forgotten.
                const bool again = psp.files->append_at(path, 50'000, std::string_view(whole).substr(50'000)) && psp.files->flush(path) &&
                                   psp.disk.content(path) == whole && psp.files->rename(path, path + "2");
                if (right && again) continue;
                if (++wrong < 5) std::printf("  other %d, how %d, call %d: %d %d %d %d\n", other, how, at, good, flushed, right, again);
            }
        }
    CHECK(wrong == 0 && losses > 10);
}

// All of it was written, and only closing the file fails.
TEST(sleep_just_before_a_file_with_old_bytes_is_closed) {
    for (const bool other : {false, true}) {
        Psp psp;
        const std::string path = "ms0:/d/a", block = bytes(64 << 10, 1);
        psp.disk.put(path, std::string(200'000, 'x'));
        CHECK(psp.files->append_at(path, 0, block));
        psp.disk.sleep(false);
        if (other) CHECK(psp.files->append("ms0:/d/b", "x"));
        CHECK(!psp.files->flush(path) && !psp.files->rename(path, path + "2"));
        CHECK(psp.files->append_at(path, 0, block) && psp.files->flush(path) && psp.disk.content(path).starts_with(block));
    }
}

// The file under the new name could be empty then, and the one before it would be gone.
TEST(sleep_just_before_a_new_file_is_closed) {
    for (const bool sized : {false, true}) {
        Psp psp;
        CHECK(psp.files->write_atomic(queuePath, "old"));
        psp.disk.sleepBeforeClose = sized;
        CHECK(!psp.files->write_atomic(queuePath, "new") && !psp.disk.sleepBeforeClose && psp.content(queuePath) == "old");
        CHECK(psp.files->write_atomic(queuePath, "new") && psp.content(queuePath) == "new");
    }
}

// Without old bytes the size tells whether all is there, so the download can go on.
TEST(sleep_just_before_an_appended_file_is_closed) {
    for (const bool sized : {false, true}) {
        Psp psp;
        const std::string path = "ms0:/d/a", block = bytes(64 << 10, 1);
        CHECK(psp.files->append(path, "abc") && psp.files->flush(path) && psp.files->append(path, block));
        psp.disk.sleepBeforeClose = sized;
        CHECK(psp.files->flush(path) == sized && !psp.disk.sleepBeforeClose);
        if (!sized) CHECK(!psp.files->flush(path) && psp.files->append_at(path, 3, block) && psp.files->flush(path));
        CHECK(psp.disk.content(path) == "abc" + block);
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
            case 2: CHECK(psp.files->append_at("ms0:/d/a", 3, "DE") && psp.files->flush("ms0:/d/a")); break;
            case 3: CHECK(psp.files->remove_folder("ms0:/d/empty")); break;
            default: CHECK(psp.files->write_atomic(queuePath, "one") && psp.files->write_atomic(queuePath, "two"));
        }
        psp.disk.take_out();
        psp.restart();
        CHECK(psp.content("ms0:/d/a") == (act < 2 ? "missing" : act == 2 ? "abcDEf" : "abcdef"));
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

TEST_MAIN

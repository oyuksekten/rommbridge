// The PSP's Files on a real folder, for the tests in files_test.cpp, files_queue_test.cpp and files_drives_test.cpp.
#pragma once
#include "files_psp.hpp"
#include "queue_tools.hpp"
#include "test_disk.hpp"

#include <memory>
#include <string>

using rb::FileResult;

inline const std::string queuePath = data + "/queue.tsv", games = "ms0:/ROMs/snes/", awayText = "The memory stick isn't there";
inline const std::string cueText = "FILE \"a.bin\" BINARY\n  TRACK 01 MODE2/2352\n";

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

inline void lose_power(TestDisk& disk, int at, int variant) {
    disk.losePowerAt = at;
    disk.lastCallDone = variant & 1;
    disk.newFilesVanish = variant & 2;
    disk.unsyncedKept = variant & 4 ? 7 : 0;
    disk.changesVanish = variant & 8;
    disk.halfDeletes = variant & 16;
}

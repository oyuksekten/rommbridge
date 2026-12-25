// ps3/source/disk.hpp on a real folder of the PC, where a call can fail or the power can go. Like lv2, it never replaces a
// file by renaming. Include it in one file of a test program.
#pragma once
#include "disk.hpp"
#include "short_memory.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <stdexcept>

struct TestDisk {
    std::string root;
    std::recursive_mutex mutex;
    int calls = 0, opened = 0;
    // The numbers of the calls that go wrong, from 1. 0 is never.
    int failAt = 0;
    int losePowerAt = 0;  // this call and all later ones fail, until restart()
    // What the power loss leaves behind.
    bool lastCallDone = false;
    uint64_t unsyncedKept = 0;
    bool newFilesVanish = false;
    uint64_t space = 1ull << 40;
    int writeMilliseconds = 0, syncMilliseconds = 0;  // how long each of these calls takes

    TestDisk() {
        char name[] = "/tmp/disk-XXXXXX";
        if (!mkdtemp(name)) throw std::runtime_error("no folder for the test disk");
        root = name;
        std::filesystem::create_directories(root + "/dev_hdd0/game/RMBR00001/USRDIR");
        now() = this;
    }
    ~TestDisk() {
        std::filesystem::remove_all(root);
        now() = nullptr;
    }
    TestDisk(const TestDisk&) = delete;
    static TestDisk*& now() {
        static TestDisk* disk = nullptr;
        return disk;
    }

    void restart() {
        powered_ = true;
        losePowerAt = 0;
    }
    std::string content(const std::string& path) const {
        std::ifstream file(root + path, std::ios::binary);
        if (!file || std::filesystem::is_directory(root + path)) return "nothing there";
        return {std::istreambuf_iterator<char>(file), {}};
    }
    bool has(const std::string& path) const { return std::filesystem::exists(root + path); }
    void put(const std::string& path, const std::string& text) {
        std::filesystem::create_directories(std::filesystem::path(root + path).parent_path());
        std::ofstream(root + path, std::ios::binary) << text;
    }

    // A call that changes something. Returns whether the caller should do it, and whether to say that it worked.
    struct Fate {
        bool act, say;
    };
    Fate next(bool changes) {
        ++calls;
        if (!powered_) return {false, false};
        if (calls == losePowerAt) {
            if (!(changes && lastCallDone)) lose_power();
            return {changes && lastCallDone, false};
        }
        const bool ok = calls != failAt;
        return {ok, ok};
    }
    // After a change that was done although the power went during it.
    void done(const Fate& fate) {
        if (fate.act && !fate.say) lose_power();
    }

    struct State {
        uint64_t synced = 0;
        bool isNew = false;
    };
    std::map<std::string, State> unsynced;  // files with data that a power loss can take
    std::map<int, std::string> handles;

private:
    void lose_power() {
        powered_ = false;
        for (const auto& [path, state] : unsynced) {
            std::error_code error;
            const uint64_t size = std::filesystem::file_size(root + path, error);
            if (error) continue;
            if (state.isNew && newFilesVanish) std::filesystem::remove(root + path);
            else std::filesystem::resize_file(root + path, std::min(size, state.synced + std::min(unsyncedKept, size)));
        }
        unsynced.clear();
    }
    bool powered_ = true;
};

namespace disk {
namespace test {
inline Error error() {
    return errno == ENOENT ? Error::Missing : errno == EEXIST ? Error::Exists : Error::Other;
}
template <typename Act>
Error change(Act act) {
    const ShortMemory::Enough enough;
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    const auto fate = disk.next(true);
    Error result = Error::Other;
    if (fate.act) result = act(disk) ? Error::None : error();
    disk.done(fate);
    return fate.say ? result : Error::Other;
}
}  // namespace test

Error info(const std::string& path, Info& info) {
    const ShortMemory::Enough enough;
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    if (!disk.next(false).act) return Error::Other;
    struct stat found = {};
    if (stat((disk.root + path).c_str(), &found) != 0) return test::error();
    info = {S_ISDIR(found.st_mode), static_cast<uint64_t>(found.st_size)};
    return Error::None;
}
Error open(const std::string& path, Mode mode, int& handle) {
    return test::change([&](TestDisk& disk) {
        const int flags[] = {O_RDONLY, O_WRONLY | O_CREAT | O_APPEND, O_WRONLY | O_CREAT | O_TRUNC, O_WRONLY};
        const bool isNew = !disk.has(path), writes = mode == Mode::Append || mode == Mode::Replace;
        const uint64_t size = isNew || !writes || mode == Mode::Replace ? 0 : std::filesystem::file_size(disk.root + path);
        handle = ::open((disk.root + path).c_str(), flags[static_cast<int>(mode)], 0666);
        if (handle < 0) return false;
        ++disk.opened;
        disk.handles[handle] = path;
        if (writes && !disk.unsynced.contains(path)) disk.unsynced[path] = {size, isNew};
        return true;
    });
}
void close(int handle) {
    const ShortMemory::Enough enough;
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    disk.handles.erase(handle);
    ::close(handle);
}
bool write(int handle, const char* data, size_t size) {
    return test::change([&](TestDisk& disk) {
               if (size > disk.space) return false;
               disk.space -= size;
               if (disk.writeMilliseconds > 0) usleep(static_cast<useconds_t>(disk.writeMilliseconds) * 1000);
               return ::write(handle, data, size) == static_cast<ssize_t>(size);
           }) == Error::None;
}
bool read(int handle, uint64_t offset, char* data, size_t size, size_t& got) {
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    if (!disk.next(false).act) return false;
    const ssize_t count = ::pread(handle, data, size, static_cast<off_t>(offset));
    got = count > 0 ? static_cast<size_t>(count) : 0;
    return count >= 0;
}
bool sync(int handle) {
    return test::change([&](TestDisk& disk) {
               disk.unsynced.erase(disk.handles.at(handle));
               if (disk.syncMilliseconds > 0) usleep(static_cast<useconds_t>(disk.syncMilliseconds) * 1000);
               return true;
           }) == Error::None;
}
bool cut(int handle, uint64_t bytes) {
    return test::change([&](TestDisk&) { return ::ftruncate(handle, static_cast<off_t>(bytes)) == 0; }) == Error::None;
}
Error rename(const std::string& from, const std::string& to) {
    return test::change([&](TestDisk& disk) {
        if (disk.has(to)) {
            errno = EEXIST;
            return false;
        }
        if (::rename((disk.root + from).c_str(), (disk.root + to).c_str()) != 0) return false;
        if (auto moved = disk.unsynced.extract(from)) {
            moved.key() = to;
            disk.unsynced.insert(std::move(moved));
        }
        return true;
    });
}
Error remove_file(const std::string& path) {
    return test::change([&](TestDisk& disk) {
        if (::unlink((disk.root + path).c_str()) != 0) return false;
        disk.unsynced.erase(path);
        return true;
    });
}
Error make_folder(const std::string& path) {
    return test::change([&](TestDisk& disk) { return ::mkdir((disk.root + path).c_str(), 0777) == 0; });
}
bool free_bytes(const std::string& folder, uint64_t& bytes) {
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    bytes = disk.space;
    return disk.next(false).act && std::filesystem::is_directory(disk.root + folder);
}
Error list(const std::string& folder, std::vector<std::string>& names) {
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    if (!disk.next(false).act) return Error::Other;
    DIR* open = opendir((disk.root + folder).c_str());
    if (!open) return test::error();
    while (const dirent* entry = readdir(open))
        if (const std::string name = entry->d_name; name != "." && name != "..") names.push_back(name);
    closedir(open);
    return Error::None;
}
uint64_t milliseconds() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<std::chrono::milliseconds>(steady_clock::now().time_since_epoch()).count());
}
}  // namespace disk

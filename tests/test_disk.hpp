// The console's disk.hpp on a real folder of the PC, where a call can fail or the power can go. Like lv2, the PS3's never
// replaces a file by renaming. The PSP's is a memory stick that can also be taken out. It takes capitals for small letters,
// and where it isn't known what a PSP does, it does the worst. Include it in one file of a test program.
#pragma once
#include "disk.hpp"
#include "short_memory.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <set>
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
#ifdef RB_PSP
        char name[] = "/dev/shm/disk-XXXXXX";  // in memory: its tests make many more calls
#else
        char name[] = "/tmp/disk-XXXXXX";
#endif
        if (!mkdtemp(name)) throw std::runtime_error("no folder for the test disk");
        root = name;
#ifdef RB_PSP
        std::filesystem::create_directories(root + "/ms0:/PSP/GAME/ROMMBRIDGE");
#else
        std::filesystem::create_directories(root + "/dev_hdd0/game/RMBR00001/USRDIR");
#endif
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
        std::ifstream file(real(path), std::ios::binary);
        if (!file || std::filesystem::is_directory(real(path))) return "nothing there";
        return {std::istreambuf_iterator<char>(file), {}};
    }
    bool has(const std::string& path) const { return std::filesystem::exists(real(path)); }
    void put(const std::string& path, const std::string& text) {
        std::filesystem::create_directories(std::filesystem::path(real(path)).parent_path());
        std::ofstream(real(path), std::ios::binary) << text;
    }
    // Where a path of the console is on the PC.
    std::string real(const std::string& path) const {
#ifdef RB_PSP
        std::error_code error;
        const std::string same = root + "/" + path;
        if (path.empty() || std::filesystem::exists(same, error)) return same;
        const size_t slash = path.rfind('/');
        const std::string name = path.substr(slash + 1);  // all of it without a slash
        const std::string folder = real(slash == path.npos ? "" : path.substr(0, slash));
        for (const auto& entry : std::filesystem::directory_iterator(folder, error))
            if (strcasecmp(entry.path().filename().c_str(), name.c_str()) == 0) return entry.path().string();
        return folder + (folder.ends_with('/') ? "" : "/") + name;
#else
        return root + path;
#endif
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
        // Of a file that is written over: what the drive had from there on, up to `synced`. It comes back with a power loss.
        uint64_t from = 0;
        std::string before = {};
    };
    std::map<std::string, State> unsynced;  // files with data that a power loss can take
    std::map<int, std::string> handles;

#ifdef RB_PSP
    // A name that was changed, or a file that was deleted, can be as before after a power loss, until the next sync.
    bool changesVanish = false;
    // A power loss while a file is deleted leaves its name and size, and not all of its content.
    bool halfDeletes = false;
    bool goneLooksMissing = false;  // what a call says while there is no stick: "no such file" or another error
    std::function<void(const char* call)> before;  // before each call but close, without the lock
    int synced = 0;
    std::map<int, uint64_t> writing;  // with the size that the file had when it was opened: the new one comes with close
    std::set<int> dead;
    std::optional<bool> sleepBeforeClose;  // once, just before the next file is closed. The value: as sleep's `sized`
    std::vector<std::function<void()>> undo;

    // The stick is taken out, now or during a call by setting losePowerAt: the app sees both in the same way.
    void take_out() {
        const std::lock_guard lock(mutex);
        if (powered_) lose_power();
    }
    void put_in() {
        const std::lock_guard lock(mutex);
        restart();
    }
    // Another stick in place of this one, and back. `name` is any word.
    void exchange(const std::string& name) {
        const std::lock_guard lock(mutex);
        if (powered_) lose_power();
        std::filesystem::rename(root + "/ms0:", root + "/stick-" + stick_);
        stick_ = name;
        if (std::filesystem::exists(root + "/stick-" + name)) std::filesystem::rename(root + "/stick-" + name, root + "/ms0:");
        else std::filesystem::create_directories(root + "/ms0:");
        restart();
    }
    // Only the stick in ms0: goes, and a PSP Go's own storage stays. Then this or another one comes.
    void eject() {
        const std::lock_guard lock(mutex);
        const auto on_it = [](const std::string& name) { return name.starts_with("ms0:"); };
        for (const auto& [handle, path] : handles)
            if (on_it(path)) {
                dead.insert(handle);
                writing.erase(handle);
            }
        for (const auto& [path, state] : unsynced)
            if (on_it(path)) lose(path, state);
        std::erase_if(unsynced, [&](const auto& file) { return on_it(file.first); });
        std::filesystem::rename(root + "/ms0:", root + "/stick-" + stick_);
    }
    void insert(const std::string& name = "own") {
        const std::lock_guard lock(mutex);
        stick_ = name;
        std::filesystem::create_directories(root + "/stick-" + name);
        std::filesystem::rename(root + "/stick-" + name, root + "/ms0:");
    }
    // The PSP slept: the stick is there, but files are no longer open. sized: whether their new size came to the stick.
    void sleep(bool sized) {
        const std::lock_guard lock(mutex);
        for (const auto& [handle, size] : writing) {
            const std::string& path = handles.at(handle);
            if (sized || dead.contains(handle) || !has(path)) continue;
            std::filesystem::resize_file(real(path), size);
            if (const auto state = unsynced.find(path); state != unsynced.end()) bring_back(path, state->second, 0);
        }
        for (const auto& [handle, path] : handles) dead.insert(handle);
        writing.clear();
    }
    bool powered() const { return powered_; }
    static uint64_t size_of(int handle) {
        struct stat found = {};
        return ::fstat(handle, &found) == 0 ? static_cast<uint64_t>(found.st_size) : 0;
    }
    std::string trash() { return root + "/trash" + std::to_string(++trashed_); }
#endif

private:
    void lose_power() {
        powered_ = false;
#ifdef RB_PSP
        if (changesVanish)
            for (; !undo.empty(); undo.pop_back()) undo.back()();
        undo.clear();
        for (const auto& [handle, path] : handles) dead.insert(handle);
        writing.clear();
#endif
        for (const auto& [path, state] : unsynced) lose(path, state);
        unsynced.clear();
    }
    void lose(const std::string& path, const State& state) const {
        std::error_code error;
        const std::string there = real(path);
        const uint64_t size = std::filesystem::file_size(there, error);
        if (error) return;
        if (state.isNew && newFilesVanish) std::filesystem::remove(there);
        else std::filesystem::resize_file(there, std::min(size, state.synced + std::min(unsyncedKept, size)));
        bring_back(path, state, unsyncedKept);
    }
    // All but the first `kept` bytes that were written over.
    void bring_back(const std::string& path, const State& state, uint64_t kept) const {
        if (state.before.size() <= kept) return;
        std::fstream file(real(path), std::ios::binary | std::ios::in | std::ios::out);
        file.seekp(static_cast<std::streamoff>(state.from + kept));
        file.write(state.before.data() + kept, static_cast<std::streamsize>(state.before.size() - kept));
    }
#ifdef RB_PSP
    std::string stick_ = "own";
    int trashed_ = 0;
#endif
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

#ifdef RB_PSP

namespace test {
inline void begin(const char* call) {
    if (TestDisk::now()->before) TestDisk::now()->before(call);
}
// Without a stick.
inline Error away(TestDisk& disk) { return !disk.powered() && disk.goneLooksMissing ? Error::Missing : Error::Other; }
inline std::string key(TestDisk& disk, const std::string& path) { return disk.real(path).substr(disk.root.size() + 1); }
template <typename Act>
Error change_stick(const char* call, Act act) {
    const ShortMemory::Enough enough;
    begin(call);
    const Error result = change(act);
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    return result == Error::Other ? away(disk) : result;
}
// What is at the path goes, and comes back when a power loss undoes that.
inline bool throw_away(TestDisk& disk, const std::string& path) {
    const std::string there = disk.real(path), trash = disk.trash(), name = key(disk, path);
    if (::rename(there.c_str(), trash.c_str()) != 0) return false;
    auto state = disk.unsynced.extract(name);
    const auto before = state ? std::optional(state.mapped()) : std::nullopt;
    disk.undo.push_back([=, &disk] {
        ::rename(trash.c_str(), there.c_str());
        if (before) disk.unsynced[name] = *before;
    });
    return true;
}
}  // namespace test

Error info(const std::string& path, Info& info) {
    const ShortMemory::Enough enough;
    test::begin("info");
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    if (!disk.next(false).act) return test::away(disk);
    struct stat found = {};
    if (stat(disk.real(path).c_str(), &found) != 0) return test::error();
    info = {S_ISDIR(found.st_mode), static_cast<uint64_t>(found.st_size)};
    for (const auto& [handle, size] : disk.writing)
        if (disk.handles.at(handle) == test::key(disk, path)) info.bytes = size;
    return Error::None;
}
Error open(const std::string& path, Mode mode, int& handle) {
    return test::change_stick("open", [&](TestDisk& disk) {
        const int flags[] = {O_RDONLY, O_WRONLY | O_CREAT | O_APPEND, O_WRONLY | O_CREAT | O_TRUNC};
        const bool isNew = !disk.has(path);
        const uint64_t size = isNew || mode == Mode::Replace || !std::filesystem::is_regular_file(disk.real(path))
                                  ? 0 : std::filesystem::file_size(disk.real(path));
        handle = ::open(disk.real(path).c_str(), flags[static_cast<int>(mode)], 0666);
        if (handle < 0) return false;
        ++disk.opened;
        const std::string name = test::key(disk, path);
        disk.handles[handle] = name;
        disk.dead.erase(handle);
        if (mode == Mode::Read) return true;
        disk.writing[handle] = size;
        if (!disk.unsynced.contains(name)) disk.unsynced[name] = {size, isNew};
        return true;
    });
}
Error open_at(const std::string& path, uint64_t position, int& handle) {
    return test::change_stick("open_at", [&](TestDisk& disk) {
        handle = ::open(disk.real(path).c_str(), O_RDWR);
        if (handle < 0) return false;
        const uint64_t size = TestDisk::size_of(handle);
        if (position > size) throw std::logic_error("opened after the end");
        ++disk.opened;
        const std::string name = test::key(disk, path);
        disk.handles[handle] = name;
        disk.dead.erase(handle);
        disk.writing[handle] = size;
        // What is there from `position` on, but with the older bytes of what isn't synced yet.
        const auto [at, added] = disk.unsynced.try_emplace(name, TestDisk::State{size});
        TestDisk::State& state = at->second;
        if (state.before.empty()) state.from = state.synced;
        if (position < state.from) {
            std::string old(state.from - position, '\0');
            if (::pread(handle, old.data(), old.size(), static_cast<off_t>(position)) != static_cast<ssize_t>(old.size())) return false;
            state.before.insert(0, old);
            state.from = position;
        }
        return ::lseek(handle, static_cast<off_t>(position), SEEK_SET) == static_cast<off_t>(position);
    });
}
bool still_open(int handle) {
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    if (const auto sized = std::exchange(disk.sleepBeforeClose, std::nullopt)) disk.sleep(*sized);
    return disk.next(false).act && !disk.dead.contains(handle);
}
bool close_only(int handle) {
    const ShortMemory::Enough enough;
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    const auto fate = disk.next(true);
    if (disk.handles.erase(handle) == 0) throw std::logic_error("closed twice");
    disk.writing.erase(handle);
    ::close(handle);
    disk.done(fate);
    // The PSP says yes also for a dead one.
    return disk.dead.erase(handle) > 0 || fate.say;
}
bool write(int handle, const char* data, size_t size) {
    if (size > 64 << 10 || reinterpret_cast<uintptr_t>(data) % 64 != 0) throw std::logic_error("not a block");
    return test::change_stick("write", [&](TestDisk& disk) {
               if (disk.dead.contains(handle)) return false;
               // Only what is after the end takes space.
               const bool appends = ::fcntl(handle, F_GETFL) & O_APPEND;
               const uint64_t end = static_cast<uint64_t>(::lseek(handle, 0, SEEK_CUR)), had = TestDisk::size_of(handle);
               const uint64_t old = appends ? 0 : std::min<uint64_t>(size, had - std::min(had, end));
               const size_t fits = std::min<uint64_t>(size, old + disk.space);
               disk.space -= fits - std::min<uint64_t>(fits, old);
               return ::write(handle, data, fits) == static_cast<ssize_t>(size);
           }) == Error::None;
}
bool read(int handle, uint64_t offset, char* data, size_t size, size_t& got) {
    test::begin("read");
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    if (size > 64 << 10) throw std::logic_error("not a block");
    if (!disk.next(false).act || disk.dead.contains(handle)) return false;
    const ssize_t count = ::pread(handle, data, size, static_cast<off_t>(offset));
    got = count > 0 ? static_cast<size_t>(count) : 0;
    return count >= 0;
}
bool sync(const std::string& drive) {
    return test::change_stick("sync", [&](TestDisk& disk) {
               if (!disk.has(drive)) return false;
               ++disk.synced;
               disk.undo.clear();
               std::erase_if(disk.unsynced, [&](const auto& file) {
                   return file.first.starts_with(drive) &&
                          std::ranges::none_of(disk.writing, [&](const auto& open) { return disk.handles.at(open.first) == file.first; });
               });
               return true;
           }) == Error::None;
}
// The folder of the new name is ignored, and a file with that name is replaced.
Error rename(const std::string& from, const std::string& to) {
    return test::change_stick("rename", [&](TestDisk& disk) {
        const std::string source = disk.real(from), target = from.substr(0, from.rfind('/')) + to.substr(to.rfind('/'));
        if (!std::filesystem::exists(source)) {
            errno = ENOENT;
            return false;
        }
        const std::string name = test::key(disk, from);
        if (disk.has(target) && disk.real(target) != source) test::throw_away(disk, target);
        const std::string there = disk.real(target), newName = test::key(disk, target);
        if (::rename(source.c_str(), there.c_str()) != 0) return false;
        const auto move = [&disk](const std::string& before, const std::string& after) {
            if (auto moved = disk.unsynced.extract(before)) {
                moved.key() = after;
                disk.unsynced.insert(std::move(moved));
            }
        };
        move(name, newName);
        disk.undo.push_back([=] {
            ::rename(there.c_str(), source.c_str());
            move(newName, name);
        });
        return true;
    });
}
// Also a folder with all that is in it.
Error remove_file(const std::string& path) {
    {
        TestDisk& disk = *TestDisk::now();
        const std::lock_guard lock(disk.mutex);
        // Nothing else before change_stick: a test can have no memory for it.
        if (disk.halfDeletes && disk.calls + 1 == disk.losePowerAt) {
            if (const std::string there = disk.real(path); std::filesystem::is_regular_file(there)) {
                const auto size = std::filesystem::file_size(there);
                std::filesystem::resize_file(there, size / 2);
                std::filesystem::resize_file(there, size);
            }
        }
    }
    return test::change_stick("remove_file", [&](TestDisk& disk) { return test::throw_away(disk, path); });
}
Error remove_folder(const std::string& path) {
    return test::change_stick("remove_folder", [&](TestDisk& disk) { return test::throw_away(disk, path); });
}
Error make_folder(const std::string& path) {
    return test::change_stick("make_folder", [&](TestDisk& disk) { return ::mkdir(disk.real(path).c_str(), 0777) == 0; });
}
bool there(const std::string& drive) {
    test::begin("there");
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    return disk.next(false).act && disk.has(drive);
}
bool free_bytes(const std::string& drive, uint64_t& bytes) {
    test::begin("free_bytes");
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    bytes = disk.space;
    return disk.next(false).act && disk.has(drive);
}
// Of a file: nothing in it.
Error list(const std::string& folder, std::vector<std::string>& names, std::vector<Info>* infos) {
    test::begin("list");
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    if (!disk.next(false).act) return test::away(disk);
    if (std::filesystem::is_regular_file(disk.real(folder))) return Error::None;
    if (!disk.has(folder)) return Error::Missing;
    for (const auto& entry : std::filesystem::directory_iterator(disk.real(folder))) {
        names.push_back(entry.path().filename());
        if (infos) infos->push_back({entry.is_directory(), entry.is_directory() ? 0 : entry.file_size()});
    }
    return Error::None;
}

#else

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
Error remove_folder(const std::string& path) {
    return test::change([&](TestDisk& disk) { return ::rmdir((disk.root + path).c_str()) == 0; });
}
bool free_bytes(const std::string& folder, uint64_t& bytes) {
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    bytes = disk.space;
    return disk.next(false).act && std::filesystem::is_directory(disk.root + folder);
}
Error list(const std::string& folder, std::vector<std::string>& names, std::vector<Is>* kinds) {
    TestDisk& disk = *TestDisk::now();
    const std::lock_guard lock(disk.mutex);
    if (!disk.next(false).act) return Error::Other;
    DIR* open = opendir((disk.root + folder).c_str());
    if (!open) return test::error();
    while (const dirent* entry = readdir(open))
        if (const std::string name = entry->d_name; name != "." && name != "..") {
            names.push_back(name);
            struct stat found = {};
            const bool known = lstat((disk.root + folder + "/" + name).c_str(), &found) == 0;
            if (kinds) kinds->push_back(known && S_ISREG(found.st_mode) ? Is::File : known && S_ISDIR(found.st_mode) ? Is::Folder : Is::Other);
        }
    closedir(open);
    return Error::None;
}
uint64_t milliseconds() {
    using namespace std::chrono;
    return static_cast<uint64_t>(duration_cast<std::chrono::milliseconds>(steady_clock::now().time_since_epoch()).count());
}

#endif
}  // namespace disk

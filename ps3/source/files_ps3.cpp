#include "files_ps3.hpp"

#include "rb/console.hpp"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <utility>
#ifdef RB_SPEED_TEST
#include "speed_meter.hpp"
#endif

using disk::Error;
using disk::Mode;
using rb::FileResult;

namespace {

#ifdef RB_SPEED_TEST
const size_t& bufferBytes = speed::switches.writeBytes;
#else
// During a download, writing took a third of the time that it takes with 1 MB. For the drive alone the two are almost the same.
constexpr size_t bufferBytes = 256 << 10;
#endif

// "/dev_hdd0" of "/dev_hdd0/game/...".
std::string root_of(const std::string& path) { return path.substr(0, path.find('/', 1)); }
bool disk_there(const std::string& path) {
    disk::Info info;
    return disk::info(root_of(path), info) == Error::None && info.folder;
}
// write_atomic is only for the app's own files, and only those can have a .new beside them.
bool own(const std::string& path) { return path.starts_with(rb::data_folder()) && path.substr(rb::data_folder().size(), 1) == "/"; }

bool gone(const std::string& path) {
    const Error error = disk::remove_file(path);
    return error == Error::None || error == Error::Missing;
}

bool make_folders_for(const std::string& path) {
    if (!disk_there(path)) return false;
    for (size_t end = path.find('/', root_of(path).size() + 1); end != path.npos; end = path.find('/', end + 1)) {
        const Error error = disk::make_folder(path.substr(0, end));
        if (error != Error::None && error != Error::Exists) return false;
    }
    return true;
}

// Notes how long something took, when that was the longest so far.
class Timer {
public:
    explicit Timer(std::atomic<uint64_t>& slowest) : slowest_(slowest) {}
    ~Timer() { slowest_ = std::max(slowest_.load(), disk::milliseconds() - start_); }
    Timer(const Timer&) = delete;
    Timer& operator=(const Timer&) = delete;

private:
    std::atomic<uint64_t>& slowest_;
    const uint64_t start_ = disk::milliseconds();
};

}  // namespace

// The steps of write_atomic for `path`:
//   1. The content goes to path.tmp and to the disk.
//   2. path.tmp becomes path.new, which is therefore always complete.
//   3. path is deleted, and path.new gets its name.
// So a missing path with a .new beside it is a write that only has to be finished. A .new beside an existing path was
// cut off before step 3, and must go before the next change: otherwise it could come back later.
// False when that can't be done now. A leftover path.tmp is of no use, and can hold the token.
bool Ps3Files::settle(const std::string& path) {
    if (!own(path)) return true;
    gone(path + ".tmp");
    const std::string next = path + ".new";
    disk::Info info;
    const Error there = disk::info(path, info);
    if (there == Error::None) return gone(next);
    if (there != Error::Missing) return false;
    const Error error = disk::rename(next, path);
    return error == Error::None || error == Error::Missing;
}

bool Ps3Files::replace(const std::string& path, std::string_view content) {
    disk::Info info;
    const Error there = disk::info(path, info);
    if (there == Error::Other || info.folder) return false;

    const std::string tmp = path + ".tmp", next = path + ".new";
    int handle = -1;
    if (!open_or_create(tmp, Mode::Replace, handle)) return false;
    const bool written = disk::write(handle, content.data(), content.size()) && disk::sync(handle);
    disk::close(handle);
    if (!written) {
        gone(tmp);
        return false;
    }
    if (disk::rename(tmp, there == Error::Missing ? path : next) != Error::None) {
        gone(tmp);
        return false;
    }
    if (there == Error::None && (disk::remove_file(path) != Error::None || disk::rename(next, path) != Error::None)) return false;
    return sync_file(path);
}

FileResult Ps3Files::nothing_at(const std::string& path) {
    return disk_there(path) ? FileResult::Missing : FileResult::Failed;
}

bool Ps3Files::open_or_create(const std::string& path, Mode mode, int& handle) {
    Error error = disk::open(path, mode, handle);
    if (error == Error::Missing && make_folders_for(path)) error = disk::open(path, mode, handle);
    return error == Error::None;
}

bool Ps3Files::sync_file(const std::string& path) {
    int handle = -1;
    if (disk::open(path, Mode::Change, handle) != Error::None) return false;
    const bool done = disk::sync(handle);
    disk::close(handle);
    return done;
}

// ---- The two open files

bool Ps3Files::write_out() {
    if (used_ == 0) return true;
    const bool written = disk::write(writer_.handle, buffer_.get(), used_);
    used_ = 0;
    if (!written) lost_.insert(std::move(writers_));
    return written;
}
bool Ps3Files::close_writer() {
    if (writer_.handle < 0) return true;
    const bool written = write_out();
    disk::close(writer_.handle);
    writer_ = {};
    return written;
}
void Ps3Files::close_reader() {
    if (reader_.handle >= 0) disk::close(reader_.handle);
    reader_ = {};
}
// Before something else happens to a file. False when data appended to it was lost.
bool Ps3Files::let_go(const std::string& path) {
    if (reader_.is(path)) close_reader();
    return !writer_.is(path) || close_writer();
}

Ps3Files::~Ps3Files() {
    close_reader();
    close_writer();
}

// ---- Files. When the PS3 could not create the lock, they all fail.

bool Ps3Files::exists(const std::string& path) {
    if (!lock_.ready()) return true;
    const std::lock_guard<rb::Lock> guard(lock_);
    disk::Info info;
    if (!settle(path)) return true;
    return disk::info(path, info) != Error::Missing || !disk_there(path);
}

FileResult Ps3Files::size(const std::string& path, uint64_t& bytes) {
    bytes = 0;
    if (!lock_.ready()) return FileResult::Failed;
    const std::lock_guard<rb::Lock> guard(lock_);
    if ((writer_.is(path) && !close_writer()) || !settle(path)) return FileResult::Failed;
    disk::Info info;
    const Error error = disk::info(path, info);
    if (error == Error::Missing) return nothing_at(path);
    if (error != Error::None || info.folder) return FileResult::Failed;
    bytes = info.bytes;
    return FileResult::Ok;
}

FileResult Ps3Files::read(const std::string& path, uint64_t offset, char* buffer, size_t length, size_t& got) {
    got = 0;
    if (!lock_.ready()) return FileResult::Failed;
    const std::lock_guard<rb::Lock> guard(lock_);
    if (writer_.is(path) && !write_out()) return FileResult::Failed;
    if (!reader_.is(path)) {
        close_reader();
        if (!settle(path)) return FileResult::Failed;
        const Error error = disk::open(path, Mode::Read, reader_.handle);
        if (error != Error::None) {
            reader_ = {};
            return error == Error::Missing ? nothing_at(path) : FileResult::Failed;
        }
        reader_.path = path;
    }
    if (!disk::read(reader_.handle, offset, buffer, length, got)) {
        got = 0;
        close_reader();
        return FileResult::Failed;
    }
    if (got < length) close_reader();  // the end: most files are read once
    return FileResult::Ok;
}

bool Ps3Files::write_atomic(const std::string& path, std::string_view content) {
    if (!lock_.ready()) return false;
    const Timer timer(slowestAtomic_);
    const std::lock_guard<rb::Lock> guard(lock_);
    let_go(path);  // all of it is replaced
    lost_.erase(path);
    return own(path) && settle(path) && replace(path, content);
}

bool Ps3Files::append(const std::string& path, std::string_view data) {
    if (!lock_.ready()) return false;
    const std::lock_guard<rb::Lock> guard(lock_);
    if (!writer_.is(path)) {
        close_writer();  // a failure is told by that file's next flush
        // All that can throw comes before the file is open.
        if (!buffer_) buffer_.reset(new char[bufferBytes]);
        std::set<std::string> name = {path};
        writers_ = name.extract(path);
        writer_.path = path;
        int handle = -1;
        if (!settle(path) || !open_or_create(path, Mode::Append, handle)) return false;
        writer_.handle = handle;
    }
    while (!data.empty()) {
        const size_t part = std::min(data.size(), bufferBytes - used_);
        std::memcpy(buffer_.get() + used_, data.data(), part);
        used_ += part;
        data.remove_prefix(part);
        if (used_ == bufferBytes && !write_out()) return false;
    }
    return true;
}

bool Ps3Files::flush(const std::string& path) {
    if (!lock_.ready()) return false;
    const Timer timer(slowestFlush_);
    const std::lock_guard<rb::Lock> guard(lock_);
    const bool written = !writer_.is(path) || write_out();
    if (!written || lost_.contains(path)) return false;
    return writer_.is(path) ? disk::sync(writer_.handle) : settle(path) && sync_file(path);
}

void Ps3Files::drop() {
    if (!lock_.ready()) return;
    const std::lock_guard<rb::Lock> guard(lock_);
    used_ = 0;
    close_writer();
    close_reader();
}

bool Ps3Files::truncate(const std::string& path, uint64_t bytes) {
    if (!lock_.ready()) return false;
    const std::lock_guard<rb::Lock> guard(lock_);
    let_go(path);  // data that was lost is most likely what has to go
    disk::Info info;
    if (!settle(path) || disk::info(path, info) != Error::None || info.folder || bytes > info.bytes) return false;
    int handle = -1;
    if (disk::open(path, Mode::Change, handle) != Error::None) return false;
    const bool done = disk::cut(handle, bytes) && disk::sync(handle);
    disk::close(handle);
    if (done) lost_.erase(path);
    return done;
}

bool Ps3Files::rename(const std::string& from, const std::string& to) {
    if (!lock_.ready()) return false;
    const std::lock_guard<rb::Lock> guard(lock_);
    if (!let_go(from) || lost_.contains(from) || !settle(from) || !settle(to)) return false;
    if (disk::rename(from, to) != Error::None) return false;
    sync_file(to);  // so that the new name survives a power loss
    return true;
}

bool Ps3Files::remove(const std::string& path) {
    if (!lock_.ready()) return false;
    const std::lock_guard<rb::Lock> guard(lock_);
    let_go(path);
    if (!settle(path) || (own(path) && !gone(path + ".tmp"))) return false;
    const Error error = disk::remove_file(path);
    if (error != Error::None && (error != Error::Missing || !disk_there(path))) return false;
    lost_.erase(path);
    return true;
}

bool Ps3Files::remove_folder(const std::string& path) {
    if (!lock_.ready()) return false;
    const std::lock_guard<rb::Lock> guard(lock_);
    const Error error = disk::remove_folder(path);
    return error == Error::None || (error == Error::Missing && disk_there(path));
}

FileResult Ps3Files::free_bytes(const std::string& path, uint64_t& bytes) {
    bytes = 0;
    if (!lock_.ready()) return FileResult::Failed;
    const std::lock_guard<rb::Lock> guard(lock_);
    if (!disk_there(path)) return FileResult::Failed;
    std::string folder = path;
    disk::Info info;
    while (folder.size() > root_of(path).size() && (disk::info(folder, info) != Error::None || !info.folder))
        folder.resize(folder.rfind('/'));
    if (disk::free_bytes(folder, bytes)) return FileResult::Ok;
    bytes = 0;
    return FileResult::Failed;
}

FileResult Ps3Files::list(const std::string& folder, std::vector<std::string>& names) {
    names.clear();
    if (!lock_.ready()) return FileResult::Failed;
    const std::lock_guard<rb::Lock> guard(lock_);
    const Error error = disk::list(folder, names);
    if (error == Error::None) return FileResult::Ok;
    names.clear();
    return error == Error::Missing ? nothing_at(folder) : FileResult::Failed;
}

FileResult Ps3Files::list_kinds(const std::string& folder, std::vector<rb::Listed>& found) {
    found.clear();
    if (!lock_.ready()) return FileResult::Failed;
    const std::lock_guard<rb::Lock> guard(lock_);
    std::vector<std::string> names;
    std::vector<disk::Is> kinds;
    const Error error = disk::list(folder, names, &kinds);
    if (error != Error::None) return error == Error::Missing ? nothing_at(folder) : FileResult::Failed;
    if (kinds.size() != names.size()) return FileResult::Failed;
    for (size_t i = 0; i < names.size(); ++i) {
        const disk::Is is = kinds[i];
        found.push_back({std::move(names[i]), is == disk::Is::File     ? rb::FileKind::File
                                              : is == disk::Is::Folder ? rb::FileKind::Folder
                                                                       : rb::FileKind::Other});
    }
    return FileResult::Ok;
}

Ps3Files::Slowest Ps3Files::slowest() { return {slowestAtomic_.exchange(0), slowestFlush_.exchange(0)}; }

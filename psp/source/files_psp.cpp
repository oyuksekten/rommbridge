#include "files_psp.hpp"

#include "../../core/source/place_names.hpp"
#include "rb/console.hpp"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <utility>

using disk::Error;
using disk::Info;
using disk::Mode;
using rb::FileResult;

namespace {

constexpr size_t blockBytes = 64 << 10;

// "ms0:" of "ms0:/PSP/GAME/...", and empty without one.
std::string drive_of(const std::string& path) { return path.substr(0, path.find(':') + 1); }
std::string_view folder_of(std::string_view path) { return path.substr(0, std::min(path.rfind('/'), path.size())); }
bool sync(const std::string& path) { return disk::sync(drive_of(path)); }
// write_atomic is only for the app's own files, and only those can have a .new beside them.
bool own(const std::string& path) { return path.starts_with(rb::data_folder()) && path.substr(rb::data_folder().size(), 1) == "/"; }

bool gone(const std::string& path) {
    const Error error = disk::remove_file(path);
    return error == Error::None || error == Error::Missing;
}

}  // namespace

class PspFiles::Turn {
public:
    explicit Turn(PspFiles& files) : files_(files) {
        ++files_.working_;
        files_.lock_.lock();
    }
    ~Turn() {
        files_.lock_.unlock();
        --files_.working_;
    }
    Turn(const Turn&) = delete;
    Turn& operator=(const Turn&) = delete;

private:
    PspFiles& files_;
};

bool PspFiles::Open::is(const std::string& other) const { return handle >= 0 && rb::same_name(path, other); }

bool PspFiles::present() {
    if (working_ > 0) return there_;
    return there_ = disk::there(rb::games_drive());
}

bool PspFiles::there(const std::string& path) {
    const std::string drive = drive_of(path);
    const bool is = !drive.empty() && disk::there(drive);
    if (rb::same_name(drive, rb::games_drive())) there_ = is;
    return is;
}

// As disk::info, but Missing is certain: asked again while the drive is there, because it can have come back just now.
Error PspFiles::look(const std::string& path, Info& info) {
    const Error error = disk::info(path, info);
    if (error != Error::Missing) return error;
    return there(path) ? disk::info(path, info) : Error::Other;
}
FileResult PspFiles::nothing_at(const std::string& path) {
    Info info;
    return look(path, info) == Error::Missing ? FileResult::Missing : FileResult::Failed;
}

// The steps of write_atomic for `path`:
//   1. The content goes to path.tmp and to the stick.
//   2. path.tmp becomes path.new, which is therefore always complete. That goes to the stick too.
//   3. path is deleted, and path.new gets its name.
// So a missing path with a .new beside it is a write that only has to be finished. A .new beside an existing path was
// cut off before step 3, and must go before the next change: otherwise it could come back later.
// False when that can't be done now. A leftover path.tmp is of no use, and can hold the token.
bool PspFiles::settle(const std::string& path) {
    if (!own(path)) return true;
    gone(path + ".tmp");
    const std::string next = path + ".new";
    Info info;
    const Error found = look(path, info);
    if (found != Error::None && found != Error::Missing) return false;
    const Error error = found == Error::None ? disk::remove_file(next) : disk::rename(next, path);
    return error == Error::Missing || (error == Error::None && sync(path));
}

bool PspFiles::write_new(const std::string& path, std::string_view content) {
    char* const part = block();
    int handle = -1;
    if (!open_or_create(path, Mode::Replace, handle)) return false;
    bool written = true;
    while (written && !content.empty()) {
        const size_t size = std::min(content.size(), blockBytes);
        std::memcpy(part, content.data(), size);
        written = disk::write(handle, part, size);
        content.remove_prefix(size);
    }
    return disk::close(handle) && written && sync(path);
}

bool PspFiles::replace(const std::string& path, std::string_view content) {
    Info info;
    const Error found = look(path, info);
    if ((found != Error::None && found != Error::Missing) || info.folder) return false;
    const std::string tmp = path + ".tmp", next = path + ".new";
    if (!write_new(tmp, content) || disk::rename(tmp, found == Error::Missing ? path : next) != Error::None) {
        gone(tmp);
        return false;
    }
    if (found == Error::Missing) return sync(path);
    return sync(path) && disk::remove_file(path) == Error::None && disk::rename(next, path) == Error::None && sync(path);
}

bool PspFiles::make_folders_for(const std::string& path) {
    if (!there(path)) return false;
    for (size_t end = path.find('/', drive_of(path).size() + 1); end != path.npos; end = path.find('/', end + 1)) {
        const std::string folder = path.substr(0, end);
        Info info;
        if (disk::make_folder(folder) != Error::None && (disk::info(folder, info) != Error::None || !info.folder)) return false;
    }
    return true;
}

bool PspFiles::open_or_create(const std::string& path, Mode mode, int& handle) {
    Error error = disk::open(path, mode, handle);
    if (error == Error::Missing && make_folders_for(path)) error = disk::open(path, mode, handle);
    return error == Error::None;
}

char* PspFiles::block() {
    if (!block_) block_.reset(new Block);
    return block_->bytes;
}

// ---- The two open files

// Of the writer's file: what it must have on the stick from now on, or that some of it is lost. Needs no memory.
void PspFiles::note(bool written) {
    const auto [at, added, rest] = unsure_.insert(std::move(node_));
    if (at == unsure_.end()) return;
    Unsure& file = at->second;
    if (added) file.from = start_;
    file.end = written_;
    file.size = std::max(before_, written_);
    file.lost = file.lost || !written;
}
bool PspFiles::lost(const std::string& path) const {
    const auto found = unsure_.find(rb::name_key(path));
    return found != unsure_.end() && found->second.lost;
}

bool PspFiles::write_out() {
    if (used_ == 0) return true;
    const size_t size = std::exchange(used_, 0);
    if (!disk::write(writer_.handle, buffer_->bytes, size) && !write_again(size)) {
        note(false);
        return false;
    }
    written_ += size;
    return true;
}
// The file can be open no longer because the PSP slept or the stick was out for a moment. Then it goes on where it was, when
// all that was written before is there. The size tells that, but not over old bytes: then what was written is lost.
// Never makes a file: it can be another stick.
bool PspFiles::write_again(size_t size) {
    disk::close(std::exchange(writer_.handle, -1));
    Info info;
    if (before_ > start_ && written_ > start_) return false;
    if (look(writer_.path, info) != Error::None || info.folder || info.bytes < std::max(before_, written_)) return false;
    // A part of this block can be there already.
    return disk::open_at(writer_.path, written_, writer_.handle) == Error::None &&
           disk::write(writer_.handle, buffer_->bytes, size);
}
bool PspFiles::close_writer() {
    if (writer_.handle < 0) return true;
    bool written = write_out();
    const bool closed = writer_.handle < 0 || disk::close(writer_.handle);
    if (before_ > start_ && written_ > start_) {
        // Later nobody could see whether it is there.
        written = written && closed && sync(writer_.path);
    } else if (!closed) {
        Info info;
        written = written && look(writer_.path, info) == Error::None && info.bytes == std::max(before_, written_);
    }
    note(written);
    writer_ = {};
    return written;
}
void PspFiles::close_reader() {
    if (reader_.handle >= 0) disk::close(reader_.handle);
    reader_ = {};
}
// Before something else happens to a file. False when data appended to it was lost.
bool PspFiles::let_go(const std::string& path) {
    if (reader_.is(path)) close_reader();
    return !writer_.is(path) || close_writer();
}

PspFiles::~PspFiles() {
    close_reader();
    close_writer();
}

// ---- Files. When the PSP could not create the lock, they all fail.

bool PspFiles::exists(const std::string& path) {
    if (!lock_.ready()) return true;
    const Turn turn(*this);
    Info info;
    return !settle(path) || look(path, info) != Error::Missing;
}

FileResult PspFiles::size(const std::string& path, uint64_t& bytes) {
    bytes = 0;
    if (!lock_.ready()) return FileResult::Failed;
    const Turn turn(*this);
    if ((writer_.is(path) && !close_writer()) || !settle(path)) return FileResult::Failed;
    Info info;
    const Error error = look(path, info);
    if (error == Error::Missing) {
        unsure_.erase(rb::name_key(path));  // what is appended from now on is a new file
        return FileResult::Missing;
    }
    if (error != Error::None || info.folder) return FileResult::Failed;
    bytes = info.bytes;
    return FileResult::Ok;
}

bool PspFiles::open_reader(const std::string& path, FileResult& problem) {
    if (reader_.is(path)) return true;
    close_reader();
    problem = FileResult::Failed;
    if (!settle(path)) return false;
    reader_.path = path;
    const Error error = disk::open(path, Mode::Read, reader_.handle);
    if (error == Error::None) return true;
    reader_ = {};
    if (error == Error::Missing) problem = nothing_at(path);
    return false;
}

FileResult PspFiles::read(const std::string& path, uint64_t offset, char* buffer, size_t length, size_t& got) {
    got = 0;
    if (!lock_.ready()) return FileResult::Failed;
    const Turn turn(*this);
    if (writer_.is(path) && !close_writer()) return FileResult::Failed;
    char* const part = block();
    for (bool again = false; got < length || length == 0;) {
        FileResult problem = FileResult::Ok;
        if (!open_reader(path, problem)) {
            got = 0;
            return problem;
        }
        const size_t wanted = std::min(length - got, blockBytes);
        size_t came = 0;
        if (disk::read(reader_.handle, offset + got, part, wanted, came)) {
            std::memcpy(buffer + got, part, came);
            got += came;
            if (came < wanted) close_reader();  // the end: most files are read once
            if (came < wanted || length == 0) break;
            continue;
        }
        // An open file no longer works after the PSP slept, so it is opened once more.
        close_reader();
        if (std::exchange(again, true)) {
            got = 0;
            return FileResult::Failed;
        }
    }
    return FileResult::Ok;
}

bool PspFiles::write_atomic(const std::string& path, std::string_view content) {
    if (!lock_.ready()) return false;
    const Turn turn(*this);
    let_go(path);  // all of it is replaced
    unsure_.erase(rb::name_key(path));
    return own(path) && settle(path) && replace(path, content);
}

bool PspFiles::append(const std::string& path, std::string_view data) {
    if (!lock_.ready()) return false;
    const Turn turn(*this);
    return add(path, {}, data);
}
bool PspFiles::append_at(const std::string& path, uint64_t position, std::string_view data) {
    if (!lock_.ready()) return false;
    const Turn turn(*this);
    return add(path, position, data);
}

// position: empty for the end of the file.
bool PspFiles::open_writer(const std::string& path, std::optional<uint64_t> position) {
    close_writer();  // a failure is told by that file's next flush
    if (reader_.is(path)) close_reader();
    // All that can throw comes before the file is open.
    if (!buffer_) buffer_.reset(new Block);
    const std::string key = rb::name_key(path);
    std::map<std::string, Unsure> name;
    name.try_emplace(key);
    node_ = name.extract(key);
    writer_.path = path;
    Info info;
    if (!settle(path)) return false;
    const Error error = look(path, info);
    if ((error != Error::None && error != Error::Missing) || info.folder) return false;
    const uint64_t start = position.value_or(info.bytes);
    if (start > info.bytes) return false;
    if (const auto before = unsure_.find(key); position && before != unsure_.end() && start <= before->second.from) unsure_.erase(before);
    if (const auto before = unsure_.find(key); before != unsure_.end()) {
        // What was appended before and not flushed went with the stick.
        if (before->second.size != info.bytes) before->second.lost = true;
        if (position && (before->second.lost || start != before->second.end)) return false;
    }
    int handle = -1;
    const bool open = start < info.bytes ? disk::open_at(path, start, handle) == Error::None : open_or_create(path, Mode::Append, handle);
    if (!open) return false;
    writer_.handle = handle;
    written_ = start_ = start;
    before_ = info.bytes;
    return true;
}

bool PspFiles::add(const std::string& path, std::optional<uint64_t> position, std::string_view data) {
    const bool goesOn = writer_.is(path) && (!position || *position == written_ + used_);
    if (!goesOn && !open_writer(path, position)) return false;
    while (!data.empty()) {
        const size_t part = std::min(data.size(), blockBytes - used_);
        std::memcpy(buffer_->bytes + used_, data.data(), part);
        used_ += part;
        data.remove_prefix(part);
        if (used_ == blockBytes && !write_out()) return false;
    }
    return true;
}

bool PspFiles::flush(const std::string& path) {
    if (!lock_.ready()) return false;
    const Turn turn(*this);
    if (writer_.is(path)) close_writer();  // a failure is in unsure_
    if (lost(path) || !settle(path) || !sync(path)) return false;
    Info info;
    if (look(path, info) != Error::None || info.folder) return false;
    const auto expected = unsure_.find(rb::name_key(path));
    if (expected == unsure_.end()) return true;
    if (expected->second.size != info.bytes) {
        expected->second.lost = true;
        return false;
    }
    unsure_.erase(expected);
    return true;
}

void PspFiles::drop() {
    if (!lock_.ready()) return;
    const Turn turn(*this);
    used_ = 0;
    close_writer();
    close_reader();
    unsure_.clear();
}

bool PspFiles::rename(const std::string& from, const std::string& to) {
    if (!lock_.ready()) return false;
    const Turn turn(*this);
    if (!rb::same_name(folder_of(from), folder_of(to))) return false;
    std::string key = rb::name_key(to);
    if (!let_go(from) || lost(from) || !settle(from) || !settle(to)) return false;
    Info info;
    if (look(to, info) != Error::Missing || disk::rename(from, to) != Error::None) return false;
    if (!sync(from)) {
        disk::rename(to, from);  // nobody knows which name a power loss would leave
        return false;
    }
    unsure_.erase(key);
    if (auto moved = unsure_.extract(rb::name_key(from))) {
        moved.key() = std::move(key);
        unsure_.insert(std::move(moved));
    }
    return true;
}

bool PspFiles::remove(const std::string& path) {
    if (!lock_.ready()) return false;
    const Turn turn(*this);
    let_go(path);
    if (!settle(path) || (own(path) && !gone(path + ".tmp"))) return false;
    Info info;
    const Error found = look(path, info);
    if ((found != Error::None && found != Error::Missing) || info.folder) return false;
    // Also when it is missing: the call that deleted it can have failed after that.
    if ((found == Error::None && disk::remove_file(path) != Error::None) || !sync(path)) return false;
    unsure_.erase(rb::name_key(path));
    return true;
}

bool PspFiles::remove_folder(const std::string& path) {
    if (!lock_.ready()) return false;
    const Turn turn(*this);
    std::vector<std::string> names;
    const Error found = names_in(path, names);
    if (found == Error::Missing) return sync(path);
    return found == Error::None && names.empty() && disk::remove_folder(path) == Error::None && sync(path);
}

FileResult PspFiles::free_bytes(const std::string& path, uint64_t& bytes) {
    bytes = 0;
    if (!lock_.ready()) return FileResult::Failed;
    const Turn turn(*this);
    if (there(path) && disk::free_bytes(drive_of(path), bytes)) return FileResult::Ok;
    bytes = 0;
    return FileResult::Failed;
}

// Missing is certain, and None is a folder.
Error PspFiles::names_in(const std::string& folder, std::vector<std::string>& names, std::vector<Info>* infos) {
    Info info;
    if (const Error error = look(folder, info); error != Error::None) return error;
    // The list can have ended early because the drive went.
    return info.folder && disk::list(folder, names, infos) == Error::None && there(folder) ? Error::None : Error::Other;
}

FileResult PspFiles::list(const std::string& folder, std::vector<std::string>& names) {
    names.clear();
    if (!lock_.ready()) return FileResult::Failed;
    const Turn turn(*this);
    const Error error = names_in(folder, names);
    if (error == Error::None) return FileResult::Ok;
    names.clear();
    return error == Error::Missing ? FileResult::Missing : FileResult::Failed;
}

// The PSP has no links.
FileResult PspFiles::list_kinds(const std::string& folder, std::vector<rb::Listed>& found) {
    found.clear();
    if (!lock_.ready()) return FileResult::Failed;
    const Turn turn(*this);
    std::vector<std::string> names;
    std::vector<Info> infos;
    const Error error = names_in(folder, names, &infos);
    if (error != Error::None) return error == Error::Missing ? FileResult::Missing : FileResult::Failed;
    for (size_t i = 0; i < names.size(); ++i)
        found.push_back({std::move(names[i]), infos[i].folder ? rb::FileKind::Folder : rb::FileKind::File, infos[i].bytes});
    return FileResult::Ok;
}

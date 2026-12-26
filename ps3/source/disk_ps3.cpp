// disk.hpp on lv2's own calls, which take 64-bit sizes and offsets.
#include "disk.hpp"

#include <sys/file.h>
#include <sys/systime.h>

namespace disk {
namespace {

// lv2's numbers for "no such file" and "exists already".
Error error_of(s32 result) {
    switch (static_cast<u32>(result)) {
        case 0: return Error::None;
        case 0x80010006: return Error::Missing;
        case 0x80010014: return Error::Exists;
        default: return Error::Other;
    }
}

}  // namespace

Error info(const std::string& path, Info& info) {
    sysFSStat found = {};
    const Error error = error_of(sysLv2FsStat(path.c_str(), &found));
    if (error == Error::None) info = {(found.st_mode & 0170000) == 0040000, found.st_size};
    return error;
}

Error open(const std::string& path, Mode mode, int& handle) {
    constexpr s32 flags[] = {SYS_O_RDONLY, SYS_O_WRONLY | SYS_O_CREAT | SYS_O_APPEND, SYS_O_WRONLY | SYS_O_CREAT | SYS_O_TRUNC,
                             SYS_O_WRONLY};
    s32 opened = -1;
    const Error error = error_of(sysLv2FsOpen(path.c_str(), flags[static_cast<int>(mode)], &opened, 0666, nullptr, 0));
    handle = error == Error::None ? opened : -1;
    return error;
}

void close(int handle) { sysLv2FsClose(handle); }

bool write(int handle, const char* data, size_t size) {
    while (size > 0) {
        u64 written = 0;
        if (sysLv2FsWrite(handle, data, size, &written) != 0 || written == 0) return false;
        data += written;
        size -= written;
    }
    return true;
}

bool read(int handle, uint64_t offset, char* data, size_t size, size_t& got) {
    got = 0;
    u64 position = 0;
    if (sysLv2FsLSeek64(handle, offset, SEEK_SET, &position) != 0 || position != offset) return false;
    while (got < size) {
        u64 part = 0;
        if (sysLv2FsRead(handle, data + got, size - got, &part) != 0) return false;
        if (part == 0) break;
        got += part;
    }
    return true;
}

bool sync(int handle) { return sysLv2FsFsync(handle) == 0; }
bool cut(int handle, uint64_t bytes) { return sysLv2FsFtruncate(handle, bytes) == 0; }

Error rename(const std::string& from, const std::string& to) {
    Info there;
    const Error error = info(to, there);
    if (error != Error::Missing) return error == Error::None ? Error::Exists : error;
    return error_of(sysLv2FsRename(from.c_str(), to.c_str()));
}

Error remove_file(const std::string& path) { return error_of(sysLv2FsUnlink(path.c_str())); }
Error make_folder(const std::string& path) { return error_of(sysLv2FsMkdir(path.c_str(), 0777)); }
Error remove_folder(const std::string& path) { return error_of(sysLv2FsRmdir(path.c_str())); }

bool free_bytes(const std::string& folder, uint64_t& bytes) {
    u32 blockSize = 0;
    u64 blocks = 0;
    if (sysFsGetFreeSize(folder.c_str(), &blockSize, &blocks) != 0) return false;
    bytes = blocks * blockSize;
    return true;
}

Error list(const std::string& folder, std::vector<std::string>& names, std::vector<Is>* kinds) {
    s32 handle = -1;
    if (const Error error = error_of(sysLv2FsOpenDir(folder.c_str(), &handle)); error != Error::None) return error;
    sysFSDirent entry = {};
    u64 got = 0;
    s32 result = 0;
    try {
        while ((result = sysLv2FsReadDir(handle, &entry, &got)) == 0 && got > 0)
            if (const std::string name = entry.d_name; name != "." && name != "..") {
                names.push_back(name);
                // As in lv2: 1 is a folder, 2 a file, and 3 a link.
                if (kinds) kinds->push_back(entry.d_type == 1 ? Is::Folder : entry.d_type == 2 ? Is::File : Is::Other);
            }
    } catch (...) {
        sysLv2FsCloseDir(handle);
        throw;
    }
    sysLv2FsCloseDir(handle);
    return error_of(result);
}

uint64_t milliseconds() { return static_cast<uint64_t>(sysGetSystemTime()) / 1000; }

}  // namespace disk

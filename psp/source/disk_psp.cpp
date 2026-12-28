// disk.hpp on the PSP's own calls.
#include "disk.hpp"

#include <pspiofilemgr.h>

namespace disk {
namespace {

// The PSP's numbers have those of errno in them. A driver's own ones are Other.
Error error_of(int result) {
    if (result >= 0) return Error::None;
    switch (static_cast<unsigned int>(result)) {
        case 0x80010002: return Error::Missing;
        case 0x80010011: return Error::Exists;
        default: return Error::Other;
    }
}

}  // namespace

Error info(const std::string& path, Info& info) {
    SceIoStat found = {};
    const Error error = error_of(sceIoGetstat(path.c_str(), &found));
    if (error == Error::None) info = {FIO_S_ISDIR(found.st_mode), static_cast<uint64_t>(found.st_size)};
    return error;
}

Error open(const std::string& path, Mode mode, int& handle) {
    constexpr int flags[] = {PSP_O_RDONLY, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_APPEND, PSP_O_WRONLY | PSP_O_CREAT | PSP_O_TRUNC};
    handle = sceIoOpen(path.c_str(), flags[static_cast<int>(mode)], 0777);
    return error_of(handle);
}

Error open_at(const std::string& path, uint64_t position, int& handle) {
    handle = sceIoOpen(path.c_str(), PSP_O_WRONLY, 0777);
    if (handle < 0) return error_of(handle);
    const SceOff wanted = static_cast<SceOff>(position);
    if (sceIoLseek(handle, wanted, PSP_SEEK_SET) == wanted) return Error::None;
    close(handle);
    handle = -1;
    return Error::Other;
}

bool still_open(int handle) { return sceIoLseek(handle, 0, PSP_SEEK_CUR) >= 0; }
bool close_only(int handle) { return sceIoClose(handle) >= 0; }

bool write(int handle, const char* data, size_t size) {
    while (size > 0) {
        const int written = sceIoWrite(handle, data, size);
        if (written <= 0) return false;
        data += written;
        size -= static_cast<size_t>(written);
    }
    return true;
}

bool read(int handle, uint64_t offset, char* data, size_t size, size_t& got) {
    got = 0;
    const SceOff position = static_cast<SceOff>(offset);
    if (sceIoLseek(handle, position, PSP_SEEK_SET) != position) {
        const SceOff end = sceIoLseek(handle, 0, PSP_SEEK_END);
        return end >= 0 && position >= end;  // nothing is after the end
    }
    while (got < size) {
        const int part = sceIoRead(handle, data + got, size - got);
        if (part < 0) return false;
        if (part == 0) break;
        got += static_cast<size_t>(part);
    }
    return true;
}

bool sync(const std::string& drive) { return sceIoSync(drive.c_str(), 0) >= 0; }

Error rename(const std::string& from, const std::string& to) { return error_of(sceIoRename(from.c_str(), to.c_str())); }
Error remove_file(const std::string& path) { return error_of(sceIoRemove(path.c_str())); }
Error make_folder(const std::string& path) { return error_of(sceIoMkdir(path.c_str(), 0777)); }
Error remove_folder(const std::string& path) { return error_of(sceIoRmdir(path.c_str())); }

bool there(const std::string& drive) {
    const SceUID root = sceIoDopen((drive + "/").c_str());
    if (root < 0) return false;
    sceIoDclose(root);
    return true;
}

bool free_bytes(const std::string& drive, uint64_t& bytes) {
    struct {
        uint32_t maxClusters, freeClusters, maxSectors, sectorSize, sectorsPerCluster;
    } size = {};
    void* into = &size;  // the command wants a pointer to this pointer
    if (sceIoDevctl(drive.c_str(), 0x02425818, &into, sizeof into, nullptr, 0) < 0 || size.sectorSize == 0) return false;
    bytes = uint64_t{size.freeClusters} * size.sectorsPerCluster * size.sectorSize;
    return true;
}

Error list(const std::string& folder, std::vector<std::string>& names, std::vector<Info>* infos) {
    const SceUID handle = sceIoDopen(folder.c_str());
    if (handle < 0) return error_of(handle);
    int result = 0;
    try {
        for (;;) {
            SceIoDirent entry = {};  // the driver looks at d_private
            if ((result = sceIoDread(handle, &entry)) <= 0) break;
            const std::string name = entry.d_name;
            if (name == "." || name == "..") continue;
            names.push_back(name);
            if (infos) infos->push_back({FIO_S_ISDIR(entry.d_stat.st_mode), static_cast<uint64_t>(entry.d_stat.st_size)});
        }
    } catch (...) {
        sceIoDclose(handle);
        throw;
    }
    sceIoDclose(handle);
    return error_of(result);
}

}  // namespace disk

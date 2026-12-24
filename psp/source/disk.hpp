// The few calls that files_psp.cpp needs from the console: disk_psp.cpp has them for the PSP, tests/test_disk.hpp for a folder on
// a PC. Paths begin with a drive, such as "ms0:", and nothing throws but list, when the memory is short. For any thread.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace disk {

// Missing: "no such file", which some call may also say while there is no stick.
enum class Error { None, Missing, Exists, Other };
// Read: from the start. Append: at the end, creates the file. Replace: empties or creates it. Change: at the end, must exist.
enum class Mode { Read, Append, Replace, Change };
struct Info {
    bool folder = false;
    uint64_t bytes = 0;
};

// Of a file that is open for writing, the size can be the one from before.
Error info(const std::string& path, Info& info);
// `handle` is 0 or higher after None. It no longer works after the PSP slept or the stick was taken out.
Error open(const std::string& path, Mode mode, int& handle);
// The size of a written file only reaches the stick here. False when that isn't sure.
bool close(int handle);
// All of it, or false. Fast from memory that is aligned to 64 bytes, and in blocks of 64 KB.
bool write(int handle, const char* data, size_t size);
bool read(int handle, uint64_t offset, char* data, size_t size, size_t& got);
// Everything that was closed, renamed or deleted on this drive.
bool sync(const std::string& drive);
// Only shortens. Look at the size after it.
bool cut(const std::string& path, uint64_t bytes);
// Only within one folder: the PSP ignores another one. It may replace what is there.
Error rename(const std::string& from, const std::string& to);
Error remove_file(const std::string& path);
Error make_folder(const std::string& path);
Error remove_folder(const std::string& path);
// Quick, without reading files.
bool there(const std::string& drive);
bool free_bytes(const std::string& drive, uint64_t& bytes);
Error list(const std::string& folder, std::vector<std::string>& names);

}  // namespace disk

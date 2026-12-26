// The few calls that files_ps3.cpp needs from the console: disk_ps3.cpp has them for lv2, tests/test_disk.hpp for a folder on a PC.
// Paths are absolute, sizes and offsets have 64 bits, and nothing throws. For any thread.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace disk {

enum class Error { None, Missing, Exists, Other };
// Read: from the start. Append: at the end, creates the file. Replace: empties or creates it. Change: must exist.
enum class Mode { Read, Append, Replace, Change };
struct Info {
    bool folder = false;
    uint64_t bytes = 0;
};

Error info(const std::string& path, Info& info);
// `handle` is 0 or higher after None.
Error open(const std::string& path, Mode mode, int& handle);
void close(int handle);
// All of it, or false.
bool write(int handle, const char* data, size_t size);
bool read(int handle, uint64_t offset, char* data, size_t size, size_t& got);
bool sync(int handle);
bool cut(int handle, uint64_t bytes);
// Exists when something is at `to`: lv2 never replaces.
Error rename(const std::string& from, const std::string& to);
Error remove_file(const std::string& path);
Error make_folder(const std::string& path);
Error remove_folder(const std::string& path);  // only an empty one
bool free_bytes(const std::string& folder, uint64_t& bytes);
enum class Is { File, Folder, Other };
// kinds: when it isn't null, what each of them is itself, without following a link.
Error list(const std::string& folder, std::vector<std::string>& names, std::vector<Is>* kinds = nullptr);
uint64_t milliseconds();

}  // namespace disk

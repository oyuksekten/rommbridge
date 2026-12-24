#pragma once
#include "rb/files.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

struct ZipEntry {
    std::string name;       // for the player and for its ending, never a path; always UTF-8, without a zero byte
    uint64_t size, packed;  // in bytes, as the zip states them
    uint64_t at;            // where the entry's own header starts in the zip
    uint32_t crc;
    uint16_t method;  // 0 stored, 8 deflate; unpack refuses all others
};

// Damaged: the content is wrong or ends too early, also when the file became shorter meanwhile.
// Unsupported: encrypted, another method, several parts, or too large a list.
// Unreadable: Files gave no size or a read failed, which includes a missing file and a folder. unpack also returns it if zlib
// can't start or needs more than the memory set aside for it, which the zlib in use never does.
// Stopped: keepGoing said no. NotSaved: sink said no.
enum class Zip { Ok, Damaged, Unsupported, Unreadable, Stopped, NotSaved };

// Both functions throw only std::bad_alloc and what the functions given to them throw.

// The files in the zip, in its order and without the folders. Empty unless Ok. An encrypted file and one with another method
// are listed too, because the caller may not need them; unpack refuses them.
Zip list_zip(Files& files, const std::string& path, std::vector<ZipEntry>& entries);

// sink gets the bytes in order, never more than entry.size, and no call for an empty file. keepGoing gets the bytes so far,
// before each block of at most 64 KB. Ok only when size and CRC-32 are right: until then the bytes can be wrong.
// Unpacking ends where the deflate stream says so. Packed bytes after that are not looked at and don't change the result. A stored
// file has no such end: there packed and size must be the same, otherwise it is Damaged.
Zip unpack(Files& files, const std::string& path, const ZipEntry& entry, const std::function<bool(std::string_view)>& sink,
           const std::function<bool(uint64_t)>& keepGoing);

}  // namespace rb

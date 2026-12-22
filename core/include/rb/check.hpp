#pragma once
#include "rb/files.hpp"
#include "rb/places.hpp"
#include "rb/sha1.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>

namespace rb {

// Verified:   a checksum from RomM or inside the package matches.
// SizeOnly:   the drive holds what arrived and the size is right, but there is no checksum to compare with.
// Unreadable: nothing is known about the file, which may be fine.
enum class Verdict { Verified, SizeOnly, Damaged, Unreadable, Stopped };

// Reads the file once. A package must pass its own checks and also match RomM's hash when there is one.
// received: of all bytes as they arrived. stop can be null and progress empty; progress gets the number of
// bytes read so far.
Verdict check_file(Files&, const std::string& path, const RomFile&, Check, const Sha1& received,
                   const std::atomic<bool>* stop, std::function<void(uint64_t)> progress);

}  // namespace rb

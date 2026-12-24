// Keeps the log of the run before, so that opening the app again after a hang doesn't erase what it said.
#pragma once
#include "disk.hpp"

// Call it once, before the new log is written. When it fails, the new log replaces the last one.
inline void keep_old_log(const std::string& log, const std::string& old) {
    disk::Info info;
    if (disk::info(log, info) != disk::Error::None) return;
    disk::remove_file(old);  // lv2 can't replace it by renaming
    disk::rename(log, old);
}

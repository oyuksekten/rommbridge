// Keeps the log of the run before, so that opening the app again after a hang doesn't erase what it said.
#pragma once
#include "disk.hpp"

// Call it once, before the new log is written. A power loss or an error between any two of its calls loses only the oldest log.
// An empty log, of a start that ended before its first line, replaces nothing.
// older: one more, for the start's trace (log.hpp).
inline void keep_old_log(const std::string& log, const std::string& old, const std::string& older) {
    // False when `from` still has something. First the place is emptied: lv2 can't replace by renaming.
    const auto move = [](const std::string& from, const std::string& to) {
        disk::Info info;
        const disk::Error error = disk::info(from, info);
        if (error == disk::Error::Missing || (error == disk::Error::None && info.bytes == 0)) return true;
        if (error != disk::Error::None) return false;
        disk::remove_file(to);
        return disk::rename(from, to) == disk::Error::None;
    };
    disk::Info info;
    if (disk::info(log, info) != disk::Error::None || info.bytes == 0) return;
    if (move(old, older)) move(log, old);
}

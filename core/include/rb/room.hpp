// The games that are on a PSP's memory stick or a PSP Go's own storage. Only for the PSP.
#pragma once
#include "rb/files.hpp"
#include "rb/identity.hpp"
#include "rb/places.hpp"

#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

enum class OnStick { Disc, Eboot };
struct Installed {
    OnStick kind;
    std::string path;  // of an Eboot: its folder, which holds nothing else
    uint64_t bytes;
    GameKey key;
    std::string title;  // of an Eboot: its own, which can be empty. Of a Disc: its file name without the ending
};

// Finds the games in ISO and PSP/GAME, and in the folders directly in those. What may be a program, or holds files that no
// game has, is left out: what is listed can be deleted later. For one thread.
class Stick {
public:
    explicit Stick(Files& files) : files_(files) {}
    // Looks at the drive of these folders once. False when stopped or when something couldn't be read: then games() has only
    // what was found.
    bool scan(const Folders&, const std::atomic<bool>& stop);
    // Largest first. Empty before the first scan.
    const std::vector<Installed>& games() const { return games_; }
    bool has(const GameKey&) const;

private:
    Files& files_;
    std::vector<Installed> games_;
};

// For each kind of game the folder on this drive that has the most of them, else the usual one. drive: "ms0:" or "ef0:".
// Once stop is set, only what was found until then counts.
Folders find_folders(Files&, std::string_view drive, const std::atomic<bool>* stop = nullptr);

}  // namespace rb

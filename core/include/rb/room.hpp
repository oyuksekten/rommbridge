// The games that are on a PSP's memory stick or a PSP Go's own storage, and which of them make room for downloads. Only for
// the PSP.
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

struct Item;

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
    // Null when it isn't there.
    const Installed* find(const GameKey&) const;
    // The same for a PSP or PS1 game of the server. The ids in its files say more than its name.
    const Installed* find(const Rom&) const;
    bool has(const GameKey& key) const { return find(key) != nullptr; }

private:
    Files& files_;
    std::vector<Installed> games_;
};

// For each kind of game the folder on this drive that has the most of them, else the usual one. drive: "ms0:" or "ef0:".
// Once stop is set, only what was found until then counts.
Folders find_folders(Files&, std::string_view drive, const std::atomic<bool>* stop = nullptr);

// Whether a game can be downloaded again. OtherFormat: it is there only as a file the PSP can't use. Unknown: not all of the
// server's games were looked at.
enum class OnServer { Unknown, Yes, OtherFormat, No };

// What the server has now of the consoles whose games are listed. For one thread.
class ServerGames {
public:
    void add(const std::vector<Rom>&);  // of any console, also in several parts
    void complete() { complete_ = true; }  // all of them were added
    void unreadable() { unread_ = true; }  // but for one: a game that isn't found can be that one, so it stays Unknown
    OnServer look(const Installed&) const;

private:
    struct Game {
        GameKey key;
        bool usable, psp;
    };
    std::vector<Game> games_;
    bool complete_ = false, unread_ = false;
};

struct RoomRow {
    Installed game;
    OnServer server;
    bool ticked;
};
struct Deletion;
// The page where the player ticks the games that may go.
struct RoomPlan {
    uint64_t needed, free;  // bytes. needed: for the downloads, with what always stays free
    std::vector<RoomRow> rows;
    std::vector<size_t> order = {};  // the ticked rows, in the order of their ticks. Only tick changes it
    void tick(size_t row, bool on);
    uint64_t chosen() const;  // the bytes of those that are ticked
    bool enough() const;
    std::vector<Deletion> deletions() const;  // the ticked games in their order, for Queue::add
};
// games: from Stick::games, and in their order. downloads: those in the queue and those to be added. A game of one that isn't
// finished isn't listed. The space for those that need attention isn't in needed, as in plan_batch.
// ticked: from Queue::deletions. Those games are ticked again, in their order, so that the player sees all that may go.
RoomPlan plan_room(const std::vector<Installed>& games, const ServerGames&, const std::vector<Item>& downloads,
                   const std::vector<Deletion>& ticked, uint64_t free);

// A game that the player ticked, for Queue::add. It is deleted only when a download needs the space, and only when the same
// game is still there: with the same path, size and id, and the same title of an Eboot.
struct Deletion {
    OnStick kind;
    std::string path;
    uint64_t bytes;
    bool started = false;  // only the queue sets it: some of the game's files can be gone
    GameKey key = {};
    std::string title = {};
    bool revoked = false;  // only the queue sets it: started, but the player doesn't have it ticked any more
    bool operator==(const Deletion&) const = default;
};
Deletion deletion_of(const Installed&);

}  // namespace rb

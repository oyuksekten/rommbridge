// The games that are on the console, and which of them can make room for downloads. What may be listed differs: stick.cpp has
// the PSP's rules, room_ps3.cpp the PS3's.
#pragma once
#include "rb/files.hpp"
#include "rb/identity.hpp"
#include "rb/places.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace rb {

struct Item;

// Retro: a game of a console that needs an emulator. On a PS3 there is no Eboot, on a PSP no Package. There only GameToDelete can
// have a Retro: nothing finds those to make room.
enum class OnStick { Disc, Eboot, Package, Retro };
struct Installed {
    OnStick kind;
    std::string path;  // of an Eboot: its folder, which holds nothing else
    uint64_t bytes;
    GameKey key;        // of a Package: with its whole content ID as id
    std::string title;  // of an Eboot: its own, which can be empty. Of an installed Package: its game's. Else its file name
                        // without the ending
    // Only on a PS3. consoles: RomM's names of those that can have this file there, the likeliest first.
    std::vector<std::string> consoles = {};
    bool installed = false;  // of a Package: it is a whole game, and that game is installed
};

#ifndef RB_PSP
// Finds the files that may make room, largest first: packages, disc images, and games in the emulators' folders. All that isn't
// certainly one of those is left out. A package that isn't installed is among them, but only plan_room says whether it may go.
// False when stopped or when something couldn't be read: then the list has only what was found. For one thread.
bool scan_removable(Files&, const Folders&, const std::atomic<bool>& stop, std::vector<Installed>&);
#endif

// Only for the PSP. Finds the games in ISO and PSP/GAME, and in the folders directly in those. What may be a program, or holds
// files that no game has, is left out: what is listed can be deleted later. For one thread.
class Stick {
public:
    explicit Stick(Files& files) : files_(files) {}
    // Looks at the drive of these folders once. False when stopped or when something couldn't be read: then games() has only
    // what was found.
    bool scan(const Folders&, const std::atomic<bool>& stop);
    // Largest first. Empty before the first scan.
    const std::vector<Installed>& games() const { return games_; }
    // What the same scan has seen and left out, because it may be a program or its folder holds something else too. It may be shown and
    // started, but nothing here can be deleted. By the names alone, so some may be no games at all. Not this app itself.
    struct Other {
        OnStick kind;      // Disc or Eboot
        std::string path;  // as in Installed
    };
    const std::vector<Other>& others() const { return others_; }
    // Then games() has only the one at this path, if it is still there. Nothing else is looked at.
    void look_at(const std::string& path);
    // This one was deleted since.
    void forget(std::string_view path);
    // Null when it isn't there.
    const Installed* find(const GameKey&) const;
    // The same for a PSP or PS1 game of the server. The ids in its files say more than its name.
    const Installed* find(const Rom&) const;
    bool has(const GameKey& key) const { return find(key) != nullptr; }

private:
    Files& files_;
    std::vector<Installed> games_;
    std::vector<Other> others_;
};

// For each kind of game the folder on this drive that has the most of them, else the usual one. drive: "ms0:" or "ef0:".
// Once stop is set, only what was found until then counts.
Folders find_folders(Files&, std::string_view drive, const std::atomic<bool>* stop = nullptr);

// Whether a game can be downloaded again. OtherFormat: it is there only as a file the PSP can't use. Unknown: not all of the
// server's games were looked at.
// On a PS3, Yes: the server has a file of that console with the same name and exactly the same size.
enum class OnServer { Unknown, Yes, OtherFormat, No };

// What the server has now of the consoles whose games are listed. For one thread.
class ServerGames {
public:
    void add(const std::vector<Rom>&);  // of any console, also in several parts
    void complete() { complete_ = true; }  // all of them were added
    void unreadable() { unread_ = true; }  // but for one: a game that isn't found can be that one, so it stays Unknown
    OnServer look(const Installed&) const;
#ifdef RB_PSP
    // Whether this app has downloaded that file for the game with this id. Asked for a copy that has only the disc's id in common with
    // the server's game, because a changed game keeps its id: without this it isn't the server's.
    void ask_placed(std::function<bool(int rom, const Installed&)> placed) { placed_ = std::move(placed); }
#endif

private:
#ifdef RB_PSP
    struct Game {
        int rom;
        GameKey key;
        std::vector<std::string> names;  // other ones that its file can have, as in GameKey::stem
        bool usable, psp;
    };
    std::function<bool(int rom, const Installed&)> placed_;
#else
    struct Game {
        std::string name, console;
        uint64_t bytes;
    };
#endif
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
// games: from Stick::games or scan_removable, and in their order. downloads: those in the queue and those to be added. A game of
// one that isn't finished isn't listed, and of a PS3's packages that aren't installed only those that the server has. The space
// for those that need attention isn't in needed, as in plan_batch.
// ticked: from Queue::deletions. Those games are ticked again, in their order, so that the player sees all that may go.
RoomPlan plan_room(const std::vector<Installed>& games, const ServerGames&, const std::vector<Item>& downloads,
                   const std::vector<Deletion>& ticked, uint64_t free);

// A game that the player ticked, for Queue::add. It is deleted only when a download needs the space, and only when the same
// game is still there: with the same path, size and id, and the same title of an Eboot. A Package also has to be installed still,
// unless the server had it when it was ticked: that counts only until the app ends.
struct Deletion {
    OnStick kind;
    std::string path;
    uint64_t bytes;
    bool started = false;  // only the queue sets it: some of the game's files can be gone
    GameKey key = {};
    std::string title = {};
    bool revoked = false;  // only the queue sets it: started, but the player doesn't have it ticked any more
    bool served = false;   // of a Package that isn't installed: the server had it. RoomPlan::deletions sets it. Not in queue.tsv
    bool operator==(const Deletion&) const = default;
};
Deletion deletion_of(const Installed&);

// With canDeleteGames: a game that the player deletes, for Queue::delete_games.
struct GameToDelete {
    int rom = 0;
    std::string origin = {};  // the server that the id is from
    // All that is here of the game, such as each of its discs. All of it goes, or nothing.
    std::vector<Deletion> parts = {};
};
// Why a game stays.
enum class Stays {
    No,           // it goes
    NotHere,
    Unread,       // it couldn't be looked at, such as when the stick is out
    Download,     // of an unfinished download, or perhaps
    Ticked,       // the queue may delete it to make room
    OtherSize,    // it isn't known to be RomM's or a download of this app
    OtherName,    // the same, but only its name says so: a changed copy often keeps the disc id and the size
    SameFile,     // it goes with another game, because its file is that one's too
    OtherFiles,   // its folder holds something else too
    OtherFolder,  // nothing is deleted in the folder that it is in
    Changed,      // since the player was asked
    Failed,       // it couldn't be deleted, or not all of it
};
struct DeletedGame {
    int rom = 0;
    std::string origin = {};
    Stays stays = Stays::No;
    std::vector<std::string> gone = {};  // the parts that aren't games any more, by their paths
};

}  // namespace rb

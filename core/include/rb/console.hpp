// What differs between the consoles. RB_PSP means the PSP; without it this is the PS3.
#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#if defined(__psp__) && !defined(RB_PSP)
#error "a build for the PSP needs -DRB_PSP: without it the app would use the PS3's paths"
#endif

#ifdef RB_PSP

#define RB_DEVICE "PSP"            // the console's name, to be joined with texts
#define RB_STORAGE "memory stick"  // where its games are, to be joined with texts

namespace rb {

inline std::string& data_folder_value() {
    static std::string folder = "ms0:/PSP/GAME/ROMMBRIDGE/data";
    return folder;
}
// The app's own files: account, settings and queue.
inline const std::string& data_folder() { return data_folder_value(); }
// A PSP Go can run the app from ef0:. Call it once, before App is made.
inline void set_data_folder(std::string folder) { data_folder_value() = std::move(folder); }
// The drive of the games, the one the app is on: "ms0:" or "ef0:".
inline std::string games_drive() { return data_folder().substr(0, data_folder().find(':') + 1); }

inline constexpr char pairPlatform[] = "psp";  // what RomM is told at pairing
inline constexpr uint64_t spareBytes = 64ull << 20;  // kept free on the drive
inline constexpr uint64_t largestFile = 0xFFFFFFFF;  // FAT32
inline constexpr bool ignoresCase = true;  // FAT32 takes "Game" and "game" for one name
inline constexpr std::string_view gameDrives[] = {"ms0:", "ef0:"};  // the stick and a PSP Go's own storage
// What the PSP's menu calls the drive of this path. `text` is a text about a memory stick.
inline std::string about_drive(std::string text, std::string_view path) {
    if (!path.starts_with("ef0:")) return text;
    if (const size_t at = text.find("on the " RB_STORAGE); at != text.npos) text.replace(at, 2, "in");
    if (const size_t at = text.find(RB_STORAGE); at != text.npos) text.replace(at, sizeof RB_STORAGE - 1, "System Storage");
    return text;
}
// Whether a folder of the queue starts at a drive of games.
inline bool on_a_drive(std::string_view folder) {
    for (const std::string_view drive : gameDrives)
        if (folder.starts_with(drive) && folder.substr(drive.size()).starts_with('/')) return true;
    return false;
}

// The most games in one View, and the most rows of a list.
inline constexpr int gamesShown = 7, rowsShown = 7;
// The consoles of the first page: tiles in this many columns, and the most of them in one View.
inline constexpr int tileColumns = 4, tilesShown = 8;

inline constexpr bool sideMenu = false, smallFirst = true, canMakeRoom = true, asksWhoFailed = true;
inline constexpr bool findsGamesHere = true;
inline constexpr bool listsWhatDoesntFit = false;  // before the player is asked to make room
inline constexpr bool othersChangeFiles = false;
inline constexpr bool canLoseDrive = true;  // the games' drive can be taken out while the app runs
inline constexpr bool canShorten = false;   // whether Files::truncate works. Else there is append_at
inline constexpr int noDataSeconds = 20;  // without a byte from the server, a request has failed
inline constexpr bool remindsPowerOff = false;  // the player has to turn off the automatic power-off
inline constexpr bool hasLicences = false, hasPs3gba = false;
inline constexpr bool hasEboots = true;  // games are placed by the id in their EBOOT.PBP
inline constexpr bool canKeepZips = false;  // whether a setting can keep the zips of unpacked games
inline constexpr bool canStartGames = true;  // the app can end and start a game in its place
inline constexpr bool canDeleteGames = true;  // the player can delete a game that is here, not only to make room
// How many times its zip's size a game is taken to need before the zip is there. 0: only the zip itself counts.
inline constexpr uint64_t unpackedZips = 2;

}  // namespace rb

#else

#define RB_DEVICE "PS3"
#define RB_STORAGE "PS3's drive"

// ps3/Makefile gives the id, because the test copy has its own.
#ifndef RB_APP_ID
#define RB_APP_ID "RMBR00001"
#endif

namespace rb {

inline constexpr std::string_view data_folder() { return "/dev_hdd0/game/" RB_APP_ID "/USRDIR/data"; }
inline std::string games_drive() { return "/dev_hdd0"; }
inline std::string about_drive(std::string text, std::string_view) { return text; }  // it has only one

inline constexpr char pairPlatform[] = "ps3";
inline constexpr uint64_t spareBytes = 1ull << 30;  // kept free on the drive
inline constexpr uint64_t largestFile = UINT64_MAX;
inline constexpr bool ignoresCase = false;
// Whether a folder of the queue starts at a drive of games.
inline bool on_a_drive(std::string_view folder) { return folder.starts_with('/'); }

// The most games in one View: two full rows and the top of the third.
inline constexpr int gamesShown = 15, rowsShown = 12;  // and the most rows of a list
// The consoles of the first page: tiles in this many columns, and the most of them in one View.
inline constexpr int tileColumns = 4, tilesShown = 12;

inline constexpr bool sideMenu = true, smallFirst = false, canMakeRoom = true, asksWhoFailed = false;
inline constexpr bool listsWhatDoesntFit = true;  // before the player is asked to make room
inline constexpr bool findsGamesHere = false;  // whether the app looks for a game also where a download wouldn't put it
inline constexpr bool othersChangeFiles = true;  // other programs can change the drive while the app runs, such as webMAN's FTP
inline constexpr bool canLoseDrive = false, canShorten = true;
inline constexpr int noDataSeconds = 30;  // without a byte from the server, a request has failed
inline constexpr bool remindsPowerOff = true;
inline constexpr bool hasLicences = true, hasPs3gba = true, hasEboots = false;
inline constexpr bool canKeepZips = true;
inline constexpr bool canStartGames = false;
inline constexpr bool canDeleteGames = false;
inline constexpr uint64_t unpackedZips = 0;

}  // namespace rb

#endif

namespace rb {

// With smallFirst, a game whose download is smaller goes before the larger ones that haven't started.
inline constexpr uint64_t smallBytes = 32ull << 20;

}  // namespace rb

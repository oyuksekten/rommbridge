#pragma once
#include "rb/account.hpp"
#include "rb/console.hpp"
#include "rb/files.hpp"
#include "rb/http.hpp"
#include "rb/places.hpp"
#include "rb/room.hpp"

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace rb {

enum class State { Waiting, Downloading, Checking, Unpacking, Ready, Paused, NeedsAttention };
// Texts in Item::reason that the app does something with, such as adding advice.
inline constexpr char badCertificate[] = "Check the " RB_DEVICE "'s date and time, then the server's certificate";
inline constexpr char notEnoughSpace[] = "Not enough space";
// On a PSP Go only the stick can be taken out.
inline constexpr char driveAway[] = "The " RB_STORAGE " isn't there";
struct Item {
    std::string id;  // see item_id
    Rom rom;
    Placement place;
    bool replace = false;  // whether the player chose to replace a game that is already there
    State state = State::Waiting;
    std::string reason;  // to show the player; can also explain why an item is still waiting
    uint64_t done = 0, total = 0;  // bytes, of all files together; once Ready, of a zip's game instead of the zip
    bool sizeOnly = false;  // no checksum was available for at least one file, licences not counted
    std::string origin;  // the server it came from
    // The rest is not saved. fileDone: of `done`, the bytes of each file in place.files.
    std::vector<uint64_t> fileDone = {};
    int file = -1;         // the one in place.files that is downloaded or checked now; -1 when none is
    uint64_t checked = 0;  // bytes of it that were read back; while Unpacking, how much of unpackWork is done
    uint64_t unpackWork = 0;
    // What a .part file has after the bytes that count as done. They are written over, so for them no more space is needed. Only
    // without canShorten.
    uint64_t oldBytes = 0;
    int silent = 0;        // seconds that the server has sent nothing, without the time that the PS3's drive took
};
// The game's id in RomM as text. A download of only a game's licence has "-licence" after it, so it stands in the queue
// beside the finished download of the packages instead of taking its place.
inline constexpr std::string_view licenceOnly = "-licence";
inline std::string item_id(int rom, bool onlyLicence) {
    return std::to_string(rom) + (onlyLicence ? std::string(licenceOnly) : "");
}
inline bool is_licence_only(const Item& item) { return item.id.ends_with(licenceOnly); }
// Of its game, the same for both downloads.
inline std::string game_id(const Item& item) {
    return item.id.substr(0, item.id.size() - (is_licence_only(item) ? licenceOnly.size() : 0));
}
// A file of a finished download.
struct Finished {
    std::string name;               // the one that it has on the drive
    std::string id, cover, origin;  // as in its Item
    auto operator<=>(const Finished&) const = default;
};
// The same with its size, for what belongs to a game.
struct PlacedFile {
    int rom = 0;
    std::string origin = {}, path = {};
    uint64_t bytes = 0;
    bool operator==(const PlacedFile&) const = default;
};
// Running also covers the wait after a game that the server didn't send although it answers. WaitingForNetwork also covers
// a server that is busy or whose certificate is refused.
enum class Line { Running, WaitingForNetwork, SignedOut, Idle };

// Says which of two programs, the app and the menu helper, may change the queue and its files. The file queue.lease holds
// the owner's name and a time. `seconds` is a clock both read, such as the system time; it may be set back or forward.
// Use a Lease only on the thread that calls Queue::run. When the memory is short, renew, asked and give don't throw.
class Lease {
public:
    // The owner's name is fixed for each program and has no tabs or line breaks.
    Lease(Files&, std::string owner, std::function<uint64_t()> seconds);

    // True when it was free, already this owner's, or not renewed for 10 seconds. An owner seen for the first time also
    // has to stay silent while take is called about once a second for 6 seconds, because the clock could be wrong.
    bool take();
    // Call it before every change on the drive, and at least each second. Renews the lease when the last time is 3 seconds
    // ago, and each second after a failure. False when this owner no longer has the lease, or can't be sure.
    bool keep() { return keep(now()); }
    // time: what now() has just said, with no call to a file or the network since.
    bool keep(uint64_t time);
    // The same at once.
    bool renew();
    // Asks the other owner to give the lease away. Then call take, or Queue::run, each second until it works.
    void ask();
    // Whether the other owner has asked for it.
    bool asked() const;
    void give();
    // Whether the last take or give failed because of the drive or the memory, and not because of the other owner.
    bool failed() const { return failed_; }
    uint64_t now() const { return seconds_(); }

private:
    // How long a file has been seen with the same content.
    struct Watch {
        std::optional<std::string> text;
        uint64_t last = 0, unchanged = 0;
        bool stale(const std::string& content, std::optional<uint64_t> written, uint64_t now);
    };
    std::string line(bool held);

    Files& files_;
    std::string owner_;
    std::function<uint64_t()> seconds_;
    const std::string leasePath_, askPath_;
    bool held_ = false, asking_ = false, failed_ = false;
    uint64_t renewed_ = 0, tried_ = 0, count_ = 0;  // renewed_: when the last write that worked began
    Watch lease_, ask_;
};

// For zips that are unpacked. Both are called on run's thread, and may be empty.
struct Unpacking {
    // Asked when a game has been unpacked: whether its zip is to stay, under its own name in its own folder. Without it, no.
    std::function<bool()> keepZips = {};
    // Gets a short text for the log, without anything of the player's. On a PSP also where each request for a file starts.
    std::function<void(const char* what, long long value)> log = {};
    // The app's own. When the drive had no room for its file at the start, the app makes that later, and it is still the same drive.
    std::string installId = {};
};

// Downloads its items one after another, checks them and gives them their names. It is kept in queue.tsv, so it continues
// after a restart or a power loss.
//
// A zip whose Place says so is unpacked once it is complete, and then deleted or kept. After an interruption the unpacking
// starts again from the zip.
//
// A licence that is already on the PS3 is left alone, even with replace: the item drops its own one and goes on without it.
//
// run may be called on one thread while others call the other methods. Those return quickly and use no files: run does the
// work for them, and saves it. A change made while run isn't working or has no lease is kept and saved by the next run.
class Queue {
public:
    // account is called on every thread that calls add or run. Its token may be empty when signed out.
    // wait sleeps for the given seconds, always 1.
    // saveEvery: how many bytes a power loss may cost.
    Queue(Files&, Http&, Lease&, std::function<Account()> account, std::function<void(int seconds)> wait,
          uint64_t saveEvery = 64ull << 20, Unpacking = {});
    ~Queue();

    // False when the PS3 could not create the lock between the threads. Such a queue stays empty and Idle, and its calls do
    // nothing. Only a new Queue can be ready.
    bool ready() const;

    // Needs id, rom and place; replace and origin are optional: without an origin it is the account's, now or when there is
    // one. An item without an id is not taken. One whose files can't be saved safely is kept without them, as
    // NeedsAttention with a reason; resume can't repair it. An id that is already queued is ignored, unless that
    // item is Ready or NeedsAttention: then the new one takes over, at the end of the queue. A whole game also takes over
    // from each download of only a licence that is NeedsAttention and is its own or has the same file.
    // With smallFirst, one under smallBytes goes before the larger ones that haven't started and aren't there by to_top.
    //
    // Without a second list, the ticked games stay as they are.
    void add(std::vector<Item>);
    // With canMakeRoom, also what the player ticked on the page for making room, in this order. It replaces all that was
    // ticked before, also when it or the first list is empty; only a deletion that is started goes on. Show the player
    // deletions() on that page. Without canMakeRoom it is the same as add(items).
    //
    // One game is deleted when a download would otherwise not have enough space: only after the server has begun to send that
    // file, and only when all games that are left can make enough. It then has to be the same game still, on the drive of
    // the download and not of any unfinished one. They stay in the list for later downloads, until all are finished or removed.
    void add(std::vector<Item>, std::vector<Deletion>);
    // The games that are still ticked, in their order, as far as they aren't being deleted.
    std::vector<Deletion> deletions() const;

    // With canDeleteGames: deletes these games, one after the other, also while a download goes on. The player has confirmed it.
    // Each is looked at again right before: all of its parts have to be the same still, and neither of an unfinished download nor
    // ticked. A finished download of it leaves the list. One that fails doesn't stop the others.
    // They aren't in the record until their turn, so after a restart only one that was begun is deleted, or its rest. When the drive
    // is out or the queue can't be saved, those that are left stay.
    void delete_games(std::vector<GameToDelete>);
    // What became of them, each one once.
    std::vector<DeletedGame> take_deleted();
    // The files of the finished downloads in the list, but for those that another one has replaced since.
    std::vector<PlacedFile> placed() const;

    void pause(std::string_view id);
    // Until resume_all, nothing starts and unfinished items are shown as Paused. Items paused singly stay paused after it.
    void pause_all();
    void resume_all();
    // For Paused and NeedsAttention. A file that was damaged or changed on the server starts again from zero. When its size
    // changed on the server that fails again: add the game with fresh details from RomM instead, which replaces the item.
    void resume(std::string_view id);
    // Puts it before all that haven't started; the running one goes on. A restart keeps the place. When the server can't
    // send it, it goes behind the others all the same. Does nothing for the running one and those that are Ready.
    void to_top(std::string_view id);
    // Also deletes what was downloaded, but never a finished game.
    void remove(std::string_view id);
    // Takes those of these ids that are Ready off the list, in one change. The games stay, and finished_in still knows them
    // as long as this Queue lives.
    void clear_finished(std::set<std::string> ids);
    // The player's own server has another address now, and the account has it already: all that came from the old one belongs to
    // the new one, and unfinished downloads go on there. Both as origin_of gives them. Doing it again changes nothing.
    void move_server(const std::string& from, const std::string& to);
    // The PS3's network works again: a wait because the server could not be reached ends within a second, or within
    // five when the wait before it ended this way too, and the next waits are short again. It also counts during an attempt,
    // for the wait after it. Call it once each time the network comes back. It does nothing at other times.
    void network_back();

    // With asksWhoFailed: called on run's thread after each third network failure in a row, of whatever games, to join the
    // network again. Any answer from the server starts the count again. It may call the queue's methods but run, such as
    // network_back once it has joined. The queue can't end it, so it has to return soon when the app closes. While it runs,
    // the lease isn't renewed and no change by the player is saved.
    // Call this before the first run.
    void on_rejoin(std::function<void()>);

    // In the order in which they are downloaded, and those that are Ready among them in the order in which they finished.
    // Without rom.files and place.refused, which the queue doesn't keep.
    std::vector<Item> items() const;
    // Those that were put into this folder, at most one for each name in any case of its letters: the one that finished last.
    // Without those that a download in the queue is to replace. The player can have deleted some since.
    std::vector<Finished> finished_in(std::string_view folder) const;
    Line line() const;
    // The seconds until the next attempt while it waits for one, else 0.
    int next_try() const;
    // With canLoseDrive: run has found that the drive with the queue is out, so nothing the player changes is saved.
    bool drive_out() const;
    // Whether all that the player changed is in queue.tsv.
    bool saved() const;

    // Works while it holds the lease, and gives it back at the end. Returns when
    //   - nothing is left that it can do,
    //   - stop is set or the other owner asked for the lease,
    //   - the player has to sign in again: line() is SignedOut until account returns another token,
    //   - the lease or queue.tsv can't be had or was lost,
    //   - the memory is short: the lease is given back and 5 seconds have passed,
    //   - with canLoseDrive: the drive with the queue is out, or it is another one, without the install_id that was there when
    //     this Queue was made. Unfinished items then wait with a reason, nothing is written, and it goes on from the record once
    //     the drive is back. When there was no install_id, no drive counts as the same one after it was out.
    // Items on another drive that is out wait in the same way, while the others go on.
    // In every case call it again later, about once a second.
    //
    // Once all is done that can be done, the next calls use no files and leave the lease free, until the player changes
    // something, account returns another one, or a drive that items wait for is back: for that they look at the drive. So what
    // another program does to the queue meanwhile is seen only then.
    // What failed, such as saving or deleting a file, is tried again: a few times at once, then with every 30th call.
    void run(const std::atomic<bool>& stop);

private:
    class Work;
    std::unique_ptr<Work> work_;
};

}  // namespace rb

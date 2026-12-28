#include "rb/queue.hpp"

#include "cue.hpp"
#include "lock.hpp"
#include "making_room.hpp"
#include "md5.hpp"
#include "place_names.hpp"
#include "queue_file.hpp"
#include "rb/batch.hpp"
#include "rb/check.hpp"
#include "rb/sha1.hpp"
#include "rb/url.hpp"
#include "text.hpp"
#include "zip.hpp"

#include <algorithm>
#include <exception>
#include <iterator>
#include <utility>

namespace rb {
namespace {

constexpr uint64_t maxQueueBytes = 16 << 20;
constexpr size_t maxCueBytes = 64 << 10;
constexpr uint32_t mostUncounted = 1 << 20;  // bytes of a download that are not in its item yet, see uncounted_
constexpr int busyTries = 5;
constexpr uint64_t mostUnpacked = 4ull << 30;  // bytes of one item
constexpr int mostTurns = 3;  // of a game that the server can't send
constexpr int rejoinFailures = 3;  // of the network in a row, before it is joined again
constexpr int memorySeconds = 5;  // before the next run, when the memory was short
// What failed is tried again by the next runs, and after that many of them only by every pauseRuns-th.
constexpr int quickRuns = 5, pauseRuns = 30;
constexpr uint64_t retrySeconds = 5;  // after the drive failed: after sleep it can need a moment

constexpr char gone[] = "No longer on the server";
constexpr char changed[] = "It changed on the server";
constexpr char damaged[] = "The download was damaged";
constexpr char alreadyThere[] = "Already on this " RB_DEVICE;
constexpr char refused[] = "The server couldn't send this game";
constexpr char otherServer[] = "This game is on another RomM server";
constexpr char sameFile[] = "Another game in the queue has the same file name";
constexpr char folderInTheWay[] = "A folder with this game's file name is in the way";
constexpr char notUsable[] = "This game's files can't be saved on this " RB_DEVICE;
constexpr char blocked[] = "Waiting until an earlier game's files can be deleted";
constexpr char oldInTheWay[] = "An older file with .old after its name is in the way";
constexpr char nothingToDownload[] = "This game has no file to download";
constexpr char badCue[] = "This disc's .cue file doesn't match its other files";
constexpr char badZip[] = "This zip is damaged on the server";
constexpr char splitZip[] = "This zip has several parts or too many files. Unpack it on a PC.";
constexpr char lockedZip[] = "This zip has a password. Unpack it on a PC.";
constexpr char otherZip[] = "This zip is packed in a way that this app can't read. Unpack it on a PC.";
constexpr char largeZip[] = "This zip holds more than 4 GB. Unpack it on a PC.";
constexpr char sameInZips[] = "Two files in this game's zips have the same name. Unpack them on a PC.";
constexpr char foreignTrack[] = "Another game on this " RB_DEVICE " has a file with the name of one of this disc's tracks";
constexpr char cannotRead[] = "The " RB_STORAGE " couldn't be read";
constexpr char cannotWrite[] = "The " RB_STORAGE " couldn't save this game";

// So that the player knows which file to leave out.
std::string about(const Place& place, const char* reason) {
    return (is_licence(place) ? "Licence: " : "") + std::string(reason);
}

std::string final_path(const Place& place) { return place.folder + "/" + place.name; }
std::string part_path(const Place& place) { return final_path(place) + ".part"; }
std::string old_path(const Place& place) { return final_path(place) + ".old"; }
bool is_cue(const Place& place) { return lower(place.name).ends_with(".cue"); }

template <typename Is>
bool any_place(const Entry& entry, Is is) {
    const auto place = [&](const auto& file) { return is(file.second); };
    return std::ranges::any_of(entry.item.place.files, place) || std::ranges::any_of(entry.games, place);
}
// Needs no memory.
bool share_a_file(const Entry& a, const Entry& b) {
    return any_place(a, [&](const Place& mine) {
        return any_place(b, [&](const Place& other) { return same_file(mine, other); });
    });
}

// The files that get their names in the end.
struct Targets {
    std::vector<std::pair<RomFile, Place>>& files;
    std::vector<Part>& parts;
};
Targets targets(Entry& entry) {
    if (has_zip(entry.item)) return {entry.games, entry.gameParts};
    return {entry.item.place.files, entry.parts};
}
bool same_path(const Place& a, const Place& b) { return same_name(a.folder, b.folder) && same_name(a.name, b.name); }
bool among(const std::vector<std::pair<RomFile, Place>>& files, const Place& place) {
    return std::ranges::any_of(files, [&](const auto& file) { return same_path(file.second, place); });
}

// Whether this place's file can get the name, in any case of its letters. Of what is in a zip the ending isn't known before.
bool can_have(const Place& place, std::string_view folder, std::string_view name) {
    if (!is_unpacked(place)) return same_name(place.folder, folder) && same_text(place.name, name);
    const auto stem = [](std::string_view text) { return text.substr(0, text.rfind('.')); };
    return same_name(place.gameFolder, folder) && same_text(stem(place.name), stem(name));
}

struct Change {
    enum Kind { Add, Pause, Resume, Remove, Top, PauseAll, ResumeAll, Clear, Tick, Move } kind;
    std::string id;  // for Move, the old address
    Item item;       // for Add, and for Move its origin: the new address
    std::set<std::string> ids = {};  // for Clear
    std::vector<Deletion> deletions = {};  // for Tick
};

bool has_room(uint64_t free, uint64_t needed) { return free >= spareBytes && free - spareBytes >= needed; }

// A file of a finished item that the player cleared from the list.
struct Cleared {
    std::string folder;
    Finished game;
};

}  // namespace

// Which thread uses what:
//   - Only run's thread uses files_, http_, lease_, the parts and `stage` of the entries, takes entries out of entries_ and
//     files out of an item, and changes `games`.
//   - lock_ guards entries_, the items, games and flags in them, Part::replaced, cleared_, changes_, changed_, allPaused_,
//     deletions_, toDelete_, deleted_, line_ and current_. It is never held during a file or network call. run's thread may
//     read without it what no other thread changes.
class Queue::Work {
public:
    Work(Files& files, Http& http, Lease& lease, std::function<Account()> account, std::function<void(int)> wait,
         uint64_t saveEvery, Unpacking unpacking)
        : files_(files), http_(http), lease_(lease), account_(std::move(account)), wait_(std::move(wait)),
          saveEvery_(saveEvery), unpacking_(std::move(unpacking)) {
        if (!ready()) return;
        drive_lost();  // to know the drive that the queue is read from
        std::string text;
        read_queue(entries_, allPaused_, deletions_, text);
    }

    // Without it, none of the methods below may be called.
    bool ready() const { return lock_.ready(); }

    // All or nothing, also when it throws.
    void change(Change change) {
        const std::lock_guard<Lock> guard(lock_);
        change_locked(std::move(change));
    }
    void change_locked(Change change) {
        changes_.push_back(std::move(change));
        try {
            apply(changes_.back());
        } catch (...) {
            changes_.pop_back();
            throw;
        }
        changed_ = playerActed_ = true;
    }

    // The same. An id counts only while its item is Ready, also when a later run has to do this change again.
    void clear_finished(std::set<std::string> ids) {
        const std::lock_guard<Lock> guard(lock_);
        std::vector<Cleared> cleared = cleared_;
        bool any = false;
        for (const auto& entry : entries_) {
            const Item& item = entry->item;
            if (entry->removed || item.state != State::Ready || !ids.contains(item.id)) continue;
            any = true;
            const auto [files, parts] = targets(*entry);
            for (size_t i = 0; i < files.size(); ++i)
                if (!parts[i].replaced)
                    cleared.push_back({files[i].second.folder, {files[i].second.name, item.id, item.rom.cover, item.origin}});
        }
        if (!any) return;
        changes_.push_back({Change::Clear, {}, {}, std::move(ids)});
        apply(changes_.back());  // of this kind it can't throw
        changed_ = true;
        cleared_.swap(cleared);
    }

    // ticked: what the player confirmed with it, if there was a page for that.
    void add(std::vector<Item> items, std::optional<std::vector<Deletion>> ticked) {
        if (!canMakeRoom) ticked.reset();
        std::vector<Change> together;
        // In one step, so that no download starts without what may go for it. The old list ends first: when the memory is
        // short after that, no game goes that the player no longer has ticked.
        if (ticked) together.push_back({Change::Tick, {}, {}});
        for (Item& item : items) {
            if (item.id.empty()) continue;
            const bool ownOrigin = !item.origin.empty();
            item.origin = origin_of(ownOrigin ? item.origin : account_().origin);
            item.rom.files = {};
            item.place.refused = {};
            std::ranges::stable_partition(item.place.files, [](const auto& file) { return !is_cue(file.second); });
            item.state = State::Waiting;
            item.reason.clear();
            item.sizeOnly = false;
            if (!usable(item) || (ownOrigin && item.origin.empty())) {
                item.place.files.clear();
                item.rom.id = std::max(item.rom.id, 0);
                item.state = State::NeedsAttention;
                item.reason = notUsable;
            }
            std::string id = item.id;
            Change added{Change::Add, std::move(id), std::move(item)};
            if (!ticked) change(std::move(added));
            else together.push_back(std::move(added));
        }
        if (!ticked) return;
        together.push_back({.kind = Change::Tick, .id = {}, .item = {}, .deletions = std::move(*ticked)});
        const std::lock_guard<Lock> guard(lock_);
        for (Change& change : together) change_locked(std::move(change));
    }

    std::vector<Deletion> deletions() const {
        const std::lock_guard<Lock> guard(lock_);
        std::vector<Deletion> result;
        std::ranges::copy_if(deletions_, std::back_inserter(result), [](const Deletion& one) { return !one.started; });
        return result;
    }

    void delete_games(std::vector<GameToDelete> games) {
        const std::lock_guard<Lock> guard(lock_);
        toDelete_.insert(toDelete_.end(), std::make_move_iterator(games.begin()), std::make_move_iterator(games.end()));
        changed_ = true;
    }
    std::vector<DeletedGame> take_deleted() {
        const std::lock_guard<Lock> guard(lock_);
        return std::exchange(deleted_, {});
    }
    std::vector<PlacedFile> placed() const {
        const std::lock_guard<Lock> guard(lock_);
        std::vector<PlacedFile> result;
        for (const auto& entry : entries_) {
            const Item& item = entry->item;
            if (entry->removed || item.state != State::Ready || is_licence_only(item)) continue;
            const auto [files, parts] = targets(*entry);
            for (size_t i = 0; i < files.size(); ++i)
                if (!parts[i].replaced) result.push_back({item.rom.id, item.origin, final_path(files[i].second), files[i].first.size});
        }
        return result;
    }

    std::vector<Item> items() const {
        const std::lock_guard<Lock> guard(lock_);
        std::vector<Item> result;
        for (const auto& entry : entries_) {
            if (entry->removed) continue;
            result.push_back(entry->item);
            if (const int file = entry->item.file; file >= 0) {
                Item& now = result.back();
                now.silent = silent_;
                if (const uint32_t more = uncounted_; more > 0) {
                    now.done += more;
                    now.oldBytes -= std::min<uint64_t>(now.oldBytes, more);
                    now.fileDone[static_cast<size_t>(file)] += more;
                }
            }
            State& state = result.back().state;
            if (allPaused_ && state != State::Ready && state != State::NeedsAttention) state = State::Paused;
        }
        return result;
    }

    std::vector<Finished> finished_in(std::string_view folder) const {
        const std::lock_guard<Lock> guard(lock_);
        std::vector<Finished> result;
        // The version before didn't note what was replaced. Of its items the last one in the queue counts.
        const auto add = [&](Finished one) {
            std::erase_if(result, [&](const Finished& other) { return same_text(other.name, one.name); });
            result.push_back(std::move(one));
        };
        for (const Cleared& one : cleared_)
            if (one.folder == folder) add(one.game);
        for (const auto& entry : entries_) {
            const Item& item = entry->item;
            if (entry->removed || item.state != State::Ready) continue;
            const auto [files, parts] = targets(*entry);
            for (size_t i = 0; i < files.size(); ++i) {
                const Place& place = files[i].second;
                if (place.folder == folder && !parts[i].replaced) add({place.name, item.id, item.rom.cover, item.origin});
            }
        }
        std::erase_if(result, [&](const Finished& one) {
            return std::ranges::any_of(entries_, [&](const auto& entry) {
                const State state = entry->item.state;
                return state != State::Ready && (entry->item.replace || is_working(state)) &&
                       any_place(*entry, [&](const Place& place) { return can_have(place, folder, one.name); });
            });
        });
        return result;
    }

    Line line() const {
        const std::lock_guard<Lock> guard(lock_);
        return line_;
    }

    int next_try() const { return nextTry_; }
    bool drive_out() const {
        const std::lock_guard<Lock> guard(lock_);
        return away_;
    }
    bool saved() const {
        const std::lock_guard<Lock> guard(lock_);
        return changes_.empty();
    }

    void network_back() { networkBack_ = true; }
    void on_rejoin(std::function<void()> rejoin) { rejoin_ = std::move(rejoin); }

    void run(const std::atomic<bool>& stop) {
        if (stop) return;
        const bool resting = !driveGone_ && rests();
        // Without an id, only looking all the time shows that the drive was out.
        if (resting && (!canLoseDrive || !driveId_.empty())) return;
        try {
            if (drive_lost()) return wait_for_drive();
            set_away(false);
            if (resting) return;
            if (!lease_.take()) {
                if (lease_.failed()) {
                    keep_games(Stays::Failed);
                    rest(true);
                }
                return;
            }
            stop_ = &stop;
            leaving_ = broken_ = saveFailed_ = removing_ = false;
            lastSecond_ = lease_.now();
            failures_ = 0;
            const bool loaded = load(), signedOut = loaded && work();
            if (driveGone_ || ((broken_ || !loaded) && drive_lost())) return wait_for_drive();
            set_line(signedOut ? Line::SignedOut : Line::Idle);
            if (!leaving_) keep_games(Stays::Failed);
            give_back();
            const bool lost = broken_ && !saveFailed_;  // the lease
            if (!leaving_ && !lost) rest(!loaded || saveFailed_ || lease_.failed() || something_left());
        } catch (const std::exception&) {
            leave_for_now();
            for (int i = 0; i < memorySeconds && !stop; ++i) wait_(1);
        }
    }

private:
    static bool is_working(State state) {
        return state == State::Downloading || state == State::Checking || state == State::Unpacking;
    }

    // ---- With nothing to do, the drive is left alone

    // After a run that did all it could. failed: something has to be tried again.
    void rest(bool failed) {
        failedRuns_ = failed ? std::min(failedRuns_ + 1, quickRuns) : 0;
        pause_ = failed ? pauseRuns : 0;
        resting_ = !failed || failedRuns_ == quickRuns;
    }
    // Whether this run has nothing to do. Doesn't throw.
    bool rests() {
        if (has_news() || other_is_back()) failedRuns_ = 0;
        else if (resting_ && (pause_ == 0 || --pause_ > 0)) return true;
        resting_ = false;
        return false;
    }
    // Whether the player changed something, or there is another account. Without the memory to know, the next run asks again.
    bool has_news() {
        {
            const std::lock_guard<Lock> guard(lock_);
            if (std::exchange(changed_, false)) return true;
        }
        if (!resting_) return false;
        try {
            Account account = account_();
            if (account == known_) return false;
            known_ = std::move(account);
        } catch (const std::exception&) {
            return false;
        }
        // The app takes SignedOut for the account that it gave last.
        set_line(Line::Idle);
        return true;
    }
    // What the next run has to try again.
    bool something_left() const {
        const std::lock_guard<Lock> guard(lock_);
        return !changes_.empty() || std::ranges::any_of(entries_, [](const auto& entry) {
            return entry->removed || entry->stage == Stage::Placing || old_left(*entry);
        }) || std::ranges::any_of(deletions_, &Deletion::started);
    }

    // What isn't in the record by now may not reach the drive after another program has the lease.
    void give_back() {
        files_.drop();
        if (!driveGone_) lease_.give();  // does nothing when it was lost
    }

    // ---- A drive that can be taken out

    // Looks whether the drive with the queue is out, or another one is in its place: then nothing may be changed, and what was
    // read isn't known to be true. A drive that only fails isn't lost.
    bool drive_lost() {
        if constexpr (!canLoseDrive) return false;
        if (!neverSure_) {
            char id[64];
            size_t got = 0;
            uint64_t free = 0;
            const FileResult result = files_.read(installIdPath_, 0, id, sizeof(id), got);
            const std::string_view found(id, got);
            if (result == FileResult::Failed) {
                driveGone_ = files_.free_bytes(queuePath_, free) == FileResult::Failed;
            } else if (!driveId_.empty()) {
                driveGone_ = found != driveId_;
            } else {
                // The app makes the file before the queue, so one that comes later is another drive's, unless there was no room for it.
                driveGone_ = !found.empty() && noId_ && found != unpacking_.installId;
                if (found.empty()) noId_ = true;
                else if (!driveGone_) driveId_ = found;
            }
            neverSure_ = driveGone_ && driveId_.empty();
        }
        broken_ = broken_ || driveGone_;
        return driveGone_;
    }
    // Only for this run: the next one looks for the drive again, and reads the record. The player's changes are kept until then.
    void wait_for_drive() {
        give_back();
        keep_games(Stays::Unread);
        const std::lock_guard<Lock> guard(lock_);
        away_ = true;
        line_ = Line::Idle;
        for (const auto& entry : entries_) {
            Item& item = entry->item;
            if (item.state == State::Ready || item.state == State::NeedsAttention) continue;
            item.file = -1;
            item.checked = 0;
            if (item.state != State::Paused) item.state = State::Waiting;
            tell(item, true);
        }
    }
    void set_away(bool away) {
        const std::lock_guard<Lock> guard(lock_);
        away_ = away;
    }
    // Of an unfinished item that isn't being worked on. Needs lock_ held.
    void tell(Item& item, bool away) const {
        if (away && item.state == State::Waiting && !allPaused_) item.reason = driveAway;
        else if (item.reason == driveAway) item.reason.clear();
    }

    // The same for a drive of games that isn't the app's. There are two drives at most, so it is one. It has no id: another one
    // in its place looks like the same.
    static bool elsewhere(const std::string& folder) {
        return canLoseDrive && !folder.empty() && !same_name(drive_of(folder), games_drive());
    }
    static bool elsewhere(const Entry& entry) {
        return canLoseDrive &&
               any_place(entry, [](const Place& place) { return elsewhere(place.folder) || elsewhere(place.gameFolder); });
    }
    // Looks whether it is there, when something is to be done on it, and tells the player about the items that wait for it.
    void look_at_other() {
        if constexpr (!canLoseDrive) return;
        std::string path;
        {
            const std::lock_guard<Lock> guard(lock_);
            for (const auto& entry : entries_) {
                const State state = entry->item.state;
                if (!path.empty()) break;
                if (!entry->removed && entry->stage != Stage::Placing && !old_left(*entry) &&
                    (state == State::Ready || state == State::NeedsAttention))
                    continue;
                any_place(*entry, [&](const Place& place) {
                    if (elsewhere(place.folder)) path = place.folder;
                    else if (elsewhere(place.gameFolder)) path = place.gameFolder;
                    return !path.empty();
                });
            }
            for (const Deletion& one : deletions_)
                if (path.empty() && one.started && elsewhere(one.path)) path = one.path;
        }
        uint64_t free = 0;
        otherGone_ = !path.empty() && files_.free_bytes(path, free) == FileResult::Failed;
        if (otherGone_) {
            deletionsLeft_ = true;
            ++otherTime_;
            otherPath_ = std::move(path);
        }
        const std::lock_guard<Lock> guard(lock_);
        for (const auto& entry : entries_)
            if (entry.get() != current_ && entry->item.state != State::Ready && entry->item.state != State::NeedsAttention)
                tell(entry->item, otherGone_ && elsewhere(*entry));
    }
    // While nothing else is to be done. Doesn't throw.
    bool other_is_back() {
        if (!otherGone_) return false;
        try {
            uint64_t free = 0;
            return files_.free_bytes(otherPath_, free) == FileResult::Ok;
        } catch (const std::exception&) {
            return false;
        }
    }
    // Whether a checked file is still the one that was checked, also when another drive may have come in place of the one from
    // then. Reads it again when the drive was out or failed since, or when it was checked before this run. Nothing when that
    // isn't known now, also because the player paused or removed the item: then heldUp_ is set.
    std::optional<bool> sure(const Entry& entry, const RomFile& file, Part& part, const std::string& path) {
        if (part.sureAt == otherTime_) return true;
        const auto held_up = [&] {
            if (removing_) return false;
            const std::lock_guard<Lock> guard(lock_);
            return heldUp_ = allPaused_ || entry.removed || entry.item.state == State::Paused;
        };
        if (held_up()) return {};
        const auto checked = Sha1::load(part.hash);
        if (!checked) return false;
        const uint64_t time = otherTime_;
        std::atomic<bool> stop = false;
        const Verdict verdict = check_file(files_, path, file, Check::SizeOnly, *checked, &stop, [&](uint64_t) {
            (void)going();
            stop = broken_ || leaving_ || otherGone_ || held_up();
        });
        if (verdict == Verdict::Stopped || verdict == Verdict::Unreadable || time != otherTime_) return {};
        if (verdict == Verdict::Damaged) return false;
        part.sureAt = time;
        return true;
    }

    // The memory is short. The items here may be ahead of the record, so the next run reads that again and goes on from it.
    void leave_for_now() {
        {
            const std::lock_guard<Lock> guard(lock_);
            current_ = nullptr;
            line_ = Line::Idle;
            for (const auto& entry : entries_) {
                entry->item.file = -1;
                entry->item.checked = 0;
                State& state = entry->item.state;
                if (is_working(state)) state = State::Waiting;
            }
        }
        give_back();
    }

    // ---- Changes by the player

    // Called with lock_ held. When it throws, nothing has changed.
    void apply(const Change& change) {
        if (change.kind == Change::PauseAll || change.kind == Change::ResumeAll) {
            allPaused_ = change.kind == Change::PauseAll;
            return;
        }
        if (change.kind == Change::Clear) {
            for (const auto& entry : entries_)
                if (entry->item.state == State::Ready && change.ids.contains(entry->item.id)) entry->removed = true;
            return;
        }
        if (change.kind == Change::Tick) {
            tick(change.deletions);
            return;
        }
        if (change.kind == Change::Move) {
            move(change.id, change.item.origin);
            return;
        }
        const auto found = std::ranges::find_if(
            entries_, [&](const auto& entry) { return !entry->removed && entry->item.id == change.id; });
        Entry* entry = found == entries_.end() ? nullptr : found->get();
        std::string clashReason = sameFile;
        if (change.kind == Change::Add) {
            if (entry && entry->item.state != State::Ready && entry->item.state != State::NeedsAttention) return;
            auto added = std::make_unique<Entry>();
            added->item = change.item;
            added->parts.resize(change.item.place.files.size());
            count(*added);
            std::vector<Entry*> replaced;
            if (entry) replaced.push_back(entry);
            for (const auto& other : entries_) {
                if (is_licence_only(added->item) || !is_licence_only(other->item) ||
                    other->item.state != State::NeedsAttention)
                    continue;
                const bool own = game_id(other->item) == change.id && other->item.origin == change.item.origin;
                if (own || share_a_file(*other, *added)) replaced.push_back(other.get());
            }
            Entry& made = *added;
            entries_.insert(place_in_line(made), std::move(added));
            for (Entry* other : replaced) other->removed = true;
            check_clash(made, clashReason);
            return;
        }
        if (!entry) return;
        State& state = entry->item.state;
        if (change.kind == Change::Remove) {
            entry->removed = true;
            end_deletions();
        } else if (change.kind == Change::Top) {
            if (state != State::Ready && !running(*entry)) move_to_top(found);
        } else if (change.kind == Change::Pause) {
            if (state != State::Ready && state != State::NeedsAttention) state = State::Paused;
        } else if (state == State::Paused || (state == State::NeedsAttention && !entry->item.place.files.empty())) {
            state = State::Waiting;
            entry->item.reason.clear();
            check_clash(*entry, clashReason);
        }
    }

    // Needs lock_ held. All or nothing, also when it throws.
    void move(const std::string& from, const std::string& to) {
        std::vector<std::string*> old;
        const auto look = [&](std::string& origin) {
            if (origin == from) old.push_back(&origin);
        };
        for (const auto& entry : entries_) look(entry->item.origin);
        for (Cleared& one : cleared_) look(one.game.origin);
        for (GameToDelete& game : toDelete_) look(game.origin);
        std::vector<std::string> addresses(old.size(), to);
        for (size_t i = 0; i < old.size(); ++i) old[i]->swap(addresses[i]);
        for (const auto& entry : entries_)
            if (entry->item.origin == to && entry->item.reason == otherServer) entry->item.reason.clear();
    }

    // Only these stay ticked. Needs lock_ held. All or nothing, also when it throws.
    void tick(const std::vector<Deletion>& chosen) {
        std::vector<Deletion> all = deletions_;
        untick(all);
        for (const Deletion& one : chosen) {
            if constexpr (canMakeRoom)
                if (!may_be_deleted(one.kind, one.path)) continue;
            const auto before = std::ranges::find_if(all, [&](const Deletion& other) { return same_name(other.path, one.path); });
            if (before != all.end()) {
                before->revoked = false;
                continue;
            }
            all.push_back(one);
            all.back().started = all.back().revoked = false;
        }
        deletions_.swap(all);
        end_deletions();
    }
    // What is started stays, because some of the game can be gone. Needs no memory.
    static void untick(std::vector<Deletion>& deletions) {
        std::erase_if(deletions, [](const Deletion& one) { return !one.started; });
        for (Deletion& one : deletions) one.revoked = true;
    }
    // Once no download is left that could still need space, nothing more may be deleted for one that comes later. Needs lock_
    // held, and no memory.
    void end_deletions() {
        const bool left = std::ranges::any_of(
            entries_, [](const auto& entry) { return !entry->removed && entry->item.state != State::Ready; });
        if (!left) untick(deletions_);
    }

    // The next four need lock_ held, and no memory.
    // The current one no longer counts once it was sent behind the others: only the wait after that is left.
    bool running(const Entry& entry) const { return &entry == current_ && !entry.behind; }
    bool started(const Entry& entry) const { return running(entry) || (entry.item.done > 0 && !entry.behind); }
    // Where a new one goes.
    Entries::iterator place_in_line(const Entry& added) {
        const auto small = [](const Entry& entry) { return entry.item.total < smallBytes; };
        if (!smallFirst || !small(added)) return entries_.end();
        const auto unfinished = [](const Entry& entry) { return !entry.removed && entry.item.state != State::Ready; };
        auto from = entries_.begin();
        for (auto at = from; at != entries_.end(); ++at)
            if ((*at)->top && unfinished(**at)) from = at + 1;
        return std::find_if(from, entries_.end(),
                            [&](const auto& entry) { return unfinished(*entry) && !small(*entry) && !started(*entry); });
    }
    void move_to_top(Entries::iterator at) {
        (*at)->top = true;
        const auto to = std::find_if(entries_.begin(), at, [&](const auto& entry) {
            return !entry->removed && entry->item.state != State::Ready && !started(*entry);
        });
        std::rotate(to, at, at + 1);
    }

    // Two items with the same file would write to the same .part file. reason: sameFile, made before so that this can't throw.
    void check_clash(Entry& entry, std::string& reason) {
        entry.clash = std::ranges::any_of(entries_, [&](const auto& other) {
            return other.get() != &entry && !other->removed && !other->clash && other->item.state != State::Ready &&
                   share_a_file(*other, entry);
        });
        if (!entry.clash) return;
        entry.item.state = State::NeedsAttention;
        entry.item.reason.swap(reason);
    }

    // Bytes that are certainly on the disk, or all when the item is ready.
    static void count(Entry& entry) {
        entry.item.done = entry.item.total = 0;
        entry.item.fileDone.resize(entry.parts.size());
        for (size_t i = 0; i < entry.parts.size(); ++i) {
            entry.item.done += entry.item.fileDone[i] = entry.parts[i].position;
            entry.item.total += entry.item.place.files[i].first.size;
        }
        if (entry.stage != Stage::Placed || entry.games.empty()) return;
        entry.item.total = 0;
        for (const auto& [file, place] : entry.games)
            if (!is_unpacked(place)) entry.item.total += file.size;
        entry.item.done = entry.item.total;
    }

    // ---- queue.tsv

    enum class Read { Ok, SomeLost, Damaged, Failed };
    Read read_queue(Entries& entries, bool& allPaused, std::vector<Deletion>& deletions, std::string& text) {
        uint64_t size = 0;
        const FileResult found = files_.size(queuePath_, size);
        if (found == FileResult::Missing) return Read::Ok;
        if (found == FileResult::Failed) return Read::Failed;
        if (size > maxQueueBytes) return Read::Damaged;
        text.assign(size, '\0');
        size_t got = 0;
        if (files_.read(queuePath_, 0, text.data(), text.size(), got) != FileResult::Ok) return Read::Failed;
        const Loaded loaded = got == size ? from_text(text, entries, allPaused, &deletions) : Loaded::None;
        if (loaded == Loaded::None) return Read::Damaged;
        for (const auto& entry : entries) {
            count(*entry);
            if constexpr (!canShorten) entry->item.oldBytes = old_bytes(*entry);
        }
        return loaded == Loaded::All ? Read::Ok : Read::SomeLost;
    }

    // Of an unfinished item, for the space that it still needs. prepare looks again at the file that goes on.
    uint64_t old_bytes(const Entry& entry) {
        uint64_t all = 0;
        if (entry.stage != Stage::Fetching || entry.clash) return all;
        for (size_t i = 0; i < entry.parts.size(); ++i) {
            const auto& [file, place] = entry.item.place.files[i];
            const Part& part = entry.parts[i];
            uint64_t size = 0;
            if (part.position == 0 || part.checked || files_.size(part_path(place), size) != FileResult::Ok) continue;
            all += std::max(std::min(size, file.size), part.position) - part.position;
        }
        return all;
    }

    // Another owner may have worked on the queue since the last time.
    bool load() {
        Entries entries;
        std::vector<Deletion> deletions;
        bool allPaused = false;
        bool unsaved = false;
        {
            std::string text;
            const Read result = read_queue(entries, allPaused, deletions, text);
            if (result == Read::Failed || (result == Read::Damaged && !set_aside())) return false;
            if (result == Read::SomeLost) {
                // A copy: until the next save, a power loss must not cost the items that are fine.
                if (!keep_copy(text)) return false;
                unsaved = true;
            }
        }
        {
            const std::lock_guard<Lock> guard(lock_);
            entries_.swap(entries);
            deletions_.swap(deletions);
            std::swap(allPaused_, allPaused);
            try {
                for (const Change& change : changes_) apply(change);
            } catch (...) {
                // Without the player's changes the items would look as they were before those.
                entries_.swap(entries);
                deletions_.swap(deletions);
                std::swap(allPaused_, allPaused);
                throw;
            }
            unsaved = unsaved || !changes_.empty();
        }
        return !unsaved || save();
    }

    static constexpr int maxBadFiles = 1000;
    static std::string bad_path(int number) {
        return std::string(data_folder()) + "/queue.bad" + (number > 1 ? std::to_string(number) : "") + ".tsv";
    }
    bool set_aside() {
        for (int number = 1; number < maxBadFiles; ++number)
            if (!files_.exists(bad_path(number))) return rename(queuePath_, bad_path(number));
        return false;
    }
    // One copy is enough, also when queue.tsv can't be saved and is read again and again.
    bool keep_copy(const std::string& text) {
        for (int number = 1; number < maxBadFiles; ++number) {
            const std::string path = bad_path(number);
            if (!files_.exists(path)) return still_ours() && files_.write_atomic(path, text);
            if (holds(path, text)) return true;
        }
        return false;
    }
    bool holds(const std::string& path, const std::string& text) {
        uint64_t size = 0;
        if (files_.size(path, size) != FileResult::Ok || size != text.size()) return false;
        std::string found(text.size(), '\0');
        size_t got = 0;
        return files_.read(path, 0, found.data(), found.size(), got) == FileResult::Ok && got == size && found == text;
    }

    // After false nothing more may be changed: the disk would no longer match the record.
    bool save() {
        std::string text;
        size_t saved = 0;
        {
            const std::lock_guard<Lock> guard(lock_);
            // As end_deletions, but the record of the last download already says that it is finished.
            if (std::ranges::none_of(entries_, [](const auto& entry) { return !entry->removed && entry->stage != Stage::Placed; }))
                untick(deletions_);
            text = to_text(entries_, allPaused_, deletions_);
            saved = changes_.size();
        }
        if (!still_ours()) return false;
        if (!files_.write_atomic(queuePath_, text)) {
            broken_ = saveFailed_ = true;
            return false;
        }
        const std::lock_guard<Lock> guard(lock_);
        changes_.erase(changes_.begin(), changes_.begin() + static_cast<std::ptrdiff_t>(saved));
        return true;
    }
    bool save_changes() {
        {
            const std::lock_guard<Lock> guard(lock_);
            if (changes_.empty()) return true;
        }
        return save();
    }

    // ---- The lease, and when to stop

    // Asking for the time and taking the lock are slow on PS3, and hundreds of blocks arrive each second. So each question below
    // asks for the time once. `now` is only handed on where no call to a file or the network came in between.

    // Asked right before every change on the disk, because the call before it may have blocked for long.
    bool still_ours() { return still_ours(lease_.now()); }
    bool still_ours(uint64_t now) {
        if (canLoseDrive && !broken_ && lookedAt_ != now) {
            lookedAt_ = now;
            try {
                drive_lost();
            } catch (const std::exception&) {
                // The memory is short, which says nothing about the drive.
            }
            now = lease_.now();
        }
        broken_ = broken_ || !lease_.keep(now);
        return !broken_;
    }

    // Called at least every 100 ms, whatever run is doing. False when it has to leave what it is doing. It doesn't throw:
    // what fails because the memory is short is tried again a second later.
    bool going() { return going(lease_.now()); }
    // Uses files only in a new second, so when lastSecond_ isn't `now` yet.
    bool going(uint64_t now) {
        if (!still_ours(now)) return false;
        leaving_ = leaving_ || *stop_;
        if (!leaving_ && lastSecond_ != now) {
            lastSecond_ = now;
            leaving_ = lease_.asked();
            try {
                if (!save_changes()) return false;
                if constexpr (canDeleteGames) (void)delete_next();
                if (broken_) return false;
                if (otherGone_ || (current_ && elsewhere(*current_))) look_at_other();
            } catch (const std::exception&) {
                // They are still in changes_.
            }
        }
        return !leaving_ && !dropped() && !(otherGone_ && current_ && elsewhere(*current_));
    }

    // The same right before bytes from the server are written. Asks again when saving a change can have blocked.
    bool may_write() {
        const uint64_t now = lease_.now();
        const bool blocks = lastSecond_ != now;
        return going(now) && (!blocks || still_ours());
    }

    uint64_t seconds_since(uint64_t time) const {
        const uint64_t now = lease_.now();
        return now > time ? now - time : 0;
    }
    // The same during a fetch, while nothing arrives. The time that going needs is not the server's.
    bool going_in_silence() {
        const uint64_t begin = lease_.now();
        // The clock can be set back. And this is asked right after each block, so then the block was written just now.
        heardAt_ = std::exchange(heard_, false) ? begin : std::min(heardAt_, begin);
        silent_ = static_cast<int>(std::min<uint64_t>(begin - heardAt_, 3600));
        const bool blocks = lastSecond_ != begin;
        const bool goes = going(begin);
        if (blocks) heardAt_ += seconds_since(begin);
        return goes;
    }

    // Whether the player paused or removed the current item.
    bool dropped() {
        // The lock puts what the player did in order. Here it only matters that it is seen the next time.
        if (!playerActed_.load(std::memory_order_relaxed)) return false;
        const std::lock_guard<Lock> guard(lock_);
        playerActed_ = false;
        if (!current_) return false;
        State& state = current_->item.state;
        // Paused and resumed since the last look.
        if (state == State::Waiting) state = shown_;
        return playerActed_ = allPaused_ || current_->removed || state == State::Paused;
    }

    bool removed(const Entry& entry) const {
        const std::lock_guard<Lock> guard(lock_);
        return entry.removed;
    }

    void wait_to_retry(Entry& entry, const char* reason, bool offline = false, Line line = Line::WaitingForNetwork) {
        show(entry, State::Waiting, reason);
        set_line(line);
        wait_longer(offline, [] { return true; });
    }
    // Waits 5, 10, 20, 40, 60, 60... seconds, or until `wanted` is false.
    template <typename Wanted>
    void wait_longer(bool offline, Wanted wanted) {
        const int seconds = std::min(5 << std::min(failures_, 4), 60);
        ++failures_;
        // The network can have come back since the attempt began. When it comes and goes, each attempt still waits 5 seconds.
        const int soonest = early_ ? 5 : 1;
        for (int i = 0; i < seconds && going() && wanted(); ++i) {
            if (offline && i >= soonest && networkBack_) break;
            nextTry_ = seconds - i;
            wait_(1);
        }
        nextTry_ = 0;
        early_ = offline && networkBack_.exchange(false);
        if (early_) failures_ = 0;
    }

    // ---- What the player sees

    void set_line(Line line) {
        const std::lock_guard<Lock> guard(lock_);
        line_ = line;
    }
    // For the states while working on the current item. A pause by the player stays.
    void show(Entry& entry, State state, std::string_view reason = {}) {
        shown_ = state;
        const std::lock_guard<Lock> guard(lock_);
        if (entry.item.state != State::Paused) entry.item.state = state;
        entry.item.reason = reason;
    }
    // Always false: the item is not going on.
    bool needs_attention(Entry& entry, std::string_view reason) {
        if constexpr (canLoseDrive) {
            const bool failed = reason == cannotRead || reason == cannotWrite;
            if (drive_away(entry, failed)) return false;
            // It can have been out for a moment, or the PSP slept, and then the next attempt works.
            if (failed && !std::exchange(entry.failedOnce, true)) return try_later(entry);
            entry.failedOnce = false;
        }
        {
            const auto& files = entry.item.place.files;
            std::string text = about_drive(std::string(reason), files.empty() ? "" : files[0].second.folder);
            const uint64_t old = canShorten ? 0 : old_bytes(entry);
            const std::lock_guard<Lock> guard(lock_);
            entry.item.state = State::NeedsAttention;
            entry.item.reason = std::move(text);
            entry.item.oldBytes = old;
            count(entry);
        }
        entry.busy = entry.turns = 0;
        entry.movedAt.reset();
        save();
        return false;
    }
    // Whether one of the item's drives is out, so that it waits for that. failed: a call for the item has failed.
    bool drive_away(Entry& entry, bool failed) {
        if (drive_lost()) return true;
        deletionsLeft_ = deletionsLeft_ || failed;
        if (!elsewhere(entry)) return false;
        if (failed) ++otherTime_;  // it can have been out for a moment
        look_at_other();
        if (otherGone_) show(entry, State::Waiting, driveAway);
        return otherGone_;
    }
    // Always false: the others go first for a moment.
    bool try_later(Entry& entry) {
        entry.notBefore = lease_.now() + retrySeconds;
        show(entry, State::Waiting);
        save();
        return false;
    }
    // -1: none of its files.
    void on_file(Entry& entry, int file) {
        const std::lock_guard<Lock> guard(lock_);
        entry.item.file = file;
        entry.item.checked = entry.item.unpackWork = 0;
    }
    void recount(Entry& entry) {
        const std::lock_guard<Lock> guard(lock_);
        count(entry);
    }

    // ---- The queue

    // True when the player has to sign in.
    bool work() {
        look_at_other();
        settle();
        while (clean_up() && going()) {
            look_at_other();
            if constexpr (canMakeRoom) {
                // While the other drive is out, each look sets it again.
                if (std::exchange(deletionsLeft_, false)) finish_deletions();
                if (broken_) return false;
            }
            if constexpr (canDeleteGames) {
                while (delete_next())
                    if (!going()) return false;
                if (has_more_to_clean()) continue;
            }
            const Account account = known_ = account_();
            const std::string origin = origin_of(account.origin);
            const bool signedOut = account.token.empty() || (account.token == refusedToken_ && origin == refusedAt_) || origin.empty();
            if (!signedOut && !fill_in_origin(origin)) return false;
            soon_ = false;
            Entry* entry = next(signedOut ? "" : origin);
            if (!entry && has_more_to_clean()) continue;
            if (!entry && soon_) {
                wait_(1);
                continue;
            }
            if (!entry) return false;
            if (signedOut) return true;
            refusedToken_.clear();
            set_current(entry);
            if (entry->stage == Stage::Placing || (fetch_all(*entry) && unpack_all(*entry))) place(*entry);
            set_current(nullptr);
            on_file(*entry, -1);
            const std::lock_guard<Lock> guard(lock_);
            if (is_working(entry->item.state)) entry->item.state = State::Waiting;
        }
        return false;
    }

    void set_current(Entry* entry) {
        const std::lock_guard<Lock> guard(lock_);
        current_ = entry;
        playerActed_ = true;  // perhaps to this one, before
        if (entry) entry->behind = false;
    }

    // The next item to download from this server. An empty origin stands for any server.
    Entry* next(const std::string& origin, const Entry* except = nullptr) {
        const std::lock_guard<Lock> guard(lock_);
        if (allPaused_) return nullptr;
        for (const auto& entry : entries_) {
            if (entry.get() == except || entry->removed || entry->item.state != State::Waiting) continue;
            if (!origin.empty() && entry->item.origin != origin) {
                entry->item.reason = otherServer;
                continue;
            }
            if constexpr (canLoseDrive) {
                if (!origin.empty() && otherGone_ && elsewhere(*entry)) continue;
                const uint64_t now = lease_.now(), at = entry->notBefore.value_or(now);
                if (!origin.empty() && at > now && at - now <= retrySeconds) {  // the clock can be set back
                    soon_ = true;
                    continue;
                }
            }
            // Their .part or .old file has the same name, and is still to be deleted.
            bool busy = false, failed = false;
            for (const auto& other : entries_) {
                if (other == entry || !(other->removed || old_left(*other)) || !share_a_file(*other, *entry)) continue;
                busy = true;
                failed = failed || other->stuck || old_left(*other);
            }
            if (!busy) return entry.get();
            entry->item.reason = failed ? blocked : "";
        }
        return nullptr;
    }

    // For run's thread, because move can change it at any time.
    std::string origin_now(const Entry& entry) const {
        const std::lock_guard<Lock> guard(lock_);
        return entry.item.origin;
    }

    // For items that were added while there was no account.
    bool fill_in_origin(const std::string& origin) {
        bool any = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            for (const auto& entry : entries_) {
                if (!entry->item.origin.empty()) continue;
                entry->item.origin = origin;
                any = true;
            }
        }
        return !any || save();
    }

    // Whether a finished item still has a .old file or a zip to delete.
    static bool old_left(const Entry& entry) {
        if (entry.stage != Stage::Placed) return false;
        if (std::ranges::any_of(entry.parts, &Part::hadOld) || std::ranges::any_of(entry.gameParts, &Part::hadOld)) return true;
        for (size_t i = 0; i < entry.parts.size(); ++i)
            if (zip_left(entry, i)) return true;
        return false;
    }
    // A zip that is kept is one of the games, and has its final name by now.
    static bool zip_left(const Entry& entry, size_t i) {
        const Place& place = entry.item.place.files[i].second;
        return is_unpacked(place) && entry.parts[i].checked && !among(entry.games, place);
    }

    // Goes on where a power loss interrupted the renaming, whatever the state of the item or the network.
    void settle() {
        if constexpr (canMakeRoom) finish_deletions();
        std::vector<Entry*> unsettled;
        {
            const std::lock_guard<Lock> guard(lock_);
            for (const auto& entry : entries_)
                if (!entry->removed && entry->stage != Stage::Fetching)
                    unsettled.push_back(entry.get());
        }
        for (Entry* entry : unsettled) {
            if (otherGone_ && elsewhere(*entry)) continue;
            if (entry->stage == Stage::Placing) place(*entry);
            else (void)delete_old(*entry);  // the next run tries again
        }
    }

    // Saves the player's changes, then deletes the files of removed items and forgets the items. False when the disk
    // can't be changed any more.
    bool clean_up() {
        std::vector<Entry*> removed;
        {
            const std::lock_guard<Lock> guard(lock_);
            for (const auto& entry : entries_)
                if (entry->removed && !entry->stuck) removed.push_back(entry.get());
        }
        if (broken_ || !save_changes()) return false;
        if (removed.empty()) return true;
        std::erase_if(removed, [&](Entry* entry) { return entry->stuck = !delete_files(*entry); });
        if (broken_) return false;
        if (removed.empty()) return true;
        {
            const std::lock_guard<Lock> guard(lock_);
            std::erase_if(entries_, [&](const auto& entry) {
                return std::ranges::find(removed, entry.get()) != removed.end();
            });
        }
        return save();
    }

    bool has_more_to_clean() const {
        const std::lock_guard<Lock> guard(lock_);
        return std::ranges::any_of(entries_, [](const auto& entry) { return entry->removed && !entry->stuck; });
    }

    // Deletes everything of a removed item except a finished game. False when something is left.
    bool delete_files(Entry& entry) {
        if (entry.stage == Stage::Placed) return delete_old(entry);
        if (entry.stage == Stage::Placing) {
            removing_ = true;
            const bool back = put_back(entry);
            removing_ = false;
            if (!back) return false;
        }
        if (entry.clash) return true;
        bool all = true;
        for (const auto& [file, place] : entry.item.place.files) all = remove(part_path(place)) && all;
        for (const auto& [file, place] : entry.games) all = remove(part_path(place)) && all;
        return all;
    }

    // ---- Downloading. These return false when the item can't go on now, and have said why.

    bool fetch_all(Entry& entry) {
        show(entry, State::Downloading);
        // A licence that was there already leaves nothing to do.
        if (entry.parts.empty() && !is_licence_only(entry.item)) return needs_attention(entry, nothingToDownload);
        std::vector<bool> old;
        if (!names_free(entry, entry.item.place.files, old, keep_zips())) return false;
        for (size_t i = 0; i < entry.parts.size(); ++i) {
            Sha1 received;
            bool full = false;
            if (!prepare(entry, i, received, full)) return false;
            if (entry.parts[i].checked) continue;
            on_file(entry, static_cast<int>(i));
            if (!fetch(entry, i, received, full) || !check(entry, i, received)) return false;
        }
        on_file(entry, -1);
        return check_cues(entry);
    }

    // Unknown: it couldn't be looked at. Never take that for No.
    enum class There { No, File, Folder, Unknown };
    There look_at(const std::string& path, uint64_t& size) {
        const FileResult result = files_.size(path, size);
        if (result == FileResult::Ok) return There::File;
        if (result == FileResult::Missing) return There::No;
        std::vector<std::string> names;
        return files_.list(path, names) == FileResult::Ok ? There::Folder : There::Unknown;
    }

    // Whether the files can get their names. old: for each file, whether an old one certainly goes to .old, and that name
    // is certainly free. Drops the licences that are there already. files: the item's own, or its games.
    bool names_free(Entry& entry, const std::vector<std::pair<RomFile, Place>>& files, std::vector<bool>& old, bool zips = true) {
        while (old.size() < files.size()) {
            const Place& place = files[old.size()].second;
            if (is_unpacked(place) && !zips) {
                old.push_back(false);
                continue;
            }
            uint64_t size = 0;
            const There final = look_at(final_path(place), size);
            if (final == There::Unknown) return needs_attention(entry, about(place, cannotRead));
            if (final == There::Folder) return needs_attention(entry, about(place, folderInTheWay));
            if (final == There::File && is_licence(place)) {
                if (drop(entry, old.size())) continue;
                return needs_attention(entry, "Licence: " + std::string(cannotWrite));
            }
            old.push_back(final == There::File);
            if (final == There::No) continue;
            if (!entry.item.replace) return needs_attention(entry, alreadyThere);
            const There before = look_at(old_path(place), size);
            if (before == There::Unknown) return needs_attention(entry, cannotRead);
            if (before != There::No) return needs_attention(entry, oldInTheWay);
        }
        return true;
    }

    // Takes a licence out of the item because there is one on the PS3 already. That one is never touched. False when the
    // .part file is still there or the record couldn't be saved.
    bool drop(Entry& entry, size_t i) {
        // Once the .part file is gone, the file with the final name would look like the item's own.
        if (entry.stage == Stage::Placing && !entry.parts[i].hadOld) {
            entry.parts[i].hadOld = true;
            if (!save()) return false;
        }
        if (!remove(part_path(entry.item.place.files[i].second))) return false;
        {
            const std::lock_guard<Lock> guard(lock_);
            const auto at = static_cast<std::ptrdiff_t>(i);
            entry.item.place.files.erase(entry.item.place.files.begin() + at);
            entry.parts.erase(entry.parts.begin() + at);
            count(entry);
        }
        return save();
    }

    // Makes the .part file ready to go on from its record, or starts it again. received: the bytes up to there. full: ticked
    // games have to go before the rest is written. Without canShorten, what is after the record stays until it is written over,
    // so a file that is longer than the game would stay so.
    bool prepare(Entry& entry, size_t i, Sha1& received, bool& full) {
        const auto& [file, place] = entry.item.place.files[i];
        const std::string path = part_path(place);
        Part& part = entry.parts[i];
        uint64_t size = 0;
        const FileResult found = files_.size(path, size);
        if (found == FileResult::Failed) return needs_attention(entry, about(place, cannotRead));

        if (part.checked && size == file.size && found == FileResult::Ok) return true;
        const auto saved = Sha1::load(part.hash);
        const bool goesOn = !part.checked && part.position > 0 && found == FileResult::Ok && size >= part.position &&
                            (canShorten || size <= file.size) && saved && saved->length() == part.position;
        if (goesOn) {
            if (canShorten && size > part.position && !cut(path, part.position))
                return needs_attention(entry, about(place, cannotWrite));
            received = *saved;
        } else {
            const bool recorded = part.position > 0;
            part = {.again = part.again};
            recount(entry);
            // Before the file changes, or the old position could be believed for the new bytes.
            if (recorded && !save()) return false;
            if (found == FileResult::Ok && !remove(path)) return needs_attention(entry, about(place, cannotWrite));
        }
        if constexpr (!canShorten) {
            const std::lock_guard<Lock> guard(lock_);
            count(entry);  // after a failure it still has what had arrived
            entry.item.oldBytes = goesOn ? size - part.position : 0;
        }

        return part.position == file.size || room_for(entry, i, &full);
    }
    // For the rest of this file. later: as in make_room.
    bool room_for(Entry& entry, size_t i, bool* later) {
        const auto rest = [&](size_t at) {
            return entry.item.place.files[at].first.size - entry.parts[at].position - (at == i ? entry.item.oldBytes : 0);
        };
        uint64_t all = unpacked_bytes(entry.item);
        for (size_t at = i; at < entry.parts.size(); ++at) all = all > UINT64_MAX - rest(at) ? UINT64_MAX : all + rest(at);
        return make_room(entry, part_path(entry.item.place.files[i].second), rest(i), all, later);
    }

    // ---- Making room. Only here games of the player are deleted that no download replaces: those that they ticked.

    // Whether `needed` bytes can be written at this path now. When not, ticked games go, one at a time, but none when even all
    // of them can't make enough for `all` that the item still takes. False when the item can't go on now, and has said why.
    // later: nothing goes yet, and it is set when that would be enough.
    bool make_room(Entry& entry, const std::string& path, uint64_t needed, [[maybe_unused]] uint64_t all,
                   [[maybe_unused]] bool* later = nullptr) {
        uint64_t free = 0;
        if (files_.free_bytes(path, free) != FileResult::Ok) return needs_attention(entry, cannotRead);
        if (has_room(free, needed)) return true;
        if constexpr (canMakeRoom) {
            // going, which find_deletable calls too, can have deleted what the player chose. That can be enough.
            const auto measured = [&] { return !canDeleteGames || files_.free_bytes(path, free) == FileResult::Ok; };
            std::vector<Deletion> games;
            if (!find_deletable(drive_of(path), games)) return false;
            if (!measured()) return needs_attention(entry, cannotRead);
            if (canDeleteGames && has_room(free, needed)) return true;
            for (;;) {
                uint64_t most = free;
                for (const Deletion& game : games) most += game.bytes;
                if (games.empty() || !has_room(most, all)) break;
                if (later) return *later = true;
                if (!going()) return false;
                if (!measured()) return needs_attention(entry, cannotRead);
                if (canDeleteGames && has_room(free, needed)) return true;
                const Went went = delete_first(entry, games);
                if (went == Went::Stop) return false;
                if (went == Went::ListChanged) {
                    if (!find_deletable(drive_of(path), games)) return false;
                } else {
                    games.erase(games.begin());
                }
                if (files_.free_bytes(path, free) != FileResult::Ok) return needs_attention(entry, cannotRead);
                if (has_room(free, needed)) return true;
            }
            // Before the next attempt a started one is finished or taken back.
            if (canLoseDrive && deletion_started(drive_of(path)) && !std::exchange(entry.failedOnce, true))
                return !drive_away(entry, true) && try_later(entry);
        }
        return needs_attention(entry, notEnoughSpace);
    }

    bool deletion_started(std::string_view drive) const {
        const std::lock_guard<Lock> guard(lock_);
        return std::ranges::any_of(deletions_, [&](const Deletion& one) { return one.started && same_name(drive_of(one.path), drive); });
    }
    // The ticked games on this drive that could go now, in their order. False when run has to leave the item.
    bool find_deletable(std::string_view drive, std::vector<Deletion>& games) {
        games.clear();
        std::vector<Deletion> ticked;
        {
            const std::lock_guard<Lock> guard(lock_);
            ticked = deletions_;
        }
        for (Deletion& game : ticked) {
            if (game.started || !same_name(drive_of(game.path), drive)) continue;
            if (!going()) return false;
            std::vector<std::string> files;
            const Look look = look_again(files_, game, files);
            if (look == Look::Other) forget(game.path);  // for good: later something else can come there
            const std::lock_guard<Lock> guard(lock_);
            if (look == Look::Same && !downloaded(game)) games.push_back(std::move(game));
        }
        return true;
    }

    // Whether the game is one of an unfinished download, or has a file of it. Needs lock_ held.
    bool downloaded(const Deletion& game) const {
        return std::ranges::any_of(entries_, [&](const auto& entry) {
            return entry->stage != Stage::Placed &&
                   (in_download(entry->item, game.path, game.key) ||
                    (canDeleteGames && std::ranges::any_of(entry->games, [&](const auto& file) { return touches(file.second, game.path); })));
        });
    }

    // Next: go on with the next game. It says nothing about the space.
    enum class Went { Next, ListChanged, Stop };
    // Looks at the first game once more, records that its deletion is started, and only then deletes it. The others are those
    // that the space was added up with.
    Went delete_first(const Entry& entry, const std::vector<Deletion>& games) {
        const Deletion& game = games.front();
        std::vector<std::string> files;
        const Look look = look_again(files_, game, files);
        if (look == Look::Other) forget(game.path);
        if (look != Look::Same) return Went::Next;
        {
            // The player can have changed something during the look.
            const std::lock_guard<Lock> guard(lock_);
            if (entry.removed || allPaused_ || entry.item.state == State::Paused) return Went::Stop;
            for (const Deletion& one : games)
                if (!std::ranges::contains(deletions_, one) || downloaded(one)) return Went::ListChanged;
            std::ranges::find(deletions_, game)->started = true;
        }
        if (!save()) return Went::Stop;
        if constexpr (othersChangeFiles) {
            // Another program can have put something else there meanwhile.
            const Look now = look_again(files_, game, files);
            if (now != Look::Same) {
                if (now == Look::Other) forget(game.path);
                take_back(game);
                return broken_ ? Went::Stop : Went::Next;
            }
        }
        delete_files_of(game, files);
        return broken_ ? Went::Stop : Went::Next;
    }
    // When the first file can't be deleted, nothing has happened. When a later one can't, the rest stays for the next run.
    enum class Gone { No, Begun, All };
    Gone delete_files_of(const Deletion& game, const std::vector<std::string>& files) {
        for (const std::string& file : files) {
            if (remove(file)) continue;
            uint64_t size = 0;
            if (file != files.front()) return Gone::Begun;
            if (still_ours() && still_whole(game, files) && files_.size(file, size) == FileResult::Ok) take_back(game);
            return Gone::No;
        }
        if (game.kind == OnStick::Eboot && !(still_ours() && files_.remove_folder(game.path))) return Gone::Begun;
        forget(game.path);
        save();
        return Gone::All;
    }

    // ---- Games that the player deletes, without a download that needs the space

    // The next one. False when there is none. Called from going too, so it doesn't call that.
    bool delete_next() {
        GameToDelete game;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (toDelete_.empty()) return false;
            game = toDelete_.front();
        }
        DeletedGame done{.rom = game.rom, .origin = game.origin};
        done.gone.reserve(game.parts.size());
        done.stays = delete_game(game, done.gone);
        const std::lock_guard<Lock> guard(lock_);
        if (done.stays == Stays::No) take_off_list(game, done.gone);
        deleted_.push_back(std::move(done));
        toDelete_.erase(toDelete_.begin());
        return true;
    }
    Stays delete_game(const GameToDelete& game, std::vector<std::string>& gone) {
        std::vector<std::string> files;
        // All of it has to be there before any of it goes.
        if (game.parts.size() > 1)
            for (const Deletion& part : game.parts)
                if (const Stays why = why_it_stays(game, part, files); why != Stays::No) return why;
        for (const Deletion& part : game.parts) {
            if (const Stays why = why_it_stays(game, part, files); why != Stays::No) return why;
            {
                // Started, so that its rest goes after a power loss, and revoked, so that nothing goes later when it is still whole.
                const std::lock_guard<Lock> guard(lock_);
                if (const Stays why = why_not_now(game, part); why != Stays::No) return why;
                deletions_.push_back(part);
                deletions_.back().started = deletions_.back().revoked = true;
            }
            if (!save()) return driveGone_ ? Stays::Unread : Stays::Failed;
            const Gone went = delete_files_of(part, files);
            if (went != Gone::No) gone.push_back(part.path);
            if (went == Gone::All) continue;
            deletionsLeft_ = true;
            return drive_reads(part.path) ? Stays::Failed : Stays::Unread;
        }
        return Stays::No;
    }
    bool drive_reads(const std::string& path) {
        uint64_t free = 0;
        return still_ours() && files_.free_bytes(path, free) == FileResult::Ok;
    }
    // Looks at it on the drive. files: as in look_again.
    Stays why_it_stays(const GameToDelete& game, const Deletion& part, std::vector<std::string>& files) {
        Deletion whole = part;
        whole.started = false;
        // Without the drive a file can seem to be missing.
        if (!drive_reads(part.path)) return Stays::Unread;
        const Look look = look_again(files_, whole, files);
        if (look == Look::Unread || !drive_reads(part.path)) return Stays::Unread;
        if (look == Look::Other) return Stays::Changed;
        const std::lock_guard<Lock> guard(lock_);
        return why_not_now(game, part);
    }
    // Needs lock_ held.
    Stays why_not_now(const GameToDelete& game, const Deletion& part) const {
        const std::string id = std::to_string(game.rom);
        const bool queued = downloaded(part) || std::ranges::any_of(entries_, [&](const auto& entry) {
            return entry->stage != Stage::Placed && game_id(entry->item) == id && (entry->item.origin.empty() || entry->item.origin == game.origin);
        });
        if (queued) return Stays::Download;
        return std::ranges::any_of(deletions_, [&](const Deletion& one) { return same_name(one.path, part.path); }) ? Stays::Ticked : Stays::No;
    }
    // Its finished download, and those of other games that had put the same file there, in one change that is saved with the next.
    // Needs lock_ held.
    void take_off_list(const GameToDelete& game, const std::vector<std::string>& gone) {
        const auto went = [&](const std::string& path) {
            return std::ranges::any_of(gone, [&](const std::string& one) { return same_name(path, one) || same_name(path, one + "/EBOOT.PBP"); });
        };
        std::set<std::string> ids;
        for (const auto& entry : entries_) {
            const Item& item = entry->item;
            if (entry->removed || item.state != State::Ready) continue;
            const bool its = item.id == std::to_string(game.rom) && item.origin == game.origin;
            if (its || std::ranges::any_of(targets(*entry).files, [&](const auto& file) { return went(final_path(file.second)); })) ids.insert(item.id);
        }
        if (ids.empty()) return;
        changes_.push_back({Change::Clear, {}, {}, std::move(ids)});
        apply(changes_.back());
    }
    // Nothing goes later than the player expects: what couldn't be deleted now stays.
    void keep_games(Stays why) {
        if constexpr (!canDeleteGames) return;
        const std::lock_guard<Lock> guard(lock_);
        while (!toDelete_.empty()) {
            deleted_.push_back({.rom = toDelete_.front().rom, .origin = toDelete_.front().origin, .stays = why});
            toDelete_.erase(toDelete_.begin());
        }
    }

    // The game is still whole, so it is only ticked again, unless the player changed that meanwhile.
    void take_back(const Deletion& game) {
        {
            const std::lock_guard<Lock> guard(lock_);
            std::erase_if(deletions_, [&](const Deletion& one) { return one.revoked && same_name(one.path, game.path); });
            for (Deletion& one : deletions_)
                if (same_name(one.path, game.path)) one.started = false;
        }
        save();
    }

    // Deletes the rest of a game when a power loss or an error came in between, because the player had confirmed it.
    void finish_deletions() {
        std::vector<Deletion> started;
        {
            const std::lock_guard<Lock> guard(lock_);
            std::ranges::copy_if(deletions_, std::back_inserter(started), &Deletion::started);
        }
        for (const Deletion& game : started) {
            std::vector<std::string> files;
            const Look look = look_again(files_, game, files);
            if (look == Look::Unread) continue;
            const bool whole = look == Look::Same && still_whole(game, files);
            // What is left can also be from a download that is putting its files there.
            const bool wanted = [&] {
                const std::lock_guard<Lock> guard(lock_);
                return std::ranges::any_of(entries_, [&](const auto& entry) {
                    return entry->stage == Stage::Placing && in_download(entry->item, game.path, game.key);
                });
            }();
            if (whole) {
                take_back(game);
            } else if (look == Look::Same && !wanted) {
                delete_files_of(game, files);
            } else {
                forget(game.path);
                save();
            }
            if (broken_) return;
        }
    }

    void forget(const std::string& path) {
        const std::lock_guard<Lock> guard(lock_);
        std::erase_if(deletions_, [&](const Deletion& one) { return same_name(one.path, path); });
    }
    // What a download has put there isn't what the player ticked, also when it looks the same.
    void forget_replaced(const Entry& entry) {
        const std::lock_guard<Lock> guard(lock_);
        std::erase_if(deletions_, [&](const Deletion& one) {
            return any_place(entry, [&](const Place& place) { return touches(place, one.path); });
        });
    }

    // full: ticked games have to go first. They go only once the server has begun to send this file, because until then it
    // isn't sure that the space is of any use. So the first request ends at its first bytes, and a second one gets them all.
    bool fetch(Entry& entry, size_t i, Sha1& received, bool full) {
        const auto& [file, place] = entry.item.place.files[i];
        const std::string path = part_path(place);
        Part& part = entry.parts[i];
        recount(entry);
        const uint64_t others = entry.item.done - part.position, old = part.position + entry.item.oldBytes;
        bool diskFailed = false, arrived = false, left = false, sends = false;
        bool started = false;  // some of this request's bytes are in the item
        const auto count_received = [&] {
            const std::lock_guard<Lock> guard(lock_);
            entry.item.done = others + received.length();
            entry.item.fileDone[i] = received.length();
            entry.item.oldBytes = std::max(old, received.length()) - received.length();
            uncounted_ = 0;
        };
        // An empty file is never given to the sink.
        if (file.size == 0 && !(still_ours() && files_.append(path, "") && files_.flush(path)))
            return needs_attention(entry, cannotWrite);

        const auto bytes_came = [&] {
            entry.busy = entry.turns = 0;
            server_answered();
            entry.movedAt.reset();
            if (failures_ > 0) show(entry, State::Downloading);
            failures_ = 0;
            early_ = false;
        };
        const auto write = [&](const char* data, size_t size) {
            left = !may_write();
            if (left) return false;
            if (full) {
                bytes_came();
                left = sends = true;
                return false;
            }
            // The position is given each time: the file can be longer.
            if (!(canShorten ? files_.append(path, {data, size}) : files_.append_at(path, received.length(), {data, size}))) {
                diskFailed = true;
                return false;
            }
            received.add(data, size);
            arrived = true;
            bytes_came();
            uncounted_ += static_cast<uint32_t>(size);
            if (!started || uncounted_ >= mostUncounted) count_received();
            if (!std::exchange(started, true)) set_line(Line::Running);
            if (received.length() - part.position < saveEvery_) return true;
            return record(entry, i, received, diskFailed);
        };
        const auto sink = [&](const char* data, size_t size) {
            silent_ = 0;
            const bool more = write(data, size);
            heard_ = true;
            return more;
        };

        for (;;) {
            const Account account = account_();
            const std::string origin = origin_of(account.origin);
            const bool ours = origin == origin_now(entry);
            // The main loop finds out what to do about it.
            if (!ours || account.token.empty()) return false;
            if (failures_ == 0) {
                show(entry, State::Downloading);
                set_line(Line::Running);
            }
            networkBack_ = false;
            left = sends = started = false;
            const uint64_t before = received.length();  // the request starts there
            FetchEnd end = FetchEnd::SinkFailed;
            // An exception, which means that the memory is short.
            bool threw = false;
            try {
                Fetch request;
                request.url = file_address(origin, entry.item.rom.id, file.id, file.name);
                request.bearer = account.token;
                request.offset = received.length();
                request.expectedSize = file.size;
                request.validator = &part.validator;
                request.keepGoing = [this] { return going_in_silence(); };
                note_start(request);
                heardAt_ = lease_.now();
                heard_ = false;
                silent_ = 0;
                end = http_.fetch(request, sink);
                threw = end == FetchEnd::SinkFailed && !left;  // the sink's own
            } catch (const std::exception&) {
                threw = true;
            }
            silent_ = 0;
            if (uncounted_ > 0) count_received();
            if (broken_) return false;
            try {
                if (!diskFailed && !removed(entry)) record(entry, i, received, diskFailed);
            } catch (const std::exception&) {
                threw = true;
            }
            if (diskFailed) {
                if (canShorten) cut(path, part.position);
                return needs_attention(entry, about(place, cannotWrite));
            }
            if (broken_) return false;
            if (threw) {
                if (!going()) return false;
                wait_to_retry(entry, "", true);
                if (!going()) return false;
                continue;
            }
            if (sends) {
                full = false;
                if (!room_for(entry, i, nullptr)) return false;
                continue;
            }
            if (end == FetchEnd::Complete) {
                downloads_ += arrived;
                return true;
            }
            if (!going()) return false;

            if (end != FetchEnd::Offline && end != FetchEnd::BadCertificate && end != FetchEnd::Stopped) server_answered();
            switch (end) {
                case FetchEnd::Unauthorized:
                    refusedToken_ = account.token;
                    refusedAt_ = origin;
                    return false;
                case FetchEnd::Missing:
                    return needs_attention(entry, about(place, gone));
                case FetchEnd::Changed:
                    part = {};
                    return needs_attention(entry, about(place, changed));
                case FetchEnd::ServerBusy:
                case FetchEnd::Redirected:
                    if (++entry.busy >= busyTries && !try_others_first(entry, place)) return false;
                    wait_to_retry(entry, "");
                    break;
                case FetchEnd::BadCertificate:
                    wait_to_retry(entry, badCertificate);
                    break;
                case FetchEnd::Offline:
                    if (!asksWhoFailed) wait_to_retry(entry, "", true);
                    else if (!find_who_failed(entry, place, received.length() > before)) return false;
                    break;
                default:  // stopped for something that is over by now, such as a pause
                    break;
            }
            if (!going()) return false;
        }
    }

    void server_answered() {
        offline_ = 0;
        outage_ = false;
    }

    enum class Answer { Good, Other, None };
    // Asks the server for something small, without the token. Takes only a 2xx for Good.
    Answer ask_server(const std::string& origin) {
        Net net = Net::NoMemory;
        Reply reply;
        try {
            Request request;
            request.method = "GET";
            request.url = origin + "/api/heartbeat";
            request.keepGoing = [this] { return going(); };
            net = http_.send(request, reply);
        } catch (const std::exception&) {
            // The memory is short, which says nothing about the server.
        }
        if (net == Net::Offline || net == Net::BadCertificate) {
            outage_ = true;
            return Answer::None;
        }
        if (net == Net::Ok || net == Net::Redirected || net == Net::TooLarge) server_answered();
        return net == Net::Ok && reply.status >= 200 && reply.status < 300 ? Answer::Good : Answer::Other;
    }

    // After an attempt without an answer, or whose connection was lost. It is the game's fault only when the server answers
    // something else and no byte of the game came. When the network was away just before, it can have come back during the
    // question, so the game is tried once more first. Waits before the next attempt. False when the item can't go on now.
    bool find_who_failed(Entry& entry, const Place& place, bool brought) {
        show(entry, State::Waiting);
        set_line(Line::WaitingForNetwork);
        const bool again = brought || outage_;
        const Answer answer = ask_server(origin_now(entry));
        if (!going()) return false;
        if (answer == Answer::Good) {
            if (again) failures_ = 0;  // for the shortest wait
            else if (++entry.turns >= mostTurns) return give_up(entry, place);
            else move_to_end(entry, true);  // not saved: after a restart the turns begin again too
            // Also before another game: when the server can send none of them, they don't use up their turns within seconds.
            wait_to_retry(entry, "", false, Line::Running);
            return again;
        }
        const bool offline = answer == Answer::None;
        if (offline && ++offline_ == rejoinFailures) {
            offline_ = 0;
            if (rejoin_) rejoin_();
        }
        wait_to_retry(entry, "", offline);
        return true;
    }
    // After the last turn. The wait before the next game isn't this one's any more: the player can already resume it.
    bool give_up(Entry& entry, const Place& place) {
        needs_attention(entry, about(place, refused));
        on_file(entry, -1);
        set_current(nullptr);
        set_line(Line::Running);
        wait_longer(false, [&] { return next(origin_now(entry), &entry) != nullptr; });
        return false;
    }

    // Records everything received so far. The order matters: the record may only name bytes that are on the disk.
    bool record(Entry& entry, size_t i, const Sha1& received, bool& diskFailed) {
        Part& part = entry.parts[i];
        if (received.length() == part.position) return true;
        const Place& place = entry.item.place.files[i].second;
        if (!files_.flush(part_path(place))) {
            diskFailed = true;
            return false;
        }
        // It holds the last bytes themselves, and a licence is a key. Without it, a licence starts again after a stop.
        std::string hash = is_licence(place) ? "" : received.save();
        part.position = received.length();
        part.hash = std::move(hash);
        entry.failedOnce = false;
        return save();
    }

    // An item whose file at `place` the server keeps refusing. False when it no longer comes first.
    bool try_others_first(Entry& entry, const Place& place) {
        if (entry.movedAt && downloads_ > *entry.movedAt) return needs_attention(entry, about(place, refused));
        if (!next(origin_now(entry), &entry)) return true;
        entry.busy = 0;
        if (!entry.movedAt) entry.movedAt = downloads_;
        move_to_end(entry, true);
        save();
        return false;
    }
    // behind: for a turn or a busy server, so not when it is finished.
    void move_to_end(Entry& entry, bool behind) {
        const std::lock_guard<Lock> guard(lock_);
        entry.top = false;
        entry.behind = behind;
        const auto at = std::ranges::find_if(entries_, [&](const auto& other) { return other.get() == &entry; });
        std::rotate(at, at + 1, entries_.end());
    }

    bool check(Entry& entry, size_t i, const Sha1& received) {
        const auto& [file, place] = entry.item.place.files[i];
        Part& part = entry.parts[i];
        show(entry, State::Checking);
        std::atomic<bool> stop = !going();
        uint64_t shownAt = lastSecond_;
        const auto progress = [&](uint64_t checked) {
            stop = !going();
            if (shownAt == lastSecond_) return;  // for the player, once a second is enough
            shownAt = lastSecond_;
            const std::lock_guard<Lock> guard(lock_);
            entry.item.checked = checked;
        };
        const uint64_t time = otherTime_;
        const Verdict verdict = check_file(files_, part_path(place), file, place.check, received, &stop, progress);
        if (broken_) return false;
        switch (verdict) {
            case Verdict::Stopped:
                return false;
            case Verdict::Unreadable:
                return needs_attention(entry, about(place, cannotRead));
            case Verdict::Damaged:
                part = {};
                needs_attention(entry, about(place, damaged));
                if (!broken_) remove(part_path(place));
                return false;
            case Verdict::SizeOnly: {
                // The text about it is for the game. A zip has a checksum for what is in it.
                if (is_licence(place) || is_unpacked(place)) break;
                const std::lock_guard<Lock> guard(lock_);
                entry.item.sizeOnly = true;
                break;
            }
            case Verdict::Verified:
                break;
        }
        part.checked = true;
        part.hash = elsewhere(place.folder) ? received.save() : std::string();
        part.sureAt = time;
        part.validator = {};
        show(entry, State::Downloading);
        return save();
    }

    // The placement can't see what a .cue names. A disc with a missing track must not look ready.
    bool check_cues(Entry& entry) {
        std::vector<std::string> tracks;
        for (const auto& [file, place] : entry.item.place.files)
            if (!is_cue(place)) tracks.push_back(place.name);
        for (const auto& [file, place] : entry.item.place.files) {
            if (!is_cue(place)) continue;
            if (file.size > maxCueBytes) return needs_attention(entry, badCue);
            std::string text(file.size, '\0');
            size_t got = 0;
            if (files_.read(part_path(place), 0, text.data(), text.size(), got) != FileResult::Ok || got != text.size())
                return needs_attention(entry, cannotRead);
            if (!cue_matches(text, tracks)) return needs_attention(entry, badCue);
        }
        return true;
    }

    // ---- Unpacking. What it makes is in `games` and in the record before it is on the drive, and is thrown away and made
    // again after an interruption. These return false when the item can't go on now, and have said why.

    using PlacedFiles = std::vector<std::pair<RomFile, Place>>;
    struct Source {
        size_t zip, game;  // indexes in item.place.files and games
        ZipEntry entry;
        bool largest;  // of all in the zip, so the one that RomM's hashes are of
    };

    // Only on a PSP: so that after a power cut its log shows whether the download went on from the record.
    void note_start([[maybe_unused]] const Fetch& request) const {
#ifdef RB_PSP
        if (!unpacking_.log) return;
        unpacking_.log("download request goes on from KB:", static_cast<long long>(request.offset / 1024));
        unpacking_.log("of a file of KB:", static_cast<long long>(request.expectedSize / 1024));
#endif
    }
    bool keep_zips() const { return unpacking_.keepZips && unpacking_.keepZips(); }

    bool unpack_all(Entry& entry) {
        if (!has_zip(entry.item)) return true;
        show(entry, State::Unpacking);
        set_line(Line::Running);
        on_file(entry, -1);
        if (!forget_games(entry)) return needs_attention(entry, cannotWrite);
        PlacedFiles games;
        std::vector<Source> sources;
        if (!find_games(entry, games, sources) || !games_fit(entry, games, sources)) return false;
        std::vector<Part> parts(games.size());
        for (size_t i = 0; i < games.size(); ++i)
            for (size_t own = 0; own < entry.parts.size(); ++own)
                if (same_path(games[i].second, entry.item.place.files[own].second)) parts[i] = entry.parts[own];
        // Asked again, because another item can have been added since. From now on that one sees these names.
        const bool taken = [&] {
            const std::lock_guard<Lock> guard(lock_);
            if (others_have(entry, games)) return true;
            entry.games.swap(games);
            entry.gameParts.swap(parts);
            return false;
        }();
        if (taken) return needs_attention(entry, sameFile);
        if (!save()) return false;

        uint64_t work = 0, done = 0;
        for (const Source& source : sources) work += source.entry.size * 2;  // written, and read again
        for (const Source& source : sources) {
            {
                const std::lock_guard<Lock> guard(lock_);
                entry.item.file = static_cast<int>(source.zip);
                entry.item.unpackWork = work;
            }
            if (!unpack_one(entry, source, done)) return false;
            done += source.entry.size * 2;
        }
        return going();
    }

    // Deletes what was unpacked. The item's own files stay, although some are among the games.
    bool forget_games(Entry& entry) {
        for (const auto& [file, place] : entry.games)
            if (!among(entry.item.place.files, place) && !remove(part_path(place))) return false;
        const std::lock_guard<Lock> guard(lock_);
        entry.games.clear();
        entry.gameParts.clear();
        return true;
    }
    bool cannot_unpack(Entry& entry, std::string_view reason) {
        if (broken_) return false;
        (void)forget_games(entry);  // when it fails they stay in the record
        return needs_attention(entry, reason);
    }

    // After anything but Ok from the zip with this index.
    bool zip_failed(Entry& entry, size_t i, Zip result, const char* unsupported) {
        if (broken_ || result == Zip::Stopped) return false;
        const std::string path = part_path(entry.item.place.files[i].second);
        uint64_t size = 0;
        const bool gone = result == Zip::Unreadable && files_.size(path, size) == FileResult::Missing;
        if (result == Zip::Unsupported) return cannot_unpack(entry, unsupported);
        if (result != Zip::Damaged && !gone) return cannot_unpack(entry, result == Zip::NotSaved ? cannotWrite : cannotRead);
        // The first time it is downloaded again: the item stays the next one of the queue.
        const bool again = !entry.parts[i].again;
        if (!forget_games(entry)) return needs_attention(entry, cannotWrite);
        entry.parts[i] = {.again = again};
        recount(entry);
        if (again) save();
        else needs_attention(entry, badZip);
        if (!broken_) remove(path);  // only now, as in prepare
        return false;
    }

    // Reads the zips. games: all that get their names in the end, sources: those of them that come out of a zip.
    bool find_games(Entry& entry, PlacedFiles& games, std::vector<Source>& sources) {
        uint64_t bytes = 0;
        for (size_t i = 0; i < entry.parts.size(); ++i) {
            const auto& [file, place] = entry.item.place.files[i];
            if (!is_unpacked(place)) {
                games.emplace_back(file, place);
                continue;
            }
            const std::string path = part_path(place);
            std::vector<ZipEntry> entries;
            if (const Zip listed = list_zip(files_, path, entries); listed != Zip::Ok) return zip_failed(entry, i, listed, splitZip);
            std::vector<std::string> names;
            for (ZipEntry& one : entries) names.push_back(std::move(one.name));
            std::vector<Unpacked> chosen;
            if (const std::string why = choose_games(entry.item.rom.platformSlug, place, names, chosen); !why.empty())
                return cannot_unpack(entry, why);
            const auto largest = std::ranges::max_element(entries, {}, &ZipEntry::size);
            std::vector<std::string> tracks;
            for (const Unpacked& game : chosen) {
                const ZipEntry& one = entries[game.entry];
                if (one.method != 0 && one.method != 8) return cannot_unpack(entry, one.method == 99 ? lockedZip : otherZip);
                if (one.size > std::min(mostUnpacked - bytes, largestFile)) return cannot_unpack(entry, largeZip);
                bytes += one.size;
                Place to{place.gameFolder, game.name, Check::SizeOnly};
                // The last one has the zip's name. The others are tracks, and keep the names that the .cue has for them.
                if (&game == &chosen.back() && !use_spelling_there(to)) return cannot_unpack(entry, cannotRead);
                if (is_cue(to)) {
                    if (!cue_fits(entry, i, one, tracks)) return false;
                } else {
                    tracks.push_back(game.name);
                }
                if (among(games, to)) return cannot_unpack(entry, sameInZips);
                RomFile made{};
                made.id = file.id;
                made.name = to.name;
                made.size = one.size;
                sources.push_back({i, games.size(), one, &one == &*largest});
                games.emplace_back(std::move(made), to);
            }
        }
        return true;
    }

    // A game that is there can have its ending in capitals. The new one gets that name too, so that it replaces that game and
    // doesn't stand beside it. False when the drive can't be read.
    bool use_spelling_there(Place& place) {
        if (files_.exists(final_path(place))) return true;
        std::vector<std::string> names;
        if (files_.list(place.folder, names) == FileResult::Failed) return false;
        const auto found = std::ranges::find(names, place.name, with_small_ending);
        if (found != names.end()) place.name = *found;
        return true;
    }

    // Looked at before gigabytes are written.
    bool cue_fits(Entry& entry, size_t zip, const ZipEntry& cue, const std::vector<std::string>& tracks) {
        if (cue.size > maxCueBytes) return cannot_unpack(entry, badCue);
        std::string text;
        const auto sink = [&](std::string_view data) {
            text += data;
            return true;
        };
        const Zip result = unpack(files_, part_path(entry.item.place.files[zip].second), cue, sink, [this](uint64_t) { return going(); });
        if (result != Zip::Ok) return zip_failed(entry, zip, result, lockedZip);
        return cue_matches(text, tracks) || cannot_unpack(entry, badCue);
    }

    // Whether the games can be written, and get their names later.
    bool games_fit(Entry& entry, const PlacedFiles& games, const std::vector<Source>& sources) {
        const bool taken = [&] {
            const std::lock_guard<Lock> guard(lock_);
            return others_have(entry, games);
        }();
        if (taken) return needs_attention(entry, sameFile);
        std::vector<bool> old;
        if (!own_tracks(entry, games, sources) || !names_free(entry, games, old)) return false;
        uint64_t needed = 0;
        for (const Source& source : sources) needed += source.entry.size;
        return make_room(entry, part_path(games.front().second), needed, needed);  // the zip is here, so the server isn't asked
    }

    // The names of a disc's tracks weren't known when the items were added. Needs lock_ held, and no memory.
    bool others_have(const Entry& entry, const PlacedFiles& games) const {
        return std::ranges::any_of(entries_, [&](const auto& other) {
            if (other.get() == &entry || other->clash) return false;
            if (other->item.state == State::Ready && !old_left(*other)) return false;  // also when it was removed: its games stay
            return any_place(*other, [&](const Place& place) {
                return std::ranges::any_of(games, [&](const auto& game) { return same_file(game.second, place); });
            });
        });
    }

    // Tracks keep the names from the zip, which can be as plain as "Track 01.bin". One that is there already may only be
    // replaced when it belongs to the same game, so when that one's .cue names it.
    bool own_tracks(Entry& entry, const PlacedFiles& games, const std::vector<Source>& sources) {
        for (const Source& cue : sources) {
            const Place& place = games[cue.game].second;
            if (!is_cue(place)) continue;
            std::string text;
            uint64_t size = 0;
            if (look_at(final_path(place), size) == There::File && size <= maxCueBytes) {
                text.resize(size);
                size_t got = 0;
                if (files_.read(final_path(place), 0, text.data(), text.size(), got) != FileResult::Ok)
                    return needs_attention(entry, cannotRead);
                text.resize(got);
            }
            const std::vector<std::string> named = cue_tracks(text);
            for (const Source& track : sources) {
                const Place& to = games[track.game].second;
                if (track.zip == cue.zip && track.game != cue.game && !std::ranges::contains(named, to.name) &&
                    look_at(final_path(to), size) == There::File)
                    return needs_attention(entry, foreignTrack);
            }
        }
        return true;
    }

    // before: the work done for the games before it.
    bool unpack_one(Entry& entry, const Source& source, uint64_t before) {
        const auto& [made, place] = entry.games[source.game];
        const auto& [zip, zipPlace] = entry.item.place.files[source.zip];
        const std::string path = part_path(place);
        if (!remove(path) || !still_ours() || !files_.append(path, "")) return cannot_unpack(entry, cannotWrite);

        uint64_t shownAt = 0;
        const auto progress = [&](uint64_t bytes) {
            const bool goes = going();
            if (shownAt == lastSecond_) return goes;
            shownAt = lastSecond_;
            const std::lock_guard<Lock> guard(lock_);
            entry.item.checked = before + bytes;
            return goes;
        };
        const bool needsMd5 = source.largest && zip.sha1.empty() && !zip.md5.empty();
        Sha1 written;
        Md5 md5;
        uint64_t unflushed = 0;
        const auto sink = [&](std::string_view data) {
            // Asked again because saving a change can block.
            if (!still_ours() || !files_.append(path, data)) return false;
            written.add(data.data(), data.size());
            if (needsMd5) md5.add(data.data(), data.size());
            unflushed += data.size();
            if (unflushed < saveEvery_) return true;
            unflushed = 0;
            return files_.flush(path);
        };
        const Zip result = unpack(files_, part_path(zipPlace), source.entry, sink, progress);
        if (result != Zip::Ok) return zip_failed(entry, source.zip, result, lockedZip);
        if (!still_ours() || !files_.flush(path)) return cannot_unpack(entry, cannotWrite);

        // The zip can go only when the drive has the same bytes.
        std::atomic<bool> stop = false;
        const uint64_t time = otherTime_;
        const Verdict verdict = check_file(files_, path, made, Check::SizeOnly, written, &stop,
                                           [&](uint64_t bytes) { stop = !progress(made.size + bytes); });
        if (broken_ || verdict == Verdict::Stopped) return false;
        if (verdict == Verdict::Unreadable) return cannot_unpack(entry, cannotRead);
        if (verdict == Verdict::Damaged) return cannot_unpack(entry, cannotWrite);
        compare_with_romm(source, zip, written, md5);
        Part& part = entry.gameParts[source.game];
        part.position = made.size;
        part.checked = true;
        if (elsewhere(place.folder)) part.hash = written.save();
        part.sureAt = time;
        return true;
    }

    // RomM's hash can be of an older zip, or of another file when two are equally large. The zip's own CRC was right.
    void compare_with_romm(const Source& source, const RomFile& zip, const Sha1& written, const Md5& md5) {
        if (!source.largest || (zip.sha1.empty() && zip.md5.empty()) || !unpacking_.log) return;
        const auto sha1 = written.done();
        const bool same = zip.sha1.empty() ? hex(md5.done().data(), 16) == zip.md5 : hex(sha1.data(), sha1.size()) == zip.sha1;
        if (!same) unpacking_.log("CRC right but not RomM's hash, unpacked files:", 1);
    }

    // The zips that stay become files to be named too. It is recorded together with Placing.
    void keep_or_not(Entry& entry) {
        if (!has_zip(entry.item) || !keep_zips()) return;
        auto games = entry.games;
        auto parts = entry.gameParts;
        for (size_t i = 0; i < entry.parts.size(); ++i) {
            if (!is_unpacked(entry.item.place.files[i].second)) continue;
            games.push_back(entry.item.place.files[i]);
            parts.push_back(entry.parts[i]);
        }
        const std::lock_guard<Lock> guard(lock_);
        entry.games.swap(games);
        entry.gameParts.swap(parts);
    }

    // The only place that deletes the zip of a finished game. It still has its .part name.
    bool delete_zips(Entry& entry) {
        bool any = false;
        for (size_t i = 0; i < entry.parts.size(); ++i) {
            if (!zip_left(entry, i) || !remove(part_path(entry.item.place.files[i].second))) continue;
            entry.parts[i] = {};
            any = true;
        }
        return any;
    }

    // ---- Giving the files their names. A power loss can come between any two calls.

    // Where the three names of one file stand.
    struct Names {
        There part, final, old;
        bool known;  // false when one of them can't be looked at: then nothing may be concluded
        // The final name is certainly the new file's: it had its .part name when Placing was recorded.
        bool placed;
        bool foreign = false;  // the new file isn't the one that was checked: another drive has come
    };
    // back: to undo the renaming. Then it doesn't matter what a .part file is.
    Names look(Entry& entry, size_t i, bool back = false) {
        const auto& [file, place] = targets(entry).files[i];
        Part& part = targets(entry).parts[i];
        const bool hadOld = part.hadOld;
        uint64_t other = 0, size = 0;
        Names names{look_at(part_path(place), other), look_at(final_path(place), size),
                    is_licence(place) ? There::No : look_at(old_path(place), other), false, false};  // it has no .old
        names.known = names.part != There::Unknown && names.final != There::Unknown && names.old != There::Unknown;
        names.placed = names.known && names.part == There::No && names.final == There::File && size == file.size &&
                       (names.old == There::File || !hadOld);
        if (names.known && elsewhere(place.folder) && (names.placed || (names.part == There::File && !back))) {
            const std::optional<bool> same = sure(entry, file, part, names.placed ? final_path(place) : part_path(place));
            names.known = same.has_value();
            names.foreign = same == false;
            names.placed = names.placed && same == true;
        }
        return names;
    }

    // Whether somebody else's licence has the final name, so that the item's own has to be dropped.
    static bool already_there(Entry& entry, size_t i, const Names& names) {
        return is_licence(targets(entry).files[i].second) &&
               (targets(entry).parts[i].hadOld || (names.part == There::File && names.final == There::File));
    }

    void place(Entry& entry) {
        if (entry.stage == Stage::Fetching) {
            keep_or_not(entry);
            const auto [files, parts] = targets(entry);
            std::vector<bool> old;
            if (!names_free(entry, files, old)) {
                if (!broken_ && has_zip(entry.item) && forget_games(entry)) save();
                return;
            }
            for (size_t i = 0; i < parts.size(); ++i) parts[i].hadOld = old[i];
            entry.stage = Stage::Placing;
            if (!save()) return;
        }
        heldUp_ = false;
        const std::string problem = move_all(entry);
        // Held up, it stays half renamed: undoing that would need the same reading.
        if (broken_ || heldUp_ || (canLoseDrive && leaving_ && !problem.empty())) return;
        if (!problem.empty()) {
            if (put_back(entry)) {
                forget_lost_parts(entry);
                (void)forget_games(entry);
            }
            if (!broken_ && !heldUp_) needs_attention(entry, problem);
            return;
        }
        // The record says Ready with it. The player sees that only once it is saved: until then the record says Placing, and
        // removing the item would delete the new files. When this fails, the next run tries again.
        entry.stage = Stage::Placed;
        if constexpr (canLoseDrive)
            for (std::vector<Part>* parts : {&entry.parts, &entry.gameParts})
                for (Part& part : *parts) part.hash.clear();
        note_replaced(entry);
        if constexpr (canMakeRoom) forget_replaced(entry);
        move_to_end(entry, false);  // so the record says which one finished last. The others keep their order
        if (!save()) return;
        {
            const std::lock_guard<Lock> guard(lock_);
            entry.item.state = State::Ready;
            entry.item.reason.clear();
            count(entry);
            end_deletions();
        }
        (void)delete_old(entry);
    }

    // For finished_in: a game that was replaced doesn't come back when the one that finished last is removed. Needs no memory.
    void note_replaced(const Entry& entry) {
        const std::lock_guard<Lock> guard(lock_);
        const PlacedFiles& mine = has_zip(entry.item) ? entry.games : entry.item.place.files;
        const auto is_mine = [&](std::string_view folder, std::string_view name) {
            return std::ranges::any_of(
                mine, [&](const auto& file) { return file.second.folder == folder && same_text(file.second.name, name); });
        };
        std::erase_if(cleared_, [&](const Cleared& one) { return is_mine(one.folder, one.game.name); });
        for (const auto& other : entries_) {
            if (other.get() == &entry || other->stage != Stage::Placed) continue;
            const auto [files, parts] = targets(*other);
            for (size_t i = 0; i < files.size(); ++i)
                if (is_mine(files[i].second.folder, files[i].second.name)) parts[i].replaced = true;
        }
    }

    // Returns the problem, or an empty text. The old files go first and the .cue leaves first and comes last, so a .cue
    // never stands beside tracks of the other version.
    std::string move_all(Entry& entry) {
        const auto [files, parts] = targets(entry);
        for (size_t i = files.size(); i-- > 0;) {
            const Place& place = files[i].second;
            const Names names = look(entry, i);
            if (!names.known) return about(place, cannotRead);
            if (names.placed) continue;
            if (already_there(entry, i, names)) {
                if (!drop(entry, i)) return "Licence: " + std::string(cannotWrite);
                continue;
            }
            if (names.part != There::File || names.foreign) return about(place, damaged);
            if (names.final == There::Folder) return about(place, folderInTheWay);
            const bool final = names.final == There::File, old = names.old != There::No;
            if (final && !parts[i].hadOld) return alreadyThere;
            if (final && old) return oldInTheWay;
            if (final && !rename(final_path(place), old_path(place))) return cannotWrite;
            if (!final && !old && parts[i].hadOld) {
                // Somebody deleted it. Without this, the new file could be taken for it later.
                parts[i].hadOld = false;
                if (!save()) return cannotWrite;
            }
        }
        for (size_t i = 0; i < files.size();) {
            const Place place = files[i].second;  // a copy: drop takes the original away
            const Names names = look(entry, i);
            if (!names.known) return about(place, cannotRead);
            if (names.foreign) return about(place, damaged);
            if (names.placed || (!already_there(entry, i, names) && rename(part_path(place), final_path(place)))) {
                ++i;
                continue;
            }
            // A licence can have come there since the last look.
            if (!already_there(entry, i, look(entry, i)) || !drop(entry, i)) return about(place, cannotWrite);
        }
        return {};
    }

    // Undoes move_all. False when some file couldn't be put back; then the item stays in Placing and it is tried again.
    bool put_back(Entry& entry) {
        const auto [files, parts] = targets(entry);
        for (size_t i = files.size(); i-- > 0;) {
            const Names names = look(entry, i, true);
            if (!names.known) return false;
            if (names.placed && !rename(final_path(files[i].second), part_path(files[i].second))) return false;
        }
        for (size_t i = 0; i < files.size(); ++i) {
            const Names names = look(entry, i, true);
            if (!names.known) return false;
            if (parts[i].hadOld && names.old == There::File && names.final == There::No &&
                !rename(old_path(files[i].second), final_path(files[i].second)))
                return false;
        }
        for (Part& part : parts) part.hadOld = false;
        entry.stage = Stage::Fetching;
        return save();
    }

    // So that the item doesn't count bytes that are gone.
    void forget_lost_parts(Entry& entry) {
        if (has_zip(entry.item)) return;  // the next attempt looks at them
        for (size_t i = 0; i < entry.parts.size(); ++i) {
            const Names names = look(entry, i);
            if (names.part == There::No || names.foreign) entry.parts[i] = {};
        }
    }

    // Every new file has its name by now. Deletes the old ones, and the zips. False when one is left.
    bool delete_old(Entry& entry) {
        const auto [files, parts] = targets(entry);
        bool any = delete_zips(entry);
        for (size_t i = 0; i < parts.size(); ++i) {
            bool& hadOld = parts[i].hadOld;
            if (!hadOld || !remove(old_path(files[i].second))) continue;
            hadOld = false;
            any = true;
        }
        return (!any || save()) && !old_left(entry);
    }

    bool rename(const std::string& from, const std::string& to) { return still_ours() && files_.rename(from, to); }
    bool remove(const std::string& path) { return still_ours() && files_.remove(path); }
    bool cut(const std::string& path, uint64_t bytes) { return still_ours() && files_.truncate(path, bytes); }

    Files& files_;
    Http& http_;
    Lease& lease_;
    const std::function<Account()> account_;
    const std::function<void(int)> wait_;
    const uint64_t saveEvery_;
    const Unpacking unpacking_;
    std::function<void()> rejoin_;  // set before the first run
    const std::string queuePath_ = std::string(data_folder()) + "/queue.tsv";
    const std::string installIdPath_ = install_id_path();
    std::atomic<bool> networkBack_ = false;  // since the last attempt began
    std::atomic<int> silent_ = 0;            // as Item::silent
    // Bytes that arrived for the current file since its item was last changed, so that not each block needs the lock. Goes back
    // to 0 only with lock_ held.
    std::atomic<uint32_t> uncounted_ = 0;
    std::atomic<int> nextTry_ = 0;           // seconds

    mutable Lock lock_;
    Entries entries_;
    std::vector<Change> changes_;  // not in queue.tsv yet
    std::vector<Cleared> cleared_;  // in the order in which they finished, without those whose name another item has got since
    std::vector<Deletion> deletions_;  // the games that the player ticked, in their order. Empty without canMakeRoom
    // With canDeleteGames: what the player deletes, in this order, and what became of those before.
    std::vector<GameToDelete> toDelete_;
    std::vector<DeletedGame> deleted_;
    bool changed_ = false;  // by the player, since the last run began
    // Whether the current item can have been paused or removed since dropped last looked. Set with lock_ held, read without it.
    std::atomic<bool> playerActed_ = true;
    bool allPaused_ = false;
    bool away_ = false;  // the drive with the queue was out when run last looked
    Line line_ = Line::Idle;

    // Of run's thread.
    const std::atomic<bool>* stop_ = nullptr;
    bool leaving_ = false;  // stop, or the other owner asked
    bool broken_ = false;   // the lease is lost or queue.tsv can't be written: change nothing more
    bool saveFailed_ = false;  // it was queue.tsv
    // With canLoseDrive. driveId_: what is in install_id's file, which is the same as long as the drive is. Empty: not known.
    std::string driveId_;
    bool noId_ = false;       // the file was missing
    bool neverSure_ = false;  // the drive was out and has no id, so whatever is there now can be another one
    bool driveGone_ = false;  // at the last look
    // The drive of games that isn't the app's. otherTime_ goes on whenever it is out or fails.
    bool otherGone_ = false;
    std::string otherPath_;
    uint64_t otherTime_ = 1;
    bool deletionsLeft_ = false;  // a drive was out or failed, so deletions can have been left started
    bool heldUp_ = false;         // see sure
    bool removing_ = false;       // sure works for the removal of an item
    bool soon_ = false;  // next has left out an item that is tried again in a moment
    uint64_t lookedAt_ = 0;   // when still_ours last looked
    bool resting_ = false;  // all is done but what failed. That waits for pause_ more runs
    int pause_ = 0, failedRuns_ = 0;  // failedRuns_: in a row, up to quickRuns
    Account known_;  // the last one that work or has_news saw
    uint64_t lastSecond_ = 0;  // when going last looked for changes and at queue.ask
    uint64_t heardAt_ = 0;  // when the server sent the last bytes, later by the time spent at the drive since
    bool heard_ = false;     // it sent some since the last question, so heardAt_ is still to be set
    Entry* current_ = nullptr;
    State shown_ = State::Waiting;  // the last state given to show
    bool early_ = false;  // the last wait ended because the network was back
    int failures_ = 0;  // in a row, without a byte in between
    // Both also over several runs. offline_: failures of the network since the server's last answer or the last rejoin_.
    int offline_ = 0;
    bool outage_ = false;  // since the server's last answer, a question to it got none
    uint64_t downloads_ = 0;  // files completed with bytes from the server, not from the disk
    std::string refusedToken_, refusedAt_;  // and the address of the server that did
};

Queue::Queue(Files& files, Http& http, Lease& lease, std::function<Account()> account,
             std::function<void(int seconds)> wait, uint64_t saveEvery, Unpacking unpacking)
    : work_(std::make_unique<Work>(files, http, lease, std::move(account), std::move(wait), saveEvery, std::move(unpacking))) {}
Queue::~Queue() = default;

bool Queue::ready() const { return work_->ready(); }
void Queue::add(std::vector<Item> items) {
    if (ready()) work_->add(std::move(items), {});
}
std::vector<Deletion> Queue::deletions() const { return ready() ? work_->deletions() : std::vector<Deletion>(); }
void Queue::add(std::vector<Item> items, std::vector<Deletion> deletions) {
    if (ready()) work_->add(std::move(items), std::move(deletions));
}
void Queue::delete_games(std::vector<GameToDelete> games) {
    if (canDeleteGames && ready()) work_->delete_games(std::move(games));
}
std::vector<DeletedGame> Queue::take_deleted() { return ready() ? work_->take_deleted() : std::vector<DeletedGame>(); }
std::vector<PlacedFile> Queue::placed() const { return ready() ? work_->placed() : std::vector<PlacedFile>(); }
void Queue::pause(std::string_view id) {
    if (ready()) work_->change({Change::Pause, std::string(id), {}});
}
void Queue::pause_all() {
    if (ready()) work_->change({Change::PauseAll, {}, {}});
}
void Queue::resume_all() {
    if (ready()) work_->change({Change::ResumeAll, {}, {}});
}
void Queue::resume(std::string_view id) {
    if (ready()) work_->change({Change::Resume, std::string(id), {}});
}
void Queue::remove(std::string_view id) {
    if (ready()) work_->change({Change::Remove, std::string(id), {}});
}
void Queue::clear_finished(std::set<std::string> ids) {
    if (ready()) work_->clear_finished(std::move(ids));
}
void Queue::move_server(const std::string& from, const std::string& to) {
    if (!ready() || from.empty() || to.empty()) return;
    Change moved{Change::Move, from, {}};
    moved.item.origin = to;
    work_->change(std::move(moved));
}
void Queue::network_back() {
    if (ready()) work_->network_back();
}
void Queue::to_top(std::string_view id) {
    if (ready()) work_->change({Change::Top, std::string(id), {}});
}
void Queue::on_rejoin(std::function<void()> rejoin) {
    if (ready()) work_->on_rejoin(std::move(rejoin));
}
std::vector<Item> Queue::items() const { return ready() ? work_->items() : std::vector<Item>(); }
std::vector<Finished> Queue::finished_in([[maybe_unused]] std::string_view folder) const {
    return ready() ? work_->finished_in(folder) : std::vector<Finished>();
}
Line Queue::line() const { return ready() ? work_->line() : Line::Idle; }
int Queue::next_try() const { return ready() ? work_->next_try() : 0; }
bool Queue::drive_out() const { return ready() && work_->drive_out(); }
bool Queue::saved() const { return !ready() || work_->saved(); }
void Queue::run(const std::atomic<bool>& stop) {
    if (ready()) work_->run(stop);
}

}  // namespace rb

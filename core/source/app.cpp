#include "rb/app.hpp"

#include "app_text.hpp"
#include "folder_page.hpp"
#include "game_page.hpp"
#include "job_time.hpp"
#include "library.hpp"
#include "lock.hpp"
#include "making_room.hpp"
#include "options_card.hpp"
#include "options_page.hpp"
#include "own_page.hpp"
#include "page.hpp"
#include "place_names.hpp"
#include "psp_text.hpp"
#include "rb/account.hpp"
#include "rb/batch.hpp"
#include "rb/name.hpp"
#include "rb/places.hpp"
#include "rb/queue.hpp"
#include "rb/romm.hpp"
#include "rb/room.hpp"
#include "rb/url.hpp"
#include "room_page.hpp"
#include "sfo.hpp"
#include "text.hpp"

#include <algorithm>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <tuple>

namespace rb {
namespace {

// A choice of the player with its own small file, which holds one of these lines. Anything else there, or no file, means
// the first one.
template <typename Value>
struct Remembered {
    const std::string path;
    const std::vector<std::pair<Value, std::string_view>> lines;
    Value value = {};
    bool toWrite = false;  // value isn't on the drive yet
    bool known = false;    // what the file says was read, or the player has chosen since
};
constexpr uint64_t saveEvery = 64ull << 20;  // see Queue
constexpr int listStep = 5;            // rows, for L1 and R1
constexpr size_t iconsKept = 16;
constexpr size_t coversKept = sideMenu ? 24 : 6;  // a PSP shows one at a time, and has little memory for them
constexpr size_t namesShown = 5;        // of a question that is longer than one page, below its message
constexpr size_t downloadsShown = 5;    // on a PSP, because each has two lines; one less below a message
constexpr uint64_t speedSeconds = 10;   // the speed shown is the average of this time
constexpr uint64_t checkSeconds = 3;    // so long the speed of a check says too little
constexpr int stallSeconds = 10;        // without a byte
constexpr uint64_t shortGap = 3;      // seconds. Bytes that come further apart mean that the network stalled
constexpr uint64_t sureSeconds = 3;     // so long a download takes at least until its speed says something about the next ones
constexpr uint64_t serverSeconds = 10;  // between two tries to get the server's games for making room

static_assert(gamesShown == coverShape.shown && listShape.shown <= gamesShown);

// The first five are what the menu's Home shows. Downloads and Settings take their place, and Sort, a card over Games,
// Options, a card over Downloads, Summary, Own and Question open on top of all, in this order. Own is the last one of
// own_, which has its own Page.
enum class Screen { Address, Pairing, Home, Games, Game, Downloads, Settings, Sort, Options, Summary, Own, Question };
constexpr size_t screenCount = 12;

// The menu, in its order. A PSP has these as tabs.
enum class MenuPlace { Home, Downloads, Settings };
constexpr struct {
    MenuPlace place;
    const char* text;
} menuPlaces[] = {{MenuPlace::Home, "Home"}, {MenuPlace::Downloads, "Downloads"}, {MenuPlace::Settings, "Settings"}};

struct Console {
    Platform platform;
    std::string why;  // why its games can't be downloaded; empty when they can
    // For Tile::icon. Consoles for which the server is asked the same have the same one.
    std::string icon() const { return platform.slug + "/" + platform.folder; }
};

struct Pairing {
    std::string origin;
    PairCode code;
    int interval = 0;
    uint64_t age = 0, sinceAnswer = 0;  // seconds
    bool asking = false;
};

enum class From { Selection, GamePage, Licence, Retry };
// What starting some games would do, for the player to agree with.
struct Offer {
    From from = From::Selection;
    std::string origin = {};
    BatchPlan keep = {}, replace = {};  // replace is empty when no game is there already
    std::vector<std::string> queued = {};
    std::string retried = {};  // the id of the item it is for, with From::Retry
    std::vector<std::string> added = {};  // the ids that the queue has taken already
    bool remind = false, replacing = false;
#ifdef RB_PSP
    std::shared_ptr<const std::pair<RoomWish, RoomNow>> room = {};  // when it doesn't fit
#else
    // All of keep and of replace, also what doesn't fit. Null when all of it does.
    std::shared_ptr<const RoomWish> keepRoom = {}, replaceRoom = {};
    const std::shared_ptr<const RoomWish>& wish() const { return replacing ? replaceRoom : keepRoom; }
#endif

    BatchPlan& plan() { return replacing ? replace : keep; }
    const BatchPlan& plan() const { return replacing ? replace : keep; }
    // Whether all of it can start.
    bool clear() const {
        const BatchPlan& now = replacing ? replace : keep;
        return (replacing || keep.existing.empty()) && now.noSpace.empty() && now.unsupported.empty() && now.nameClash.empty() &&
               queued.empty();
    }
};

// What was open under Home when a game's page was opened from Downloads. It comes back when that page closes, or when the
// player goes to Home.
struct UnderGame {
    Screen screen;
    Page page;  // of Screen::Game, and what belongs to it
    Game game;
    std::vector<GameRow> gameRows;
    std::string gameNote;
    std::optional<Offer> offer;  // see offerThere_
    std::optional<MenuPlace> downloadsFrom;
    std::string id;       // of the item whose page it is
    bool loaded = false;  // the page has what the server says
};

std::string trimmed(std::string_view text) {
    const size_t start = text.find_first_not_of(" \t\r\n");
    return start == text.npos ? "" : std::string(text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1));
}

uint64_t size_of(const Placement& placed) {
    uint64_t bytes = 0;
    for (const auto& [file, place] : placed.files) bytes += file.size;
    return bytes;
}

#ifndef RB_PSP
// Whether the player may leave this file out of its game when there are several like it.
bool can_leave_out(const Place& place) { return place.check == Check::Package || is_licence(place); }
bool has_choice(const Placement& placed) {
    return std::ranges::count_if(placed.files, [](const auto& file) { return can_leave_out(file.second); }) > 1;
}
#endif

// Whether the queue would download the same bytes to the same place again.
// anyFolder: or to another folder, because the player has changed those since.
bool same_files(const Placement& a, const Placement& b, bool anyFolder) {
    return std::ranges::equal(a.files, b.files, [anyFolder](const auto& x, const auto& y) {
        return x.first.id == y.first.id && x.first.name == y.first.name && x.first.size == y.first.size &&
               x.first.updatedAt == y.first.updatedAt && x.second.name == y.second.name &&
               (anyFolder || (x.second.folder == y.second.folder && x.second.gameFolder == y.second.gameFolder));
    });
}

// Without what the player left out when the item was queued. When none of its packages is found again, that can't be told.
void keep_chosen_files(const Item& item, Rom& fresh) {
    std::set<int> chosen;
    for (const auto& [file, place] : item.place.files) chosen.insert(file.id);
    const auto wanted = [&](const RomFile& file) { return chosen.contains(file.id); };
    if (fresh.platformSlug != "ps3" || chosen.empty() ||
        static_cast<size_t>(std::ranges::count_if(fresh.files, wanted)) != chosen.size()) {
        // Some have gone or have a new number. A package or licence that wasn't queued must not come along.
        const auto ends = [](const RomFile& file, std::string_view ending) { return lower(file.name).ends_with(ending); };
        const auto queued = [&](const RomFile& file) {
            return wanted(file) || std::ranges::any_of(item.place.files, [&](const auto& was) {
                       return was.first.name == file.name && was.first.folder == file.folder;
                   });
        };
        const std::string_view main = is_licence_only(item) ? ".rap" : ".pkg";
        const bool found = std::ranges::any_of(fresh.files, [&](const RomFile& file) {
            return ends(file, main) && queued(file);
        });
        for (RomFile& file : fresh.files) {
            const bool choice = ends(file, ".pkg") || ends(file, ".rap");
            file.leftOut = found ? choice && !queued(file) : is_licence_only(item) && !ends(file, main);
        }
        return;
    }
    for (RomFile& file : fresh.files) file.leftOut = !wanted(file);
}

// A part of a list, for the Jobs thread to load.
struct WantedPart {
    int visit = 0, networkReturns = 0;  // listVisit_ and networkReturns_ when it was asked for
    int first = 0;
    RomQuery query = {};
};

struct PictureFile {
    std::string file;     // empty when there is none
    bool failed = false;  // it can be there after all, when the server is asked again
};

struct ReadPart {
    std::vector<std::optional<Rom>> roms;  // one for each place, as far as the list goes
    int total = 0;
    std::vector<Letter> letters;
};
// When it is too large for one reply, or for the memory, it comes in smaller ones. One game that can't be read by itself
// leaves its place empty. No value when stillWanted, asked before each request but the first, says no.
std::optional<Api> read_games(Romm& romm, const WantedPart& part, const std::function<bool()>& stillWanted, ReadPart& read) {
    int limit = GameList::perLoad, failedEnd = 0;  // failedEnd: of the last request that was too large
    RomQuery query = part.query;
    bool leftOut = false;
    for (int at = part.first, end = part.first + GameList::perLoad; at < end;) {
        if ((at > part.first || failedEnd > 0) && !stillWanted()) return {};
        RomPage page;
        const Api api = romm.roms(query, at, limit, page);
        if ((api == Api::BadReply || api == Api::NoMemory) && limit > 1) {
            failedEnd = at + limit;
            limit /= 2;
        } else if (api == Api::BadReply && !leftOut) {
            leftOut = true;
            failedEnd = at + 1;
            ++at;
        } else if (api != Api::Ok) {
            return api;
        } else {
            if (query.letters) read.letters = std::move(page.letters);
            query.letters = false;
            read.total = page.total;
            end = std::min(part.first + GameList::perLoad, page.total);  // the library can change in between
            read.roms.resize(static_cast<size_t>(std::max(end - part.first, 0)));
            if (page.items.empty()) break;
            for (Rom& rom : page.items)
                if (at < end) read.roms[static_cast<size_t>(at++ - part.first)] = std::move(rom);
            if (at >= failedEnd) limit = std::min(limit * 2, GameList::perLoad);
        }
    }
    return Api::Ok;
}

}  // namespace

// Which thread uses what:
//   - lock_ guards everything below it. It is never held during a file or network call.
//   - accountLock_ guards the account. It may be taken while lock_ is held, not the other way round.
//   - files_ belongs to the workers' threads and the queue, and each Http to one thread.
//   - ps3gbaGames_, ps3gbaDone_ and ps3gbaRefused_ belong to the Covers thread.
// The main thread leaves work for the Jobs thread in jobs_. A job that belongs to what the screen shows keeps the number of
// that visit, and when the player has gone on meanwhile, its result is dropped.
// Methods that lock say so, except the public ones, which all do. The others need lock_ held.
// Any call can throw std::bad_alloc, and the app goes on after it. So what needs memory comes first, and the state changes
// after that: then a key is only lost. What a second does is done by the next one.
class App::Work {
public:
    explicit Work(Outside outside)
        : files_(outside.files), seconds_(std::move(outside.seconds)), jobsHttp_(outside.http()),
          coversHttp_(outside.http()), queueHttp_(outside.http()),
#ifdef RB_PSP
          log_(outside.log),
#endif
          installId_(install_id(files_, outside.random)),  // before the queue, which knows its drive by it
          lease_(files_, "app", seconds_),
          queue_(files_, *queueHttp_, lease_, [this] { return account_for_queue(); }, std::move(outside.wait), saveEvery,
                 {.keepZips = [this] { return keeps_zips_for_queue(); }, .log = std::move(outside.log)}),
          networkName_(std::move(outside.networkName)), chooseNetwork_(std::move(outside.chooseNetwork)),
          smallCover_(std::move(outside.smallCover)),
          lastSecond_(seconds_()) {
        page(Screen::Address).title = "Your RomM server";
        page(Screen::Downloads).title = "Downloads";
        page(Screen::Settings).title = "Settings";
        if (!ready()) return;
        const auto stored = load_account(files_);
#ifdef RB_PSP
        // While the file can't be read the usual ones are used, and the player isn't asked: that would replace what it says.
        if (auto folders = load_folders(files_, foldersUnread_)) folders_ = chosenFolders_ = std::move(*folders);
        else foldersKnown_ = foldersUnread_;
        foldersKnown_ = foldersKnown_ || !folders_.drive.empty();
#endif
        const std::lock_guard<Lock> guard(lock_);
        // First, so before the consoles or a library are there.
        later([this] { read(asList_, &Work::show_as_list); });
        later([this] { read(sort_, &Work::sort_by); });
        later([this] { read(showAll_, &Work::show_all); });
        later([this] {
            if (!read(keepZips_, &Work::keep_zips)) keep_zips_for_now();
        });
        if (!sideMenu) later([this] { read(stayOn_, &Work::stay_on); });
#ifndef RB_PSP
        later([this] { load_speeds(); });
#endif
        if (stored) {
            set_account(*stored);
            show_home("");
        } else {
            show_address("");
        }
        refresh();
    }

    void key(Key key, bool repeated) {
        if (!ready() || (repeated && !moves(key))) return;
        const std::lock_guard<Lock> guard(lock_);
        if (!keyboard_) key_on_page(key, repeated);
        else if (key == Key::Back) keyboard_.reset();
        show_waiting_offer();
    }

    void text(const std::string& text) {
        if (!ready()) return;
        const std::lock_guard<Lock> guard(lock_);
        if (!keyboard_) return;
        take_text(trimmed(text));
        keyboard_.reset();  // last: when the memory is short, the keyboard opens again
    }

    void cancel_text() {
        if (!ready()) return;
        const std::lock_guard<Lock> guard(lock_);
        keyboard_.reset();
        show_waiting_offer();
    }

    void tick() {
        if (!ready()) return;
        const std::lock_guard<Lock> guard(lock_);
        const uint64_t now = seconds_();
        if (now == lastSecond_) return;
        const uint64_t passed = now > lastSecond_ ? now - lastSecond_ : 0;  // the clock can be set back
        lastSecond_ = now;
        time_passed_for_pairing(passed);
        refresh();
        follow_options();
        run_after_question();
        if (!answers_.empty()) return;  // the open question comes first
        const Account account = account_now();
        if (!account.token.empty() && account.token == refused_token() && account.token != askedAgainFor_) sign_in_again();
    }

    View view() const {
        View view;
        if (!ready()) {
            view.title = appName;
            view.message = std::string("The " RB_DEVICE " has no room left to run ") + appName + ". Close " + appName + " and start it again.";
            return view;
        }
        const std::lock_guard<Lock> guard(lock_);
        view = view_of(top());
        if (view.kind == Kind::Card) view.under.push_back(view_of(open_screen()));
        return view;
    }

    std::string cover(const std::string& cover) const {
        if (!ready()) return {};
        const std::lock_guard<Lock> guard(lock_);
        const auto found = covers_.find(cover);
        return found == covers_.end() ? "" : found->second.file;
    }

    std::string icon(const std::string& icon) const {
        if (!ready()) return {};
        const std::lock_guard<Lock> guard(lock_);
        const auto found = icons_.find(icon);
        return found == icons_.end() ? "" : found->second.file;
    }

    bool work(Worker worker) {
        if (!ready()) return false;
        if (stop_) {
            if (worker == Worker::Jobs) {
                finish_disconnect();
                write(asList_);
                write(sort_);
                write(showAll_);
                write(keepZips_);
                write(stayOn_);
            }
            return false;
        }
        switch (worker) {
            case Worker::Jobs: return next_job();
            case Worker::Covers:
                try {
                    return next_cover() || next_icon() || next_ps3gba_cover();
                } catch (const std::exception&) {
                    return false;  // out of memory: the next call tries again
                }
            case Worker::Downloads: break;
        }
        run_queue();
        if (queue_.line() == Line::SignedOut) {
            try {
                const std::lock_guard<Lock> guard(accountLock_);
                refusedToken_ = queueToken_;
            } catch (const std::exception&) {
                // Out of memory: the next run is signed out too.
            }
        }
        return false;
    }

    void network_back() {
        queue_.network_back();
        if (!ready()) return;
        const std::lock_guard<Lock> guard(lock_);
        ++networkReturns_;
        ps3gbaGo_ = true;
        serverFailed_.reset();
        try_failed_again();
        try_icons_again();
        if (!sideMenu && screen_ == Screen::Home && consoles_.empty() && !busy_) show_home("");
    }

    void stop() {
        stop_ = true;  // first, because hold looks at it after it has let the queue go on
        queueStop_ = true;
        roomStop_ = true;
    }

    void hold(std::string why) {
        if (!ready()) return;
        const std::lock_guard<Lock> guard(lock_);
        held_ = std::move(why);
        queueStop_ = !held_.empty();
        if (stop_) queueStop_ = true;  // it can have come in between
        refresh();
    }
    bool holding() const {
        if (!ready()) return false;
        const std::lock_guard<Lock> guard(lock_);
        return !held_.empty() && !queueRuns_;
    }
    bool should_sleep() const {
        if (!ready()) return false;
        const std::lock_guard<Lock> guard(lock_);
        return didSomething_ && !stayOn_.value && held_.empty() && queueDone_ && !items_.empty() &&
               !any_unfinished();
    }
    void rejoin_with(std::function<void()> rejoin) { queue_.on_rejoin(std::move(rejoin)); }

private:
    bool ready() const { return lock_.ready() && accountLock_.ready() && queue_.ready(); }

    void take_text(std::string text) {
        if (screen_ == Screen::Games) {
            if (text.empty() && all_consoles()) leave_games();
            else show_games(platform_, std::move(text));
        } else if (screen_ == Screen::Home) {
            if (!text.empty()) show_games({.id = 0, .slug = "", .name = "All consoles", .romCount = 0}, std::move(text));
        } else if (screen_ == Screen::Address) {
            use_address(text);
        }
    }

    // ---- The account. These lock accountLock_ themselves.

    Account account_now() const {
        const std::lock_guard<Lock> guard(accountLock_);
        return account_;
    }
    void set_account(Account account) {
        const std::lock_guard<Lock> guard(accountLock_);
        account_ = std::move(account);
    }
    Account account_for_queue() {
        const std::lock_guard<Lock> guard(accountLock_);
        // Both or neither: a token that the queue didn't get must not count as refused.
        Account account = account_;
        std::string token = account.token;
        queueToken_.swap(token);
        return account;
    }
    // The last token that the server refused for a download.
    std::string refused_token() const {
        const std::lock_guard<Lock> guard(accountLock_);
        return refusedToken_;
    }

    // ---- The threads' work. These lock.

    void run_queue() {
        queueRuns_ = true;  // before the look at queueStop_, so that holding is never true too early
        if (!queueStop_) {
            // A run without anything to do changes nothing for should_sleep.
            if (queue_has_work()) queueDone_ = false;
            queue_.run(queueStop_);
            if (!queueStop_) queueDone_ = true;
        }
        queueRuns_ = false;
    }
    // Doesn't throw. True when it can't be told.
    bool queue_has_work() const {
        try {
            return !sideMenu && std::ranges::any_of(queue_.items(), unfinished);
        } catch (const std::exception&) {
            return true;
        }
    }

    void later(std::function<void()> job) { jobs_.push_back(std::move(job)); }  // except this one

    bool next_job() {
        std::optional<WantedPart> part;
        bool server = false, space = false, begun = false;
        try {
            std::function<void()> job;
            {
                const std::lock_guard<Lock> guard(lock_);
                if (!jobs_.empty()) {
                    job = std::move(jobs_.front());
                    jobs_.pop_front();
                } else if (part = wanted_part(); !part && !(server = server_wanted())) {
                    space = std::exchange(spaceWanted_, false);
                    if (!space) return false;
                }
            }
            begun = true;
            if (part) load(*part);
            else if (server) check_server();
            else if (space) look_at_space();
            else job();
        } catch (const std::exception&) {
            if (begun) job_failed(part);
        }
        return begun;
    }

    // Doesn't throw. Locks.
    void job_failed(const std::optional<WantedPart>& part) {
        const std::lock_guard<Lock> guard(lock_);
        try {
            if (part) {
                if (still_wanted(*part)) listProblem_ = outOfMemory;
                return;
            }
        } catch (const std::exception&) {
            return;  // the part is asked for again
        }
        const bool waited = std::exchange(busy_, false);
        if (pairing_) pairing_->asking = false;
        page(Screen::Downloads).message.clear();
        try {
            for (const auto& own : own_)
                if (own->waiting()) return own->fail(outOfMemory);
        } catch (const std::exception&) {
            if (own_.back()->can_close()) own_.pop_back();
            return;
        }
        std::string& message = page(waited ? screen_ : open_screen()).message;
        message.clear();
        try {
            message = outOfMemory;
        } catch (const std::exception&) {
            // Then the page doesn't say why.
        }
    }

    // Doesn't throw. After stop there is no time to tell the server, but the next start must not be signed in again.
    void finish_disconnect() {
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!accountToDelete_) return;
            accountToDelete_ = false;
        }
        try {
            delete_account(files_);
        } catch (const std::exception&) {
            const std::lock_guard<Lock> guard(lock_);
            accountToDelete_ = true;
        }
    }

    // use: sets it, with lock_ held. False when it isn't known what the file says. Doesn't throw.
    template <typename Value>
    bool read(Remembered<Value>& choice, void (Work::*use)(Value)) {
        char text[16] = {};
        size_t got = 0;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (choice.known) return true;
        }
        try {
            const FileResult result = files_.read(choice.path, 0, text, sizeof text, got);
            const std::lock_guard<Lock> guard(lock_);
            if (choice.known) return true;  // the player was faster
            if (result == FileResult::Failed) return false;
            const auto line = std::ranges::find(choice.lines, std::string_view(text, got), [](const auto& one) { return one.second; });
            const bool found = result == FileResult::Ok && line != choice.lines.end();
            (this->*use)(found ? line->first : choice.lines.front().first);
            return choice.known = true;
        } catch (const std::exception&) {
            return false;
        }
    }
    // After a failure it is tried again with the player's next change of it, and when the app closes. Only for the Jobs thread.
    template <typename Value>
    void write(Remembered<Value>& choice) {
        Value value = {};
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!std::exchange(choice.toWrite, false)) return;
            value = choice.value;
        }
        try {
            const auto line = std::ranges::find(choice.lines, value, [](const auto& one) { return one.first; });
            if (files_.write_atomic(choice.path, line->second)) return;
        } catch (const std::exception&) {
        }
        const std::lock_guard<Lock> guard(lock_);
        choice.toWrite = true;  // the next try writes what is chosen then
    }
    // The player wants this one. This needs lock_ held.
    template <typename Value>
    void change(Remembered<Value>& choice, Value value, void (Work::*use)(Value)) {
        later([this, &choice] { write(choice); });  // does nothing when the next line throws
        (this->*use)(value);
        choice.toWrite = choice.known = true;
    }

    bool is_current(int visit) const {
        const std::lock_guard<Lock> guard(lock_);
        return visit == visit_;
    }

    bool next_cover() {
        Rom rom;
        Account account;
        int returns = 0;
        {
            const std::lock_guard<Lock> guard(lock_);
            returns = networkReturns_;
            account = account_now();  // with the path: another server can have the same one
            const std::vector<std::string> near = covers_near(), kept = covers_kept(near);
            std::erase_if(covers_, [&](const auto& cover) { return !std::ranges::contains(kept, cover.first); });
            const auto wanted = std::ranges::find_if(near, [&](const std::string& cover) { return !covers_.contains(cover); });
            if (wanted == near.end()) return false;
            rom.cover = *wanted;
        }
        // Without an answer the picture stays empty, and isn't asked for again while the cursor is near it, or until
        // try_failed_again.
        PictureFile picture;
        const Api api = Romm(*coversHttp_, account).cover(rom, picture.file);
        picture.failed = api != Api::Ok && api != Api::BadReply;
        const std::lock_guard<Lock> guard(lock_);
        if ((picture.failed && returns != networkReturns_) || account.token != account_now().token) return true;
        if (std::ranges::contains(covers_near(), rom.cover)) covers_[rom.cover] = std::move(picture);
        return true;
    }

    bool next_icon() {
        Platform platform{};
        std::string name;
        int tries = 0;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (screen_ != Screen::Home) return false;
            std::vector<const Console*> near = consoles_by_distance();
            if (near.size() > iconsKept) near.resize(iconsKept);
            const auto wanted = std::ranges::find_if(near, [&](const Console* console) {
                return !icons_.contains(console->icon()) && !noIcon_.contains(console->icon());
            });
            if (wanted == near.end()) return false;
            platform = (*wanted)->platform;
            name = (*wanted)->icon();
            tries = iconTries_;
        }
        PictureFile picture;
        const Api api = Romm(*coversHttp_, account_now()).icon(platform, picture.file);
        picture.failed = api != Api::Ok;
        const std::lock_guard<Lock> guard(lock_);
        if (api != Api::Ok && tries != iconTries_) return true;
        if (api == Api::BadReply) {
            noIcon_.insert(name);
        } else {
            icons_[name] = std::move(picture);
            drop_far_icons();
        }
        return true;
    }

    // ps3gba shows only the covers in its own folder, so its new games get RomM's there. A cover that is there always stays.
    // A failure is told to nobody. That game's next try is at the next start, but when the server can't be asked at all, it
    // waits for the network, a sign-in or the next finished download. The same when this throws.
    bool next_ps3gba_cover() {
        if (!hasPs3gba || !smallCover_) return false;
        Account account;
        bool look = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!std::exchange(ps3gbaGo_, false)) return false;
            look = std::exchange(ps3gbaLook_, false);
            account = account_now();
        }
        if (look) look_for_ps3gba_games(account.origin);
        if (ps3gbaGames_.empty() || account.token.empty()) return false;
        const Finished game = ps3gbaGames_.back();
        Rom rom;
        rom.cover = game.cover;
        std::string file;
        const bool ours = game.origin == account.origin;  // the path means nothing to another server
        const Api api = ours ? Romm(*coversHttp_, account).cover(rom, file) : Api::BadReply;
        if (api == Api::Offline || api == Api::BadCertificate) return true;
        const bool refusedBefore = std::exchange(ps3gbaRefused_, api == Api::SignedOut);
        if (api == Api::SignedOut) {
            // That can be about this cover only, so the next game is asked for too, and this one again after the others.
            if (refusedBefore || ps3gbaGames_.size() == 1) {
                ps3gbaRefused_ = false;
                return true;
            }
            std::ranges::rotate(ps3gbaGames_, ps3gbaGames_.end() - 1);
        } else {
            ps3gbaGames_.pop_back();
            try {
                ps3gbaDone_.insert(game);
                const std::string png = api == Api::Ok ? smallCover_(file) : "";
                if (!png.empty()) save_ps3gba_cover(game, png);
            } catch (const std::exception&) {
                // Out of memory. The game is out of the list, so the others go on.
            }
        }
        const std::lock_guard<Lock> guard(lock_);
        ps3gbaGo_ = true;
        return true;
    }
    // Lists the folders only when a game may need it: they can hold thousands of files.
    void look_for_ps3gba_games(const std::string& origin) {
        ps3gbaGames_.clear();
        std::vector<Finished> games = queue_.finished_in(ps3gbaGames);
        std::erase_if(games, [&](const Finished& game) {
            return game.cover.empty() || game.origin != origin || ps3gbaDone_.contains(game) || ps3gba_covers(game.name).empty();
        });
        if (games.empty()) return;
        std::vector<std::string> names;
        if (files_.list(std::string(ps3gbaGames), names) != FileResult::Ok) return;
        const std::set<std::string> here(names.begin(), names.end());
        if (files_.list(std::string(ps3gbaCovers), names) == FileResult::Failed) return;
        std::set<std::string> covers;
        for (const std::string& name : names) covers.insert(lower(name));
        for (Finished& game : games) {
            if (!here.contains(game.name)) continue;
            const std::vector<std::string> wanted = ps3gba_covers(game.name);
            const std::string part = wanted[0] + ".part";
            if (covers.contains(lower(part))) files_.remove(std::string(ps3gbaCovers) + "/" + part);
            if (std::ranges::any_of(wanted, [&](const std::string& name) { return covers.contains(lower(name)); }))
                ps3gbaDone_.insert(std::move(game));
            else ps3gbaGames_.push_back(std::move(game));
        }
        std::ranges::reverse(ps3gbaGames_);
    }
    void save_ps3gba_cover(const Finished& game, const std::string& png) {
        const std::string name = ps3gba_covers(game.name).at(0), path = std::string(ps3gbaCovers) + "/" + name, part = path + ".part";
        bool whole = false;
        for (int tries = 0; !whole && tries < 3; ++tries) {
            if (!files_.remove(part) || !files_.append(part, png) || !files_.flush(part)) break;
            // The queue's Files::drop can have come in between, and then bytes are missing.
            uint64_t size = 0;
            whole = files_.size(part, size) == FileResult::Ok && size == png.size();
        }
        // Asked last: another game can have come to this name, or be on its way, since the cover was asked for.
        if (!whole || !std::ranges::contains(queue_.finished_in(ps3gbaGames), game) || !files_.rename(part, path)) {
            files_.remove(part);
            return;
        }
        // Another game can be shown with the same cover.
        std::erase_if(ps3gbaGames_, [&](const Finished& other) {
            return std::ranges::any_of(ps3gba_covers(other.name), [&](const std::string& one) { return lower(one) == lower(name); });
        });
    }

    // The consoles of Home, those whose icons matter most first: on the screen, then the nearest rows. Of rows that are
    // equally far those that are here come first, so that none is fetched again for one that is no nearer.
    std::vector<const Console*> consoles_by_distance() const {
        const int count = shown_consoles(), row = homeCursor_ / tileColumns;
        const int top = homeFirst_ / tileColumns, bottom = (homeFirst_ + tilesShown - 1) / tileColumns;
        std::vector<std::pair<std::tuple<int, bool, int>, const Console*>> all;
        for (int place = 0; place < count; ++place) {
            const Console& console = consoles_[static_cast<size_t>(place)];
            const std::string icon = console.icon();
            const int at = place / tileColumns;
            const bool missing = !icons_.contains(icon) && !noIcon_.contains(icon);
            all.push_back({{std::max({top - at, at - bottom, 0}), missing, place == homeCursor_ ? -1 : std::abs(at - row)}, &console});
        }
        std::ranges::stable_sort(all, {}, [](const auto& one) { return one.first; });
        std::vector<const Console*> consoles;
        for (const auto& [distance, console] : all) consoles.push_back(console);
        return consoles;
    }

    // Lets go of the furthest icons when there are too many.
    void drop_far_icons() {
        std::set<std::string> kept;
        for (const Console* console : consoles_by_distance())
            if (kept.size() < iconsKept && icons_.contains(console->icon())) kept.insert(console->icon());
        std::erase_if(icons_, [&](const auto& icon) { return !kept.contains(icon.first); });
    }

    // Those that are missing for another reason than that there is none.
    void try_icons_again() {
        ++iconTries_;
        std::erase_if(icons_, [](const auto& icon) { return icon.second.failed; });
    }

    // Looks at the drive, so only for the Jobs thread.
    void look_at_space() {
        uint64_t bytes = 0;
        try {
            if (files_.free_bytes(drive(), bytes) != FileResult::Ok) bytes = 0;
        } catch (const std::exception&) {
            bytes = 0;
        }
        const std::lock_guard<Lock> guard(lock_);
        freeBytes_ = bytes;
    }

    // The covers to have here, the most urgent first: of the page on top, then of the library.
    std::vector<std::string> covers_near() const {
        std::vector<std::string> covers;
        const auto add = [&](const std::string& cover) {
            if (!cover.empty() && covers.size() < coversKept && !std::ranges::contains(covers, cover)) covers.push_back(cover);
        };
        if (open_screen() == Screen::Downloads) {
            const Page& page = pages_[static_cast<size_t>(Screen::Downloads)];
            const size_t end = std::min(page.first + rowsShown, page.rows.size());
            for (size_t away = 0; away < rowsShown; ++away) {
                if (page.cursor + away < end) add(page.rows[page.cursor + away].cover);
                if (away > 0 && page.cursor >= page.first + away) add(page.rows[page.cursor - away].cover);
            }
        }
        if (screen_ == Screen::Game) add(game_.rom.cover);
        if (list_open() && (sideMenu || !asList_.value))
            for (const int place : games_.pictures()) add(games_.at(place)->rom.cover);
        return covers;
    }
    // These, and as long as there is room those that are here of the games around the cursor: the other view needs them.
    std::vector<std::string> covers_kept(std::vector<std::string> covers) const {
        if (!list_open()) return covers;
        const int most = static_cast<int>(coversKept);
        for (int away = 1; away <= most; ++away)
            for (const int place : {games_.cursor() - away, games_.cursor() + away}) {
                const Game* game = covers.size() < coversKept ? games_.at(place) : nullptr;
                if (game && covers_.contains(game->rom.cover) && !std::ranges::contains(covers, game->rom.cover))
                    covers.push_back(game->rom.cover);
            }
        return covers;
    }
    bool cover_ready(const std::string& cover) const {
        const auto found = covers_.find(cover);
        return found != covers_.end() && !found->second.file.empty();
    }

    // What is on the PSP's memory stick, for jobs. Nothing when none of these is a game that Stick finds. again: the player
    // can have changed it since the last scan.
    const Stick* stick_for([[maybe_unused]] const std::vector<Rom>& roms, [[maybe_unused]] bool again) {
#ifdef RB_PSP
        if (std::ranges::none_of(roms, [](const Rom& rom) { return rom.platformSlug == "psp" || rom.platformSlug == "psx"; }))
            return nullptr;
        scan_stick(again);
        return &stick_;
#else
        return nullptr;
#endif
    }
#ifdef RB_PSP
    // at: the drive, or the one where new games go.
    void scan_stick(bool again, std::string at = {}) {
        if (at.empty()) at = drive();
        if (!again && stickScanned_ && at == stickDrive_) return;
        Folders folders = folders_;
        folders.drive = stickDrive_ = std::move(at);
        stickScanned_ = stick_.scan(folders, stop_);
        if (!stickScanned_ && !stop_ && log_)
            log_("memory stick not read fully, games found:", static_cast<long long>(stick_.games().size()));
    }
#endif
    // Where new games go.
    std::string drive() const { return folders_.drive.empty() ? games_drive() : folders_.drive; }
    // Asks the server for the ids in the game's EBOOTs, which give their folders their names. For jobs, before place. An
    // EBOOT that can't be asked for keeps the game's name. False when the next one would fail too.
    bool read_disc_ids(Rom& rom, const Account& account) {
        if (!hasEboots) return true;
        std::string start;
        for (RomFile& file : rom.files) {
            if (stop_ || file.missing || file.leftOut || !lower(file.name).ends_with(".pbp")) continue;
            const Api api = Romm(*jobsHttp_, account).start_of(rom, file, pbpStartBytes, start, &stop_);
            if (api != Api::Ok && api != Api::BadReply) return false;
            if (const auto sfo = read_sfo(start)) file.discId = sfo->discId;  // nothing was read without Ok
        }
        return true;
    }

    // Looks at the drive, so only for jobs.
    Offer look(const std::vector<Rom>& roms, From from, const std::string& origin) {
        Offer offer{.from = from, .origin = origin};
        const std::vector<Item> queued = queue_.items();
        const bool keepZips = keeps_zips();
        const Stick* stick = stick_for(roms, true);
        offer.keep = plan_batch(roms, folders_, files_, queued, false, origin, keepZips, stick, !listsWhatDoesntFit);
        if (!offer.keep.existing.empty())
            offer.replace = plan_batch(roms, folders_, files_, queued, true, origin, keepZips, stick, !listsWhatDoesntFit);
#ifndef RB_PSP
        const auto all = [&](const BatchPlan& plan, bool replaces) -> std::shared_ptr<const RoomWish> {
            if (plan.noSpace.empty()) return {};
            BatchPlan whole = plan_batch(roms, folders_, files_, queued, replaces, origin, keepZips, stick, true);
            return std::make_shared<const RoomWish>(RoomWish{.items = std::move(whole.start), .drive = drive()});
        };
        offer.keepRoom = all(offer.keep, false);
        offer.replaceRoom = all(offer.replace, true);
#endif
        offer.queued = offer.keep.queued;
        offer.remind = remindsPowerOff && from != From::Licence && from != From::Retry && !files_.exists(remindedPath_);
        return offer;
    }

    // What the games need that failed, once more: the next part, and the covers that may be there after all.
    void try_failed_again() {
        listProblem_.clear();
        std::erase_if(covers_, [](const auto& cover) { return cover.second.failed; });
    }

    std::map<int, std::string> licences_of(const Rom& rom) const {
        std::map<int, std::string> licences;
        for (const auto& [file, to] : place(rom, folders_).files)
            if (is_licence(to)) licences[file.id] = to.folder + "/" + to.name;
        return licences;
    }
    // Looks at the drive, so only for jobs.
    std::set<int> licences_here(const std::map<int, std::string>& licences) {
        std::set<int> here;
        uint64_t size = 0;
        for (const auto& [file, path] : licences)
            if (files_.size(path, size) == FileResult::Ok) here.insert(file);
        return here;
    }

    // For jobs. All games that are here, because two can have the same licence. A part that is still on its way when a
    // download finishes is loaded before this, or looks at the drive later.
    void look_for_licences() {
        std::map<int, std::map<int, std::string>> games;
        {
            const std::lock_guard<Lock> guard(lock_);
            const auto add = [&](const Game& game) {
                if (!game.licences.empty()) games.emplace(game.rom.id, game.licences);
            };
            games_.each(add);
            add(game_);
        }
        for (const auto& [id, licences] : games) {
            const std::set<int> here = licences_here(licences);
            const std::lock_guard<Lock> guard(lock_);
            games_.each([&](Game& game) {
                if (game.rom.id == id) game.licencesHere = here;
            });
            if (game_.rom.id == id) game_.licencesHere = here;
        }
        const std::lock_guard<Lock> guard(lock_);
        if (screen_ == Screen::Game) list_files();
    }

    // ---- Screens

    Page& page(Screen screen) { return pages_[static_cast<size_t>(screen)]; }

    Screen top() const {
        if (!answers_.empty()) return Screen::Question;
        if (!own_.empty()) return Screen::Own;
        if (offer_) return Screen::Summary;
        if (options_) return Screen::Options;
        if (sorting_) return Screen::Sort;
        return open_screen();
    }
    // Without a card, a summary or a question on top of it.
    Screen open_screen() const {
        switch (place_) {
            case MenuPlace::Downloads: return underGame_ ? screen_ : Screen::Downloads;
            case MenuPlace::Settings: return Screen::Settings;
            case MenuPlace::Home: break;
        }
        return screen_;
    }
    Kind kind(Screen screen) const {
        switch (screen) {
            case Screen::Pairing: return Kind::Pairing;
            case Screen::Home: return Kind::Home;
            case Screen::Games: return Kind::Library;
            case Screen::Game: return Kind::Game;
            case Screen::Downloads: return Kind::Downloads;
            case Screen::Sort:
            case Screen::Options: return Kind::Card;
            case Screen::Own: return own_.back()->kind();
            default: return Kind::Rows;
        }
    }

    // Shows another screen, or the same one again. Results for the old one are dropped, also those that are still on
    // their way.
    int go_to(Screen screen) {
        screen_ = screen;
        busy_ = false;
        look_.reset();
        offerThere_.reset();
        page(screen).message.clear();
        return ++visit_;
    }
    // The same, with this message until the job is done. The job gets the number of the visit. When it throws, nothing has
    // changed.
    void wait_for(Screen screen, std::string message, std::function<void(int visit)> job) {
        later([job = std::move(job), visit = visit_ + 1] { job(visit); });
        go_to(screen);
        page(screen).message = std::move(message);
        busy_ = true;
    }

    // Held down, only these count again.
    static bool moves(Key key) {
        switch (key) {
            case Key::Up:
            case Key::Down:
            case Key::Left:
            case Key::Right:
            case Key::Previous:
            case Key::Next:
            case Key::PreviousLetter:
            case Key::NextLetter:
            case Key::PreviousTab:
            case Key::NextTab: return true;
            case Key::Ok:
            case Key::Back:
            case Key::Select:
            case Key::Search:
            case Key::Downloads:
            case Key::ChangeView:
            case Key::Sort: return false;
        }
        return false;
    }
    // For what is on top, when the keyboard is closed.
    void key_on_page(Key key, bool repeated) {
        const Screen screen = top();
        if (screen == Screen::Home && !consoles_.empty()) page(Screen::Home).message.clear();  // a notice over the tiles
        if (key == Key::PreviousTab || key == Key::NextTab) {
            if (screen != Screen::Games && screen != Screen::Game) change_tab(key == Key::NextTab);  // there L and R page
            return;
        }
        if (screen == Screen::Own) return key_on_own(key);
        if (in_menu()) return key_in_menu(key);
        if (!sideMenu && screen == Screen::Question && key != Key::Ok && key != Key::Back) return move_in_question(key, repeated);
        if (screen == Screen::Question && (key == Key::Up || key == Key::Down || key == Key::Previous || key == Key::Next))
            return move_in_question(key, repeated);
        const bool leftOrRight = key == Key::Left || key == Key::Right;
        if (key == Key::Up || key == Key::Down || leftOrRight) {
            if (screen == Screen::Games && !sideMenu && leftOrRight)
                return move_in_games(key == Key::Left ? Key::PreviousLetter : Key::NextLetter);
            if (screen == Screen::Games) return move_in_games(key);
            if (screen == Screen::Home) return move_in_home(key);
            if (key == Key::Left) return open_menu();
            if (key != Key::Right) move_in_list(page(screen), key == Key::Up ? -1 : 1);
            return;
        }
        if ((key == Key::Previous || key == Key::Next) && screen != Screen::Games && screen != Screen::Home)
            return move_in_list(page(screen), key == Key::Previous ? -listStep : listStep);
        switch (screen) {
            case Screen::Address: return key_on_address(key);
            case Screen::Pairing: return key_on_pairing(key);
            case Screen::Home: return key_on_home(key);
            case Screen::Games: return key_on_games(key);
            case Screen::Game: return key_on_game(key);
            case Screen::Downloads: return key_on_downloads(key);
            case Screen::Settings: return key_on_settings(key);
            case Screen::Sort: return key_on_sort(key);
            case Screen::Options: return key_on_options(key);
            case Screen::Summary: return key_on_summary(key);
            case Screen::Question: return key_on_question(key);
            case Screen::Own: return;  // above
        }
    }
    void key_on_own(Key key) {
        OwnPage& own = *own_.back();
        if (key == Key::Up || key == Key::Down) return own.move(key == Key::Up ? -1 : 1);
        if (key == Key::Previous || key == Key::Next) return own.move(key == Key::Previous ? -listStep : listStep);
        if (key == Key::Back) {
            if (own.can_close()) close_own();
            return;
        }
        if (const OwnPage::Action action = own.press(key)) action();
    }
    // Closes the one on top. For jobs, ownVisit_ is then another one.
    void close_own() {
        own_.pop_back();
        ++ownVisit_;
        roomStop_ = true;
    }
    void close_all_own() {
        own_.clear();
        ++ownVisit_;
        roomStop_ = true;
    }

    // ---- The menu, on a PSP the tabs

    // Not while the player isn't signed in.
    bool has_menu() const { return screen_ != Screen::Address && screen_ != Screen::Pairing; }
    bool in_menu() const { return inMenu_ && has_menu() && top() == open_screen(); }
    // Does nothing where the menu can't be entered.
    void open_menu() { inMenu_ = sideMenu && has_menu() && top() == open_screen(); }

    // Shows this page. The one that was open under Home, or a game's page under Downloads, stays as it is. from: see
    // downloadsFrom_.
    void open_place(MenuPlace place, std::optional<MenuPlace> from = {}) {
        if (place == MenuPlace::Settings) list_settings();
        place_ = place;
        downloadsFrom_ = from;
        if (open_screen() == screen_) {
            if (screen_ == Screen::Home) try_icons_again();
            return;
        }
        page(open_screen()).message.clear();
        spaceWanted_ = true;
        if (place == MenuPlace::Downloads) {
            std::erase_if(covers_, [](const auto& cover) { return cover.second.failed; });
            refresh();
        }
    }
    // Always the list.
    void open_downloads() {
        if (underGame_ && place_ == MenuPlace::Downloads) return close_game_of_download(true);
        const bool leaves = underGame_.has_value();  // from Settings
        if (leaves) leave_game_of_download(true);
        const MenuPlace from = place_ == MenuPlace::Downloads ? downloadsFrom_.value_or(MenuPlace::Home) : place_;
        inMenu_ = false;
        open_place(MenuPlace::Downloads, from);
        if (leaves) load_under_again();
    }
    void close_downloads() {
        inMenu_ = false;
        open_place(downloadsFrom_.value_or(MenuPlace::Home));
    }
    // Opened from another page, not in the menu.
    bool downloads_go_back() const { return downloadsFrom_ || !has_menu(); }

    void change_tab(bool forward) {
        if (sideMenu || !has_menu() || top() != open_screen()) return;
        const int count = static_cast<int>(std::size(menuPlaces));
        open_place(menuPlaces[sbui::tab_move(static_cast<int>(place_), count, forward)].place);
    }

    void key_in_menu(Key key) {
        if (key == Key::Downloads) return open_screen() == Screen::Downloads ? close_downloads() : open_downloads();
        if (key == Key::Right || key == Key::Ok) inMenu_ = false;
        if (key != Key::Up && key != Key::Down) return;
        const int next = static_cast<int>(place_) + (key == Key::Up ? -1 : 1);
        if (next < 0 || next >= static_cast<int>(std::size(menuPlaces))) return;
        const bool leaves = underGame_ && menuPlaces[next].place == MenuPlace::Home;
        if (leaves) leave_game_of_download(true);
        open_place(menuPlaces[next].place);
        if (leaves) load_under_again();
    }

    // ---- Settings

    std::vector<Row> settings_rows(bool showAll, bool keepZips) const {
#ifdef RB_PSP
        (void)keepZips;
        std::vector<Row> own = {{serverText, shown_server(account_now().origin)}};
        if (chooseNetwork_) own.push_back({networkText});  // view adds its name
        own.push_back({whenDoneText, stayOn_.value ? "Stay on" : "Sleep"});
        own.push_back({foldersText, folder_text(with_usual_folders(chosenFolders_).discs) + " and 2 more"});
        own.push_back({showAllText, showAll ? "On" : "Off"});
        own.push_back({disconnectText});
        own.push_back({.text = "Version", .detail = appVersion, .kind = RowKind::Fact});
        return own;
#endif
        std::vector<Row> rows = {{serverText, shown_server(account_now().origin)},
                                 {"Version", appVersion},
                                 {showAllText, showAll ? "On" : "Off"}};
        if (canKeepZips) rows.push_back({deleteZipsText, keepZips ? "Off" : "On"});
        rows.push_back({disconnectText});
        return rows;
    }
    void list_settings() { set_rows(page(Screen::Settings), settings_rows(showAll_.value, keepZips_.value)); }
    bool on_setting(std::string_view text) const {
        const Page& page = pages_[static_cast<size_t>(Screen::Settings)];
        return page.cursor < page.rows.size() && page.rows[page.cursor].text == text;
    }
    // Whether Home has the consoles that the PS3 can't play too. When it throws, nothing has changed.
    void show_all(bool all) {
        std::vector<Row> rows = settings_rows(all, keepZips_.value);
        showAll_.value = all;
        set_rows(page(Screen::Settings), std::move(rows));
        // The order stays, so the chosen tile keeps its place while it is there.
        const int count = shown_consoles();
        if (homeCursor_ >= count) homeCursor_ = homeFirst_ = 0;
        const int lastRow = std::max(count - 1, 0) / tileColumns * tileColumns;
        homeFirst_ = std::min(homeFirst_, std::max(lastRow - tilesShown + tileColumns, 0));
    }
    void keep_zips(bool keep) {
        std::vector<Row> rows = settings_rows(showAll_.value, keep);
        keepZips_.value = keep;
        set_rows(page(Screen::Settings), std::move(rows));
    }
    // What a PSP does once the queue is done.
    void stay_on(bool on) {
        const bool before = std::exchange(stayOn_.value, on);
        try {
            list_settings();
        } catch (...) {
            stayOn_.value = before;
            throw;
        }
    }
    // These lock.
    bool keeps_zips() const {
        const std::lock_guard<Lock> guard(lock_);
        return keepZips_.value;
    }
    // A deleted zip can't be brought back, so while the player's choice can't be read, zips stay. Doesn't throw.
    void keep_zips_for_now() {
        const std::lock_guard<Lock> guard(lock_);
        if (keepZips_.known) return;
        keepZips_.value = true;
        try {
            list_settings();
        } catch (const std::exception&) {
            // Out of memory: Settings shows it when it is opened again.
        }
    }
    // Reads the file again when that has failed so far, or wasn't done yet. After another failure zips stay until the app
    // is closed, or the player chooses.
    bool keeps_zips_for_queue() {
        if (!read(keepZips_, &Work::keep_zips)) {
            keep_zips_for_now();
            const std::lock_guard<Lock> guard(lock_);
            keepZips_.known = true;
        }
        return keeps_zips();
    }
    void key_on_settings(Key key) {
        if (key == Key::Downloads) return open_downloads();
        if (key == Key::Back) return sideMenu ? open_menu() : open_place(MenuPlace::Home);
        if (key == Key::Ok && on_setting(whenDoneText)) return change(stayOn_, !stayOn_.value, &Work::stay_on);
        if (key == Key::Ok && on_setting(foldersText)) return open_folders();
        if (key == Key::Ok && on_setting(networkText)) return chooseNetwork_();
        if (key == Key::Ok && on_setting(showAllText)) return change(showAll_, !showAll_.value, &Work::show_all);
        if (key == Key::Ok && on_setting(deleteZipsText)) return change(keepZips_, !keepZips_.value, &Work::keep_zips);
        // Another server on a PSP too: there the first line says which one it is.
        if (key != Key::Ok || (!on_setting(disconnectText) && (sideMenu || !on_setting(serverText)))) return;
        ask("Disconnect from RomM?",
            "This " RB_DEVICE " is signed out of " + shown_server(account_now().origin) +
                (sideMenu ? ". Games on this " RB_DEVICE " stay, and unfinished downloads wait until you pair again."
                          : ". Games on the " RB_STORAGE " stay. Unfinished downloads wait until you pair again."),
            {{"Stay connected", nullptr}, {"Disconnect", [this] { disconnect(); }}});
    }

    // ---- Questions

    using Answers = std::vector<std::pair<std::string, std::function<void()>>>;
    // The first answer should be the safe one: the cursor starts there.
    // facts: rows between the message and the answers.
    void ask(std::string title, std::string message, Answers answers, std::string detail = "", std::vector<Row> facts = {}) {
        Page fresh{std::move(title), std::move(message), {}};
        if (!sideMenu && std::ranges::any_of(facts, takes_cursor)) fresh.shown = namesShown;
        if (sideMenu) {
            fresh.cursor = facts.size();  // on the first answer, also below rows that take the cursor
            fresh.answers = answers.size();
        }
        for (const auto& [text, action] : answers) facts.push_back({.text = text, .kind = sideMenu ? RowKind::Plain : RowKind::Button});
        set_rows(fresh, std::move(facts));
        fresh.detail = std::move(detail);
        answers_ = std::move(answers);
        page(Screen::Question) = std::move(fresh);
    }
    // On a PSP the answers are beside each other. A page and a held key stop at the first answer, the safe one: each of the
    // others takes a press of its own.
    void move_in_question(Key key, bool repeated) {
        Page& shown = page(Screen::Question);
        const bool pages = key == Key::Previous || key == Key::Next, forward = key == Key::Down || key == Key::Right || key == Key::Next;
        if (!pages && !forward && key != Key::Up && key != Key::Left) return;
        const int by = pages ? listStep : 1;
        const size_t last = std::max(shown.cursor, shown.rows.size() - answers_.size());
        move_in_list(shown, forward ? by : -by);
        if (forward && (pages || repeated) && shown.cursor > last) {
            shown.cursor = last;
            scroll(shown);
        }
    }
    void key_on_question(Key key) {
        if (key != Key::Ok && key != Key::Back) return;
        const Page& shown = page(Screen::Question);
        const size_t facts = shown.rows.size() - answers_.size();
        if (key == Key::Ok && shown.cursor < facts) return;  // on a name in a long question
        const auto action = key == Key::Ok ? std::move(answers_[shown.cursor - facts].second) : nullptr;
        answers_.clear();
        if (action) action();
        run_after_question();
    }
    // What waited for the answer. When it throws, it still waits.
    void run_after_question() {
        if (!answers_.empty() || !afterQuestion_) return;
        const auto waiting = afterQuestion_;
        waiting();
        afterQuestion_ = nullptr;
    }
    // For jobs, whose results can come at any time: an answer to the open question must not count for another one. The
    // action waits until it is answered, and is dropped when the player has gone on by then.
    void after_question(std::function<void()> action) {
        if (answers_.empty()) return action();
        afterQuestion_ = [this, visit = visit_, action = std::move(action)] {
            if (visit == visit_) action();
        };
    }

    // ---- The server's address, and pairing

    void show_address(std::string message) {
        list_address(typed_);
        pairing_.reset();
        go_to(Screen::Address);
        page(Screen::Address).message = std::move(message);
    }
    void list_address(const std::string& address) { set_rows(page(Screen::Address), {{"Server address", address}}); }

    void key_on_address(Key key) {
        if (key == Key::Downloads && sideMenu) return open_downloads();
        if (key == Key::Ok) {
            keyboard_ = Keyboard{"The address of your RomM server, such as romm.example.com", typed_};
            if (busy_) go_to(Screen::Address);  // the player wants another address than the one being tried
        }
        if (key == Key::Back && !account_now().token.empty()) show_home("");
    }

    void use_address(const std::string& address) {
        if (address.empty()) return;
        answers_.clear();  // a question about the address before
        typed_ = address;
        const bool schemeGiven = address.find("://") != address.npos;
        const std::string origin = origin_of(schemeGiven ? address : "https://" + address);
        show_address(origin.empty() ? "This isn't an address the " RB_DEVICE " can use: " + address : "");
        if (!origin.empty()) connect(screen_, origin, schemeGiven ? "" : origin_of("http://" + address));
    }

    void ask_for_http(const std::string& origin, const std::string& httpOrigin) {
        ask("Use HTTP?",
            shown_server(origin) + " doesn't answer over HTTPS. With HTTP, anyone on your network can read what the " RB_DEVICE " " +
                "sends, including its sign-in to RomM. Use it only on a network you trust.",
            {{"Go back", nullptr}, {"Use HTTP", [this, httpOrigin] { connect(screen_, httpOrigin, ""); }}});
    }

    // Asks the server for a code, on this screen. httpOrigin: offered when there is no answer, unless empty. When it throws,
    // nothing has changed.
    void connect(Screen screen, const std::string& origin, const std::string& httpOrigin) {
        std::string copy = origin;
        wait_for(screen, "Connecting to " + shown_server(origin), [this, origin, httpOrigin](int visit) {
            if (!is_current(visit)) return;
            Romm romm(*jobsHttp_, {origin, "", "", installId_, 0});
            std::string version;
            PairCode code;
            Api api = romm.version(version);
            const bool found = api == Api::Ok;
            if (found) api = romm.pair_start(code);

            const std::lock_guard<Lock> guard(lock_);
            if (visit != visit_) return;
            go_to(screen_);
            std::string& message = page(screen_).message;
            if (api == Api::Ok)
                show_code(origin, std::move(code));
            else if (api == Api::Offline && !httpOrigin.empty())
                after_question([this, origin, httpOrigin] { ask_for_http(origin, httpOrigin); });
            else if (api == Api::TooOld)
                message = "This server has RomM " + version + ". " + appName + " needs RomM 5.5.2 or newer.";
            else if (api == Api::BadReply || api == Api::SignedOut)
                message = found ? "The server didn't give a code for pairing." : "There is no RomM server at this address.";
            else
                message = problem_text(api, origin);
        });
        pairing_.reset();
        pairOrigin_ = std::move(copy);
    }

    void show_code(const std::string& origin, PairCode code) {
        if (screen_ == Screen::Address) page(Screen::Pairing).title = "Pair with RomM";
        go_to(Screen::Pairing);
        set_rows(page(Screen::Pairing),
                 {{sideMenu ? "Open this page on a phone or computer" : "Scan this, or open this page on a phone or computer",
                   shown_address(code.page)},
                  {"Code", code.userCode}});
        const int interval = code.interval;
        pairing_ = {origin, std::move(code), interval};
    }

    void end_code(std::string message) {
        pairing_.reset();
        go_to(Screen::Pairing);
        page(Screen::Pairing).rows.clear();
        page(Screen::Pairing).message = std::move(message);
    }

    void key_on_pairing(Key key) {
        if (key == Key::Downloads && sideMenu) open_downloads();
        if (key == Key::Back) show_address("");
        if (key == Key::Ok && !pairing_ && !busy_) connect(Screen::Pairing, pairOrigin_, "");
    }

    // When a pairing ends. go_to has dropped offerThere_, and a look that is still under way finds out itself.
    void forget_offers() {
        offer_.reset();
        offerInDownloads_.reset();
        kept_.clear();
    }

    // The server refused this PS3's sign-in.
    void sign_in_again() {
        Account account = account_now();
        std::string title = "Sign in to RomM again", address = shown_address(account.origin);
        connect(Screen::Pairing, account.origin, "");
        page(Screen::Pairing).title = std::move(title);
        set_rows(page(Screen::Pairing), {});
        askedAgainFor_ = std::move(account.token);
        close_all_own();
        forget_library();
        place_ = MenuPlace::Home;
        inMenu_ = false;
        options_.reset();
        forget_offers();
        keyboard_.reset();
        typed_ = std::move(address);
    }

    void time_passed_for_pairing(uint64_t passed) {
        if (!pairing_) return;
        pairing_->age += passed;
        pairing_->sinceAnswer += passed;
        if (pairing_->age >= static_cast<uint64_t>(pairing_->code.expiresIn)) return end_code(codeExpired);
        if (pairing_->asking || pairing_->sinceAnswer < static_cast<uint64_t>(pairing_->interval)) return;
        later([this, visit = visit_, origin = pairing_->origin, code = pairing_->code] {
            if (!is_current(visit)) return;
            Account account;
            const PairState state = Romm(*jobsHttp_, {origin, "", "", installId_, 0}).pair_poll(code, account);
            if (state != PairState::Approved) {
                const std::lock_guard<Lock> guard(lock_);
                if (visit == visit_) not_approved(state);
                return;
            }
            if (is_current(visit)) {
                const bool saved = save_account(files_, account);
                {
                    const std::lock_guard<Lock> guard(lock_);
                    accountToDelete_ = false;
                    if (visit == visit_) {
                        set_account(account);
                        ps3gbaLook_ = ps3gbaGo_ = true;
                        show_home(
                            saved ? "" : "The " RB_DEVICE " couldn't save the sign-in. After closing the app you have to pair again.");
                        return;
                    }
                }
                delete_account(files_);
            }
            // The player went back, so nobody would use this token again.
            Romm(*jobsHttp_, account).disconnect();
        });
        pairing_->asking = true;
    }

    void not_approved(PairState state) {
        pairing_->asking = false;
        pairing_->sinceAnswer = 0;
        page(Screen::Pairing).message = state == PairState::Offline ? problem_text(Api::Offline, pairing_->origin) : "";
        if (state == PairState::SlowDown) pairing_->interval += 5;
        if (state == PairState::Denied) end_code("The code was refused in RomM. Get a new code to try again.");
        if (state == PairState::Expired) end_code(codeExpired);
    }

    void disconnect() {
        const Account old = account_now();
        std::string address = shown_address(old.origin);
        list_address(address);
        wait_for(Screen::Address, "Disconnecting", [this, old](int visit) {
            const Api told = Romm(*jobsHttp_, old).disconnect();
            const bool deleted = delete_account(files_);
            const std::lock_guard<Lock> guard(lock_);
            accountToDelete_ = false;
            if (visit == visit_) busy_ = false;
            if (deleted && visit != visit_) return;
            const std::string byHand = " Delete this " RB_DEVICE "'s sign-in in RomM's settings.";
            page(Screen::Address).message = !deleted           ? "The sign-in couldn't be deleted from this " RB_DEVICE "." + byHand
                                            : told != Api::Ok ? "Disconnected, but the server couldn't be told." + byHand
                                                              : "Disconnected";
        });
        set_account({});
        accountToDelete_ = true;
        forget_library();
        place_ = MenuPlace::Home;
        inMenu_ = false;
        forget_offers();
        pairing_.reset();
        typed_ = std::move(address);
    }

    // ---- Home and the games of a console

    // For the screen that asked.
    void show_problem(Api api) {
        if (api == Api::SignedOut) return after_question([this] { sign_in_again(); });
        page(screen_).message = problem_text(api, account_now().origin);
    }

    // The selection ends here too.
    void close_library() {
        close_list();
        selected_.clear();
        leftOut_.clear();
        covers_.clear();
        search_.clear();
    }
    // What the player asked for stays: Home also loads again while the pairing lasts. See forget_offers.
    void forget_library() {
        underGame_.reset();
        close_library();
        consoles_.clear();
        homeCursor_ = homeFirst_ = 0;
        icons_.clear();
        noIcon_.clear();
        ++iconTries_;
    }

    // notice: shown over the consoles, until the next key.
    void show_home(const std::string& notice) {
        std::string title = sideMenu ? "Your consoles" : appName;
        wait_for(Screen::Home, "Loading the consoles", [this, notice, returns = networkReturns_](int visit) {
            if (!is_current(visit)) return;
            std::vector<Platform> found;
            const Api api = Romm(*jobsHttp_, account_now()).platforms(found);
            const std::lock_guard<Lock> guard(lock_);
            if (visit != visit_) return;
            go_to(Screen::Home);
            // The network came back meanwhile, so another try can work.
            if (!sideMenu && api != Api::Ok && api != Api::SignedOut && returns != networkReturns_) return show_home(notice);
            if (api != Api::Ok) return show_problem(api);
            list_consoles(std::move(found));
            page(Screen::Home).message = consoles_.empty() ? "RomM shows this " RB_DEVICE " no consoles with games." : notice;
        });
        page(Screen::Home).title = std::move(title);
        pairing_.reset();
        forget_library();
        spaceWanted_ = true;
        ask_for_folders();
    }

    // In RomM's order, but first those whose games can be downloaded.
    void list_consoles(std::vector<Platform> found) {
        std::vector<Console> consoles;
        for (Platform& platform : found) {
            if (platform.romCount == 0) continue;
            Console& console = consoles.emplace_back(Console{std::move(platform), ""});
            supported(console.platform.slug, console.why);
        }
        std::ranges::stable_partition(consoles, playable);
        consoles_ = std::move(consoles);
    }

    static bool playable(const Console& console) { return console.why.empty(); }
    // How many of consoles_ Home has, from the first one on.
    int shown_consoles() const {
        return static_cast<int>(showAll_.value ? std::ssize(consoles_) : std::ranges::count_if(consoles_, playable));
    }

    const Console* console_at_cursor() const {
        return shown_consoles() == 0 ? nullptr : &consoles_[static_cast<size_t>(homeCursor_)];
    }

    void add_tiles(View& view) const {
        const int count = shown_consoles();
        view.total = count;
        view.first = homeFirst_;
        if (count == 0) return;
        view.cursor = homeCursor_ - homeFirst_;
        for (int place = homeFirst_; place < std::min(homeFirst_ + tilesShown, count); ++place) {
            const Console& console = consoles_[static_cast<size_t>(place)];
            const auto icon = icons_.find(console.icon());
            const bool here = icon != icons_.end() && !icon->second.failed;
            const bool none = noIcon_.contains(console.icon()) || (icon != icons_.end() && icon->second.failed);
            view.tiles.push_back({.name = console.platform.name,
                                  .detail = games_text(static_cast<size_t>(console.platform.romCount)),
                                  .icon = none ? "" : console.icon(),
                                  .iconReady = here,
                                  .usable = console.why.empty()});
        }
        if (!sideMenu) return;  // the free space is there
        view.detail = console_at_cursor()->why;
        if (!view.detail.empty() && !in_menu()) return;
        size_t games = 0;
        for (const Console& console : consoles_) games += static_cast<size_t>(console.platform.romCount);
        const size_t shown = static_cast<size_t>(count), hidden = consoles_.size() - shown;
        view.detail = consoles_text(shown) + ", " + (hidden > 0 ? std::to_string(hidden) + " hidden" : games_text(games));
    }

    void move_in_home(Key key) {
        const int count = shown_consoles();
        if (count == 0) {
            if (key == Key::Left) open_menu();
            return;
        }
        const sbui::Move move = key == Key::Up     ? sbui::Move::Up
                                : key == Key::Down ? sbui::Move::Down
                                : key == Key::Left ? sbui::Move::Left
                                                   : sbui::Move::Right;
        const int next = sbui::grid_move(homeCursor_, count, tileColumns, move);
        if (next < 0) return open_menu();
        homeCursor_ = next;
        const int row = next - next % tileColumns;
        homeFirst_ = std::clamp(homeFirst_, std::max(row - tilesShown + tileColumns, 0), row);
    }

    void key_on_home(Key key) {
        if (key == Key::Downloads) return open_downloads();
        if (key == Key::Back) return open_menu();
        if (busy_) return;
        if (key == Key::Search && shown_consoles() > 0) keyboard_ = Keyboard{searchAll, ""};
        if (key != Key::Ok) return;
        if (shown_consoles() == 0) return show_home("");
        const Console& console = *console_at_cursor();
        if (console.why.empty()) show_games(console.platform, "");
    }

    // Whether the games are what a search over all consoles found.
    bool all_consoles() const { return platform_.id == 0; }

    // Whether games_ is in use, also when something else is on top of it.
    bool list_open() const {
        const Screen screen = underGame_ ? underGame_->screen : screen_;
        return screen == Screen::Games || screen == Screen::Game;
    }

    void close_list() {
        ++listVisit_;
        games_ = GameList();
        listProblem_.clear();
        sorting_ = false;
        arrived_.clear();  // the look at the drive that comes with each part finds what is there
    }

    // The games of a console that a search finds, or all without one, from the first one. The Jobs thread sees by itself
    // which parts are missing.
    void show_games(Platform platform, std::string search) {
        std::string title = search.empty() ? platform.name : sideMenu ? platform.name + ", search: " + search : "Search: " + search;
        const bool byName = sort_.value == Sort::NameUp || sort_.value == Sort::NameDown;
        GameList games(search.empty() && byName);
        games.shape(shape());
        std::vector<int> asked;
        if (platform.id != 0) {
            asked = {platform.id};
        } else if (const auto count = static_cast<size_t>(shown_consoles()); count < consoles_.size()) {
            for (size_t i = 0; i < count; ++i) asked.push_back(consoles_[i].platform.id);
            if (asked.empty()) games.put(0, {});  // nothing to find, and without a number the server looks everywhere
        }
        close_list();
        platform_ = std::move(platform);
        platformsAsked_ = std::move(asked);
        search_ = std::move(search);
        games_ = std::move(games);
        page(Screen::Games).title = std::move(title);
        go_to(Screen::Games);
    }

    std::optional<WantedPart> wanted_part() const {
        const std::optional<int> first = list_open() && listProblem_.empty() ? games_.wanted() : std::nullopt;
        if (!first) return {};
        return WantedPart{listVisit_, networkReturns_, *first, {platformsAsked_, search_, sort_.value, games_.letters_wanted()}};
    }
    // Whether its games would still be kept.
    bool of_use(const WantedPart& part) const {
        const std::lock_guard<Lock> guard(lock_);
        return !stop_ && part.visit == listVisit_ && games_.is_near(part.first);
    }
    // False when the player or the network has moved on meanwhile, so that its failure doesn't matter.
    bool still_wanted(const WantedPart& part) const {
        return part.visit == listVisit_ && part.networkReturns == networkReturns_ && games_.wanted() == part.first;
    }

    // Asks the server and looks at the drive, so only for the Jobs thread.
    void load(const WantedPart& part) {
        ReadPart read;
        Romm romm(*jobsHttp_, account_now());
        const std::optional<Api> answer = read_games(romm, part, [&] { return of_use(part); }, read);
        if (!answer) return;
        const Api api = *answer;
        if (api != Api::Ok) {
            const std::lock_guard<Lock> guard(lock_);
            if (!still_wanted(part)) return;
            listProblem_ = api == Api::SignedOut ? "The server refused this " RB_DEVICE "'s sign-in."
                                                 : problem_text(api, account_now().origin);
            if (api == Api::SignedOut) after_question([this] { sign_in_again(); });
            return;
        }
        std::vector<Rom> roms;
        for (const std::optional<Rom>& rom : read.roms)
            if (rom) roms.push_back(*rom);
        // With an empty queue this only finds out what is on the drive.
        const Stick* stick = stick_for(roms, false);
        const BatchPlan here = plan_batch(roms, folders_, files_, {}, false, {}, false, stick);
        GamePart loaded{.games = {}, .total = read.total, .letters = {}};
        if (part.query.letters) loaded.letters = std::move(read.letters);
        for (std::optional<Rom>& rom : read.roms) {
            std::optional<Game>& game = loaded.games.emplace_back();
            if (!rom) continue;
            game = Game{.rom = std::move(*rom)};
            game->onThisPs3 = std::ranges::contains(here.existing, game->rom.id, &Rom::id);
            find_on_stick(*game, stick, here);
            game->licences = licences_of(game->rom);
            game->licencesHere = licences_here(game->licences);
        }

        const std::lock_guard<Lock> guard(lock_);
        if (part.visit != listVisit_) return;
        freeBytes_ = here.freeBytes;
        for (std::optional<Game>& game : loaded.games)
            if (game) measure(*game);
        games_.put(part.first, std::move(loaded));
        refresh();
    }

    // ---- The order of the games

    void open_sort() {
        std::vector<Row> rows;
        size_t cursor = 0;
        for (const auto& [sort, line] : sort_.lines) {
            const bool chosen = sort == sort_.value;
            if (chosen) cursor = rows.size();
            rows.push_back({.text = sort_text(sort), .tick = chosen ? Tick::On : Tick::Off});
        }
        page(Screen::Sort) = {"Sort by", "", std::move(rows), cursor};
        sorting_ = true;
    }
    void key_on_sort(Key key) {
        if (key == Key::Back) sorting_ = false;
        if (key == Key::Ok) change(sort_, sort_.lines[page(Screen::Sort).cursor].first, &Work::sort_by);
    }
    // An open list begins again. When it throws, nothing has changed.
    void sort_by(Sort sort) {
        const Sort before = std::exchange(sort_.value, sort);
        if (screen_ != Screen::Games) return;
        try {
            show_games(platform_, search_);
        } catch (...) {
            sort_.value = before;
            throw;
        }
    }

    // Whether the cursor is on a place that isn't loaded. Also before the first answer.
    bool games_missing() const { return games_.total() != 0 && !games_.loaded(games_.cursor()); }

    std::string games_message() const {
        if (games_.total() == 0) return search_.empty() ? "This console has no games." : "No games found.";
        if (!games_missing()) return "";
        return listProblem_.empty() ? "Loading the games" : listProblem_;
    }

    const GameShape& shape() const { return asList_.value ? listShape : coverShape; }
    void show_as_list(bool list) {
        asList_.value = list;
        games_.shape(shape());
    }

    void move_in_games(Key key) {
        const int before = games_.cursor() / GameList::perLoad;
        switch (key) {
            case Key::Up: games_.move(sbui::Move::Up); break;
            case Key::Down: games_.move(sbui::Move::Down); break;
            case Key::Left:
                if (!games_.move(sbui::Move::Left)) return open_menu();
                break;
            case Key::Right: games_.move(sbui::Move::Right); break;
            case Key::Previous:
            case Key::Next: games_.page(key == Key::Next); break;
            case Key::PreviousLetter:
            case Key::NextLetter: games_.jump(key == Key::NextLetter); break;
            default: return;
        }
        if (games_.cursor() / GameList::perLoad != before) listProblem_.clear();
        if (!busy_) page(Screen::Games).message.clear();  // it stands where the game's name belongs
    }

    void key_on_games(Key key) {
        if (key == Key::Back) {
            if (search_.empty() || all_consoles()) return leave_games();
            return show_games(platform_, "");
        }
        if (key == Key::Search) {
            keyboard_ = Keyboard{all_consoles() ? searchAll : "Search " + short_console(platform_.name), search_};
            return;
        }
        if (key == Key::ChangeView) return change(asList_, !asList_.value, &Work::show_as_list);
        if (key == Key::Sort) return open_sort();
        if (key == Key::Downloads && selected_.empty()) return open_downloads();
        if (key == Key::Next || key == Key::Previous || key == Key::NextLetter || key == Key::PreviousLetter)
            return move_in_games(key);
        if (busy_) return;
        if (key == Key::Downloads) return choose(roms_selected(), From::Selection);
        if (games_.total() == 0 && key == Key::Ok) return show_games(platform_, search_);
        if (games_missing() && key == Key::Ok) try_failed_again();
        const Game* chosen = games_.at(games_.cursor());
        if (!chosen) return;
        const Game& game = *chosen;
        if (key == Key::Select) {
            if (std::erase_if(selected_, [&](const Game& other) { return other.rom.id == game.rom.id; }) == 0)
                selected_.push_back(game);
        } else if (key == Key::Ok) {
            Game copy = game;
            page(Screen::Game) = {copy.rom.name, "", {}, 0};
            game_ = std::move(copy);
            gameRows_.clear();
            gameNote_.clear();
            go_to(Screen::Game);
            refresh();  // lists the files, with the newest state of its download
        }
    }

    // The consoles are still there.
    void leave_games() {
        close_library();
        go_to(Screen::Home);
        try_icons_again();
    }

    // The game without what the player left out.
    Rom chosen(const Rom& rom) const {
        Rom result = rom;
        if (const auto out = leftOut_.find(rom.id); out != leftOut_.end())
            for (RomFile& file : result.files) file.leftOut = out->second.contains(file.id);
        return result;
    }
    void measure(Game& game) const {
        const Placement placed = place(chosen(game.rom), folders_);
        game.bytes = size_of(placed);
        game.downloadable = !placed.files.empty();
    }

    // By name in every order of the list, because they can be from several lists.
    std::vector<Rom> roms_selected() const {
        std::vector<Rom> roms;
        for (const Game& game : selected_) roms.push_back(chosen(game.rom));
        std::ranges::stable_sort(roms, {}, [](const Rom& rom) { return lower(rom.name); });
        return roms;
    }

    // ---- One game. First what can be started or is going on, then the facts, then the files.

    // The download of a game from this server while it isn't finished, but not one of only its licence.
    const Item* download_of(const Game& game, const std::string& origin) const {
        const auto found = std::ranges::find_if(items_, [&](const Item& item) {
            return item.rom.id == game.rom.id && item.state != State::Ready && !is_licence_only(item) && item.origin == origin;
        });
        return found == items_.end() ? nullptr : &*found;
    }

    // The download of the game whose page it is, or of its licence, while it isn't finished.
    const Item* queued_game() const {
        const std::string id = std::to_string(game_.rom.id), origin = account_now().origin;
        const auto found = std::ranges::find_if(items_, [&](const Item& item) {
            return game_id(item) == id && item.origin == origin && item.state != State::Ready;
        });
        return found == items_.end() ? nullptr : &*found;
    }

    void list_files() {
#ifdef RB_PSP
        list_game();
#else
        const Placement placed = place(game_.rom, folders_), wanted = place(chosen(game_.rom), folders_);
        const Item* queued = queued_game();
        // What is in the queue can't be changed here.
        const bool choice = !queued && has_choice(placed);
        const auto out = leftOut_.find(game_.rom.id);
        std::set<int> downloading;
        if (queued)
            for (const auto& [file, to] : queued->place.files) downloading.insert(file.id);
        // None of them: the files have new numbers on the server since, or the item was kept without them.
        const bool known = std::ranges::any_of(placed.files, [&](const auto& file) {
            return downloading.contains(file.first.id);
        });
        std::vector<Row> rows;
        std::vector<GameRow> gameRows;
        std::string note;
        bool howIsSaid = false;
        std::optional<JobSeconds> time;  // of the button Download
        if (queued) {
            rows.push_back(timed_row(*queued, whole_, speeds_, speed_, stalled_));
            rows.back().text = "In your downloads";
            gameRows.push_back({GameRow::Queued});
        } else if (game_.downloadable) {
            const bool onlyLicence = only_licences(wanted);
            const uint64_t licences = size_of(missing_licences(wanted));
            if (licences > 0 && (game_.onThisPs3 || onlyLicence)) {
                rows.push_back({.text = licenceButton, .detail = size_text(licences), .kind = RowKind::Button});
                gameRows.push_back({GameRow::Licence});
            }
            if (!onlyLicence) {
                time = expected(wanted, speeds_);
                rows.push_back({.text = game_.onThisPs3 ? "Download again" : "Download",
                                .detail = size_text(game_.bytes),
                                .kind = RowKind::Button});
                gameRows.push_back({GameRow::Download});
            }
            if (game_.onThisPs3) {
                const std::string& how = (onlyLicence ? placed : wanted).whenReady;
                note = "This game is on this " RB_DEVICE "." + (how.empty() ? "" : " " + how);
                howIsSaid = true;
            }
            if (onlyLicence && licences == 0)
                note += std::string(note.empty() ? "" : " ") + licenceIsHere;
        } else {
            note = why_not(game_.rom, wanted);
        }
        if (underGame_ && !underGame_->loaded) note = "The game couldn't be loaded. Go back and open it again.";
        const auto add_fact = [&](const char* name, const std::string& value, const std::string& hint) {
            rows.push_back({.text = name, .detail = value, .note = hint, .kind = RowKind::Fact});
            gameRows.push_back({GameRow::Fact});
        };
        add_fact("Console", game_.rom.console.empty() && !underGame_ ? platform_.name : game_.rom.console, "");
        if (time) add_fact("Time", expected_text(*time), "");
        const auto main = std::ranges::find_if(placed.files, [](const auto& file) { return !is_licence(file.second); });
        if (main != placed.files.end()) {
            const Place& place = main->second;
            add_fact("Goes to", is_unpacked(place) ? place.gameFolder : place.folder, howIsSaid ? "" : wanted.whenReady);
        }
        for (const auto& [file, to] : placed.files) {
            const bool taken = out == leftOut_.end() || !out->second.contains(file.id);
            const bool mayLeave = choice && can_leave_out(to);
            const bool absent = known && !downloading.contains(file.id);
            rows.push_back({.text = to.name, .detail = absent ? "Not in this download" : size_text(file.size),
                            .tick = !mayLeave ? Tick::None : taken ? Tick::On : Tick::Off});
            gameRows.push_back({mayLeave ? GameRow::Choice : GameRow::File, file.id});
        }
        for (const auto& [file, why] : placed.refused) {
            // The message says it already when this is the only file.
            const bool said = placed.files.empty() && placed.refused.size() == 1 && note == why;
            rows.push_back({file.name, said ? size_text(file.size) : why});
            gameRows.push_back({GameRow::File, file.id});
        }
        show_game_rows(std::move(rows), std::move(gameRows), std::move(note));
#endif
    }
    // The page of game_. gameRows: one for each row.
    void show_game_rows(std::vector<Row> rows, std::vector<GameRow> gameRows, std::string note) {
        const bool any = at_row();
        const GameRow before = any ? gameRows_[page(Screen::Game).cursor] : GameRow{GameRow::Fact};
        gameRows_ = std::move(gameRows);
        gameNote_ = std::move(note);
        // The cursor stays on its row, although others can have come or gone above it. From a button that is gone it goes to
        // what is in its place.
        if (any) {
            const auto same = std::ranges::find_if(gameRows_, [&](const GameRow& row) {
                return before.file != 0 ? row.file == before.file : row.kind == before.kind;
            });
            if (same != gameRows_.end()) page(Screen::Game).cursor = static_cast<size_t>(same - gameRows_.begin());
            else if (before.file == 0) page(Screen::Game).cursor = 0;
        }
        set_rows(page(Screen::Game), std::move(rows));
    }

    // Whether the cursor of the game's page is on a row.
    bool at_row() const { return pages_[static_cast<size_t>(Screen::Game)].cursor < gameRows_.size(); }

    // Of those the player wants.
    Placement missing_licences(Placement wanted) const {
        std::erase_if(wanted.files, [&](const auto& file) {
            return !is_licence(file.second) || game_.licencesHere.contains(file.first.id);
        });
        return wanted;
    }

    void download_licence() {
        Rom rom = chosen(game_.rom);
        const Placement wanted = missing_licences(place(rom, folders_));
        for (RomFile& file : rom.files)
            file.leftOut = std::ranges::none_of(wanted.files, [&](const auto& other) { return other.first.id == file.id; });
        choose({std::move(rom)}, From::Licence);
    }

    void toggle_file(int file) {
        if (choiceChanged_ != 0) follow_choice();
        std::set<int>& out = leftOut_[game_.rom.id];
        if (out.erase(file) == 0) {
            const Placement placed = place(game_.rom, folders_);
            if (out.size() + 1 == placed.files.size()) {
                page(Screen::Game).message = "At least one file has to stay.";
                return;
            }
            out.insert(file);
        }
        choiceChanged_ = game_.rom.id;
        page(Screen::Game).message.clear();
        follow_choice();
        list_files();
    }
    // The sizes of the game after toggle_file.
    void follow_choice() {
        const auto again = [this](Game& game) {
            if (game.rom.id == choiceChanged_) measure(game);
        };
        again(game_);
        games_.each(again);
        std::ranges::for_each(selected_, again);
        choiceChanged_ = 0;
    }

    // The first button of the page. Start does the same as that one.
    std::optional<GameRow::Kind> button() const {
        for (const GameRow& row : gameRows_)
            if (row.kind == GameRow::Licence || row.kind == GameRow::Download) return row.kind;
        return {};
    }
    void press_button(GameRow::Kind kind) {
        if (kind == GameRow::Licence) download_licence();
        if (kind == GameRow::Download) choose({chosen(game_.rom)}, From::GamePage);
    }

    void key_on_game(Key key) {
        if (key == Key::Downloads && (!sideMenu || !button())) return open_downloads();  // on a PSP only X downloads
        if (key == Key::Back) {
            if (underGame_) return close_game_of_download(false);
            go_to(Screen::Games);
            return;
        }
        const Item* queued = queued_game();
        // The page of a download has this row before the server has answered.
        if (underGame_ && key == Key::Ok && queued && at_row() && gameRows_[page(Screen::Game).cursor].kind == GameRow::Queued)
            return show_download(queued->id);
        if (busy_) return;
        if (key == Key::Downloads) return press_button(*button());
        if (!at_row() || (key != Key::Ok && key != Key::Select)) return;
        const GameRow row = gameRows_[page(Screen::Game).cursor];
        if (row.kind == GameRow::Choice) return toggle_file(row.file);
        if (key != Key::Ok) return;
        press_button(row.kind);
        queued = queued_game();
        if (row.kind == GameRow::Queued && queued) show_download(queued->id);
    }

    // Downloads, with the cursor on this one.
    void show_download(const std::string& id) {
        if (underGame_) underGame_->id = id;
        page(Screen::Downloads).cursor = static_cast<size_t>(std::ranges::find(items_, id, &Item::id) - items_.begin());
        open_downloads();
    }

    // The page of a download's game. It has what the queue knows until the server has answered. refresh lists its rows.
    void open_game_of_download(const Item& item) {
        const Account account = account_now();
        const bool signedIn = has_menu() && !account.token.empty();
        if (!signedIn || item.origin != account.origin)
            return ask("This page can't be opened", signedIn ? "This game is from another RomM server." : "Pair with RomM first.",
                       {{"Go back", nullptr}});
        Game game{.rom = item.rom};
        game.rom.files.clear();
        const auto console = std::ranges::find(consoles_, game.rom.platformSlug, [](const Console& one) { return one.platform.slug; });
        if (game.rom.console.empty() && console != consoles_.end()) game.rom.console = console->platform.name;
        Page shown{game.rom.name, "", {}};
        std::string message = "Loading the game", id = item.id;
        later([this, visit = visit_ + 1, id = game.rom.id] { load_game_of_download(visit, id); });
        // Nothing throws from here until all of it is changed.
        underGame_ = UnderGame{screen_, std::move(page(Screen::Game)), std::move(game_), std::move(gameRows_), std::move(gameNote_),
                               std::move(offerThere_), downloadsFrom_, std::move(id)};
        keep_look();
        page(Screen::Game) = std::move(shown);
        game_ = std::move(game);
        gameRows_.clear();
        gameNote_.clear();
        go_to(Screen::Game);
        page(Screen::Game).message = std::move(message);
        busy_ = true;
    }
    // Asks the server and looks at the drive, so only for the Jobs thread.
    void load_game_of_download(int visit, int id) {
        const std::string item = std::to_string(id);
        bool finishedBefore = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (visit != visit_) return;
            finishedBefore = arrived_.contains(item);
        }
        Rom rom;
        bool gone = false;
        const Api api = Romm(*jobsHttp_, account_now()).rom(id, rom, &gone);
        Game game;
        BatchPlan here;
        if (api == Api::Ok) {
            here = plan_batch({rom}, folders_, files_, {}, false);
            game = Game{.rom = std::move(rom)};
            game.onThisPs3 = !here.existing.empty();
            game.licences = licences_of(game.rom);
            game.licencesHere = licences_here(game.licences);
        }

        const std::lock_guard<Lock> guard(lock_);
        if (visit != visit_) return;
        if (gone) page(Screen::Game).message = "This game is no longer on the server.";
        else if (api != Api::Ok) show_problem(api);
        if (visit != visit_) return;  // it is the page for signing in now
        if (api == Api::Ok) {
            measure(game);
            if (game.rom.console.empty()) game.rom.console = game_.rom.console;
            Page shown{game.rom.name, "", {}};
            page(Screen::Game) = std::move(shown);  // with the cursor on the first button
            gameRows_.clear();
            game_ = std::move(game);
            underGame_->loaded = true;
            freeBytes_ = here.freeBytes;
            // It finished some time ago, and its files were deleted since.
            if (finishedBefore && !game_.onThisPs3) arrived_.erase(item);
        }
        busy_ = false;
        refresh();
    }
    // What was under Home before is there again, and Downloads is the list, with the cursor on the same game. keepRequest: what
    // the player asked for on the page goes on in Downloads. open_place has to follow, and load_under_again. When it throws,
    // nothing has changed.
    void leave_game_of_download(bool keepRequest) {
        if (keepRequest && offerThere_) kept_.push_back(std::move(*offerThere_));
        if (keepRequest) keep_look();
        choiceChanged_ = game_.rom.id;  // the player can have left out files, also of a game in the list
        UnderGame under = std::move(*underGame_);
        underGame_.reset();
        page(Screen::Game) = std::move(under.page);
        game_ = std::move(under.game);
        gameRows_ = std::move(under.gameRows);
        gameNote_ = std::move(under.gameNote);
        go_to(under.screen);
        offerThere_ = std::move(under.offer);
        if (!list_open()) leftOut_.clear();
        const auto item = std::ranges::find(items_, under.id, &Item::id);
        if (item != items_.end()) page(Screen::Downloads).cursor = static_cast<size_t>(item - items_.begin());
        downloadsFrom_ = under.downloadsFrom;
    }
    void close_game_of_download(bool keepRequest) {
        leave_game_of_download(keepRequest);
        inMenu_ = false;
        open_place(MenuPlace::Downloads, downloadsFrom_);
        load_under_again();
    }
    void load_under_again() {
        if (screen_ == Screen::Home && consoles_.empty()) show_home("");  // they were still on their way, or didn't come
        if (screen_ == Screen::Game) later([this] { look_for_licences(); });
    }

    // ---- Starting downloads

    // Before go_to, when the player hasn't given up what choose looks at. Its result then goes to Downloads.
    void keep_look() {
        if (look_) *look_ = true;
    }

    void choose(std::vector<Rom> roms, From from) {
        // The button said "Download again".
        const bool again = findsGamesHere && from == From::GamePage && game_.onThisPs3;
        auto kept = std::make_shared<bool>(false);
        wait_for(screen_, "Looking at the " RB_STORAGE,
                 [this, from, again, kept, roms = std::move(roms), origin = account_now().origin](int visit) mutable {
            const auto wanted = [&] {
                const std::lock_guard<Lock> guard(lock_);
                return visit == visit_ || *kept;
            };
            const Account account = account_now();
            for (Rom& rom : roms) {
                if (!wanted()) return;
                if (!read_disc_ids(rom, account)) break;
            }
            if (!wanted()) return;
            Offer offer = look(roms, from, origin);
            // For "Download again" the game is looked for once more: it can have been moved.
            Game here;
            if constexpr (findsGamesHere) here = found_again(roms.at(0), offer);
            offer.replacing = again && here.onThisPs3 && !here.hereElsewhere;
            find_room(offer);
            if (from == From::Licence) look_for_licences();  // it can have come since the page was opened
            const std::lock_guard<Lock> guard(lock_);
            const bool one = from == From::GamePage || from == From::Licence || (!sideMenu && roms.size() == 1);
            const bool starts = one && !needs_room(offer) && offer.clear() && !offer.remind;
            if (visit != visit_) {
                // Another page is open now. It stays, and a question waits until the player is in Downloads.
                const Account now = account_now();
                if (!*kept || !has_menu() || now.origin != origin || now.token != account.token) return;
                if (starts) return start(offer, false);
                kept_.push_back(std::move(offer));
                return show_waiting_offer(true);
            }
            go_to(screen_);
            freeBytes_ = offer.keep.freeBytes;
            if (from == From::Licence && !offer.keep.unsupported.empty()) {
                page(screen_).message = licenceIsHere;
                return;
            }
            if (findsGamesHere && from == From::GamePage && !offer.replacing && !offer.keep.existing.empty()) {
                // It has come since the page was opened. Now its button says so.
                game_.rom = std::move(here.rom);  // with the ids that were read, so that a later look finds it too
                game_.onThisPs3 = true;
                game_.hereIn = here.hereIn;
                game_.hereBytes = here.hereBytes;
                game_.hereElsewhere = here.hereElsewhere;
                list_files();
                page(screen_).message = "This game is already on this " RB_DEVICE ".";
                return;
            }
            if (starts) return start(offer);
            offerThere_ = std::move(offer);
            show_waiting_offer(true);
        });
        look_ = std::move(kept);
    }

    // For jobs: the game after look, with where it is.
    Game found_again(const Rom& rom, const Offer& offer) {
        Game here{.rom = rom};
        here.onThisPs3 = findsGamesHere && !offer.keep.existing.empty();
        find_on_stick(here, findsGamesHere ? stick_for({rom}, false) : nullptr, offer.keep);
        return here;
    }
    bool replaceable(const Rom& rom, const Offer& offer) {
        const Game here = found_again(rom, offer);
        return here.onThisPs3 && !here.hereElsewhere;
    }

    enum class Choice { Start, MakeRoom, Replace, GoBack };

    // Only on the page that asked for it, and never under the player's fingers in the menu, or over a card or a
    // question. In Downloads also what was asked on a page that the player has left since.
    // fresh: the job that made the offer calls this, so it is still true.
    void show_waiting_offer(bool fresh = false) {
        if (offer_ || sorting_ || options_ || keyboard_ || !own_.empty() || in_menu()) return;
        if (place_ == MenuPlace::Settings || !answers_.empty()) return;
        const bool inDownloads = open_screen() == Screen::Downloads;
        if (inDownloads && !offerInDownloads_ && !kept_.empty()) {
            offerInDownloads_ = std::move(kept_.front());
            kept_.erase(kept_.begin());
        }
        std::optional<Offer>& waiting = inDownloads ? offerInDownloads_ : offerThere_;
        if (waiting && waiting->from == From::Retry && !needs_attention(waiting->retried)) waiting.reset();
        if (!waiting) return;
        if (needs_room(*waiting)) open_room(*waiting, fresh);
        else show_summary(*waiting);
        waiting.reset();
    }

    // Takes the offer when all else is done.
    void show_summary(Offer& offer) {
        Page fresh;
        if (offer.remind)
            fresh.message =
                "Games download only while this app is open. Turn off the PS3's automatic power-off first, in Settings, "
                "Power Save Settings. Otherwise the PS3 can turn itself off before they are finished.";
        list_summary(offer, std::move(fresh));
        offer_ = std::move(offer);
    }

    // On this page, which then becomes the summary's. When it throws, nothing has changed.
    void list_summary(Offer& offer, Page shown) {
        const BatchPlan& plan = offer.plan();
        std::vector<Row> rows;
        std::vector<Choice> choices;
#ifdef RB_PSP
        rows = summary_rows_psp(plan, offer.queued, expected_speed());
        if (!plan.start.empty()) choices.push_back(Choice::Start);
        shown.title = plan.start.empty() ? "Nothing to download" : "Ready to download";
        set_rows(shown, std::move(rows));
        page(Screen::Summary) = std::move(shown);
        choices_ = std::move(choices);
        return;
#endif
        if (!plan.start.empty()) {
            rows.push_back({"Download " + selection_text(plan.start.size(), plan.bytes, {})});
            choices.push_back(Choice::Start);
        }
#ifndef RB_PSP
        if (offer.wish()) {
            rows.push_back({"Make room"});
            choices.push_back(Choice::MakeRoom);
        }
#endif
        if (!offer.keep.existing.empty()) {
            rows.push_back({.text = "Replace the games that are already on this " RB_DEVICE,
                            .tick = offer.replacing ? Tick::On : Tick::Off});
            choices.push_back(Choice::Replace);
        }
        rows.push_back({"Go back"});
        choices.push_back(Choice::GoBack);
        std::ranges::move(summary_rows(plan, offer.queued), std::back_inserter(rows));
        shown.title = plan.start.empty() ? "Nothing to download" : "Ready to download";
        set_rows(shown, std::move(rows));
        page(Screen::Summary) = std::move(shown);
        choices_ = std::move(choices);
    }

    void key_on_summary(Key key) {
        size_t& at = page(Screen::Summary).cursor;
        if (key == Key::Back) offer_.reset();
        if (key != Key::Ok || at >= choices_.size()) return;
        switch (choices_[at]) {
            case Choice::GoBack: offer_.reset(); return;
            case Choice::MakeRoom: return open_room(*offer_, false);  // the summary stays below it
            case Choice::Start: {
                add_to_queue(*offer_);  // when it throws, the summary stays, and what was added isn't added twice
                const Offer offer = std::move(*offer_);
                offer_.reset();
                return started(offer);
            }
            case Choice::Replace:
                offer_->replacing = !offer_->replacing;
                try {
                    list_summary(*offer_, page(Screen::Summary));
                } catch (...) {
                    offer_->replacing = !offer_->replacing;
                    throw;
                }
                at = static_cast<size_t>(std::ranges::find(choices_, Choice::Replace) - choices_.begin());
                scroll(page(Screen::Summary));
        }
    }

    // opens: Downloads, when the player is still on the page that asked.
    void start(Offer& offer, bool opens = true) {
        add_to_queue(offer);
        started(offer, opens);
    }
    void add_to_queue(Offer& offer) {
        std::vector<Item> items = offer.plan().start;
        offer.added.reserve(offer.added.size() + items.size());
        resume_if_nothing_waits();
        for (Item& item : items) {
            if (std::ranges::contains(offer.added, item.id)) continue;
            item.origin = offer.origin;  // so that the queue doesn't have to ask for the account
            std::string id = item.id;
            std::vector<Item> one;
            one.push_back(std::move(item));
            queue_.add(std::move(one));
            offer.added.push_back(std::move(id));  // has its room already, so it can't throw
        }
    }
    void started(const Offer& offer, bool opens = true) {
        if (offer.remind) later([this] { files_.write_atomic(remindedPath_, "1\n"); });
        if (offer.from == From::Selection) selected_.clear();
        if (opens && offer.from != From::Retry && top() == screen_ && !in_menu()) open_downloads();
        refresh();
        newOnesPaused_ = all_paused();
    }

    // ---- Downloads

    // Takes over the queue's state. Called each second and after a change by the player.
    void refresh() {
        Page& shown = page(Screen::Downloads);
        std::vector<Item> items = queue_.items();
        // Finished ones go below the others, the one that finished last first.
        const auto finished = std::ranges::stable_partition(items, [](const Item& item) { return item.state != State::Ready; });
        std::ranges::reverse(finished);
        name_consoles(items);
        measure_speed(items);
        std::vector<Row> rows;
#ifdef RB_PSP
        rows = download_rows(items, progress());
#else
        if (stepTimer_.look(items, lastSecond_, speeds_)) later([this] { save_speeds(); });
        whole_.keep_only(items);
        for (const Item& item : items) {
            rows.push_back(timed_row(item, whole_, speeds_, speed_, stalled_));
            rows.back().cover = cover_of(item);
        }
#endif

        // Only what finished since the last time: a finished item can stay in the list after its files were deleted.
        const std::string origin = account_now().origin;
        bool lookAgain = false;
        for (const Item& item : items) {
            if (item.state != State::Ready) continue;
            if (std::ranges::none_of(items_, [&](const Item& was) {
                    return was.id == item.id && was.state == State::Ready;
                })) {
                if (item.origin == origin) arrived_.insert(item.id);  // of only a licence, this is no game's id
                spaceWanted_ = ps3gbaLook_ = ps3gbaGo_ = true;
                lookAgain = lookAgain || findsGamesHere || item.rom.platformSlug == "ps3";
            }
        }
        if (lookAgain) later([this] { look_at_games_again(); });
        look_for_deleted_games();
        didSomething_ = didSomething_ || something_done(items);

        // Nothing throws from here until both are changed: they have to match.
        if (shown.cursor < items_.size()) {
            const auto same = std::ranges::find(items, items_[shown.cursor].id, &Item::id);
            if (same != items.end()) shown.cursor = static_cast<size_t>(same - items.begin());
        }
        items_ = std::move(items);
        if (!sideMenu) shown.shown = downloads_message().empty() ? downloadsShown : downloadsShown - 1;
        set_rows(shown, std::move(rows));

        const auto mark = [&](Game& game) {
            if (arrived_.contains(std::to_string(game.rom.id))) game.onThisPs3 = true;
        };
        games_.each(mark);
        mark(game_);
        if (choiceChanged_ != 0) follow_choice();
        if (screen_ == Screen::Game) list_files();
        update_options();
    }
    // Whether the queue got something done, or tried to, since items_ was taken over.
    bool something_done(const std::vector<Item>& items) const {
        return std::ranges::any_of(items, [&](const Item& item) {
            if (item.state == State::Downloading || item.state == State::Checking || item.state == State::Unpacking) return true;
            const auto was = std::ranges::find(items_, item.id, &Item::id);
            return was != items_.end() && unfinished(*was) && !unfinished(item);
        });
    }

    // Only from the server that is paired: the path means nothing to another one.
    std::string cover_of(const Item& item) const {
        const Account account = account_now();
        return has_menu() && !account.token.empty() && item.origin == account.origin ? item.rom.cover : "";
    }

#ifndef RB_PSP
    // These two are for the Jobs thread.
    void load_speeds() {
        char text[128] = {};
        size_t got = 0;
        if (files_.read(speedsPath_, 0, text, sizeof text, got) != FileResult::Ok) return;
        const Speeds saved = read_speeds({text, got});
        const std::lock_guard<Lock> guard(lock_);
        // Those that were measured meanwhile are newer.
        for (uint64_t Speeds::* speed : {&Speeds::download, &Speeds::check, &Speeds::unpack})
            if (speeds_.*speed == 0) speeds_.*speed = saved.*speed;
    }
    // After a failure the next step that is finished tries it again.
    void save_speeds() {
        Speeds now;
        {
            const std::lock_guard<Lock> guard(lock_);
            now = speeds_;
        }
        files_.write_atomic(speedsPath_, speeds_text(now));
    }
#endif

    // Sets speed_ and stalled_, for the item that is downloaded or checked.
    void measure_speed(const std::vector<Item>& items) {
        const auto item = std::ranges::find_if(items, [](const Item& one) {
            return one.state == State::Downloading || one.state == State::Checking || one.state == State::Unpacking;
        });
        speed_ = 0;
        stalled_ = false;
        if (item == items.end()) return samples_.clear();
        const bool unpacking = item->state == State::Unpacking, checking = item->state == State::Checking || unpacking;
        const uint64_t bytes = checking ? item->checked : item->done;
        const std::string of = item->id + (unpacking ? " zip" : checking ? " " + std::to_string(item->file) : "");
        if (of != speedOf_ || samples_.empty() || bytes < samples_.back().second || lastSecond_ < samples_.back().first) {
            samples_.clear();
            speedOf_ = of;
            speedSince_ = lastSecond_;
        }
        if (samples_.empty() || samples_.back().first != lastSecond_) samples_.emplace_back(lastSecond_, bytes);
        while (samples_.size() > 2 && lastSecond_ - samples_.front().first > speedSeconds) samples_.pop_front();
        stalled_ = !checking && item->silent >= stallSeconds;
        const auto [time, before] = samples_.front();
        if (lastSecond_ > time && (!checking || lastSecond_ - speedSince_ >= checkSeconds))
            speed_ = (samples_.back().second - before) / (lastSecond_ - time);
        if (!checking) measure_sure_speed();
    }
    // Sets lastSpeed_, from the seconds before this one in which bytes came. The two at the ends of a stall count only in part.
    void measure_sure_speed() {
        const size_t count = samples_.size();
        if (count < 3 || samples_[count - 1].second == samples_[count - 2].second) return;
        // came: the last sample before it with new bytes. What was before the first of those can be the end of a stall.
        const bool begins = samples_[0].first == speedSince_ && samples_[1].second != samples_[0].second;
        size_t first = 0, came = 0;
        for (size_t i = 1; i < count; ++i) {
            if (samples_[i].second == samples_[i - 1].second) continue;
            if ((came == 0 && !begins) || samples_[i].first - samples_[came].first > shortGap) first = i;
            came = i;
        }
        const auto [begin, before] = samples_[first];
        const auto [end, after] = samples_[count - 2];
        if (end >= begin + sureSeconds - 1 && after > before) lastSpeed_ = (after - before) / (end - begin);
    }

    std::string downloads_message() const {
        const std::string& own = pages_[static_cast<size_t>(Screen::Downloads)].message;
        if (!own.empty()) return own;
        if (!held_.empty()) return held_ + (queue_.saved() ? "" : (held_.ends_with('.') ? " " : ". ") + std::string("Changes aren't saved yet."));
        if (changes_are_lost()) return "The " RB_STORAGE " isn't there. Changes aren't saved until it is back.";
        if (items_.empty()) return "No downloads yet.";
        if (newOnesPaused_ && all_paused())
            return "Your downloads are paused, so the new ones are paused too. Resume all to start them.";
        switch (queue_.line()) {
            case Line::WaitingForNetwork: return "Waiting for the network" + next_try_text();
            case Line::SignedOut: return "Pair with RomM to go on.";
            default: return "";
        }
    }

    bool any_unfinished() const { return std::ranges::any_of(items_, unfinished); }
    bool all_paused() const {
        return any_unfinished() && std::ranges::none_of(items_, [](const Item& item) {
                   return unfinished(item) && item.state != State::Paused;
               });
    }

    void key_on_downloads(Key key) {
        if (!sideMenu) return key_on_tab_downloads(key);
        Page& shown = page(Screen::Downloads);
        if (key == Key::Downloads) return close_downloads();
        if (key == Key::Back) return downloads_go_back() ? close_downloads() : open_menu();
        if (key == Key::Select && any_unfinished()) pause_or_resume_all();
        if (key == Key::ChangeView) return clear_finished();
        if (items_.empty() || (key != Key::Ok && key != Key::Search)) return;
        const Item item = items_[shown.cursor];
        if (key == Key::Search) return open_options(item);
        if (item.state == State::NeedsAttention) return retry(item);
        if (item.state == State::Paused) resume_one(item.id);
        else if (item.state != State::Ready) queue_.pause(item.id);
        refresh();
    }

    void open_options(const Item& item) {
        OptionsCard card{.id = item.id};
        Page shown{item_name(item), "", {}};
        list_options(card, shown, item);
        page(Screen::Options) = std::move(shown);
        options_ = std::move(card);
    }
    // Only for the main thread, before the View is made: so a key is always for the row that the player sees.
    void follow_options() {
        if (options_ && !follow_queue(*options_, page(Screen::Options), items_)) options_.reset();
    }
    // The card closes only when what the key does has begun. When that throws, the key works again.
    void key_on_options(Key key) {
        if (key == Key::Back) return options_.reset();
        if (key != Key::Ok) return;
        const auto found = std::ranges::find(items_, options_->id, &Item::id);
        if (found == items_.end()) return options_.reset();
        const Item item = *found;
        switch (options_->actions.at(page(Screen::Options).cursor)) {
            case CardAction::Pause: queue_.pause(item.id); break;
            case CardAction::Resume: resume_one(item.id); break;
            case CardAction::TryAgain: retry(item); break;
            case CardAction::GamePage: open_game_of_download(item); break;
            case CardAction::Remove: remove(item); break;
        }
        options_.reset();
        refresh();
    }

    // "Pause all" stays in the queue after its last paused game is gone. The player can't see that, and new downloads
    // would never start.
    void resume_if_nothing_waits() {
        if (std::ranges::none_of(queue_.items(), unfinished)) queue_.resume_all();
    }

    void pause_or_resume_all() {
        newOnesPaused_ = false;
        const bool resume = all_paused();
        if (!resume) queue_.pause_all();
        else queue_.resume_all();
        refresh();
        // They were paused one by one, so that didn't resume any.
        if (resume && all_paused()) {
            for (const Item& item : items_)
                if (unfinished(item)) queue_.resume(item.id);
            refresh();
        }
    }

    // The queue doesn't say whether all of it is paused, or each item by itself. This gives the same result for both.
    void resume_one(const std::string& id) {
        if (all_paused()) {
            for (const Item& other : items_)
                if (unfinished(other) && other.id != id) queue_.pause(other.id);
            queue_.resume_all();
        }
        queue_.resume(id);
    }

    void remove(const Item& item) {
        const auto now = [this, id = item.id] {
            queue_.remove(id);
            refresh();
        };
        if (item.state == State::Ready) return now();  // the game itself stays
        ask("Remove " + item_name(item) + "?", "What was downloaded of it so far is deleted.",
            {{"Keep it", nullptr}, {"Remove it", now}});
    }

    // Only those that the page shows as finished: what refresh hasn't seen yet still has to reach the library.
    void clear_finished() {
        std::set<std::string> ids;
        for (const Item& item : items_)
            if (item.state == State::Ready) ids.insert(item.id);
        if (ids.empty()) return;
        queue_.clear_finished(std::move(ids));
        refresh();
    }

    // False when the player has removed it, or started it again.
    bool needs_attention(const std::string& id) const {
        return std::ranges::any_of(queue_.items(), [&](const Item& item) {
            return item.id == id && item.state == State::NeedsAttention;
        });
    }

    // The game may have changed on the server, so it is looked up again. When it is still the same, the queue goes on with
    // what it has.
    void retry(const Item& item) {
        std::string message = "Asking the server about " + item_name(item);
        later([this, item] {
            // Another press can have started it again already.
            if (!needs_attention(item.id)) {
                const std::lock_guard<Lock> guard(lock_);
                page(Screen::Downloads).message.clear();
                return;
            }
            const Account account = account_now();
            Rom fresh;
            const bool known = !account.token.empty() && account.origin == item.origin &&
                               Romm(*jobsHttp_, account).rom(item.rom.id, fresh) == Api::Ok;
            std::optional<Offer> offer;
            if (known) {
                keep_chosen_files(item, fresh);
                read_disc_ids(fresh, account);
                offer = look({fresh}, From::Retry, item.origin);
                offer->retried = item.id;
                offer->replacing = findsGamesHere && item.replace && replaceable(fresh, *offer);
                const Placement now = place(fresh, folders_);
                if (same_files(now, item.place, findsGamesHere) && (item.replace || offer->keep.existing.empty())) offer.reset();
                // Its licence is gone or no longer good. Trying again says so.
                if (is_licence_only(item) && now.files.empty()) offer.reset();
            }
            find_room(offer, item);
            const std::lock_guard<Lock> guard(lock_);
            page(Screen::Downloads).message.clear();
            // Signed out or removed meanwhile.
            if (account_now().token != account.token || !needs_attention(item.id)) return;
            if (!offer) {
                resume_if_nothing_waits();
                queue_.resume(item.id);
            } else if (offer->clear() && !needs_room(*offer)) start(*offer);
            else if (!offer_ || offer_->from != From::Retry) offerInDownloads_ = std::move(offer);
            show_waiting_offer(true);
            refresh();
        });
        page(Screen::Downloads).message = std::move(message);
        if (!sideMenu) refresh();  // there is one row less below it
    }

    // ---- Making room. Its page is in room_page.hpp; here is what joins it to the queue, the drive and the server. What both
    // consoles do is first; the rest is different, because a PSP looks at its games at other times too.

    template <typename Kind>
    Kind* own_page() const {
        for (const auto& own : own_)
            if (auto* found = dynamic_cast<Kind*>(own.get())) return found;
        return nullptr;
    }

    void ask_to_delete(DeleteQuestion question, std::function<void()> yes) {
        ask(std::move(question.title), std::move(question.message), {{"Go back", nullptr}, {"Delete and download", std::move(yes)}},
            std::move(question.detail), std::move(question.rows));
    }
    // The player has agreed to what is ticked, all on the drive `at`.
    void start_with_room(std::vector<Item> items, std::vector<Deletion> ticked, const std::string& at, const std::string& origin,
                         const std::string& goesOn, From from) {
        // The page has only the games of one drive. Those of the other one stay ticked.
        for (const Deletion& one : queue_.deletions())
            if (drive_of(one.path) != at) ticked.push_back(one);
        std::set<int> started;
        for (Item& item : items) {
            item.origin = origin;
            started.insert(item.rom.id);
        }
        const bool resumes = std::erase_if(items, [&](const Item& item) { return item.id == goesOn; }) > 0;
        resume_if_nothing_waits();
        queue_.add(std::move(items), std::move(ticked));  // together, so that the first one never finds too little space
        if (resumes) queue_.resume(goesOn);
        close_all_own();
        if (sideMenu) {
            if (from == From::Selection) selected_.clear();
            offer_.reset();  // the summary that opened the page
        } else if (from == From::Selection) {
            std::erase_if(selected_, [&](const Game& game) { return started.contains(game.rom.id); });
        }
        if (sideMenu && open_screen() == Screen::Downloads) refresh();
        else open_downloads();
        newOnesPaused_ = all_paused();
    }

    // False when it isn't known which consoles the server has.
    bool begin_server_check() {
        std::vector<int> platforms;
        uint64_t now = 0;
        bool unknown = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            now = lastSecond_;
            unknown = consoles_.empty();
            for (const Console& console : consoles_)
                if (makes_room(console.platform.slug)) platforms.push_back(console.platform.id);
        }
        if (unknown) {
            serverCheck_.forget_old(account_now().origin, now);
            return false;
        }
        std::ranges::sort(platforms);
        serverCheck_.begin(account_now().origin, std::move(platforms), now);
        return true;
    }
#ifdef RB_PSP
    static bool makes_room(const std::string& slug) { return slug == "psp" || slug == "psx"; }
#else
    // Whether a file that was found can be of this console.
    bool makes_room(const std::string& slug) const {
        return std::ranges::any_of(removable_, [&](const Installed& file) { return std::ranges::contains(file.consoles, slug); });
    }

    // Whether the page opens at once: when there is one game, and nothing else to say. Else the summary has a row for it.
    static bool needs_room(const Offer& offer) {
        const BatchPlan& plan = offer.plan();
        return offer.wish() && offer.wish()->items.size() == 1 && !offer.remind && plan.start.empty() && plan.unsupported.empty() &&
               plan.nameClash.empty() && offer.queued.empty() && (offer.replacing || offer.keep.existing.empty());
    }
    static void find_room(Offer&) {}  // look has done it
    // For jobs. A failed download goes on as it is without an offer, unless its own files don't fit.
    void find_room(std::optional<Offer>& offer, const Item& item) {
        if (offer || item.place.files.empty()) return;
        const std::string at(drive_of(item.place.files[0].second.folder));
        uint64_t free = 0;
        if (files_.free_bytes(at, free) != FileResult::Ok) return;
        std::vector<Item> own = {item};
        const bool guessed = add_unpacked(files_, own);
        const uint64_t bytes = bytes_needed(guessed ? item : own[0]);
        if (free >= spareBytes && free - spareBytes >= bytes) return;
        offer = Offer{.from = From::Retry, .origin = item.origin, .retried = item.id};
        offer->keepRoom = std::make_shared<const RoomWish>(RoomWish{.items = {item}, .goesOn = item.id, .drive = at});
    }
    // The page is there at once, and says that it is looking. fresh: means nothing here, each page looks for itself.
    void open_room(const Offer& offer, bool) {
        const RoomWish& wish = *offer.wish();
        auto shown = std::make_unique<RoomPage>(
            wish, RoomNow{}, [this](DeleteQuestion question, std::function<void()> yes) {
                // Yes is for what the page showed when it asked, also when the server has answered since.
                ask_to_delete(std::move(question), [this, known = roomKnown_, yes = std::move(yes)] {
                    const bool now = std::exchange(roomKnown_, known);
                    try {
                        yes();
                    } catch (...) {
                        roomKnown_ = now;
                        throw;
                    }
                });
            },
            [this, origin = offer.origin, goesOn = wish.goesOn, at = wish.drive, from = offer.from, remind = offer.remind](
                std::vector<Item> items, std::vector<Deletion> ticked) {
                // These the page couldn't show without the server's answer. The player agreed to them before.
                if (!roomKnown_)
                    for (const Deletion& one : queue_.deletions())
                        if (one.served) ticked.push_back(one);
                start_with_room(std::move(items), std::move(ticked), at, origin, goesOn, from);
                if (remind) later([this] { files_.write_atomic(remindedPath_, "1\n"); });
            });
        shown->plan_again();
        const auto seen = room_state();
        later([this, visit = ownVisit_] { look_for_removable(visit); });
        own_.push_back(std::move(shown));
        roomChecked_ = roomKnown_ = false;
        serverFailed_.reset();
        roomSeen_ = seen;
    }
    // Something else when a file was deleted or a download has finished.
    std::pair<size_t, size_t> room_state() const {
        return {queue_.deletions().size(), static_cast<size_t>(std::ranges::count(queue_.items(), State::Ready, &Item::state))};
    }
    // Then the open page is out of date.
    void look_for_deleted_games() {
        const RoomPage* room = own_page<RoomPage>();
        if (!room || room->outdated()) return;
        const auto now = room_state();
        if (now == roomSeen_) return;
        later([this, visit = ownVisit_] { look_for_removable(visit); });
        roomSeen_ = now;
    }

    // The rest is for the Jobs thread. visit: ownVisit_ when the page was open. Once it is closed all of this ends.
    RoomPage* room_page(int visit) const { return visit == ownVisit_ ? own_page<RoomPage>() : nullptr; }  // needs lock_ held
    void look_for_removable(int visit) {
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!room_page(visit)) return;
            roomStop_ = false;
        }
        if (stop_) roomStop_ = true;  // it can have come in between
        try {
            std::vector<Installed> found;
            const bool whole = scan_removable(files_, folders_, roomStop_, found);
            if (roomStop_) return;
            removable_ = std::move(found);
            allRemovable_ = whole;
            plan_room_again(visit);
        } catch (const std::exception&) {
            const std::lock_guard<Lock> guard(lock_);
            roomSeen_ = {SIZE_MAX, SIZE_MAX};  // a page that has a list already tries it again
            throw;
        }
    }
    // The page with the newest state of the queue and the server, and with what the player has ticked meanwhile.
    void plan_room_again(int visit) {
        const bool known = begin_server_check() && serverCheck_.complete();
        const auto ticked_in = [&](const RoomPage& room) {
            std::vector<Deletion> ticked = queue_.deletions();
            if (room.outdated()) return ticked;
            // Those that couldn't be shown until now are ticked too.
            std::erase_if(ticked, [&](const Deletion& one) { return roomKnown_ || !known || !one.served; });
            std::ranges::move(room.ticked(), std::back_inserter(ticked));
            return ticked;
        };
        for (;;) {
            RoomWish wish;
            std::vector<Deletion> ticked;
            {
                const std::lock_guard<Lock> guard(lock_);
                const RoomPage* room = room_page(visit);
                if (!room) return;
                wish = room->wish();
                ticked = ticked_in(*room);
            }
            // Before the free space: what arrives in between then counts twice, and never not at all.
            std::vector<Item> queued = queue_.items();
            uint64_t free = 0;
            if (files_.free_bytes(wish.drive, free) != FileResult::Ok) {
                const std::lock_guard<Lock> guard(lock_);
                RoomPage* room = room_page(visit);
                if (room && room->outdated()) room->fail("The " RB_STORAGE " can't be read. Go back and try again.");
                return;
            }
            bool guessed = add_unpacked(files_, wish.items);
            guessed = add_unpacked(files_, queued) || guessed;
            RoomNow now = plan_for(wish, removable_, serverCheck_.games(), queued, ticked, free, wish.drive);
            now.plan.needed += ownFileBytes;
            now.whole = allRemovable_;
            now.known = known;
            now.guessed = guessed;
            const std::lock_guard<Lock> guard(lock_);
            RoomPage* room = room_page(visit);
            if (!room) return;
            if (ticked_in(*room) != ticked) continue;
            room->update(std::move(now));
            freeBytes_ = free;
            roomChecked_ = known;
            roomKnown_ = roomKnown_ || known;
            return;
        }
    }
    bool server_wanted() const {  // needs lock_ held
        const RoomPage* room = own_page<RoomPage>();
        return room && !room->outdated() && !roomChecked_ && !(serverFailed_ && lastSecond_ - *serverFailed_ < serverSeconds);
    }
    // The next games of the server. Doesn't throw.
    void check_server() {
        bool worked = false;
        try {
            int visit = 0;
            {
                const std::lock_guard<Lock> guard(lock_);
                visit = ownVisit_;
            }
            Romm romm(*jobsHttp_, account_now());
            worked = begin_server_check() && serverCheck_.load(romm);
            if (worked && serverCheck_.complete()) {
                plan_room_again(visit);
                const std::lock_guard<Lock> guard(lock_);
                worked = roomChecked_ || !room_page(visit);
            }
        } catch (const std::exception&) {
            worked = false;
        }
        if (worked) return;
        const std::lock_guard<Lock> guard(lock_);
        serverFailed_ = lastSecond_;
    }
#endif

    // ---- What only a PSP has: tabs in place of the menu, its own way to make room, and folders to choose. Its pages are in
    // options_page.hpp, room_page.hpp and folder_page.hpp; here is what joins them to the queue, the memory stick and the server.

    const Page& page_of(Screen screen) const {
        return screen == Screen::Own ? own_.back()->page() : pages_[static_cast<size_t>(screen)];
    }
#ifdef RB_PSP
    Progress progress() const { return {speed_, stalled_, !held_.empty()}; }
    uint64_t expected_speed() const { return lastSpeed_ > 0 ? lastSpeed_ : usualSpeed; }
    std::string time_for(const Game& game) const { return game.downloadable ? about_time(game.bytes, expected_speed()) : ""; }
    static std::string in_list(const Item& item) { return short_state(item); }

    // The app's own drive is out, so the queue can't save anything. A PSP Go's own storage can't be taken out.
    bool changes_are_lost() const {
        return games_drive() == gameDrives[0] && queue_.drive_out();
    }
    std::string next_try_text() const {
        const int seconds = queue_.next_try();
        if (seconds == 0) return ". It goes on by itself.";
        return ". Trying again in " + std::to_string(seconds) + (seconds == 1 ? " second." : " seconds.");
    }
    // The queue doesn't keep the name of a game's console.
    void name_consoles(std::vector<Item>& items) const {
        for (Item& item : items) {
            if (!item.rom.console.empty()) continue;
            const auto found = std::ranges::find(consoles_, item.rom.platformSlug, [](const Console& one) { return one.platform.slug; });
            if (found != consoles_.end()) item.rom.console = found->platform.name;
        }
    }

    void finish_view(View& view, Screen screen) const {
        const std::string free = freeBytes_ > 0 ? size_text(freeBytes_) + " free" : "";
        view.detail = view.detail.empty() ? page_of(screen).detail : view.detail;
        if (screen == Screen::Home || screen == Screen::Settings || screen == Screen::Summary) view.detail = free;
        if (screen == Screen::Own && own_page<FirstFoldersPage>()) view.detail = free;
        if (screen == Screen::Game) view.detail = short_console(game_.rom.console.empty() ? platform_.name : game_.rom.console);
        if (screen == Screen::Games) view.title = short_console(view.title);
        for (Tile& tile : view.tiles) tile.name = short_console(tile.name);
        if (screen == Screen::Downloads) {
            view.detail = downloads_text(items_, progress());
            const bool nothing = items_.empty() && held_.empty() && !changes_are_lost();
            view.warns = !nothing && !view.message.empty() && page_of(screen).message.empty();
        }
        if (screen == Screen::Own) view.warns = own_.back()->warns();
        view.working = to_go(items_) > 0 && queue_.line() != Line::SignedOut;
        view.asks = screen == Screen::Question;
        if (screen == Screen::Settings && networkName_)
            for (Row& row : view.rows)
                if (row.text == networkText) row.detail = networkName_();
    }

    // The shell shows its battery on Downloads.
    std::string tab_bar(Screen screen) const {
        switch (screen) {
            case Screen::Address:
            case Screen::Pairing: return any_unfinished() ? "Your downloads are kept and go on after pairing." : "";
            case Screen::Home: {
                const Console* console = console_at_cursor();
                if (console && !console->why.empty()) return console->why;
                const size_t left = to_go(items_);
                if (left > 0 && !held_.empty()) return held_;
                return left == 0 ? "" : std::to_string(left) + (left == 1 ? " download left" : " downloads left");
            }
            case Screen::Games:
            case Screen::Sort: {
                uint64_t bytes = 0;
                for (const Game& game : selected_) bytes += game.bytes;
                return selection_text(selected_.size(), bytes, {});
            }
            case Screen::Game: return freeBytes_ > 0 ? size_text(freeBytes_) + " free" : "";
            case Screen::Summary: {
                const size_t count = offer_ ? (offer_->replacing ? offer_->replace : offer_->keep).start.size() : 0;
                return count == 0 ? "" : games_text(count) + (count == 1 ? " fits" : " fit");
            }
            case Screen::Own: return own_.back()->bar();
            default: return "";
        }
    }

    // The most important ones first. The shell draws those that fit.
    std::vector<std::pair<Key, std::string>> tab_keys(Screen screen) const {
        std::vector<std::pair<Key, std::string>> keys;
        const auto add = [&](Key key, const char* text) { keys.emplace_back(key, text); };
        const Page& page = page_of(screen);
        const bool pages = page.rows.size() > page.shown;
        switch (screen) {
            case Screen::Address:
                add(Key::Ok, "Type the address");
                if (!account_now().token.empty()) add(Key::Back, "Back");
                break;
            case Screen::Pairing:
                if (!pairing_ && !busy_) add(Key::Ok, "New code");
                add(Key::Back, "Another server");
                break;
            case Screen::Home:
                if (!busy_ && shown_consoles() == 0) add(Key::Ok, "Try again");
                if (console_at_cursor() && console_at_cursor()->why.empty()) add(Key::Ok, "Open");
                if (shown_consoles() > 0) add(Key::Search, "Search all");
                add(Key::NextTab, "Menu");
                add(Key::Downloads, "Downloads");
                break;
            case Screen::Games:
                if (games_.at(games_.cursor())) {
                    add(Key::Ok, "Open");
                    add(Key::Select, "Select");
                } else if (games_.total() == 0 || (games_missing() && !listProblem_.empty())) {
                    add(Key::Ok, "Try again");
                }
                if (!selected_.empty()) add(Key::Downloads, "Download");
                add(Key::Search, search_.empty() ? "Search" : "New search");
                if (!games_.letters().empty()) add(Key::NextLetter, "Letter");
                add(Key::Back, "Back");
                add(Key::ChangeView, asList_.value ? "Covers" : "List");
                add(Key::Sort, "Sort");
                if (games_.total() > shape().page()) add(Key::Next, "Page");
                if (selected_.empty()) add(Key::Downloads, "Downloads");
                break;
            case Screen::Game:
                if (at_row()) {
                    const GameRow::Kind kind = gameRows_[page.cursor].kind;
                    if (kind == GameRow::Queued) add(Key::Ok, "Open Downloads");
                    if (kind == GameRow::Download) add(Key::Ok, game_.onThisPs3 ? "Download again" : "Download");
                }
                if (pages) add(Key::Next, "Page");
                add(Key::Back, "Back");
                add(Key::Downloads, "Downloads");
                break;
            case Screen::Downloads:
                if (page.cursor < items_.size()) {
                    const Item& item = items_[page.cursor];
                    add(Key::Ok, "Options");
                    if (unfinished(item)) add(Key::Select, item.state == State::Paused ? "Resume" : "Pause");
                    if (can_go_to_top(item)) add(Key::Search, "To the top");
                }
                if (std::ranges::contains(items_, State::Ready, &Item::state)) add(Key::ChangeView, "Clear finished");
                add(Key::NextTab, "Menu");
                add(Key::Back, downloads_go_back() ? "Back" : "Home");
                break;
            case Screen::Settings:
                if (on_setting(disconnectText)) add(Key::Ok, "Choose");
                else if (page.cursor < page.rows.size()) add(Key::Ok, "Change");
                add(Key::NextTab, "Menu");
                add(Key::Back, "Home");
                add(Key::Downloads, "Downloads");
                break;
            case Screen::Own:
                keys = own_.back()->keys();
                if (own_.back()->can_close()) add(Key::Back, "Back");
                break;
            case Screen::Summary:
                if (page.cursor < choices_.size()) add(Key::Ok, "Download");
                if (pages) add(Key::Next, "Page");
                add(Key::Back, "Back");
                break;
            case Screen::Question:
                if (page.cursor + answers_.size() >= page.rows.size()) add(Key::Ok, "Choose");
                if (pages) add(Key::Next, "Page");
                add(Key::Back, "Back");
                break;
            case Screen::Options:
            case Screen::Sort:
                add(Key::Ok, "Choose");
                add(Key::Back, "Back");
                break;
        }
        return keys;
    }

    // ---- One game

    // Whether a download would leave this one where it is.
    static bool is_elsewhere(const Installed& game, const Placement& placed) {
        return std::ranges::none_of(placed.files, [&](const auto& file) {
            const Place& to = file.second;
            return same_name(game.path, game.kind == OnStick::Eboot ? to.folder : to.folder + "/" + to.name);
        });
    }
    // For jobs, after a look at the stick. plan: what that found.
    void find_on_stick(Game& game, const Stick* stick, const BatchPlan& plan) const {
        const Installed* found = stick && game.onThisPs3 ? stick->find(game.rom) : nullptr;
        game.hereIn = found ? found->path.substr(0, found->path.rfind('/')) : "";
        game.hereBytes = found ? found->bytes : 0;
        game.hereElsewhere = found ? is_elsewhere(*found, place(game.rom, folders_)) : plan.otherEnding.contains(game.rom.id);
    }

    void list_game() {
        std::vector<Row> rows;
        std::vector<GameRow> gameRows;
        const Item* queued = queued_game();
        game_page(game_, place(game_.rom, folders_), queued, progress(), expected_speed(), rows, gameRows);
        show_game_rows(std::move(rows), std::move(gameRows), "");
    }

    // For jobs: what is on the stick has changed, or where games go. Looks again for the games that are here.
    void look_at_games_again() {
        std::vector<Rom> roms;
        std::set<std::string> arrived;
        {
            const std::lock_guard<Lock> guard(lock_);
            games_.each([&](const Game& game) { roms.push_back(game.rom); });
            if (screen_ == Screen::Game) roms.push_back(game_.rom);
            arrived = arrived_;
        }
        stickScanned_ = false;
        if (!roms.empty()) {
            const Stick* stick = stick_for(roms, false);
            const BatchPlan here = plan_batch(roms, folders_, files_, {}, false, {}, false, stick, true);
            const bool sure = !stick || stickScanned_;
            std::map<int, Game> found;  // by id; without what isn't about the stick
            for (Rom& rom : roms) {
                const int id = rom.id;
                Game& game = found[id] = {.rom = std::move(rom)};
                game.onThisPs3 = std::ranges::contains(here.existing, id, &Rom::id);
                find_on_stick(game, stick, here);
            }
            const std::lock_guard<Lock> guard(lock_);
            const auto take = [&](Game& game) {
                const auto now = found.find(game.rom.id);
                if (now == found.end() || (!sure && game.onThisPs3)) return;
                game.onThisPs3 = now->second.onThisPs3;
                game.hereIn = now->second.hereIn;
                game.hereBytes = now->second.hereBytes;
                game.hereElsewhere = now->second.hereElsewhere;
            };
            games_.each(take);
            take(game_);
            for (const std::string& id : arrived) arrived_.erase(id);
            if (here.spaceKnown) freeBytes_ = here.freeBytes;
            if (screen_ == Screen::Game) list_files();
        }
        plan_room_again();
    }
    // Two seconds after the queue has begun to delete one, because it takes a moment.
    void look_for_deleted_games() {
        const size_t ticked = queue_.deletions().size();
        if (ticked < ticked_) deletedAt_ = lastSecond_;
        ticked_ = ticked;
        if (!deletedAt_ || lastSecond_ - *deletedAt_ < 2) return;
        later([this] { look_at_games_again(); });
        deletedAt_.reset();
        spaceWanted_ = true;
    }

    // ---- Downloads

    void key_on_tab_downloads(Key key) {
        if (key == Key::Back) return close_downloads();
        if (key == Key::ChangeView) return clear_finished();
        if (items_.empty()) return;
        const Item item = items_[page(Screen::Downloads).cursor];
        if (key == Key::Ok) {
            own_.push_back(std::make_unique<OptionsPage>(item, all_paused(), progress(),
                                                         [this](Option option, const Item& chosen) { use_option(option, chosen); }));
        } else if (key == Key::Select && unfinished(item)) {
            if (item.state == State::Paused) resume_one(item.id);
            else queue_.pause(item.id);
            refresh();
        } else if (key == Key::Search && can_go_to_top(item)) {
            queue_.to_top(item.id);
            refresh();
        }
    }
    void use_option(Option option, const Item& item) {
        close_own();
        switch (option) {
            case Option::TryAgain: return retry(item);
            case Option::Pause: queue_.pause(item.id); break;
            case Option::Resume: resume_one(item.id); break;
            case Option::ToTop: queue_.to_top(item.id); break;
            case Option::Remove: queue_.remove(item.id); break;
            case Option::PauseAll:
            case Option::ResumeAll: return pause_or_resume_all();
        }
        refresh();
    }
    void update_options() {
        OptionsPage* options = own_page<OptionsPage>();
        if (options && !options->update(items_, all_paused(), progress())) close_own();
    }

    // ---- Making room

    static bool needs_room(const Offer& offer) { return offer.room != nullptr; }

    // For jobs. Whether the offer fits, and if not, what the page needs.
    void find_room(Offer& offer) {
        const BatchPlan& plan = offer.plan();
        const size_t skipped = (offer.replacing ? 0 : plan.existing.size()) + plan.unsupported.size() + plan.nameClash.size() + offer.queued.size();
        if (plan.spaceKnown && !plan.start.empty())
            offer.room = room_for({.items = in_queue_order(plan.start), .skipped = skipped, .drive = drive()}, plan.freeBytes);
    }
    // The same for a failed download. Without an offer it goes on as it is, unless it doesn't fit.
    void find_room(std::optional<Offer>& offer, const Item& item) {
        if (offer) return find_room(*offer);
        // It goes on where it began, which can be the other drive.
        const std::string at = item.place.files.empty() ? drive() : std::string(drive_of(item.place.files[0].second.folder));
        uint64_t free = 0;
        if (files_.free_bytes(at, free) != FileResult::Ok) return;
        auto room = room_for({.items = {item}, .goesOn = item.id, .drive = at}, free);
        if (room) offer = Offer{.from = From::Retry, .origin = item.origin, .retried = item.id, .room = std::move(room)};
    }
    // Null when it fits.
    std::shared_ptr<const std::pair<RoomWish, RoomNow>> room_for(RoomWish wish, uint64_t free) {
        const std::vector<Item> queued = queue_.items();
        if (that_fit(wish.items, taken_by(queued, wish.goesOn, wish.drive), free + freed_by(wish, queued)).size() == wish.items.size()) return {};
        scan_stick(false, wish.drive);
        begin_server_check();
        RoomNow now = plan_for(wish, stick_.games(), serverCheck_.games(), queued, queue_.deletions(), free, wish.drive);
        // What the player has agreed to delete for the downloads before them is enough for some more small ones.
        const bool small = std::ranges::all_of(wish.items, [](const Item& item) { return item.total < smallBytes; });
        if (small && fits_with_confirmed(now, free)) return {};
        return std::make_shared<const std::pair<RoomWish, RoomNow>>(std::move(wish), std::move(now));
    }
    // fresh: false when it was planned some time ago. Then it is planned again before the player can choose, with the games
    // that are ticked now: Queue::add replaces them all.
    void open_room(const Offer& offer, bool fresh) {
        auto shown = std::make_unique<RoomPage>(
            offer.room->first, offer.room->second,
            [this](DeleteQuestion question, std::function<void()> yes) { ask_to_delete(std::move(question), std::move(yes)); },
            [this, origin = offer.origin, goesOn = offer.room->first.goesOn, at = offer.room->first.drive, from = offer.from](
                std::vector<Item> items, std::vector<Deletion> ticked) {
                start_with_room(std::move(items), std::move(ticked), at, origin, goesOn, from);
            });
        if (!fresh || queue_.deletions() != offer.room->second.plan.deletions()) {
            shown->plan_again();
            later([this] { plan_room_again(); });
        }
        own_.push_back(std::move(shown));
        roomChecked_ = false;
        serverFailed_.reset();
    }
    // For jobs: the page with the newest state of the stick and the queue, and with what the player has ticked meanwhile.
    void plan_room_again() {
        for (;;) {
            RoomWish wish;
            std::vector<Deletion> ticked;
            const auto ticked_in = [this](const RoomPage& room) { return room.outdated() ? queue_.deletions() : room.ticked(); };
            {
                const std::lock_guard<Lock> guard(lock_);
                const RoomPage* room = own_page<RoomPage>();
                if (!room) return;
                wish = room->wish();
                ticked = ticked_in(*room);
            }
            uint64_t free = 0;
            if (files_.free_bytes(wish.drive, free) != FileResult::Ok) {
                const std::lock_guard<Lock> guard(lock_);
                RoomPage* room = own_page<RoomPage>();
                if (room && room->outdated()) room->fail("The " RB_STORAGE " isn't there.");
                return;
            }
            scan_stick(false, wish.drive);
            RoomNow now = plan_for(wish, stick_.games(), serverCheck_.games(), queue_.items(), ticked, free, wish.drive);
            const std::lock_guard<Lock> guard(lock_);
            RoomPage* room = own_page<RoomPage>();
            if (!room) return;
            if (ticked_in(*room) != ticked) continue;
            room->update(std::move(now));
            return;
        }
    }

    // The rest is for the Jobs thread.
    bool server_wanted() const {  // needs lock_ held
        return own_page<RoomPage>() && !roomChecked_ && !(serverFailed_ && lastSecond_ - *serverFailed_ < serverSeconds);
    }
    // The next games of the server. Doesn't throw.
    void check_server() {
        bool worked = false;
        try {
            Romm romm(*jobsHttp_, account_now());
            worked = begin_server_check() && serverCheck_.load(romm);
            if (worked && serverCheck_.complete()) {
                std::string at;
                {
                    const std::lock_guard<Lock> guard(lock_);
                    if (const RoomPage* room = own_page<RoomPage>()) at = room->wish().drive;
                }
                scan_stick(false, at);
                std::vector<std::pair<std::string, OnServer>> known;
                for (const Installed& game : stick_.games()) known.emplace_back(game.path, serverCheck_.games().look(game));
                const std::lock_guard<Lock> guard(lock_);
                if (RoomPage* room = own_page<RoomPage>()) room->update(known);
                roomChecked_ = true;
            }
        } catch (const std::exception&) {
            worked = false;
        }
        if (worked) return;
        const std::lock_guard<Lock> guard(lock_);
        serverFailed_ = lastSecond_;
    }

    // ---- Folders

    // Once, over Home after the first pairing.
    void ask_for_folders() {
        if (foldersKnown_ || !own_.empty()) return;
        own_.push_back(std::make_unique<FirstFoldersPage>([this](Folders folders) {
            use_folders(std::move(folders));
            foldersKnown_ = true;
            close_own();
        }));
        try {
            later([this] {
                const Folders found = find_folders(files_, games_drive(), &stop_);
                const std::lock_guard<Lock> guard(lock_);
                if (auto* shown = own_page<FirstFoldersPage>()) shown->fill(found);
            });
        } catch (...) {
            own_.pop_back();
            throw;
        }
    }
    // The player wants these. The Jobs thread saves them, and looks for the games that are there.
    void use_folders(Folders folders) {
        const bool keep = keepFolders_ || foldersUnread_;
        later([this, folders, keep] {
            const bool saved = !keep && save_folders(files_, folders);
            {
                const std::lock_guard<Lock> guard(lock_);
                folders_ = folders;
                if (screen_ == Screen::Game) list_files();
                if (!saved) tell_unsaved_folders();
            }
            look_at_games_again();
            look_at_space();
        });
        chosenFolders_ = std::move(folders);
        keepFolders_ = keep;
        foldersUnread_ = false;
        list_settings();
    }
    void tell_unsaved_folders() {
        std::string message = std::string("The folders couldn't be saved. They are used until ") + appName + " is closed.";
        if (FoldersPage* shown = own_page<FoldersPage>()) shown->tell(std::move(message));
        else page(open_screen()).message = std::move(message);
    }
    // For jobs: the file couldn't be read at the start. The player's own choice since then comes first.
    void read_folders_again() {
        bool unread = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!foldersUnread_) return;
        }
        const auto found = load_folders(files_, unread);
        if (!found) return;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!std::exchange(foldersUnread_, false)) return;
            folders_ = chosenFolders_ = *found;
            list_settings();
        }
        look_at_games_again();
    }
    std::vector<FolderChoice> choices_of_folders(bool bothDrives) const {
        std::vector<Platform> consoles;
        for (const Console& console : consoles_) consoles.push_back(console.platform);
        return folder_choices(chosenFolders_, consoles, bothDrives);
    }
    void open_folders() {
        auto shown = std::make_unique<FoldersPage>(choices_of_folders(false), [this](const FolderChoice& choice) { choose_folder(choice); });
        // A look at the drives is needed to know whether there are two.
        later([this, visit = ownVisit_] {
            bothDrives_ = both_drives(files_);
            read_folders_again();
            update_folders(visit);
        });
        shown->wait();
        own_.push_back(std::move(shown));
    }
    // For jobs. message: what the page says then.
    void update_folders(int visit, std::string message = "") {
        const std::lock_guard<Lock> guard(lock_);
        FoldersPage* shown = own_page<FoldersPage>();
        if (!shown || visit != ownVisit_) return;
        shown->update(choices_of_folders(bothDrives_));
        shown->done();
        shown->tell(std::move(message));
    }
    void choose_folder(const FolderChoice& choice) {
        FoldersPage* shown = own_page<FoldersPage>();
        if (!shown) return;
        if (choice.what == FolderChoice::Drive) {
            const std::string other(choice.folder == gameDrives[0] ? gameDrives[1] : gameDrives[0]);
            later([this, other, visit = ownVisit_] {
                Folders found = find_folders(files_, other, &stop_);
                {
                    const std::lock_guard<Lock> guard(lock_);
                    if (visit != ownVisit_ || !own_page<FoldersPage>()) return;
                    use_folders(std::move(found));
                }
                update_folders(visit, std::string("The folders were looked up again ") +
                                          (other == "ef0:" ? "in the system storage." : "on the memory stick."));
            });
        } else {
            later([this, choice, visit = ownVisit_] {
                std::vector<std::string> folders = folders_to_choose(files_, choice, stop_);
                const std::lock_guard<Lock> guard(lock_);
                FoldersPage* below = own_page<FoldersPage>();
                if (!below || visit != ownVisit_) return;
                own_.push_back(std::make_unique<PickFolderPage>(choice, std::move(folders), [this, choice](const std::string& folder) {
                    use_folders(with_folder(chosenFolders_, choice, folder));
                    close_own();
                    if (FoldersPage* list = own_page<FoldersPage>()) list->update(choices_of_folders(bothDrives_));
                }));
                below->done();
            });
        }
        shown->wait();
    }
#else
    static void ask_for_folders() {}
    static void open_folders() {}
    static void find_on_stick(Game&, const Stick*, const BatchPlan&) {}
    void look_at_games_again() { look_for_licences(); }
    static void update_options() {}
    static bool changes_are_lost() { return false; }
    static std::string next_try_text() { return {}; }
    static void name_consoles(std::vector<Item>&) {}
    static void key_on_tab_downloads(Key) {}
    static std::string time_for(const Game&) { return {}; }
    static std::string in_list(const Item& item) { return item_state(item); }
    static void finish_view(View&, Screen) {}
    static std::string tab_bar(Screen) { return {}; }
    static std::vector<std::pair<Key, std::string>> tab_keys(Screen) { return {}; }
#endif

    // ---- What the View adds

    // One page, without what is below or on top of it.
    View view_of(Screen screen) const {
        View view;
        const Page& page = page_of(screen);
        const std::string origin = account_now().origin;
        view.kind = kind(screen);
        if (sideMenu && has_menu()) {
            for (const auto& [place, text] : menuPlaces)
                view.menu.push_back({text, place == MenuPlace::Downloads ? static_cast<int>(to_go(items_)) : 0});
            view.place = static_cast<int>(own_.empty() ? place_ : MenuPlace::Downloads);  // the page for making room is for those
            view.inMenu = in_menu();
            view.who = shown_server(origin);
        }
        view.title = page.title;
        view.message = screen == Screen::Downloads ? downloads_message() : page.message;
        if (screen == Screen::Game && view.message.empty()) view.message = gameNote_;
        if (screen == Screen::Home && view.message.empty() && !busy_ && !consoles_.empty() && shown_consoles() == 0)
            view.message = "Your RomM server has no games for this " RB_DEVICE ".\nSettings can show all consoles.";
        if (screen == Screen::Address && view.message.empty())
            view.message = "Type the address of your RomM server, for example romm.example.com";
        if (!sideMenu && screen == Screen::Pairing && view.message.empty() && pairing_) view.message = "Waiting for you to allow it";
        view.waiting = (busy_ && screen == screen_) || (screen == Screen::Own && own_.back()->waiting());
        view.keyboard = keyboard_;
        view.total = static_cast<int>(page.rows.size());
        if (!page.rows.empty()) {
            const size_t end = std::min(page.first + page.shown, page.rows.size());
            view.rows.assign(page.rows.begin() + static_cast<std::ptrdiff_t>(page.first),
                             page.rows.begin() + static_cast<std::ptrdiff_t>(end));
            view.first = static_cast<int>(page.first);
            view.answers = static_cast<int>(page.answers);
            if (takes_cursor(page.rows[page.cursor])) view.cursor = static_cast<int>(page.cursor - page.first);
        }
        if (screen == Screen::Downloads && !page.rows.empty()) {
            for (Row& row : view.rows) row.coverReady = cover_ready(row.cover);
            Row& chosen = view.rows[page.cursor - page.first];
            if (chosen.step.text.empty()) chosen.files = file_lines(items_[page.cursor]);  // a step names its file
        }
        if (screen == Screen::Home) add_tiles(view);
        if (screen == Screen::Downloads) view.detail = queue_text(items_);
        if (screen == Screen::Own) {
            view.detail = page.detail;
            view.space = own_.back()->space();
        }
        if (screen == Screen::Games) {
            const int first = games_.first(), total = std::max(games_.total(), 0);
            for (int place = first; place < std::min(first + shape().shown, total); ++place) view.cells.push_back(cell_at(place, origin));
            view.asList = asList_.value;
            view.first = first;
            view.total = total;
            if (total > 0) {
                view.cursor = games_.cursor() - first;
                view.detail = games_text(static_cast<size_t>(total));
            }
            for (const Letter& letter : games_.letters()) view.letters += letter.name;
            view.letter = games_.letter();
            view.fromZ = sort_.value == Sort::NameDown;
            if (view.message.empty()) {
                view.message = games_message();
                view.waiting = games_missing() && listProblem_.empty();
            }
        }
        if (screen == Screen::Game) view.cells.push_back(cell(game_));
        if (screen == Screen::Pairing && pairing_) view.qr = shown_address(pairing_->code.pageWithCode);
        view.bar = bar(screen);
        view.keys = keys(screen);
        if (!sideMenu) finish_view(view, screen);
        return view;
    }

    // origin: of the server that is paired.
    Cell cell_at(int place, const std::string& origin) const {
        if (!games_.loaded(place)) return {.loaded = false};
        const Game* game = games_.at(place);
        if (!game) return {.name = "This game can't be shown"};
        Cell result = cell(*game);
        if (!asList_.value && sideMenu) return result;
        if (const Item* item = download_of(*game, origin)) {
            result.state = in_list(*item);
            result.inDownloads = true;
        } else if (game->onThisPs3) {
            result.state = "On this " RB_DEVICE;
        } else if (!game->downloadable) {
            result.state = "Can't be downloaded";
        }
        if (!game->downloadable) {
            uint64_t bytes = 0;  // of all that RomM has
            for (const RomFile& file : game->rom.files) bytes += file.size;
            result.size = bytes > 0 ? size_text(bytes) : "";
        }
        return result;
    }

    // On a PSP there is little room, and its players know it by this name. Another name that the player gave it stays.
    static std::string short_console(const std::string& name) { return !sideMenu && name == "PlayStation Portable" ? "PSP" : name; }
    Cell cell(const Game& game) const {
        return {.id = game.rom.id,
                .name = game.rom.name,
                .size = game.downloadable ? size_text(game.bytes) : "Can't be downloaded",
                .cover = game.rom.cover,
                .coverReady = cover_ready(game.rom.cover),
                .onThisPs3 = game.onThisPs3,
                .selected = std::ranges::any_of(selected_, [&](const Game& g) { return g.rom.id == game.rom.id; }),
                .console = all_consoles() ? short_console(game.rom.console) : "",
                .time = time_for(game)};
    }

    std::string bar(Screen screen) const {
        if (!sideMenu) return tab_bar(screen);
        const auto free = freeBytes_ > 0 ? std::optional(freeBytes_) : std::nullopt;
        switch (screen) {
            case Screen::Games:
            case Screen::Sort: {
                uint64_t bytes = 0;
                for (const Game& game : selected_) bytes += game.bytes;
                return selection_text(selected_.size(), bytes, free);
            }
            case Screen::Options:
            case Screen::Home:
            case Screen::Game:
            case Screen::Downloads:
            case Screen::Settings:
            case Screen::Summary:
            case Screen::Own: return selection_text(0, 0, free);
            case Screen::Address:
            case Screen::Pairing: return any_unfinished() ? "Your downloads are kept and go on after pairing." : "";
            case Screen::Question: break;
        }
        return "";
    }

    std::vector<std::pair<Key, std::string>> keys(Screen screen) const {
        if (!sideMenu) return tab_keys(screen);
        std::vector<std::pair<Key, std::string>> keys;
        const auto add = [&](Key key, const char* text) { keys.emplace_back(key, text); };
        const Page& page = pages_[static_cast<size_t>(screen)];
        const size_t at = page.cursor;
        const auto add_pages = [&] {
            if (page.rows.size() > static_cast<size_t>(rowsShown)) add(Key::Next, "Page");
        };
        if (in_menu()) {
            add(Key::Ok, "Open");
            return keys;
        }
        switch (screen) {
            case Screen::Address:
                add(Key::Ok, "Type the address");
                if (!account_now().token.empty()) add(Key::Back, "Back");
                break;
            case Screen::Pairing:
                if (!pairing_ && !busy_) add(Key::Ok, "New code");
                add(Key::Back, "Another server");
                break;
            // On the pages with the menu, that shows Downloads.
            case Screen::Home:
                if (!busy_ && shown_consoles() == 0) add(Key::Ok, "Try again");
                if (console_at_cursor() && console_at_cursor()->why.empty()) add(Key::Ok, "Open");
                if (shown_consoles() > 0) add(Key::Search, "Search all");
                add(Key::Back, "Menu");
                return keys;
            case Screen::Settings:
                if (on_setting(showAllText) || on_setting(deleteZipsText)) add(Key::Ok, "Change");
                if (on_setting(disconnectText)) add(Key::Ok, "Choose");
                add(Key::Back, "Menu");
                return keys;
            case Screen::Games:
                if (games_.at(games_.cursor())) {
                    add(Key::Ok, "Open");
                    add(Key::Select, "Select");
                } else if (games_.total() == 0 || (games_missing() && !listProblem_.empty())) {
                    add(Key::Ok, "Try again");
                }
                add(Key::Search, "Search");
                add(Key::ChangeView, asList_.value ? "Covers" : "List");
                add(Key::Sort, "Sort");
                if (games_.total() > shape().page()) add(Key::Next, "Page");
                if (!games_.letters().empty()) add(Key::NextLetter, "Letter");
                // Without a selection Start opens Downloads here too. The bar has no room to say so.
                if (!selected_.empty()) add(Key::Downloads, "Download");
                add(Key::Back, search_.empty() || all_consoles() ? "Home" : "End the search");
                return keys;
            case Screen::Game:
                if (at_row()) {
                    const GameRow::Kind kind = gameRows_[at].kind;
                    if (kind == GameRow::Choice) add(Key::Select, "Choose");
                    if (kind == GameRow::Queued) add(Key::Ok, "Open Downloads");
                    if (kind == GameRow::Licence || kind == GameRow::Download) add(Key::Ok, "Download");
                }
                add_pages();
                add(Key::Back, "Back");
                if (!button()) break;
                add(Key::Downloads, *button() == GameRow::Licence ? licenceButton : "Download");
                return keys;
            case Screen::Downloads:
                if (at < items_.size()) {
                    const State state = items_[at].state;
                    if (state == State::NeedsAttention) add(Key::Ok, "Try again");
                    else if (state != State::Ready) add(Key::Ok, state == State::Paused ? "Resume" : "Pause");
                    add(Key::Search, "Options");
                }
                if (any_unfinished()) add(Key::Select, all_paused() ? "Resume all" : "Pause all");
                if (std::ranges::contains(items_, State::Ready, &Item::state)) add(Key::ChangeView, "Clear finished");
                add_pages();
                add(Key::Back, downloads_go_back() ? "Back" : "Menu");
                return keys;
            case Screen::Sort:
                add(Key::Ok, "Choose");
                add(Key::Back, "Back");
                return keys;
            case Screen::Options:
                add(Key::Ok, "Choose");
                add(Key::Back, "Close");
                return keys;
            case Screen::Own:
                keys = own_.back()->keys();
                add(Key::Back, "Back");
                return keys;
            case Screen::Summary:
            case Screen::Question:
                if (screen == Screen::Question || at < choices_.size()) add(Key::Ok, "Choose");
                add_pages();
                add(Key::Back, "Back");
                return keys;
        }
        add(Key::Downloads, "Downloads");
        return keys;
    }

    static constexpr char codeExpired[] = "The code has expired. Get a new code to try again.";
    static constexpr char licenceButton[] = "Download the licence";
    static constexpr char licenceIsHere[] = "Its licence is already on this " RB_DEVICE ".";
    static constexpr char showAllText[] = "Show all consoles";
    static constexpr char deleteZipsText[] = "Delete zips after unpacking";
    static constexpr char disconnectText[] = "Disconnect from RomM";
    static constexpr char serverText[] = "RomM server";
    // These are only on a PSP.
    static constexpr char networkText[] = "Wi-Fi connection";
    static constexpr char whenDoneText[] = "When downloads are done";
    static constexpr char foldersText[] = "Folders";
    static inline const std::string searchAll = "Search all consoles";

    Files& files_;
    // Written when the player has seen the reminder about the automatic power-off.
    const std::string remindedPath_ = std::string(data_folder()) + "/reminded.txt";
    const std::function<uint64_t()> seconds_;
    const std::unique_ptr<Http> jobsHttp_, coversHttp_, queueHttp_;
    // Only the Jobs thread changes it, with lock_ held, so that thread may read it without. It changes only on a PSP.
    Folders folders_;
#ifdef RB_PSP
    // These three are for the Jobs thread.
    Stick stick_{files_};
    bool stickScanned_ = false;  // all of it, and nothing is known to have changed since
    std::string stickDrive_;     // the drive of the last scan
    const std::function<void(const char*, long long)> log_;
#else
    // These two are for the Jobs thread: what the last look at the drive found that may be deleted, and whether that was all.
    std::vector<Installed> removable_;
    bool allRemovable_ = false;
#endif
    ServerCheck serverCheck_;  // for the Jobs thread
    std::atomic<bool> stop_ = false;
    std::atomic<bool> roomStop_ = false;  // the look at the drive for making room is to end; only on a PS3
    std::atomic<bool> queueStop_ = false;  // also while hold wants it
    std::atomic<bool> queueRuns_ = false;  // Queue::run is working
    std::atomic<bool> queueDone_ = false;  // the last run that had something to do ended by itself; only on a PSP

    mutable Lock accountLock_;
    Account account_;
    std::string queueToken_, refusedToken_;  // the last one the queue got, and the last one of those that was refused

    const std::string installId_;
    Lease lease_;
    Queue queue_;  // has its own lock
    const std::function<std::string()> networkName_;  // these two are for the main thread, see Outside
    const std::function<void()> chooseNetwork_;
    const std::function<std::string(std::string_view)> smallCover_;  // see Outside

    mutable Lock lock_;
    std::deque<std::function<void()>> jobs_;
    bool accountToDelete_ = false;  // a job is to disconnect, and hasn't deleted the account file yet
    int visit_ = 0;
    Screen screen_ = Screen::Address;  // one of the first five
    MenuPlace place_ = MenuPlace::Home;
    std::optional<MenuPlace> downloadsFrom_;  // the page that opened Downloads; empty when the menu did
    bool inMenu_ = false;  // see in_menu
    bool busy_ = false;  // screen_ waits for a job
    std::array<Page, screenCount> pages_;
    std::optional<Keyboard> keyboard_;
    Answers answers_;  // not empty while a question is open
    std::function<void()> afterQuestion_;
    uint64_t lastSecond_;

    std::string typed_, pairOrigin_, askedAgainFor_;
    std::optional<Pairing> pairing_;

    std::vector<Console> consoles_;  // all with games, first those that the PS3 can play
    Remembered<bool> showAll_{.path = std::string(data_folder()) + "/consoles.txt",
                              .lines = {{false, "playable\n"}, {true, "all\n"}}};
    Remembered<bool> keepZips_{.path = std::string(data_folder()) + "/keep-zips.txt",
                               .lines = {{false, "delete\n"}, {true, "keep\n"}},
                               .known = !canKeepZips};  // without the setting the file is never read, and no zip stays
    int homeCursor_ = 0, homeFirst_ = 0;        // places in consoles_
    std::map<std::string, PictureFile> icons_;  // by Console::icon, at most iconsKept
    std::set<std::string> noIcon_;              // those that the server doesn't have. Never written to the drive
    int iconTries_ = 0;                         // another one each time that failed icons may be asked for again
    Platform platform_{};  // whose games are listed. Its id is 0 in a search over all consoles
    std::vector<int> platformsAsked_;  // the same for the server, chosen when the list was opened: empty for all consoles
    std::string search_;
    GameList games_;
    // The games of all consoles.
    Remembered<bool> asList_{.path = std::string(data_folder()) + "/view.txt",
                             .lines = {{false, "covers\n"}, {true, "list\n"}}};
    Remembered<Sort> sort_{.path = std::string(data_folder()) + "/sort.txt",  // the same. The card has them in this order
                           .lines = {{Sort::NameUp, "name-up\n"},
                                     {Sort::NameDown, "name-down\n"},
                                     {Sort::Added, "added\n"},
                                     {Sort::Largest, "largest\n"},
                                     {Sort::Released, "released\n"},
                                     {Sort::Rated, "rated\n"}}};
    bool sorting_ = false;     // the card for sort_ is open, over the list
    int listVisit_ = 0;        // another one for each console or search that is opened
    std::string listProblem_;  // why the last part didn't come. Until it is empty again no other one is asked for
    int networkReturns_ = 0;   // how often network_back was called
    std::map<std::string, PictureFile> covers_;  // by Rom::cover, for covers_near only
    // For the Covers thread. Look: there can be new games for ps3gba. Go: it may ask the server for their covers.
    bool ps3gbaLook_ = false, ps3gbaGo_ = false;
    std::vector<Finished> ps3gbaGames_;  // those that need a cover, the next one last
    std::set<Finished> ps3gbaDone_;      // those that have a cover, or for which one try failed
    bool ps3gbaRefused_ = false;         // the last request for a cover
    std::vector<Game> selected_;
    std::map<int, std::set<int>> leftOut_;  // game -> its packages and licences that the player doesn't want
    uint64_t freeBytes_ = 0;                // 0 when it isn't known
    bool spaceWanted_ = false;              // the Jobs thread is to look it up, after all else
    Game game_{};
    std::vector<GameRow> gameRows_;  // one for each row of the game's page
    std::string gameNote_;           // the game page's message, when it has no other
    int choiceChanged_ = 0;          // the game whose sizes don't follow leftOut_ yet
    std::set<std::string> arrived_;  // ids of the items that finished since this list was opened

    std::optional<OptionsCard> options_;  // while the card is open, over Downloads
    std::optional<UnderGame> underGame_;  // while screen_ is the page of a download's game

    std::optional<Offer> offer_;  // while the summary is open
    // Those that came while their page wasn't on top: that of screen_, which go_to drops, and Downloads.
    std::optional<Offer> offerThere_, offerInDownloads_;
    std::vector<Offer> kept_;     // of pages that the player has left since. They wait for Downloads, one after the other
    std::shared_ptr<bool> look_;  // while choose looks for screen_: see keep_look
    std::vector<Choice> choices_;

    std::vector<std::unique_ptr<OwnPage>> own_;  // the pages of their own that are open, the one on top last
    int ownVisit_ = 0;                           // another one each time that one of them is closed
    std::optional<uint64_t> serverFailed_;       // the second when the server last didn't give its games for making room
    bool roomChecked_ = false;                   // the open page for making room knows what the server has
#ifndef RB_PSP
    bool roomKnown_ = false;                   // it did so once since it was opened
    std::pair<size_t, size_t> roomSeen_ = {};  // the room_state that it was planned with
#endif
    // Only a PSP uses the rest of this part.
    std::string held_;                           // why the queue is to stop, see hold
    bool didSomething_ = false;                  // the queue, since the start
    Remembered<bool> stayOn_{.path = std::string(data_folder()) + "/when-done.txt",
                             .lines = {{false, "sleep\n"}, {true, "stay on\n"}}};
#ifdef RB_PSP
    Folders chosenFolders_;      // what folders_ is or will be
    bool foldersKnown_ = false;  // the player has seen the page about them, or can have
    bool foldersUnread_ = false;  // their file couldn't be read, and the player hasn't chosen others since
    bool keepFolders_ = false;    // they have, so the file isn't written: the older choices in it would be gone
    bool bothDrives_ = false;    // a drive can be chosen in Settings
    size_t ticked_ = 0;          // how many games the queue may delete
    std::optional<uint64_t> deletedAt_;  // the second when it had one less
#endif

    std::vector<Item> items_;  // one for each row of Downloads, in the same order
    bool newOnesPaused_ = false;  // games were added while all was paused
    uint64_t lastSpeed_ = 0;                      // of the last download that took long enough, 0 before it
    uint64_t speed_ = 0;                          // of the item that is downloaded or checked, 0 when it isn't known
    bool stalled_ = false;                        // no byte has come for stallSeconds
    std::string speedOf_;                         // what samples_ belong to
    uint64_t speedSince_ = 0;                     // the second when they began
    std::deque<std::pair<uint64_t, uint64_t>> samples_;  // second, bytes
#ifndef RB_PSP
    const std::string speedsPath_ = std::string(data_folder()) + "/speeds.txt";
    Speeds speeds_;  // of the last steps that were finished
    StepTimer stepTimer_;
    WholeJob whole_;
#endif
};

App::App(Outside outside) : work_(std::make_unique<Work>(std::move(outside))) {}
App::~App() = default;
void App::key(Key key, bool repeated) { work_->key(key, repeated); }
void App::text(std::string text) { work_->text(text); }
void App::cancel_text() { work_->cancel_text(); }
void App::tick() { work_->tick(); }
View App::view() const { return work_->view(); }
std::string App::cover(const std::string& cover) const { return work_->cover(cover); }
std::string App::icon(const std::string& icon) const { return work_->icon(icon); }
bool App::work(Worker worker) { return work_->work(worker); }
void App::network_back() { work_->network_back(); }
void App::stop() { work_->stop(); }
void App::hold(std::string why) { work_->hold(std::move(why)); }
bool App::holding() const { return work_->holding(); }
bool App::should_sleep() const { return work_->should_sleep(); }
void App::rejoin_with(std::function<void()> rejoin) { work_->rejoin_with(std::move(rejoin)); }

}  // namespace rb

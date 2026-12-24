#include "rb/app.hpp"

#include "app_text.hpp"
#include "library.hpp"
#include "lock.hpp"
#include "rb/account.hpp"
#include "rb/batch.hpp"
#include "rb/name.hpp"
#include "rb/places.hpp"
#include "rb/queue.hpp"
#include "rb/romm.hpp"
#include "rb/room.hpp"
#include "rb/url.hpp"
#include "sfo.hpp"
#include "text.hpp"

#include <algorithm>
#include <deque>
#include <map>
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
constexpr size_t coversKept = 24;
constexpr uint64_t speedSeconds = 10;   // the speed shown is the average of this time
constexpr uint64_t checkSeconds = 3;    // so long the speed of a check says too little
constexpr int stallSeconds = 10;        // without a byte

static_assert(gamesShown == coverShape.shown && listShape.shown <= gamesShown);

// The first five are what the menu's Home shows. Downloads and Settings take their place, and Sort, a card over Games,
// Summary and Question open on top of all, in this order.
enum class Screen { Address, Pairing, Home, Games, Game, Downloads, Settings, Sort, Summary, Question };
constexpr size_t screenCount = 10;

// The menu, in its order.
enum class MenuPlace { Home, Downloads, Settings };
constexpr struct {
    MenuPlace place;
    const char* text;
} menuPlaces[] = {{MenuPlace::Home, "Home"}, {MenuPlace::Downloads, "Downloads"}, {MenuPlace::Settings, "Settings"}};

struct Page {
    std::string title, message;
    std::vector<Row> rows;
    size_t cursor = 0, first = 0;  // in rows; first: of those in the View
};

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

// A row of a game's own page. file: its id, for the rows of files.
struct GameRow {
    enum Kind { Queued, Licence, Download, Fact, File, Choice } kind;  // Choice: a file that can be left out
    int file = 0;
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

    BatchPlan& plan() { return replacing ? replace : keep; }
    bool clear() const {
        return keep.existing.empty() && keep.noSpace.empty() && keep.unsupported.empty() && keep.nameClash.empty() &&
               queued.empty();
    }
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

// Whether the player may leave this file out of its game when there are several like it.
bool can_leave_out(const Place& place) { return place.check == Check::Package || is_licence(place); }
bool has_choice(const Placement& placed) {
    return std::ranges::count_if(placed.files, [](const auto& file) { return can_leave_out(file.second); }) > 1;
}

// Whether the queue would download the same bytes to the same place again.
bool same_files(const Placement& a, const Placement& b) {
    return std::ranges::equal(a.files, b.files, [](const auto& x, const auto& y) {
        return x.first.id == y.first.id && x.first.name == y.first.name && x.first.size == y.first.size &&
               x.first.updatedAt == y.first.updatedAt && x.second.folder == y.second.folder &&
               x.second.name == y.second.name && x.second.gameFolder == y.second.gameFolder;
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
          smallCover_(std::move(outside.smallCover)),
          lastSecond_(seconds_()) {
        page(Screen::Address).title = "Your RomM server";
        page(Screen::Downloads).title = "Downloads";
        page(Screen::Settings).title = "Settings";
        if (!ready()) return;
        const auto stored = load_account(files_);
        const std::lock_guard<Lock> guard(lock_);
        // First, so before the consoles or a library are there.
        later([this] { read(asList_, &Work::show_as_list); });
        later([this] { read(sort_, &Work::sort_by); });
        later([this] { read(showAll_, &Work::show_all); });
        later([this] {
            if (!read(keepZips_, &Work::keep_zips)) keep_zips_for_now();
        });
        if (stored) {
            set_account(*stored);
            show_home("");
        } else {
            show_address("");
        }
        refresh();
    }

    void key(Key key) {
        if (!ready()) return;
        const std::lock_guard<Lock> guard(lock_);
        if (!keyboard_) key_on_page(key);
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
        queue_.run(stop_);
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
        try_failed_again();
        try_icons_again();
    }

    void stop() { stop_ = true; }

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

    void later(std::function<void()> job) { jobs_.push_back(std::move(job)); }  // except this one

    bool next_job() {
        std::optional<WantedPart> part;
        bool space = false, begun = false;
        try {
            std::function<void()> job;
            {
                const std::lock_guard<Lock> guard(lock_);
                if (!jobs_.empty()) {
                    job = std::move(jobs_.front());
                    jobs_.pop_front();
                } else if (part = wanted_part(); !part) {
                    space = std::exchange(spaceWanted_, false);
                    if (!space) return false;
                }
            }
            begun = true;
            if (part) load(*part);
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
            if (files_.free_bytes(games_drive(), bytes) != FileResult::Ok) bytes = 0;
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
        if (list_open())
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
        if (again || !stickScanned_) {
            stickScanned_ = stick_.scan(folders_, stop_);
            if (!stickScanned_ && !stop_ && log_)
                log_("memory stick not read fully, games found:", static_cast<long long>(stick_.games().size()));
        }
        return &stick_;
#else
        return nullptr;
#endif
    }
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
        offer.keep = plan_batch(roms, folders_, files_, queued, false, origin, keepZips, stick);
        if (!offer.keep.existing.empty())
            offer.replace = plan_batch(roms, folders_, files_, queued, true, origin, keepZips, stick);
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
        if (offer_) return Screen::Summary;
        if (sorting_) return Screen::Sort;
        return open_screen();
    }
    // Without a card, a summary or a question on top of it.
    Screen open_screen() const {
        switch (place_) {
            case MenuPlace::Downloads: return Screen::Downloads;
            case MenuPlace::Settings: return Screen::Settings;
            case MenuPlace::Home: break;
        }
        return screen_;
    }
    static Kind kind(Screen screen) {
        switch (screen) {
            case Screen::Pairing: return Kind::Pairing;
            case Screen::Home: return Kind::Home;
            case Screen::Games: return Kind::Library;
            case Screen::Game: return Kind::Game;
            case Screen::Downloads: return Kind::Downloads;
            case Screen::Sort: return Kind::Card;
            default: return Kind::Rows;
        }
    }

    // Shows another screen, or the same one again. Results for the old one are dropped, also those that are still on
    // their way.
    int go_to(Screen screen) {
        screen_ = screen;
        busy_ = false;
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

    static void set_rows(Page& page, std::vector<Row> rows) {
        page.rows = std::move(rows);
        page.cursor = page.rows.empty() ? 0 : std::min(page.cursor, page.rows.size() - 1);
        // Off a row that can't have the cursor: to the next one that can, or else back. When there is none it stays.
        const auto from = page.rows.begin() + static_cast<std::ptrdiff_t>(page.cursor);
        const auto next = std::find_if(from, page.rows.end(), takes_cursor);
        const auto before = next == page.rows.end() ? std::ranges::find_if(page.rows, takes_cursor) : next;
        if (before != page.rows.end()) page.cursor = static_cast<size_t>(before - page.rows.begin());
        scroll(page);
    }

    // Moves the part of the list that the View has, no further than needed. Headings and facts come along with the row below them.
    static void scroll(Page& page) {
        size_t top = page.cursor;
        while (top > 0 && !takes_cursor(page.rows[top - 1])) --top;
        page.first = std::min(page.first, top);
        if (page.cursor >= page.first + rowsShown) page.first = page.cursor + 1 - rowsShown;
        page.first = std::min(page.first, page.rows.size() - std::min<size_t>(page.rows.size(), rowsShown));
    }

    static void move_in_list(Page& page, int by) {
        const int size = static_cast<int>(page.rows.size()), step = by < 0 ? -1 : 1;
        for (int left = by * step; left > 0; --left) {
            int next = static_cast<int>(page.cursor) + step;
            while (next >= 0 && next < size && !takes_cursor(page.rows[static_cast<size_t>(next)])) next += step;
            if (next < 0 || next >= size) break;
            page.cursor = static_cast<size_t>(next);
        }
        if (size > 0) scroll(page);
    }

    // For what is on top, when the keyboard is closed.
    void key_on_page(Key key) {
        const Screen screen = top();
        if (screen == Screen::Home && !consoles_.empty()) page(Screen::Home).message.clear();  // a notice over the tiles
        if (in_menu()) return key_in_menu(key);
        const bool leftOrRight = key == Key::Left || key == Key::Right;
        if (key == Key::Up || key == Key::Down || leftOrRight) {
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
            case Screen::Summary: return key_on_summary(key);
            case Screen::Question: return key_on_question(key);
        }
    }

    // ---- The menu

    // Not while the player isn't signed in.
    bool has_menu() const { return screen_ != Screen::Address && screen_ != Screen::Pairing; }
    bool in_menu() const { return inMenu_ && has_menu() && top() == open_screen(); }
    // Does nothing where the menu can't be entered.
    void open_menu() { inMenu_ = has_menu() && top() == open_screen(); }

    // Shows this page. The one that was open under Home stays as it is. from: see downloadsFrom_.
    void open_place(MenuPlace place, std::optional<MenuPlace> from = {}) {
        if (place == MenuPlace::Settings) list_settings();
        place_ = place;
        downloadsFrom_ = from;
        if (place == MenuPlace::Home) {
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
    void open_downloads() {
        const MenuPlace from = place_ == MenuPlace::Downloads ? downloadsFrom_.value_or(MenuPlace::Home) : place_;
        inMenu_ = false;
        open_place(MenuPlace::Downloads, from);
    }
    void close_downloads() {
        inMenu_ = false;
        open_place(downloadsFrom_.value_or(MenuPlace::Home));
    }
    // Opened from another page, not in the menu.
    bool downloads_go_back() const { return downloadsFrom_ || !has_menu(); }

    void key_in_menu(Key key) {
        if (key == Key::Downloads) return place_ == MenuPlace::Downloads ? close_downloads() : open_downloads();
        if (key == Key::Right || key == Key::Ok) inMenu_ = false;
        if (key != Key::Up && key != Key::Down) return;
        const int next = static_cast<int>(place_) + (key == Key::Up ? -1 : 1);
        if (next >= 0 && next < static_cast<int>(std::size(menuPlaces))) open_place(menuPlaces[next].place);
    }

    // ---- Settings

    std::vector<Row> settings_rows(bool showAll, bool keepZips) const {
        std::vector<Row> rows = {{"RomM server", shown_server(account_now().origin)},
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
        if (key == Key::Back) return open_menu();
        if (key == Key::Ok && on_setting(showAllText)) return change(showAll_, !showAll_.value, &Work::show_all);
        if (key == Key::Ok && on_setting(deleteZipsText)) return change(keepZips_, !keepZips_.value, &Work::keep_zips);
        if (key != Key::Ok || !on_setting(disconnectText)) return;
        ask("Disconnect from RomM?",
            "This " RB_DEVICE " is signed out of " + shown_server(account_now().origin) +
                ". Games on this " RB_DEVICE " stay, and unfinished downloads wait until you pair again.",
            {{"Stay connected", nullptr}, {"Disconnect", [this] { disconnect(); }}});
    }

    // ---- Questions

    using Answers = std::vector<std::pair<std::string, std::function<void()>>>;
    // The first answer should be the safe one: the cursor starts there.
    void ask(std::string title, std::string message, Answers answers) {
        std::vector<Row> rows;
        for (const auto& [text, action] : answers) rows.push_back({text});
        answers_ = std::move(answers);
        page(Screen::Question) = {std::move(title), std::move(message), std::move(rows), 0};
    }
    void key_on_question(Key key) {
        if (key != Key::Ok && key != Key::Back) return;
        const auto action = key == Key::Ok ? std::move(answers_[page(Screen::Question).cursor].second) : nullptr;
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
        if (key == Key::Downloads) return open_downloads();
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
                 {{"Open this page on a phone or computer", shown_address(code.page)}, {"Code", code.userCode}});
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
        if (key == Key::Downloads) open_downloads();
        if (key == Key::Back) show_address("");
        if (key == Key::Ok && !pairing_ && !busy_) connect(Screen::Pairing, pairOrigin_, "");
    }

    // The server refused this PS3's sign-in.
    void sign_in_again() {
        Account account = account_now();
        std::string title = "Sign in to RomM again", address = shown_address(account.origin);
        connect(Screen::Pairing, account.origin, "");
        page(Screen::Pairing).title = std::move(title);
        set_rows(page(Screen::Pairing), {});
        askedAgainFor_ = std::move(account.token);
        forget_library();
        place_ = MenuPlace::Home;
        inMenu_ = false;
        offer_.reset();
        offerInDownloads_.reset();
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
        offer_.reset();
        offerInDownloads_.reset();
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
    void forget_library() {
        close_library();
        consoles_.clear();
        homeCursor_ = homeFirst_ = 0;
        icons_.clear();
        noIcon_.clear();
        ++iconTries_;
    }

    // notice: shown over the consoles, until the next key.
    void show_home(const std::string& notice) {
        std::string title = "Your consoles";
        wait_for(Screen::Home, "Loading the consoles", [this, notice](int visit) {
            if (!is_current(visit)) return;
            std::vector<Platform> found;
            const Api api = Romm(*jobsHttp_, account_now()).platforms(found);
            const std::lock_guard<Lock> guard(lock_);
            if (visit != visit_) return;
            go_to(Screen::Home);
            if (api != Api::Ok) return show_problem(api);
            list_consoles(std::move(found));
            page(Screen::Home).message = consoles_.empty() ? "RomM shows this " RB_DEVICE " no consoles with games." : notice;
        });
        page(Screen::Home).title = std::move(title);
        pairing_.reset();
        forget_library();
        spaceWanted_ = true;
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
    bool list_open() const { return screen_ == Screen::Games || screen_ == Screen::Game; }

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
        std::string title = platform.name + (search.empty() ? "" : ", search: " + search);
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
        const BatchPlan here = plan_batch(roms, folders_, files_, {}, false, {}, false, stick_for(roms, false));
        GamePart loaded{.games = {}, .total = read.total, .letters = {}};
        if (part.query.letters) loaded.letters = std::move(read.letters);
        for (std::optional<Rom>& rom : read.roms) {
            std::optional<Game>& game = loaded.games.emplace_back();
            if (!rom) continue;
            game = Game{.rom = std::move(*rom)};
            game->onThisPs3 = std::ranges::contains(here.existing, game->rom.id, &Rom::id);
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
            keyboard_ = Keyboard{all_consoles() ? searchAll : "Search " + platform_.name, search_};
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
        const std::optional<GameRow> before =
            at_row() ? std::optional(gameRows_[page(Screen::Game).cursor]) : std::nullopt;
        std::vector<Row> rows;
        std::vector<GameRow> gameRows;
        std::string note;
        bool howIsSaid = false;
        if (queued) {
            const Row state = item_row(*queued, speed_, stalled_);
            rows.push_back({.text = "In your downloads",
                            .detail = state.detail,
                            .before = state.before,
                            .steady = state.steady,
                            .note = state.note,
                            .percent = state.percent});
            gameRows.push_back({GameRow::Queued});
        } else if (game_.downloadable) {
            const bool onlyLicence = only_licences(wanted);
            const uint64_t licences = size_of(missing_licences(wanted));
            if (licences > 0 && (game_.onThisPs3 || onlyLicence)) {
                rows.push_back({.text = licenceButton, .detail = size_text(licences), .kind = RowKind::Button});
                gameRows.push_back({GameRow::Licence});
            }
            if (!onlyLicence) {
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
        const auto add_fact = [&](const char* name, const std::string& value, const std::string& hint) {
            rows.push_back({.text = name, .detail = value, .note = hint, .kind = RowKind::Fact});
            gameRows.push_back({GameRow::Fact});
        };
        add_fact("Console", game_.rom.console.empty() ? platform_.name : game_.rom.console, "");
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
        gameRows_ = std::move(gameRows);
        gameNote_ = std::move(note);
        // The cursor stays on its row, although others can have come or gone above it. From a button that is gone it goes to
        // what is in its place.
        if (before) {
            const auto same = std::ranges::find_if(gameRows_, [&](const GameRow& row) {
                return before->file != 0 ? row.file == before->file : row.kind == before->kind;
            });
            if (same != gameRows_.end()) page(Screen::Game).cursor = static_cast<size_t>(same - gameRows_.begin());
            else if (before->file == 0) page(Screen::Game).cursor = 0;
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

    // Whether the page begins with a button. Start does the same as that one.
    bool has_button() const { return !gameRows_.empty() && (gameRows_[0].kind == GameRow::Licence || gameRows_[0].kind == GameRow::Download); }
    void press_button(GameRow::Kind kind) {
        if (kind == GameRow::Licence) download_licence();
        if (kind == GameRow::Download) choose({chosen(game_.rom)}, From::GamePage);
    }

    void key_on_game(Key key) {
        if (key == Key::Downloads && !has_button()) return open_downloads();
        if (key == Key::Back) {
            go_to(Screen::Games);
            return;
        }
        if (busy_) return;
        if (key == Key::Downloads) return press_button(gameRows_[0].kind);
        if (!at_row() || (key != Key::Ok && key != Key::Select)) return;
        const GameRow row = gameRows_[page(Screen::Game).cursor];
        if (row.kind == GameRow::Choice) return toggle_file(row.file);
        if (key != Key::Ok) return;
        press_button(row.kind);
        const Item* queued = queued_game();
        if (row.kind == GameRow::Queued && queued) show_download(queued->id);
    }

    // Downloads, with the cursor on this one.
    void show_download(const std::string& id) {
        page(Screen::Downloads).cursor = static_cast<size_t>(std::ranges::find(items_, id, &Item::id) - items_.begin());
        open_downloads();
    }

    // ---- Starting downloads

    void choose(std::vector<Rom> roms, From from) {
        wait_for(screen_, "Looking at the " RB_STORAGE,
                 [this, from, roms = std::move(roms), origin = account_now().origin](int visit) mutable {
            const Account account = account_now();
            for (Rom& rom : roms) {
                if (!is_current(visit)) return;
                if (!read_disc_ids(rom, account)) break;
            }
            if (!is_current(visit)) return;
            Offer offer = look(roms, from, origin);
            if (from == From::Licence) look_for_licences();  // it can have come since the page was opened
            const std::lock_guard<Lock> guard(lock_);
            if (visit != visit_) return;
            go_to(screen_);
            freeBytes_ = offer.keep.freeBytes;
            if (from == From::Licence && !offer.keep.unsupported.empty()) {
                page(screen_).message = licenceIsHere;
                return;
            }
            if ((from == From::GamePage || from == From::Licence) && offer.clear() && !offer.remind) return start(offer);
            offerThere_ = std::move(offer);
            show_waiting_offer();
        });
    }

    enum class Choice { Start, Replace, GoBack };

    // Only on the page that asked for it, and never under the player's fingers in the menu, or over a card or a
    // question.
    void show_waiting_offer() {
        if (offer_ || sorting_ || keyboard_ || in_menu() || place_ == MenuPlace::Settings || !answers_.empty()) return;
        std::optional<Offer>& waiting = place_ == MenuPlace::Downloads ? offerInDownloads_ : offerThere_;
        if (waiting && waiting->from == From::Retry && !needs_attention(waiting->retried)) waiting.reset();
        if (!waiting) return;
        show_summary(*waiting);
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
        if (!plan.start.empty()) {
            rows.push_back({"Download " + selection_text(plan.start.size(), plan.bytes, {})});
            choices.push_back(Choice::Start);
        }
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

    void start(Offer& offer) {
        add_to_queue(offer);
        started(offer);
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
    void started(const Offer& offer) {
        if (offer.remind) later([this] { files_.write_atomic(remindedPath_, "1\n"); });
        if (offer.from == From::Selection) selected_.clear();
        if (offer.from != From::Retry && top() == screen_ && !in_menu()) open_downloads();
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
        measure_speed(items);
        std::vector<Row> rows;
        for (const Item& item : items) {
            rows.push_back(item_row(item, speed_, stalled_));
            rows.back().cover = cover_of(item);
        }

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
                lookAgain = lookAgain || item.rom.platformSlug == "ps3";
            }
        }
        if (lookAgain) later([this] { look_for_licences(); });

        // Nothing throws from here until both are changed: they have to match.
        if (shown.cursor < items_.size()) {
            const auto same = std::ranges::find(items, items_[shown.cursor].id, &Item::id);
            if (same != items.end()) shown.cursor = static_cast<size_t>(same - items.begin());
        }
        items_ = std::move(items);
        set_rows(shown, std::move(rows));

        const auto mark = [&](Game& game) {
            if (arrived_.contains(std::to_string(game.rom.id))) game.onThisPs3 = true;
        };
        games_.each(mark);
        mark(game_);
        if (choiceChanged_ != 0) follow_choice();
        if (screen_ == Screen::Game) list_files();
    }

    // Only from the server that is paired: the path means nothing to another one.
    std::string cover_of(const Item& item) const {
        const Account account = account_now();
        return has_menu() && !account.token.empty() && item.origin == account.origin ? item.rom.cover : "";
    }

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
    }

    std::string downloads_message() const {
        const std::string& own = pages_[static_cast<size_t>(Screen::Downloads)].message;
        if (!own.empty()) return own;
        if (items_.empty()) return "No downloads yet.";
        if (newOnesPaused_ && all_paused())
            return "Your downloads are paused, so the new ones are paused too. Resume all to start them.";
        switch (queue_.line()) {
            case Line::WaitingForNetwork: return "Waiting for the network";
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
        Page& shown = page(Screen::Downloads);
        if (key == Key::Downloads) return close_downloads();
        if (key == Key::Back) return downloads_go_back() ? close_downloads() : open_menu();
        if (key == Key::Select && any_unfinished()) pause_or_resume_all();
        if (key == Key::ChangeView) return clear_finished();
        if (items_.empty() || (key != Key::Ok && key != Key::Search)) return;
        const Item item = items_[shown.cursor];
        if (key == Key::Search) return remove(item);
        if (item.state == State::NeedsAttention) return retry(item);
        if (item.state == State::Paused) resume_one(item.id);
        else if (item.state != State::Ready) queue_.pause(item.id);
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
                const Placement now = place(fresh, folders_);
                if (same_files(now, item.place) && (item.replace || offer->keep.existing.empty())) offer.reset();
                // Its licence is gone or no longer good. Trying again says so.
                if (is_licence_only(item) && now.files.empty()) offer.reset();
            }
            const std::lock_guard<Lock> guard(lock_);
            page(Screen::Downloads).message.clear();
            // Signed out or removed meanwhile.
            if (account_now().token != account.token || !needs_attention(item.id)) return;
            if (!offer) {
                resume_if_nothing_waits();
                queue_.resume(item.id);
            } else if (offer->clear()) start(*offer);
            else if (!offer_ || offer_->from != From::Retry) offerInDownloads_ = std::move(offer);
            show_waiting_offer();
            refresh();
        });
        page(Screen::Downloads).message = std::move(message);
    }

    // ---- What the View adds

    // One page, without what is below or on top of it.
    View view_of(Screen screen) const {
        View view;
        const Page& page = pages_[static_cast<size_t>(screen)];
        const std::string origin = account_now().origin;
        view.kind = kind(screen);
        if (has_menu()) {
            for (const auto& [place, text] : menuPlaces)
                view.menu.push_back({text, place == MenuPlace::Downloads ? static_cast<int>(to_go(items_)) : 0});
            view.place = static_cast<int>(place_);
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
        view.waiting = busy_ && screen == screen_;
        view.keyboard = keyboard_;
        view.total = static_cast<int>(page.rows.size());
        if (!page.rows.empty()) {
            const size_t end = std::min(page.first + rowsShown, page.rows.size());
            view.rows.assign(page.rows.begin() + static_cast<std::ptrdiff_t>(page.first),
                             page.rows.begin() + static_cast<std::ptrdiff_t>(end));
            view.first = static_cast<int>(page.first);
            if (takes_cursor(page.rows[page.cursor])) view.cursor = static_cast<int>(page.cursor - page.first);
        }
        if (screen == Screen::Downloads && !page.rows.empty()) {
            for (Row& row : view.rows) row.coverReady = cover_ready(row.cover);
            view.rows[page.cursor - page.first].files = file_lines(items_[page.cursor]);
        }
        if (screen == Screen::Home) add_tiles(view);
        if (screen == Screen::Downloads) view.detail = queue_text(items_);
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
        return view;
    }

    // origin: of the server that is paired.
    Cell cell_at(int place, const std::string& origin) const {
        if (!games_.loaded(place)) return {.loaded = false};
        const Game* game = games_.at(place);
        if (!game) return {.name = "This game can't be shown"};
        Cell result = cell(*game);
        if (!asList_.value) return result;
        if (const Item* item = download_of(*game, origin)) {
            result.state = item_state(*item);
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

    Cell cell(const Game& game) const {
        return {.id = game.rom.id,
                .name = game.rom.name,
                .size = game.downloadable ? size_text(game.bytes) : "Can't be downloaded",
                .cover = game.rom.cover,
                .coverReady = cover_ready(game.rom.cover),
                .onThisPs3 = game.onThisPs3,
                .selected = std::ranges::any_of(selected_, [&](const Game& g) { return g.rom.id == game.rom.id; }),
                .console = all_consoles() ? game.rom.console : ""};
    }

    std::string bar(Screen screen) const {
        const auto free = freeBytes_ > 0 ? std::optional(freeBytes_) : std::nullopt;
        switch (screen) {
            case Screen::Games:
            case Screen::Sort: {
                uint64_t bytes = 0;
                for (const Game& game : selected_) bytes += game.bytes;
                return selection_text(selected_.size(), bytes, free);
            }
            case Screen::Home:
            case Screen::Game:
            case Screen::Downloads:
            case Screen::Settings:
            case Screen::Summary: return selection_text(0, 0, free);
            case Screen::Address:
            case Screen::Pairing: return any_unfinished() ? "Your downloads are kept and go on after pairing." : "";
            case Screen::Question: break;
        }
        return "";
    }

    std::vector<std::pair<Key, std::string>> keys(Screen screen) const {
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
                if (!has_button()) break;
                add(Key::Downloads, gameRows_[0].kind == GameRow::Licence ? licenceButton : "Download");
                return keys;
            case Screen::Downloads:
                if (at < items_.size()) {
                    const State state = items_[at].state;
                    if (state == State::NeedsAttention) add(Key::Ok, "Try again");
                    else if (state != State::Ready) add(Key::Ok, state == State::Paused ? "Resume" : "Pause");
                    add(Key::Search, "Remove");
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
    static inline const std::string searchAll = "Search all consoles";

    Files& files_;
    // Written when the player has seen the reminder about the automatic power-off.
    const std::string remindedPath_ = std::string(data_folder()) + "/reminded.txt";
    const std::function<uint64_t()> seconds_;
    const std::unique_ptr<Http> jobsHttp_, coversHttp_, queueHttp_;
    const Folders folders_;
#ifdef RB_PSP
    Stick stick_{files_};  // these two are for the Jobs thread
    bool stickScanned_ = false;  // all of it
    const std::function<void(const char*, long long)> log_;
#endif
    std::atomic<bool> stop_ = false;

    mutable Lock accountLock_;
    Account account_;
    std::string queueToken_, refusedToken_;  // the last one the queue got, and the last one of those that was refused

    const std::string installId_;
    Lease lease_;
    Queue queue_;  // has its own lock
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

    std::optional<Offer> offer_;  // while the summary is open
    // Those that came while their page wasn't on top: that of screen_, which go_to drops, and Downloads.
    std::optional<Offer> offerThere_, offerInDownloads_;
    std::vector<Choice> choices_;

    std::vector<Item> items_;  // one for each row of Downloads, in the same order
    bool newOnesPaused_ = false;  // games were added while all was paused
    uint64_t speed_ = 0;                          // of the item that is downloaded or checked, 0 when it isn't known
    bool stalled_ = false;                        // no byte has come for stallSeconds
    std::string speedOf_;                         // what samples_ belong to
    uint64_t speedSince_ = 0;                     // the second when they began
    std::deque<std::pair<uint64_t, uint64_t>> samples_;  // second, bytes
};

App::App(Outside outside) : work_(std::make_unique<Work>(std::move(outside))) {}
App::~App() = default;
void App::key(Key key) { work_->key(key); }
void App::text(std::string text) { work_->text(text); }
void App::cancel_text() { work_->cancel_text(); }
void App::tick() { work_->tick(); }
View App::view() const { return work_->view(); }
std::string App::cover(const std::string& cover) const { return work_->cover(cover); }
std::string App::icon(const std::string& icon) const { return work_->icon(icon); }
bool App::work(Worker worker) { return work_->work(worker); }
void App::network_back() { work_->network_back(); }
void App::stop() { work_->stop(); }

}  // namespace rb

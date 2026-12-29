#include "rb/app.hpp"

#include "about_page.hpp"
#include "all_covers.hpp"
#include "app_text.hpp"
#include "changes.hpp"
#include "collections.hpp"
#include "collections_page.hpp"
#include "consoles_page.hpp"
#include "continue_game.hpp"
#include "covers_page.hpp"
#include "deleting.hpp"
#include "disc_ids.hpp"
#include "emulators_page.hpp"
#include "favourites.hpp"
#include "filter_log.hpp"
#include "filter_page.hpp"
#include "folder_page.hpp"
#include "game_facts.hpp"
#include "game_filter.hpp"
#include "game_page.hpp"
#include "gives_way.hpp"
#include "home_row.hpp"
#include "job_time.hpp"
#include "library.hpp"
#include "lock.hpp"
#include "making_room.hpp"
#include "my_games.hpp"
#include "my_games_page.hpp"
#include "moved_server.hpp"
#include "noting_http.hpp"
#include "options_card.hpp"
#include "options_page.hpp"
#include "play.hpp"
#include "play_page.hpp"
#include "play_ps3.hpp"
#include "play_with.hpp"
#include "own_finder.hpp"
#include "own_games.hpp"
#include "own_page.hpp"
#include "pace.hpp"
#include "packing.hpp"
#include "page.hpp"
#include "place_names.hpp"
#include "placed_files.hpp"
#include "played.hpp"
#include "problem_report.hpp"
#include "psp_text.hpp"
#include "queue_game.hpp"
#include "rb/account.hpp"
#include "rb/batch.hpp"
#include "rb/name.hpp"
#include "rb/places.hpp"
#include "rb/queue.hpp"
#include "rb/romm.hpp"
#include "rb/room.hpp"
#include "rb/url.hpp"
#include "room_page.hpp"
#include "saved_covers.hpp"
#include "saved_lists.hpp"
#include "same_ids.hpp"
#include "server_page.hpp"
#include "sfo.hpp"
#include "surprise.hpp"
#include "text.hpp"
#include "updater.hpp"
#include "updates_page.hpp"
#include "walk_notes.hpp"

#include <algorithm>
#include <chrono>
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
constexpr size_t coversKept = sideMenu ? 24 : 45;
// A PSP shows one at a time. For a held button it has some more ready, as far as this memory goes; the largest one takes largestCover.
constexpr size_t coverMemory = sideMenu ? SIZE_MAX : 2 << 20, largestCover = sideMenu ? 0 : 46'132;
constexpr int coversAhead = 24, coversBehind = 8;
constexpr int coversReadAhead = 8;  // after those: only read, when they come with another one, and not unpacked
constexpr size_t coversAsked = sideMenu ? coversKept : 6;  // of the server: only the first ones, because each takes long
constexpr size_t namesShown = 5;        // of a question that is longer than one page, below its message
constexpr size_t downloadsShown = 5;    // on a PSP, because each has two lines; one less below a message
constexpr uint64_t speedSeconds = 10;   // the speed shown is the average of this time
constexpr uint64_t checkSeconds = 3;    // so long the speed of a check says too little
constexpr int stallSeconds = 10;        // without a byte
constexpr uint64_t shortGap = 3;      // seconds. Bytes that come further apart mean that the network stalled
constexpr uint64_t sureSeconds = 3;     // so long a download takes at least until its speed says something about the next ones
constexpr uint64_t memorySeconds = 10;  // until a cover for which the memory was too short is tried again
constexpr uint64_t closingSeconds = 5;  // for deleting covers once the app is to close: the PSP waits 20 in all
constexpr uint64_t listBytes = 640;     // about what a game takes in the saved lists
constexpr uint64_t restSeconds = 3;     // so long after the server's answer that nothing is still being written there
constexpr int mostChanges = 100;        // games. More of them aren't loaded at once while the player looks at the list
constexpr uint64_t spaceSeconds = 10;   // between two looks at the free space while the list has only what fits
constexpr uint64_t walkSeconds = 10;    // until the server is asked again for the games that a filter still has to look at
constexpr size_t lookedAtOnce = 100;     // games of My games, behind what the player waits for
constexpr uint64_t recordSeconds = 10;   // between two tries to save what is known of finished downloads
constexpr uint64_t serverSeconds = 10;  // between two tries to get the server's games for making room

#ifdef RB_PSP
static_assert(AllCovers::perPage == GameList::perLoad);  // read_games loads one, and AllCovers goes on after the other
#endif
static_assert(gamesShown == coverShape.shown && listShape.shown <= gamesShown);

// The first five are what the menu's Home shows. Downloads and Settings take their place, and Sort, a card over Games,
// Options, a card over Downloads, Summary, Own and Question open on top of all, in this order. Own is the last one of
// own_, which has its own Page. QueueGame is the page of a game that was opened from Downloads, only on a PSP. It is like Game,
// which stays as it is under Home. A PS3 shows that page as Game: see UnderGame. Continue is Home while a game is started from there, only
// on a PSP: it has its own message, and Home itself can go on loading.
enum class Screen { Address, Pairing, Home, Continue, Games, Game, Downloads, QueueGame, Settings, Sort, Options, Summary, Own, Question };
constexpr size_t screenCount = static_cast<size_t>(Screen::Question) + 1;  // the last one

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
// Of the chosen games, before a download.
struct LeftOut {
    std::vector<Rom> unread;        // the server's answer about them can't be used, so nobody knows what it has now
    std::vector<std::string> gone;  // the names of those that it no longer has
#ifdef RB_PSP
    bool whole = false;             // the player has selected a whole collection, and is always asked
    std::string notSelected = {};   // of its games, for the player
#else
    static constexpr bool whole = false;
#endif
};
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
    LeftOut leftOut = {};

    BatchPlan& plan() { return replacing ? replace : keep; }
    const BatchPlan& plan() const { return replacing ? replace : keep; }
    // Whether all of it can start.
    bool clear() const {
        const BatchPlan& now = replacing ? replace : keep;
        return (replacing || keep.existing.empty()) && now.noSpace.empty() && now.unsupported.empty() && now.nameClash.empty() &&
               queued.empty() && leftOut.unread.empty() && leftOut.gone.empty() && !leftOut.whole;
    }
};

std::string trimmed(std::string_view text) {
    const size_t start = text.find_first_not_of(" \t\r\n");
    return start == text.npos ? "" : std::string(text.substr(start, text.find_last_not_of(" \t\r\n") - start + 1));
}

[[maybe_unused]] std::vector<std::string> names_of(const std::vector<Rom>& roms) {
    std::vector<std::string> names;
    for (const Rom& rom : roms) names.push_back(rom.name);
    return names;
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

// A game's page.
struct GamePage {
    Screen screen = Screen::Game;  // which has its Page
    Game game = {};
    std::vector<GameRow> rows = {};  // one for each row of the page
    std::string note = {};           // its message, when it has no other
    bool moved = false;              // the player has moved the cursor since it was opened
#ifdef RB_PSP
    // What "About" shows.
    struct About {
        RomAbout known = {};
        int visit = 0;         // which page it is, for the Jobs thread; 0 until that has seen it
        bool looked = false;   // for a copy on the drive
        bool asked = false;    // the server has answered
        bool unsaved = false;  // what it said isn't in the copy yet
        uint64_t look = 0, ask = 0, save = 0;  // not before this second, after it has failed
    } about = {};
#endif
    // Only on a PSP: X does nothing, because another action came under the cursor by itself. It ends when the clock has shown another
    // second so many times: that also works when it is set meanwhile.
    int pause = 0;
};
// Only on a PS3: what was open under Home when a game's page was opened from Downloads. It comes back when that page closes, or
// when the player goes to Home.
struct UnderGame {
    Screen screen;
    Page page;  // of Screen::Game, and what belongs to it
    GamePage library;
    std::optional<Offer> offer;  // see offerThere_
    std::optional<MenuPlace> downloadsFrom;
    std::string id;       // of the item whose page it is
    bool loaded = false;  // the page has what the server says
};
#ifdef RB_PSP
// The one from Downloads also has what screen_ has: a page that is shown can wait for a job.
struct QueueGame : GamePage {
    std::string origin = {};  // the server that the game is from
    ServerSays says = {};
    int visit = 0;
    bool busy = false;
    std::optional<Offer> offer = {};
};
// The game that Home's "Continue" starts.
struct ContinuedGame : GamePage {
    std::string file = {}, program = {};  // with which it was started the last time, see Played
    int visit = 0;
    bool busy = false;
    bool starts = false;  // nothing ends that any more
};
#endif

// A part of a list, for the Jobs thread to load.
struct WantedPart {
    int visit = 0, networkReturns = 0;  // listVisit_ and networkReturns_ when it was asked for
    int first = 0;
    RomQuery query = {};
    bool here = false;  // only those that are on this PS3
};
// Whose games a list has.
struct Source {
    enum Kind { Console, Here, Favourites, Collection } kind = Console;  // Console: also a search over all of them
    CollectionId collection = {};
#ifdef RB_PSP
    std::string made = {};  // Collection::made
#endif
};

struct PictureFile {
    std::string file = {};  // empty when there is none
    bool failed = false;  // it can be there after all, when the server is asked again
    uint64_t again = 0;   // the second when it is asked for again by itself; 0 for never
    bool saved = false;   // that is on the drive, not at the server; only on a PSP
};

struct ReadPart {
    std::vector<std::optional<Rom>> roms;  // one for each place, as far as the list goes
    int total = 0;
    std::vector<Letter> letters;
};
// Only of a PNG that can't be shown it is remembered that there is no cover. Anything else can be another server's answer.
bool is_png(std::string_view file) { return file.starts_with("\x89PNG\r\n\x1a\n"); }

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

#ifdef RB_PSP
// The same for these games. One that isn't on the server any more is left out, and so is one that can't be read by itself: its id is in
// `unread`.
std::optional<Api> read_these(Romm& romm, const std::vector<int>& ids, const std::function<bool()>& stillWanted, std::vector<Rom>& read,
                              std::vector<int>* unread = nullptr) {
    size_t limit = static_cast<size_t>(GameList::perLoad);
    for (size_t at = 0; at < ids.size();) {
        if (at > 0 && !stillWanted()) return {};
        const std::vector<int> some(ids.begin() + static_cast<std::ptrdiff_t>(at), ids.begin() + static_cast<std::ptrdiff_t>(std::min(at + limit, ids.size())));
        std::vector<Rom> roms;
        const Api api = romm.games(some, roms);
        if ((api == Api::BadReply || api == Api::NoMemory) && some.size() > 1) {
            limit = some.size() / 2;
            if (!stillWanted()) return {};
            continue;
        }
        if (api != Api::Ok && api != Api::BadReply) return api;
        if (api == Api::BadReply && unread) unread->push_back(some[0]);
        std::ranges::move(roms, std::back_inserter(read));
        at += some.size();
    }
    return Api::Ok;
}
#endif

}  // namespace

// Which thread uses what:
//   - lock_ guards everything below it. It is never held during a file or network call.
//   - accountLock_ guards the account. It may be taken while lock_ is held, not the other way round.
//   - files_ belongs to the workers' threads and the queue, and each Http to one thread.
//   - saved_ and lists_ have their own locks, and hold them while they use files_. So they are never called with lock_ held.
//   - walk_ belongs to the Covers thread.
//   - ps3gbaGames_, ps3gbaDone_ and ps3gbaRefused_ belong to the Covers thread.
// The main thread leaves work for the Jobs thread in jobs_. A job that belongs to what the screen shows keeps the number of
// that visit, and when the player has gone on meanwhile, its result is dropped.
// Methods that lock say so, except the public ones, which all do. The others need lock_ held.
// Any call can throw std::bad_alloc, and the app goes on after it. So what needs memory comes first, and the state changes
// after that: then a key is only lost. What a second does is done by the next one.
class App::Work {
public:
    explicit Work(Outside outside)
        : files_(outside.files), seconds_(std::move(outside.seconds)),
#ifdef RB_PSP
          jobsHttp_(std::make_unique<GivesWay>(outside.http(), giveWay_, [this] {
              const bool goesOn = do_play_jobs();
              updater_.asked_again();
              return goesOn;
          }, std::move(outside.lookupsEnd))),
#else
          jobsHttp_(noting(outside.http())),
#endif
          coversHttp_(noting(outside.http())), queueHttp_(noting(outside.http())),
#ifdef RB_PSP
          log_(outside.log), filterLog_(outside.log, std::move(outside.freeMemory)),
          surprise_(outside.random), installId_(install_id(files_, outside.random, &idUnread_, &idUnwritten_)),
#else
          installId_(install_id(files_, outside.random)),
#endif
          // installId_ is before the queue, which knows its drive by it.
          lease_(files_, "app", seconds_),
          queue_(files_, *queueHttp_, lease_, [this] { return account_for_queue(); }, std::move(outside.wait), saveEvery,
                 {.keepZips = [this] { return keeps_zips_for_queue(); }, .log = std::move(outside.log), .installId = installId_}),
          networkName_(std::move(outside.networkName)), chooseNetwork_(std::move(outside.chooseNetwork)),
          smallCover_(std::move(outside.smallCover)), coverCounts_(outside.covers), packCover_(std::move(outside.packCover)),
          unpackCover_(std::move(outside.unpackCover)),
          startsGames_(canStartGames && outside.startsGames),
#ifdef RB_PSP
          extraMemoryOff_(std::move(outside.extraMemoryOff)),
          updater_(files_, std::move(outside.updates), appVersion, seconds_, log_), textLines_(std::move(outside.textLines)),
#endif
          lastSecond_(seconds_()) {
        page(Screen::Address).title = "Your RomM server";
        page(Screen::Downloads).title = "Downloads";
        page(Screen::Settings).title = "Settings";
        if (!ready()) return;
        const auto stored = load_account(files_);
        std::string typed = stored ? "" : load_typed_address(files_);
#ifdef RB_PSP
        // While the file can't be read the usual ones are used, and the player isn't asked: that would replace what it says.
        if (auto folders = load_folders(files_, foldersUnread_)) folders_ = chosenFolders_ = std::move(*folders);
        else foldersKnown_ = foldersUnread_;
        foldersKnown_ = foldersKnown_ || !folders_.drive.empty();
#else
        const auto moved = stored ? load_moved_server(files_) : std::nullopt;
#endif
        const std::lock_guard<Lock> guard(lock_);
        // First, so before the consoles or a library are there.
        later([this] { read(asList_, &Work::show_as_list); });
        later([this] { read(sort_, &Work::sort_by); });
#ifdef RB_PSP
        later([this] { read(mySort_, &Work::sort_my_games); });
#endif
        later([this] { read(showAll_, &Work::show_all); });
        later([this] {
            if (!read(keepZips_, &Work::keep_zips)) keep_zips_for_now();
        });
        if (!sideMenu) later([this] { read(stayOn_, &Work::stay_on); });
#ifdef RB_PSP
        if (packCover_) {
            for (Half* const half : {&listsHalf_, &coversHalf_}) {
                later([this, half] { read(half->save, half->saveThem); });
                later([this, half] { read(half->want, half->wantAll); });
            }
        }
        tidyAt_ = lastSecond_ + tidySeconds;
        if (updater_.on()) later([this] { read(updatesByItself_, &Work::look_for_updates); });
#else
        later([this] { load_speeds(); });
        later([this] {
            load_play_choices();
            learn_emulators();
        });
#endif
        if (stored) {
            set_account(*stored);
#ifndef RB_PSP
            follow_server(moved, stored->origin);
#endif
            show_home("");
        } else {
            typed_ = std::move(typed);
            show_address("");
        }
        refresh();
    }

    void key(Key key, bool repeated) {
        if (!ready() || (repeated && !moves(key))) return;
        const std::lock_guard<Lock> guard(lock_);
        if (!keyboard_) key_on_page(key, repeated);
        else if (key == Key::Back) keyboard_.reset();
#ifdef RB_PSP
        if (!own_page<UpdatesPage>()) updater_.stop_check();  // nobody waits for it now
#endif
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
#ifdef RB_PSP
        if (library_.pause > 0) --library_.pause;
        if (queueGame_ && queueGame_->pause > 0) --queueGame_->pause;
        for (Half* const half : {&listsHalf_, &coversHalf_}) {
            const bool goes = loads(*half) && &running() == half && covers_go_on() && why_all_waits(half->all).empty() && !half->all.skips();
            half->pace.second(passed, half->all.came(), half->all.left(), goes);
        }
        second_for_updates();
#endif
        refresh();
#ifndef RB_PSP
        follow_options();
#endif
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
                write_address();
                write(asList_);
                write(sort_);
                write(showAll_);
                write(keepZips_);
                write(stayOn_);
#ifdef RB_PSP
                write(updatesByItself_);
                for (Half* const half : {&listsHalf_, &coversHalf_}) {
                    write(half->save);
                    write(half->want);
                    write_notes(*half);
                }
                write_records();
                write_my_games_at_end();
#else
                save_play_choices();
#endif
                delete_old_covers();  // the last, because it can take all of the time
            }
            return false;
        }
        switch (worker) {
            case Worker::Jobs: return next_job();
            case Worker::Covers:
                try {
                    return next_from_copy(worker) || next_saved_cover(worker) || next_own_cover() || next_cover() || next_icon() || next_ps3gba_cover() ||
                           next_old_covers() || next_of_all();
                } catch (const std::exception&) {
                    return false;  // out of memory: the next call tries again
                }
            case Worker::Downloads: break;
        }
#ifdef RB_PSP
        if (work_on_update()) return false;
#endif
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
        ask_lists_again();
        ps3gbaGo_ = true;
        serverFailed_.reset();
        try_failed_again();
        try_icons_again();
#ifdef RB_PSP
        listsHalf_.all.network_back();
        coversHalf_.all.network_back();
        if (queueGame_) ask_again_for_queue_game();
        library_.about.ask = 0;
        if (queueGame_) queueGame_->about.ask = 0;
        collections_.try_again();
        updatesAsked_ = false;
#endif
        if (!sideMenu && screen_ == Screen::Home && consoles_.empty() && !busy_) show_home("");
    }

    void stop() {
        stop_ = true;  // first, because hold looks at it after it has let the queue go on
        queueStop_ = true;
        roomStop_ = true;
#ifdef RB_PSP
        giveWay_ = true;
        if (!ready()) return;
        const std::lock_guard<Lock> guard(lock_);
        filterLog_.close(looks_.away);
#endif
    }

    void hold(std::string why) {
        if (!ready()) return;
        const std::lock_guard<Lock> guard(lock_);
#ifdef RB_PSP
        my_.woke = my_.woke || (!held_.empty() && why.empty());
#endif
        held_ = std::move(why);
        queueStop_ = !held_.empty();
        if (stop_) queueStop_ = true;  // it can have come in between
        refresh();
    }
    bool holding() const {
        if (!ready()) return false;
        const std::lock_guard<Lock> guard(lock_);
        return !held_.empty() && !queueRuns_ && !savesCover_ && !savesList_ && !savesNotes_ && !savesRecords_;
    }
    bool should_sleep() const {
        if (!ready()) return false;
        const std::lock_guard<Lock> guard(lock_);
        if (stayOn_.value || !held_.empty() || any_unfinished() || covers_go_on()) return false;
#ifdef RB_PSP
        if (deleting_.any() || updating()) return false;
#endif
        return (didSomething_ && queueDone_ && !items_.empty()) || all_ended();
    }
    void rejoin_with(std::function<void()> rejoin) { queue_.on_rejoin(std::move(rejoin)); }
#ifdef RB_PSP
    std::optional<GameStart> take_start() {
#else
    std::optional<Ps3Start> take_start() {
#endif
        if (!ready()) return {};
        const std::lock_guard<Lock> guard(lock_);
        return std::exchange(start_, std::nullopt);
    }

private:
    bool ready() const { return lock_.ready() && accountLock_.ready() && queue_.ready() && covers_ready(); }

    void take_text(std::string text) {
#ifndef RB_PSP
        if (own_page<ServerPage>()) return look_for_new_server(text);
#endif
        if (screen_ == Screen::Games) {
            if (text.empty() && search_everywhere()) leave_games();
            else show_games(platform_, std::move(text));
        } else if (screen_ == Screen::Home) {
            if (!text.empty()) show_games({.id = 0, .slug = "", .name = "All consoles", .romCount = 0}, std::move(text), Source());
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
        if (account.origin != account_.origin) connection_ = Connection::Unknown;
        account_ = std::move(account);
    }
#ifdef RB_PSP
    static std::unique_ptr<Http> noting(std::unique_ptr<Http> http) { return http; }
#else
    std::unique_ptr<Http> noting(std::unique_ptr<Http> http) {
        return std::make_unique<NotingHttp>(std::move(http), [this](const std::string& url, bool answered) {
            const std::lock_guard<Lock> guard(accountLock_);
            // Not for a server that the player only tries.
            const std::string& ours = account_.origin;
            if (!ours.empty() && url.starts_with(ours) && url.substr(ours.size(), 1) == "/") connection_ = answered ? Connection::Good : Connection::Lost;
        });
    }
#endif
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

#ifdef RB_PSP
    // What Play needs. It comes before all else that the Jobs thread has to do, and ends the request or the look through the memory stick
    // that runs just now. Needs lock_ held.
    void play_first(std::function<void()> job) {
        playJobs_.push_back(std::move(job));
        giveWay_ = true;
    }
    // Doesn't throw. False when there is none.
    bool next_play_job() {
        std::function<void()> job;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (playJobs_.empty()) return false;
            job = std::move(playJobs_.front());
            playJobs_.pop_front();
            if (playJobs_.empty()) giveWay_ = false;
            if (stop_) giveWay_ = true;  // it can have come in between
        }
        const bool before = std::exchange(playing_, true);
        try {
            job();
        } catch (const std::exception&) {
            job_failed({});
        }
        playing_ = before;
        return true;
    }
    // In the middle of another job. Returns whether that is to go on.
    bool do_play_jobs() {
        while (!stop_ && next_play_job()) {}
        return !stop_ && !leaves_;
    }
#endif

    bool next_job() {
#ifdef RB_PSP
        if (next_play_job()) return true;
#endif
        std::optional<WantedPart> part;
        bool server = false, space = false, begun = false;
        try {
            std::function<void()> job;
            {
                const std::lock_guard<Lock> guard(lock_);
                if (!jobs_.empty()) {
                    job = std::move(jobs_.front());
                    jobs_.pop_front();
                } else {
                    part = wanted_part();
                }
            }
            if (!job && !part) {
                if (next_from_copy(Worker::Jobs) || next_from_server()) return true;
                const std::lock_guard<Lock> guard(lock_);
                server = server_wanted();
                space = !server && std::exchange(spaceWanted_, false);
            }
            if (!job && !part && !server && !space)
                return next_favourites() || next_about() || next_collections() || next_update() || walk_again() || next_deleted() || next_records() || next_saved_cover(Worker::Jobs) || next_to_filter() ||
                       next_my_games() || next_notes() || next_count_of_all() || next_change() || next_moved();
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
#ifdef RB_PSP
        if (playing_ && continued_ && continued_->busy) {
            continued_->busy = false;
            page(Screen::Continue).message.clear();
            try {
                page(Screen::Continue).message = outOfMemory;
            } catch (const std::exception&) {
                // Then Home doesn't say why.
            }
            return;
        }
#endif
        const bool waited = std::exchange(busy_, false);
#ifdef RB_PSP
        if (queueGame_) {
            queueGame_->busy = false;
            ServerSays& says = queueGame_->says;
            if (says.stage == ServerSays::Asking) says = {.stage = ServerSays::NoAnswer, .api = Api::NoMemory, .saved = says.saved};
        }
#endif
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
        bool account = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            account = std::exchange(accountToDelete_, false);
        }
        try {
            if (account) delete_account(files_);
        } catch (const std::exception&) {
            const std::lock_guard<Lock> guard(lock_);
            accountToDelete_ = true;
        }
    }

    // Doesn't throw. The address is only a help, so nobody hears of a failure.
    void write_address() {
        std::optional<std::string> address;
        {
            const std::lock_guard<Lock> guard(lock_);
            address.swap(addressToWrite_);
        }
        try {
            if (address) save_typed_address(files_, *address);
        } catch (const std::exception&) {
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
        return screen_of(visit).has_value();
    }

    // For the Covers thread: a request.
    template <typename Request>
    auto ask_for_covers(const Request& request) {
        struct Asking {
            std::atomic<bool>& now;
            explicit Asking(std::atomic<bool>& flag) : now(flag) { now = true; }
            ~Asking() { now = false; }
        } const asking(coversAsk_);
        return request();
    }

    bool is_due(const PictureFile& picture) const { return picture.again > 0 && seconds_() >= picture.again; }

    bool server_has_to_give(const std::string& cover) const {
        const auto here = covers_.find(cover);
        if (here != covers_.end()) return !here->second.saved && is_due(here->second);
        return !packCover_ || !unknown_on_drive(cover);
    }
    // Whether next_saved_cover has to look for it.
    bool unknown_on_drive(const std::string& cover) const {
        const auto missing = notSaved_.find(cover);
        return missing == notSaved_.end() || (missing->second > 0 && seconds_() >= missing->second);
    }
    bool drive_has_to_give(const std::string& cover) const {
        const auto here = covers_.find(cover);
        if (here == covers_.end()) return unknown_on_drive(cover);
        if (here->second.saved) return is_due(here->second);
        // The server had no answer while the drive was away.
        return here->second.failed && notSaved_.contains(cover) && unknown_on_drive(cover);
    }
#ifdef RB_PSP
    static bool is_own_picture(const std::string& cover) { return is_own_cover(cover); }
    // The picture of a game that isn't RomM's, from the game itself. It is saved like the server's, so it is read only once.
    bool next_own_cover() {
        std::string cover, saved;
        Account account;
        {
            const std::lock_guard<Lock> guard(lock_);
            account = account_now();
            const std::vector<std::string> near = covers_near();
            drop_far_covers(near);
            const auto last = near.begin() + static_cast<std::ptrdiff_t>(std::min(near.size(), coversAsked));
            const auto wanted = std::find_if(near.begin(), last, [&](const std::string& one) { return is_own_picture(one) && server_has_to_give(one); });
            if (wanted == last) return false;
            cover = *wanted;
        }
        PictureFile picture;
        std::optional<std::string> file = picture_of(files_, file_of_cover(cover));
        picture.failed = !file;
        bool later = false;
        if (file && packCover_) {
            if (!file->empty()) saved = packCover_(*file, later);
            std::string().swap(*file);
            if (!saved.empty()) picture.file = unpacked(saved, later);
            if (later) picture.again = seconds_() + memorySeconds;
        } else if (file) {
            picture.file = std::move(*file);
        }
        {
            const std::lock_guard<Lock> guard(lock_);
            if (std::ranges::contains(covers_near(), cover)) covers_[cover] = std::move(picture);
        }
        // Also that it has none.
        if (file && !later && packCover_) save_seen_cover(account, cover, saved);
        return true;
    }
#else
    static bool is_own_picture(const std::string&) { return false; }
    static bool next_own_cover() { return false; }
#endif
    bool next_cover() {
        Rom rom;
        Account account;
        int returns = 0;
        {
            const std::lock_guard<Lock> guard(lock_);
            returns = networkReturns_;
            account = account_now();  // with the path: another server can have the same one
            const std::vector<std::string> near = covers_near();
            drop_far_covers(near);
            const auto last = near.begin() + static_cast<std::ptrdiff_t>(std::min(near.size(), coversAsked));
            const auto wanted = std::find_if(near.begin(), last, [&](const std::string& cover) { return server_has_to_give(cover) && !is_own_picture(cover); });
            if (wanted == last || server_is_silent()) return false;
            rom.cover = *wanted;
        }
        // Without an answer the picture stays empty, and isn't asked for again while the cursor is near it, or until
        // try_failed_again.
        PictureFile picture;
        const Api api = ask_for_covers([&] { return Romm(*coversHttp_, account).cover(rom, picture.file); });
        picture.failed = api != Api::Ok && api != Api::BadReply;
        if (coverCounts_) count_fetched(api);
        const bool png = is_png(picture.file);
        bool save = false;
        std::string saved;
        if (packCover_ && api == Api::Ok) {
            bool later = false;
            saved = packCover_(picture.file, later);
            save = !later && (png || !saved.empty());
            std::string().swap(picture.file);  // the server's file can have 1 MB
            if (!saved.empty()) picture.file = unpacked(saved, later);
            if (later) picture.again = seconds_() + memorySeconds;
        }
        {
            const std::lock_guard<Lock> guard(lock_);
            if ((picture.failed && returns != networkReturns_) || account.token != account_now().token) return true;
            if (std::ranges::contains(covers_near(), rom.cover)) covers_[rom.cover] = std::move(picture);
        }
        if (save && save_seen_cover(account, rom.cover, saved)) {
            const std::lock_guard<Lock> guard(lock_);
            // Without memory for it just now, it comes from the drive the next time.
            if (const auto here = covers_.find(rom.cover); here != covers_.end() && here->second.again > 0) here->second.saved = true;
        }
        return true;
    }

#ifdef RB_PSP
    bool covers_ready() const { return saved_.ready() && lists_.ready() && updater_.ready(); }

    // ---- Saved covers, see saved_covers.hpp. These lock, and use the drive without lock_.

    // Does one step for the most urgent cover that isn't here: reads a part of what is known about its console, or the cover. For the
    // Covers thread, and for Jobs, so that a slow answer of the server doesn't hold it up. Jobs opens a cover only while Covers
    // waits for such an answer.
    bool next_saved_cover(Worker worker) {
        if (!packCover_) return false;
        std::string cover, saved;
        std::vector<std::string> others;
        Account account;
        {
            const std::lock_guard<Lock> guard(lock_);
            account = account_now();
            const std::vector<std::string> near = covers_near();
            drop_far_covers(near);
            const auto from_drive = [&](const std::string& one) { return drive_has_to_give(one); };
            const auto wanted = std::ranges::find_if(near, from_drive);
            if (wanted == near.end()) return false;
            // The one that the player is at doesn't wait for saved ones after it. Jobs goes on with them meanwhile.
            if (worker == Worker::Covers && server_has_to_give(near.front()) && !server_is_silent()) return false;
            cover = *wanted;
            if (worker == Worker::Jobs && packed_.contains(cover) && !coversAsk_) return false;
            if (const auto here = packed_.find(cover); here != packed_.end()) saved = std::move(packed_.extract(here).mapped());
            else
                for (std::string& one : covers_to_read(near))
                    if (one != cover && from_drive(one)) others.push_back(std::move(one));
        }
        const CoverName name = cover_name(cover);
        // One that is found already doesn't wait until all of its console's are known.
        if (saved.empty() && saved_.look(account.origin, name) != SavedCovers::Known::Here && read_about_covers(account.origin, name.console))
            return true;
        PictureFile picture;
        bool found = false;
        if (!saved.empty()) {
            found = unpack(account.origin, name, saved, picture);
        } else if (saved_.look(account.origin, name) == SavedCovers::Known::Here) {
            if (worker == Worker::Jobs && !coversAsk_) return false;
            const auto start = std::chrono::steady_clock::now();
            std::erase_if(others, [&](const std::string& other) { return cover_name(other).console != name.console; });
            std::vector<std::optional<std::string>> more;
            const SavedCovers::Read result = saved_.read_near(account.origin, name, saved, others, more);
            keep_packed(account, others, std::move(more));
            found = result != SavedCovers::Read::Failed;
            if (coverCounts_ && found) coverCounts_->add_reading(microseconds_since(start));
            if (result == SavedCovers::Read::Ok) found = unpack(account.origin, name, saved, picture);
        }
        // Away: it can be saved all the same.
        const bool away = !found && saved_.look(account.origin, name) == SavedCovers::Known::Away;
        const SavedCovers::Known before = away ? saved_.last_known(account.origin, name) : SavedCovers::Known::Missing;
        const std::lock_guard<Lock> guard(lock_);
        if (account.token != account_now().token || !std::ranges::contains(covers_near(), cover)) return true;
        if (before == SavedCovers::Known::Here) {
            covers_.insert_or_assign(cover, PictureFile{.again = seconds_() + SavedCovers::pauseSeconds, .saved = true});
        } else if (before == SavedCovers::Known::Unread) {
            notSaved_.insert_or_assign(cover, seconds_() + SavedCovers::pauseSeconds);  // until then the server can give it
        } else if (found) {
            covers_.insert_or_assign(cover, std::move(picture));
            if (listOpened_ > 0 && log_ && list_open())
                log_("the list's first saved cover was here after ms:", milliseconds() - std::exchange(listOpened_, 0));
        } else {
            notSaved_.insert_or_assign(cover, 0);
            covers_.erase(cover);
        }
        return true;
    }
    // Those that came with the one that was read. Never more than from one read, which is 64 KB. Locks.
    void keep_packed(const Account& account, const std::vector<std::string>& covers, std::vector<std::optional<std::string>> packed) {
        const std::lock_guard<Lock> guard(lock_);
        if (account.token != account_now().token) return;  // another server can have the same paths
        packed_.clear();
        for (size_t i = 0; i < packed.size(); ++i)
            if (packed[i]) packed_.emplace(covers[i], std::move(*packed[i]));
    }
    // False when it can't be opened: then it isn't saved any more.
    bool unpack(const std::string& origin, const CoverName& name, const std::string& saved, PictureFile& picture) {
        bool later = false;
        picture.file = unpacked(saved, later);
        if (later) picture = {.again = seconds_() + memorySeconds, .saved = true};
        else if (picture.file.empty()) return saved_.spoiled(origin, name), false;
        return true;
    }
    // From what is saved to what App::cover gives.
    std::string unpacked(const std::string& saved, bool& later) const {
        if (!unpackCover_) return saved;
        const auto start = std::chrono::steady_clock::now();
        std::string file = unpackCover_(saved, later);
        if (coverCounts_ && !file.empty()) coverCounts_->add_unpacking(microseconds_since(start));
        return file;
    }
    static int64_t microseconds_since(std::chrono::steady_clock::time_point start) {
        return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
    }
    static int64_t milliseconds() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    // One step. False when all is known that can be.
    bool read_about_covers(const std::string& origin, const std::string& console) {
        const int64_t start = milliseconds();
        if (!saved_.read_on(origin, console)) return false;
        const int64_t took = milliseconds() - start;
        {
            const std::lock_guard<Lock> guard(lock_);
            aboutCoversTime_ += took;
        }
        if (saved_.look(origin, {console, ""}) == SavedCovers::Known::Unread || !log_) return true;
        int64_t all = 0;
        {
            const std::lock_guard<Lock> guard(lock_);
            all = std::exchange(aboutCoversTime_, 0);
        }
        if (const size_t covers = saved_.saved(origin, console); covers > 0) {
            log_("saved covers of a console:", static_cast<long long>(covers));
            log_("were looked up in ms:", all);
        }
        return true;
    }

    // The game lists or the covers: whether they are saved while the player browses, and loading all of them, which doesn't look at
    // that. Only one half loads at a time.
    struct Half {
        Remembered<bool> save;
        Remembered<bool> want;  // loading all was chosen and hasn't come to its end, also over a restart
        void (Work::*saveThem)(bool);
        void (Work::*wantAll)(bool);
        const char* name;  // for the notes' file
        AllCovers all = {};
        Pace pace = {};
        WalkNotes notes = {};
        std::string notesOf = {};     // the server that they are about, once they were read. Empty while nobody knows them
        bool notesToWrite = false;    // they aren't on the drive yet
        bool notesUnsaved = false;    // that has failed, so it is tried again with the next change and when the app closes
        bool nowhere = false;               // it is wanted, but none of the ticked consoles is on Home. It begins when one is
        bool ended = false;                 // it has come to an end, also without all of them
        std::optional<uint64_t> used = {};  // bytes on the drive, once they were counted
        bool noRoom = false;                // the last one wasn't saved because of that
    };

    // While it exists, holding waits. Not when the PSP is about to sleep, when the player has disconnected, or when the run of
    // loading all has ended: what is saved can be deleted already.
    class Saving {
    public:
        Saving(Work& work, const Account& account, const Half* half = nullptr, int run = 0) : work_(work) {
            const std::lock_guard<Lock> guard(work_.lock_);
            if (work_.held_.empty() && account.token == work_.account_now().token && (!half || half->all.run() == run)) allowed_ = now_ = true;
        }
        // For the Jobs thread: a list that the player looks at. deletes: also when nothing new is to be saved.
        Saving(Work& work, const Account& account, std::atomic<bool>& now, bool deletes = false) : work_(work), now_(now) {
            const std::lock_guard<Lock> guard(work_.lock_);
            if (work_.held_.empty() && (deletes || work_.listsHalf_.save.value) && account.token == work_.account_now().token) allowed_ = now_ = true;
        }
        ~Saving() {
            if (allowed_) now_ = false;
        }
        explicit operator bool() const { return allowed_; }

    private:
        Work& work_;
        std::atomic<bool>& now_ = work_.savesCover_;
        bool allowed_ = false;
    };
    // Only for the Covers thread. An empty picture: the server's file can't be shown.
    SavedCovers::Saved save_cover(const std::string& origin, const std::string& cover, const std::string& picture, SavedCovers::From from) {
        SavedCovers::Saved result = SavedCovers::Saved::Failed;
        try {
            result = saved_.save(origin, cover_name(cover), picture, from);
        } catch (const std::bad_alloc&) {
            // It is loaded again when it is needed.
        }
        if (coverCounts_) coverCounts_->add(result == SavedCovers::Saved::Ok ? CoverCounts::Saved : CoverCounts::NotSaved);
        was_saved(coversHalf_, result);
        return result;
    }
    uint64_t used_by(const Half& half) { return &half == &listsHalf_ ? lists_.used() : saved_.used(); }
    void was_saved(Half& half, Parts::Saved result) {
        const uint64_t used = used_by(half);
        const std::lock_guard<Lock> guard(lock_);
        if (half.used) half.used = used;
        if (result != Parts::Saved::TooLong) half.noRoom = result == Parts::Saved::NoRoom;
    }
    // False when it isn't on the drive.
    bool save_seen_cover(const Account& account, const std::string& cover, const std::string& picture) {
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!coversHalf_.save.value) return false;
        }
        while (!stop_ && read_about_covers(account.origin, cover_name(cover).console)) {}
        const Saving saving(*this, account);
        return saving && save_cover(account.origin, cover, picture, SavedCovers::From::Browsing) == SavedCovers::Saved::Ok;
    }

    // For the Covers thread: deletes one part that an older version of the app has written. Not while a game is being written.
    bool next_old_covers() {
        if (!packCover_ || queueRuns_ || seconds_() < oldCoversAgain_) return false;
        const Saving deleting(*this, account_now());
        if (!deleting) return false;
        if (!saved_.remove_old() && !lists_.remove_old()) {
            oldCoversAgain_ = seconds_() + SavedCovers::pauseSeconds;  // for a stick that is away; else there are none
            return false;
        }
        for (Half* const half : {&listsHalf_, &coversHalf_}) {
            const uint64_t used = used_by(*half);
            const std::lock_guard<Lock> guard(lock_);
            if (!half->used || *half->used == used) continue;
            half->used = used;
            update_covers();
        }
        return true;
    }

    // ---- Saved lists, see saved_lists.hpp. A list shows at once from the copy, and then the server is asked, once for each opening
    // and when the network comes back: for the order of the games, and for those that were changed since. The first ones need lock_
    // held.

    // The open list doesn't come page by page.
    bool copy_waits() const { return copy_.stage != Copy::Off; }
    // While it is so, only the Jobs thread asks the server for something, and the other one is free for what is on the drive.
    bool server_is_silent() const { return silent_ || consolesAsked_; }
    void ask_lists_again() {
        if (consolesFromCopy_) later([this] { ask_for_consoles(); });
        if (copy_.stage == Copy::Here) copy_.stage = Copy::Ask;  // Failed: see try_failed_again
        looks_.again = 0;
    }
    // The server can't be asked, but there is something to show.
    void note_silence(Api api) {
        silent_ = api == Api::Offline || api == Api::Busy || api == Api::BadCertificate;
        copyNote_ = api == Api::BadCertificate ? "Saved list. Check the PSP's date and time."
                    : silent_                  ? "Saved list. The server doesn't answer."
                                               : "Saved list. The server's answer can't be used.";
    }
    // The server has answered, to whichever question.
    void note_answer() {
        silent_ = false;
        serverAnswered_ = true;
        copyNote_.clear();
        if (consolesFromCopy_ && !consolesAsked_) later([this] { ask_for_consoles(); });  // they had no answer
    }
    Game as_game(Rom rom) const {
        Game game{.rom = std::move(rom)};
        measure(game);
        return game;
    }
    // The server's newest: everywhere the player can see it.
    void take_fresh(const std::vector<Rom>& roms, bool saved) {
        std::multimap<int, Game*> selected;
        for (Game& game : selected_) selected.emplace(game.rom.id, &game);
        for (const Rom& rom : roms) {
            learn_from_server(rom);
            local_.look_again({rom.id});
            if (saved) copy_.fresh.insert(rom.id);
            const auto take = [&](Game& game) {
                if (game.rom.id != rom.id) return;
                game.rom = rom;
                measure(game);
            };
            games_.each(take);
            for (auto [at, end] = selected.equal_range(rom.id); at != end; ++at) take(*at->second);
            take(library_.game);
            if (queueGame_ && queueGame_->origin == account_now().origin) take_for_queue_game(rom);
        }
        list_open_games();
    }

    // These lock.
    bool still_open(int visit) const {
        const std::lock_guard<Lock> guard(lock_);
        return !stop_ && visit == listVisit_;
    }
    // Reads one thing from the copy. For the Jobs thread, and for Covers while that one waits for the server.
    bool next_from_copy(Worker worker) {
        struct Reading {
            Work& work;
            int visit;
            ~Reading() {
                const std::lock_guard<Lock> guard(work.lock_);
                if (visit == work.listVisit_) work.copy_.reading = false;
            }
        };
        int visit = 0;
        ListOf list(0);
        Sort sort{};
        std::string origin;
        std::optional<GameList::Wanted> wanted;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!list_open() || my_games() || !copy_waits() || copy_.reading) return false;
            if (copy_.stage != Copy::Open && !(wanted = games_.wanted_from_copy())) return false;
            origin = account_now().origin;
            visit = listVisit_;
            list = open_list();
            sort = sort_for(source_);
            copy_.reading = true;
        }
        const Reading reading{*this, visit};
        const int64_t start = milliseconds();
        if (!wanted) {
            RomOrder order;
            const bool found = lists_.order(origin, list, sort, order);
            const size_t count = order.ids.size();
            {
                const std::lock_guard<Lock> guard(lock_);
                if (visit != listVisit_) return true;
                if (found) take_order(std::move(order));
                copy_.stage = Copy::Ask;
            }
            if (found && log_) {
                log_("saved list, games:", static_cast<long long>(count));
                log_("its order was read in ms:", milliseconds() - start);
            }
            return found || worker != Worker::Jobs || next_from_server();
        }
        bool looked = false;
        while (!stop_ && lists_.read_on(origin, list)) looked = true;
        std::vector<std::optional<Rom>> roms = lists_.games(origin, list, wanted->ids);
        if (looked && log_) log_("saved games were looked up in ms:", milliseconds() - start);
        const std::lock_guard<Lock> guard(lock_);
        if (visit != listVisit_) return true;
        std::vector<std::optional<Game>> games;
        GameList::Marks ask;
        for (size_t i = 0; i < roms.size(); ++i) {
            ask[i] = !roms[i] || !as_on_server(wanted->ids[i]);
            if (roms[i]) games.push_back(as_game(std::move(*roms[i])));
            else games.emplace_back();
        }
        later([this] { look_at_games_again(false); });  // which of them are on this PSP
        games_.put(*wanted, std::move(games), ask);
        refresh();
        return true;
    }

    // Asks the server for the open list, or for the next games that the copy doesn't have. For the Jobs thread.
    bool next_from_server() {
        std::optional<GameList::Wanted> wanted;
        int visit = 0, console = 0;
        ListOf list(0);
        bool whole = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            whole = whole_list();
            if (!list_open() || my_games()) return false;
            if (copy_.stage == Copy::Here) wanted = games_.wanted_from_server();
            if (copy_.stage != Copy::Ask && !wanted) return false;
            visit = listVisit_;
            console = platform_.id;
            list = open_list();
        }
        try {
            if (wanted) load_games(*wanted, visit, list, whole);
            else if (whole) check_list(visit, console, list);
            else ask_for_order(visit, console);
        } catch (const std::bad_alloc&) {
            list_failed(Api::NoMemory, visit, list);
        }
        return true;
    }
    // whole: see whole_list. Nothing of another one is saved.
    void load_games(const GameList::Wanted& wanted, int visit, const ListOf& list, bool whole) {
        const Account account = account_now();
        std::vector<Rom> roms;
        Romm romm(*jobsHttp_, account);
        std::vector<int> unread;
        const std::optional<Api> api = read_these(romm, wanted.ids, [&] { return still_open(visit); }, roms, &unread);
        if (!api) return;
        if (*api != Api::Ok) return list_failed(*api, visit, list);
        const bool saved = whole && save_seen_games(account, list, roms);
        const std::lock_guard<Lock> guard(lock_);
        note_answer();
        if (visit != listVisit_) return;
        std::vector<std::optional<Game>> games(wanted.ids.size());
        for (Rom& rom : roms) {
            learn_from_server(rom);
            if (saved) copy_.fresh.insert(rom.id);
            games[static_cast<size_t>(std::ranges::find(wanted.ids, rom.id) - wanted.ids.begin())] = as_game(std::move(rom));
        }
        // One that couldn't be checked stays as it is.
        games_.each([&](Game& game) {
            if (std::ranges::contains(unread, game.rom.id))
                games[static_cast<size_t>(std::ranges::find(wanted.ids, game.rom.id) - wanted.ids.begin())] = game;
        });
        later([this] { look_at_games_again(false); });
        games_.put(wanted, std::move(games), {});
        refresh();
    }
    // Nothing that is shown changes.
    void list_failed(Api api, int visit, const ListOf& list) {
        const std::string origin = account_now().origin;
        while (!stop_ && lists_.read_on(origin, list)) {}
        const bool others = lists_.count(origin, list) > 0;
        const std::lock_guard<Lock> guard(lock_);
        if (visit != listVisit_) return;
        copy_.stage = Copy::Failed;
        if (api == Api::SignedOut) {
            listProblem_ = "The server refused this " RB_DEVICE "'s sign-in.";
            return after_question([this] { sign_in_again(); });
        }
        const std::string problem = problem_text(api, origin);
        listProblem_ = games_.ordered()       ? "This game isn't saved. " + problem
                       : filter_.server.any() ? "This filter needs the server. " + problem
                       : !whole_list()        ? "This search needs the server. " + problem
                       : others && !collection_open() ? "This order isn't saved. " + problem
                                              : problem;
        fail_walk(api);
        if (games_.ordered() || consolesFromCopy_) note_silence(api);
    }
    // console: 0 for a collection. The server has no changes of one, so the games of its copy are asked for when they are seen.
    void check_list(int visit, int console, const ListOf& list) {
        Sort sort{};
        bool shown = false, local = false;
        RomQuery query;
        {
            const std::lock_guard<Lock> guard(lock_);
            sort = sort_for(source_);
            query = {.sort = sort, .collection = source_.collection};
            shown = games_.ordered();
            local = filter_.local();
        }
        const Account account = account_now();
        const int64_t start = milliseconds();
        Romm romm(*jobsHttp_, account);
        std::optional<RomOrder> order;
        const Api api = console == 0 ? romm.order(query, order) : romm.order(console, sort, order);
        if (!order && (api == Api::Ok || (api == Api::BadReply && !local))) {
            {
                const std::lock_guard<Lock> guard(lock_);
                noOrders_ = noOrders_ || api == Api::Ok;
                if (visit != listVisit_) return;
                // Page by page, as without a copy. That says what is wrong when it doesn't work either.
                if (!shown) copy_ = {};
            }
            if (!shown) return;
        }
        if (!order) return list_failed(api == Api::Ok ? Api::BadReply : api, visit, list);
        const auto goes_on = [&] { return still_open(visit); };
        {
            const std::lock_guard<Lock> guard(lock_);
            note_answer();
        }
        if (!goes_on()) return;
        while (!stop_ && lists_.read_on(account.origin, list)) {}
        lists_.keep_only(account.origin, list, order->ids);
        const bool mended = save_seen([&] { return lists_.mend(account.origin, list); }, account);
        save_seen([&] { return lists_.save_order(account.origin, list, sort, *order); }, account);
        // From when on the changes have to be asked for the next time: known before any game is loaded.
        const bool none = lists_.count(account.origin, list) == 0;
        std::optional<Changes> changes;
        bool fromStart = false;
        if (console == 0) {
            if (order->ids.empty()) ask_for_collections_again();  // it can be gone
        } else if (!none) {
            changes.emplace(changes_of(account.origin, console));
            // All games again, and the next start wouldn't know it. Then the server is only asked for those that are seen.
            fromStart = changes->since().empty();
            if (!mended && fromStart) changes.reset();
        } else if (saves_lists()) {
            std::string since;
            const Api newest = romm.newest_change(console, since);
            if (newest != Api::Ok && newest != Api::BadReply && newest != Api::NoMemory) return list_failed(newest, visit, list);
            if (!since.empty()) save_seen([&] { return save_changes(account.origin, console, {}, since); }, account);
        }
        // The new order, together with the games that it brings to the screen.
        bool same = false;
        std::vector<int> missing;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (visit != listVisit_) return;
            const bool local = filter_.local();
            same = shown && (local ? local_.list() == *order : games_.ids() == order->ids && games_.letters() == order->letters);
            if (shown && !same) missing = games_.missing_with(local ? local_.matching(*order) : *order);
        }
        if (!same) {
            std::vector<Rom> roms;
            if (!missing.empty()) {
                std::vector<int> unsaved;
                std::vector<std::optional<Rom>> saved = lists_.games(account.origin, list, missing);
                for (size_t i = 0; i < saved.size(); ++i) {
                    if (saved[i]) roms.push_back(std::move(*saved[i]));
                    else unsaved.push_back(missing[i]);
                }
                std::vector<Rom> loaded;
                const std::optional<Api> answer = read_these(romm, unsaved, goes_on, loaded);
                if (!answer) return;
                if (*answer != Api::Ok) return list_failed(*answer, visit, list);
                save_seen_games(account, list, loaded);
                std::ranges::move(loaded, std::back_inserter(roms));
            }
            const std::lock_guard<Lock> guard(lock_);
            if (visit != listVisit_) return;
            std::vector<Game> more;
            for (Rom& rom : roms) more.push_back(as_game(std::move(rom)));
            if (!more.empty()) later([this] { look_at_games_again(false); });
            take_order(std::move(*order), std::move(more));
            refresh();
        }
        // The player doesn't wait for many of them: until next_change has them all, the server is asked for the games that are seen.
        bool sure = none, saved = true;
        while (changes) {
            if (!goes_on()) return;
            std::vector<Rom> roms;
            std::vector<int> unread;
            const int before = changes->left();
            const Api answer = changes->next(romm, console, roms, unread);
            if (answer == Api::BadReply || answer == Api::NoMemory) {
                changes.reset();
                break;
            }
            if (answer != Api::Ok) return list_failed(answer, visit, list);
            if (before < 0 && log_ && changes->left() >= 0) log_("games that were changed:", changes->left() + static_cast<long long>(roms.size()));
            saved = saved && save_seen([&] { return save_changes(account.origin, console, roms, changes->since(), unread); }, account);
            {
                const std::lock_guard<Lock> guard(lock_);
                if (visit != listVisit_) return;
                take_fresh(roms, saved);
            }
            if (fromStart && !saved) {
                changes.reset();
            } else if (changes->done()) {
                sure = saved;
                changes.reset();
            } else if (changes->went_back() || changes->left() > mostChanges) {
                break;
            }
        }
        const std::lock_guard<Lock> guard(lock_);
        if (visit != listVisit_) return;
        if (log_) log_("the list was compared with the server's in ms:", milliseconds() - start);
        copy_.stage = Copy::Here;
        copy_.sure = sure;
        copy_.behind.reset();
        if (saved) copy_.behind = std::move(changes);
        if (sure) games_.forget_marks();
    }
    // The same for a list that only the server can give, by a search together with a filter, or by its part of a filter. Nothing of it is
    // saved. What the copy has of its games is used when it is as the server has them.
    void ask_for_order(int visit, int console) {
        RomQuery query;
        bool local = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            query = {.platformIds = platformsAsked_, .search = search_, .sort = sort_.value, .filter = filter_.server};
            local = filter_.local();
        }
        const Account account = account_now();
        Romm romm(*jobsHttp_, account);
        std::optional<RomOrder> order;
        const Api api = romm.order(query, order);
        if (!order && (api == Api::Ok || (api == Api::BadReply && !local))) {
            const std::lock_guard<Lock> guard(lock_);
            noOrders_ = noOrders_ || api == Api::Ok;
            if (visit == listVisit_ && !games_.ordered()) copy_ = {};  // page by page
            else if (visit == listVisit_) copy_.stage = Copy::Here;
            return;
        }
        if (!order) return list_failed(api, visit, console);
        {
            const std::lock_guard<Lock> guard(lock_);
            note_answer();
            if (visit != listVisit_) return;
            take_order(std::move(*order));
            note_filtered();
            refresh();
        }
        while (!stop_ && lists_.read_on(account.origin, console)) {}
        std::vector<Rom> roms;
        std::vector<int> unread;
        bool sure = false;
        if (Changes changes = changes_of(account.origin, console); lists_.count(account.origin, console) > 0 && !changes.since().empty()) {
            const Api answer = changes.next(romm, console, roms, unread);
            if (answer != Api::Ok && answer != Api::BadReply && answer != Api::NoMemory) return list_failed(answer, visit, console);
            sure = answer == Api::Ok && changes.done();
        }
        const std::lock_guard<Lock> guard(lock_);
        if (visit != listVisit_) return;
        std::set<int> old(unread.begin(), unread.end());
        for (const Rom& rom : roms) old.insert(rom.id);
        copy_.old = std::move(old);
        copy_.sure = sure;
        if (sure) games_.forget_marks();
        take_fresh(roms, false);
        copy_.stage = Copy::Here;
    }

    // ---- The part of a filter that only this PSP can answer, see game_filter.hpp. These need lock_ held.

    // The saved list is the one of all the console's games. Any other one comes from the server, and isn't saved.
    bool whole_list() const { return search_.empty() && !filter_.server.any(); }
    // Whether what the copy has of a game is the newest.
    bool as_on_server(int game) const { return (copy_.sure && !copy_.old.contains(game)) || copy_.fresh.contains(game); }

    void choose_locally() { local_.choose(filter_.here, filter_.fits, filter_.favourites ? std::optional(favourites_of_console()) : std::nullopt); }

    // An order of the server, or the saved one.
    void take_order(RomOrder order, std::vector<Game> more = {}) {
        looks_.stuck = false;
        if (collection_open()) return take_collection(std::move(order), std::move(more));
        if (!filter_.local()) return games_.order(std::move(order), std::move(more));
        games_.order(local_.matching(order), std::move(more));
        local_.list(std::move(order));
    }
    // more: some of those that match now. fresh: as the server has them.
    void show_matching(std::vector<Game> more = {}, bool fresh = false) {
        if (!filter_.local() || !games_.ordered()) return;
        RomOrder now = local_.matching();
        if (now.ids != games_.ids()) games_.order(std::move(now), std::move(more), fresh);
    }
    uint64_t need_of(const Rom& rom) const {
        Item item;
        item.place = place(chosen(rom), folders_);
        item.total = size_of(item.place);
        return item.place.files.empty() ? LocalFilter::never : bytes_needed(item);
    }
    // Has the free space read from time to time, and when the queue has got other games.
    void want_space() {
        if (!filter_.fits || !list_open()) return;
        std::vector<std::string> queue;
        for (const Item& item : items_)
            if (item.state != State::Ready) queue.push_back(item.id);
        if (lastSecond_ < looks_.spaceAgain && queue == looks_.queue) return;
        looks_.queue = std::move(queue);
        looks_.spaceAgain = lastSecond_ + spaceSeconds;
        spaceWanted_ = true;
    }
    // What the queue still needs isn't free, but a game in it doesn't count against itself. items: the queue as it was when the free space
    // was read. Later its need gets smaller while the free space does too.
    void measure_room(const std::vector<Item>& items, uint64_t free) {
        if (!filter_.fits || !list_open()) return;
        const std::string origin = account_now().origin;
        std::map<int, bool> queued;
        for (const Item& item : items)
            if (item.state != State::Ready && item.origin == origin)
                queued[item.rom.id] = bytes_needed(item) <= free - std::min(free, taken_by(items, item.id, drive()));
        if (local_.room(free - std::min(free, taken_by(items, "", drive())), std::move(queued))) show_matching();
    }
    // A download ended or a game was deleted: only those that are here or can be are looked at again. Locks, for jobs.
    void look_at_found_games_again() {
        std::vector<Rom> roms;
        size_t fresh = 0;
        int visit = 0;
        int console = 0;
        {
            const std::lock_guard<Lock> guard(lock_);
            roms = looks_.newHere;
            fresh = roms.size();
            visit = listVisit_;
            console = local_.console();
            if (console == 0 || !local_.used()) {
                looks_.newHere.clear();
                looks_.missed = false;
                return;
            }
            looks_.stuck = false;
            for (Rom& rom : local_.games_here())
                if (!std::ranges::contains(roms, rom.id, &Rom::id)) roms.push_back(std::move(rom));
        }
        const std::string origin = account_now().origin;
        while (!roms.empty() && !stop_) {
            const auto some = roms.end() - static_cast<std::ptrdiff_t>(std::min<size_t>(roms.size(), 2 * GameList::perLoad));
            std::vector<Rom> part(std::make_move_iterator(some), std::make_move_iterator(roms.end()));
            roms.erase(some, roms.end());
            const Looked looked = look_for(std::move(part), origin, true);
            const std::lock_guard<Lock> guard(lock_);
            if (console != local_.console()) return;
            if (!learn(looked)) return;
            show_matching();
        }
        const std::lock_guard<Lock> guard(lock_);
        if (stop_ || visit != listVisit_) return;  // again then
        looks_.newHere.erase(looks_.newHere.begin(), looks_.newHere.begin() + static_cast<std::ptrdiff_t>(fresh));
        looks_.missed = false;
    }

    enum class Walking { No, Goes, Waits };  // Waits: until the server answers, the drive is back or there is memory again
    Walking walking() const {
        if (!filter_.local() || !games_.ordered() || local_.done()) return Walking::No;
        return looks_.away || looks_.stuck || copy_.stage == Copy::Failed ? Walking::Waits : Walking::Goes;
    }
    void fail_walk(Api api) {
        looks_.why = api == Api::NoMemory ? Looks::Memory : Looks::Server;
        looks_.again = seconds_() + walkSeconds;
        filterLog_.again();
    }
    std::string walk_text() const {
        if (walking() == Walking::No) return "";
        const std::string all = number_text(local_.looked()) + " of " + games_text(local_.total());
        return walking() == Walking::Goes ? "Looked at " + all : "Only " + all + " are known";
    }
    // The filter asks for what the server doesn't make possible.
    bool cannot_filter() const { return filter_.local() && !copy_waits(); }
    // Why the list is empty.
    std::string filter_message() const {
        if (cannot_filter()) return "This server gives no list of all games, so they can't be filtered by favourites, what is on this PSP or what fits.";
        switch (walking()) {
            case Walking::No:
                if (filter_.fits && !looks_.spaceRead) return "The free space can't be read now.";
                return "No game matches the filters.\nHold SELECT to change them.";
            case Walking::Goes: return walk_text();
            case Walking::Waits: break;
        }
        if (looks_.away) return about_drive("The memory stick can't be read now.", drive());
        if (looks_.why == Looks::Memory) return outOfMemory;
        const size_t left = local_.total() - local_.looked();
        return "No game found. The server doesn't answer, and " + games_text(left) + (left == 1 ? " isn't" : " aren't") + " saved here.";
    }
    // Without any game: what X and Square do.
    enum class Without { Nothing, TryAgain, Clear };
    std::pair<Without, Without> without_games() const {
        if (my_games()) return {games_.total() == 0 && my_filter().any() ? Without::Clear : Without::Nothing, Without::Nothing};
        const bool filtered = filter_.any(), problem = !listProblem_.empty() && games_missing();
        if (problem || (games_.total() == 0 && filtered && walking() == Walking::Waits))
            return {Without::TryAgain, filtered ? Without::Clear : Without::Nothing};
        if (cannot_filter()) return {Without::Clear, Without::Nothing};
        if (games_.total() == 0 && filtered) return {walking() == Walking::Goes ? Without::Nothing : Without::Clear, Without::Nothing};
        return {games_.total() == 0 ? Without::TryAgain : Without::Nothing, Without::Nothing};
    }
    void clear_filters() {
        if (my_games()) my_filter() = {};
        else filters_.erase({account_now().origin, platform_.id});
        show_games(platform_, search_);
    }
    GameFilter filter_of(int console) const {
        const auto found = filters_.find({account_now().origin, console});
        return found == filters_.end() ? GameFilter() : found->second;
    }

    void open_filter() {
        auto shown = std::make_unique<FilterPage>(
            short_console(platform_.name), SortAndFilter{sort_.value, filter_},
            [this](const FilterPage::Values& all) {
                own_.push_back(std::make_unique<PickPage>(all, [this, all](size_t place) {
                    close_own();
                    if (FilterPage* const page = own_page<FilterPage>()) page->picked(all, place);
                }));
            },
            [this](const SortAndFilter& chosen) {
                filters_[{account_now().origin, platform_.id}] = chosen.filter;
                if (chosen.sort != sort_.value) change(sort_, chosen.sort, &Work::sort_by);  // the list begins again with it
                else show_games(platform_, search_);
            });
        if (values_.console == platform_.id) shown->fill(values_.all);
        else later([this, console = platform_.id] { ask_for_values(console); });
        own_.push_back(std::move(shown));
    }
    // Locks. Without an answer the page has none, and the next time it is asked for again.
    void ask_for_values(int console) {
        RomValues values;
        const Api api = Romm(*jobsHttp_, account_now()).values(console, values);
        const std::lock_guard<Lock> guard(lock_);
        if (console != platform_.id) return;
        if (api == Api::Ok || api == Api::BadReply) {
            values_.all = values;
            values_.console = console;
        }
        if (FilterPage* const page = own_page<FilterPage>()) page->fill(std::move(values));
    }

    // Locks. For the Jobs thread, after what the player sees: looks at the next games of the list. When the server doesn't answer it goes on
    // with those that the copy has.
    bool next_to_filter() {
        try {
            return look_at_next();
        } catch (const std::bad_alloc&) {
            const std::lock_guard<Lock> guard(lock_);
            looks_.again = seconds_() + walkSeconds;
            looks_.stuck = true;  // until then
            looks_.why = Looks::Memory;
            filterLog_.again();
            return false;
        }
    }
    // For the Jobs thread, while the drive was away. What is on it can have changed since, so all games are looked at again; until then
    // the list stays as it is.
    bool drive_came_back() {
        const bool there = drive_is_there();
        const std::lock_guard<Lock> guard(lock_);
        looks_.again = there ? 0 : seconds_() + walkSeconds;
        if (!there) return false;
        looks_.away = looks_.stuck = false;
        stickScanned_ = stickTried_ = false;
        local_.look_again_at_all();
        filterLog_.look(milliseconds());
        filterLog_.again();
        return true;
    }
    // Tells the log once the filter knows all games of its list.
    void note_filtered() {
        if (!filter_.any() || !games_.ordered() || (filter_.local() && !local_.done())) return;
        const int64_t now = milliseconds();
        filterLog_.done(now);
        filterLog_.made(static_cast<size_t>(games_.total()), now);
    }
    bool drive_is_there() {
        uint64_t bytes = 0;
        return files_.free_bytes(drive(), bytes) == FileResult::Ok;
    }
    bool look_at_next() {
        std::vector<int> ids;
        std::vector<bool> newest;
        int visit = 0, console = 0;
        bool ask = false, whole = false;
        const uint64_t now = seconds_();
        bool away = false, missed = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!list_open() || place_ != MenuPlace::Home || !held_.empty() || !filter_.local() || !games_.ordered()) return false;
            away = looks_.away;
            missed = looks_.missed;
            if ((away || missed) && now < looks_.again) return false;
        }
        if (away) return drive_came_back();
        if (missed) return look_at_found_games_again(), true;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!list_open() || place_ != MenuPlace::Home || !held_.empty() || !filter_.local() || !games_.ordered()) return false;
            if (local_.done()) return note_filtered(), false;
            if (copy_.stage != Copy::Here && copy_.stage != Copy::Failed) return false;
            filterLog_.look(milliseconds());
            const bool rested = now >= looks_.again;
            if (copy_.stage == Copy::Failed && silent_ && rested) {  // next_from_server begins again
                looks_.again = now + walkSeconds;
                copy_.stage = Copy::Ask;
                return true;
            }
            ask = copy_.stage == Copy::Here && rested;
            if (looks_.stuck && !ask) return false;
            ids = local_.next(ask ? GameList::perLoad : local_.total());
            for (const int id : ids) newest.push_back(as_on_server(id));
            visit = listVisit_;
            console = platform_.id;
            whole = whole_list();
        }
        const Account account = account_now();
        while (!stop_ && lists_.read_on(account.origin, console)) {}
        if (!ask) {
            std::erase_if(ids, [&](int id) { return !lists_.holds(account.origin, console, id); });
            ids.resize(std::min<size_t>(ids.size(), GameList::perLoad));
        }
        std::vector<Rom> roms;
        std::vector<int> missing, unread;
        std::vector<std::optional<Rom>> saved = lists_.games(account.origin, console, ids);
        for (size_t i = 0; i < ids.size(); ++i) {
            if (saved[i] && (!ask || newest[i])) roms.push_back(std::move(*saved[i]));
            else missing.push_back(ids[i]);
        }
        saved.clear();
        if (ask && !missing.empty()) {
            Romm romm(*jobsHttp_, account);
            std::vector<Rom> loaded;
            const std::optional<Api> answer = read_these(romm, missing, [&] { return still_open(visit); }, loaded, &unread);
            if (!answer) return true;
            const bool kept = *answer == Api::Ok && whole && save_seen_games(account, console, loaded);
            if (*answer == Api::SignedOut) return list_failed(*answer, visit, console), true;
            const std::lock_guard<Lock> guard(lock_);
            if (*answer == Api::Ok) note_answer();
            if (visit != listVisit_) return true;
            if (*answer != Api::Ok) {
                // Those that the copy has come next.
                fail_walk(*answer);
                return true;
            }
            std::erase_if(missing, [&](int id) { return std::ranges::contains(loaded, id, &Rom::id); });
            local_.leave_out(missing);
            if (kept)
                for (const Rom& rom : loaded) copy_.fresh.insert(rom.id);
            std::ranges::move(loaded, std::back_inserter(roms));
        }
        if (!ask && roms.empty()) {
            const std::lock_guard<Lock> guard(lock_);
            if (visit == listVisit_) looks_.stuck = true;
            return false;
        }
        Looked looked = look_for(std::move(roms), account.origin, true);
        const std::lock_guard<Lock> guard(lock_);
        if (visit != listVisit_) return true;
        if (!learn(looked)) return true;
        filterLog_.looked(looked.games.size());
        if (ask) looks_.stuck = false;
        if (looked.free) freeBytes_ = *looked.free;
        std::vector<Game> more;
        for (auto& [id, game] : looked.games) {
            measure(game);
            more.push_back(std::move(game));
        }
        show_matching(std::move(more), ask);
        note_filtered();
        return true;
    }

    // Where the copy of this console's games stands.
    Changes changes_of(const std::string& origin, int console) {
        const uint64_t now = seconds_();
        uint64_t saved = 0;
        {
            const std::lock_guard<Lock> guard(lock_);
            saved = sinceSaved_;
        }
        return Changes(lists_.since(origin, console), saved == 0 || (now > saved && now - saved >= restSeconds));
    }
    Parts::Saved save_changes(const std::string& origin, int console, const std::vector<Rom>& roms, const std::string& since,
                              const std::vector<int>& unread = {}) {
        while (!stop_ && lists_.read_on(origin, console)) {}  // another program can have changed the files
        {
            const std::lock_guard<Lock> guard(lock_);
            sinceSaved_ = std::max<uint64_t>(seconds_(), 1);
        }
        return lists_.save_games(origin, console, roms, since, unread);
    }
    // For the Jobs thread, after all that the player waits for: one more page of what was changed in the open list. Not while games
    // download or another page is open. What is left then, or after a failure, comes when the list is opened again.
    bool next_change() {
        std::optional<Changes> changes;
        Account account;
        int visit = 0, console = 0;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!copy_.behind || copy_.stage != Copy::Here || open_screen() != Screen::Games || !own_.empty() || !held_.empty() || any_going() ||
                to_go(items_) > 0 || covers_come())
                return false;
            changes = copy_.behind;
            account = account_now();
            visit = listVisit_;
            console = platform_.id;
        }
        Romm romm(*jobsHttp_, account);
        std::vector<Rom> roms;
        std::vector<int> unread;
        const Api api = changes->next(romm, console, roms, unread);
        if (api == Api::SignedOut) return list_failed(api, visit, console), true;
        const bool saved = api == Api::Ok && save_seen([&] { return save_changes(account.origin, console, roms, changes->since(), unread); }, account);
        const std::lock_guard<Lock> guard(lock_);
        if (visit != listVisit_) return true;
        copy_.behind.reset();
        if (!saved) return true;
        take_fresh(roms, filter_.local());  // a filter looks at all of them, and needn't ask the server again
        if (!changes->done()) {
            copy_.behind = std::move(changes);
        } else {
            copy_.sure = true;
            games_.forget_marks();
        }
        return true;
    }

    bool saves_lists() const {
        const std::lock_guard<Lock> guard(lock_);
        return listsHalf_.save.value;
    }
    // On the Jobs thread, for what the player looks at. False when it isn't on the drive.
    template <typename Save>
    bool save_seen(const Save& save, const Account& account) {
        const Saving saving(*this, account, savesList_);
        if (!saving) return false;
        const Parts::Saved result = save();
        was_saved(listsHalf_, result);
        return result == Parts::Saved::Ok;
    }
    bool save_seen_games(const Account& account, const ListOf& list, const std::vector<Rom>& roms) {
        return roms.empty() || save_seen([&] { return lists_.save_games(account.origin, list, roms); }, account);
    }

    // ---- The consoles. These lock.

    // False when there is no copy of them. Else the player can go on at once.
    bool show_saved_consoles(int visit, const std::string& notice) {
        std::vector<Platform> found;
        if (!lists_.consoles(account_now().origin, found) || found.empty()) return false;
        const std::lock_guard<Lock> guard(lock_);
        if (visit != visit_) return true;
        go_to(Screen::Home);
        consolesFromCopy_ = consolesAsked_ = true;
        list_consoles(std::move(found));
        page(Screen::Home).message = notice;
        return true;
    }
    // Whether those of the copy are still right.
    void ask_for_consoles() {
        const Account account = account_now();
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!consolesFromCopy_ || account.token.empty()) return;
            consolesAsked_ = true;
        }
        read_notes(account.origin);  // when they couldn't be read before
        std::vector<Platform> found;
        Api api = Api::NoMemory;
        try {
            api = Romm(*jobsHttp_, account).platforms(found);
            if (api == Api::Ok) save_consoles(account, found);
        } catch (const std::bad_alloc&) {
            // Those that are shown can be right.
        }
        const std::lock_guard<Lock> guard(lock_);
        if (account.token != account_now().token || !consolesFromCopy_) return;
        consolesAsked_ = false;
        if (api == Api::SignedOut) return after_question([this] { sign_in_again(); });
        if (api != Api::Ok) return note_silence(api);
        consolesFromCopy_ = false;
        note_answer();
        const Console* const chosen = console_at_cursor();
        const int id = chosen ? chosen->platform.id : 0;
        list_consoles(std::move(found));
        const int count = tiles_on_home();
        const auto same = std::ranges::find(consoles_, id, [](const Console& one) { return one.platform.id; });
        const int place = static_cast<int>(same - consoles_.begin()) + own_tiles();
        homeChanged_ = id != 0 && place >= count;
        put_home_cursor(move_with_tile({homeCursor_, homeFirst_}, place < count ? place : std::clamp(homeCursor_, 0, std::max(count - 1, 0)), count));
    }
    void save_consoles(const Account& account, const std::vector<Platform>& found) {
        save_seen([&] { return lists_.save_consoles(account.origin, found); }, account);
    }
    bool saved_icon(const Account& account, const std::string& name, std::string& png) { return lists_.icon(account.origin, name, png); }
    // For the Covers thread.
    void save_icon(const Account& account, const std::string& name, const std::string& png) {
        if (!saves_lists()) return;
        const Saving saving(*this, account);
        if (saving) was_saved(listsHalf_, lists_.save_icon(account.origin, name, png));
    }

    // Before a download: what the server says now. Only the games that it has stay in roms. False when nothing more is to be done: the
    // server can't be asked, the player has gone on, or none stays and the page says why.
    bool ask_about_games(std::vector<Rom>& roms, int visit, LeftOut& leftOut) {
        std::vector<int> ids;
        for (const Rom& rom : roms) ids.push_back(rom.id);
        std::vector<int> unread;
        std::vector<Rom> fresh;
        Romm romm(*jobsHttp_, account_now());
        const std::optional<Api> api = read_these(romm, ids, [&] { return is_current(visit); }, fresh, &unread);
        if (!api) return false;
        const std::lock_guard<Lock> guard(lock_);
        if (*api == Api::Ok) note_answer();
        const std::optional<Screen> at = screen_of(visit);
        if (!at) return false;
        if (*at == Screen::QueueGame) note_what_server_says(*api, fresh, unread);
        if (*api != Api::Ok) {
            go_to(*at);
            show_problem(*api, *at);
            return false;
        }
        // They can be a thousand, and the player's keys wait for lock_.
        std::map<int, const Rom*> known;
        for (const Rom& rom : fresh) known.emplace(rom.id, &rom);
        const std::set<int> notRead(unread.begin(), unread.end());
        // When one has changed there can be more, and the copy has to know it.
        const auto has_changed = [&](const Rom& old) {
            const auto now = known.find(old.id);
            return now == known.end() ? !notRead.contains(old.id) : now->second->updatedAt != old.updatedAt;
        };
        if (copy_.stage == Copy::Failed || (copy_.stage == Copy::Here && std::ranges::any_of(roms, has_changed))) copy_.stage = Copy::Ask;
        take_fresh(fresh, false);
        std::vector<Rom> found;
        for (const Rom& old : roms) {
            const auto now = known.find(old.id);
            if (now != known.end()) found.push_back(chosen(*now->second));
            else if (notRead.contains(old.id)) leftOut.unread.push_back(old);
            else leftOut.gone.push_back(old.name);
        }
        // Of several the summary names those that are left out.
        if (found.empty() && (roms.size() == 1 || leftOut.unread.empty())) {
            go_to(*at);
            if (*at == Screen::QueueGame && leftOut.unread.empty()) return false;  // it says so already
            page(*at).message = !leftOut.unread.empty() ? left_out_text({leftOut.unread[0].name}, {})
                                    : roms.size() == 1      ? "This game is no longer on the server."
                                                            : "These games are no longer on the server.";
            return false;
        }
        roms = std::move(found);
        return true;
    }

    // ---- "Download all" for the game lists and for the covers, see all_covers.hpp. The first ones need lock_ held.

    Half& other_of(const Half& half) { return &half == &listsHalf_ ? coversHalf_ : listsHalf_; }
    static bool loads(const Half& half) { return half.all.stage() == AllCovers::Stage::Loading; }
    // The one that loads while the other waits.
    const Half& running() const {
        const Half& other = firstHalf_ == &listsHalf_ ? coversHalf_ : listsHalf_;
        return loads(*firstHalf_) || !loads(other) ? *firstHalf_ : other;
    }
    bool any_going() const { return listsHalf_.all.going() || coversHalf_.all.going(); }
    bool all_ended() const { return listsHalf_.ended || coversHalf_.ended; }
    // For the bar and the settings.
    std::string all_left_text() const {
        const Half& half = running();
        return loads(half) ? left_text(now_of(half), &half == &listsHalf_) : "";
    }
    // Not while a game can go on.
    bool covers_go_on() const { return any_going() && to_go(items_) == 0 && !account_now().token.empty(); }
    // For the player. Not over 99 before the end, and never less than it was.
    static int percent_of(const Half& half) {
        return std::max(half.notes.percent, std::min(percent(half.all.total() - half.all.left(), half.all.total()), 99));
    }

    // For the Jobs thread, before the consoles are listed. They lock.
    void read_notes(const std::string& origin) {
        for (Half* const half : {&listsHalf_, &coversHalf_}) {
            {
                const std::lock_guard<Lock> guard(lock_);
                if (half->notesOf == origin) continue;
            }
            write_notes(*half);  // of the server before this one
            WalkNotes notes;
            const bool known = load_notes(files_, notes_path(data_folder(), half->name, origin), notes);
            const std::lock_guard<Lock> guard(lock_);
            half->notesOf = known ? origin : "";
            half->notes = std::move(notes);
        }
    }
    void write_notes(Half& half) {
        std::string path, text;
        {
            const std::lock_guard<Lock> guard(lock_);
            if ((!half.notesToWrite && !half.notesUnsaved) || half.notesOf.empty()) return;
            path = notes_path(data_folder(), half.name, half.notesOf);
            text = notes_text(half.notes);
            half.notesToWrite = half.notesUnsaved = false;
        }
        if (files_.write_atomic(path, text)) return;
        const std::lock_guard<Lock> guard(lock_);
        half.notesUnsaved = true;
    }
    bool next_notes() {
        for (Half* const half : {&listsHalf_, &coversHalf_}) {
            {
                const std::lock_guard<Lock> guard(lock_);
                if (!half->notesToWrite || half->notesOf.empty() || !held_.empty()) continue;
                savesNotes_ = true;  // so that holding waits
            }
            struct Done {
                std::atomic<bool>& saves;
                ~Done() { saves = false; }
            } const done{savesNotes_};
            write_notes(*half);
            return true;
        }
        return false;
    }
    // After each page.
    void note_page(Half& half) {
        for (const auto& [console, games] : half.all.without()) {
            if (games == known_without(half, console)) continue;
            half.notes.without[console] = games;
            half.notesToWrite = true;
        }
        // Not each small change of it, because each write takes a moment.
        const uint32_t now = half.pace.per_hour(), before = half.notes.perHour;
        if (now == 0 || (now > before ? now - before : before - now) <= before / 8) return;
        half.notes.perHour = now;
        half.notesToWrite = true;
    }

    // From the start of the ticked consoles: what is saved is only looked up. Without any of them it stays wanted. Home is loaded.
    void start_all(Half& half) {
        std::vector<AllCovers::Console> consoles;
        for (int i = 0; i < shown_consoles(); ++i) {
            const Platform& platform = consoles_[static_cast<size_t>(i)].platform;
            if (half.notes.chose(platform.id))
                consoles.push_back({platform.id, static_cast<size_t>(platform.romCount), known_without(half, platform.id)});
        }
        half.nowhere = consoles.empty();
        if (half.nowhere) half.all.stop();
        else half.all.start(std::move(consoles));
        half.pace.forget();
        half.ended = false;
    }
    // Those from before a restart, and those that had no console. When Home or the notes aren't loaded yet, this comes again.
    void start_wanted() {
        if (consoles_.empty() || consolesFromCopy_ || !packCover_) return;
        for (Half* const half : {&listsHalf_, &coversHalf_})
            if (half->want.value && !half->notesOf.empty() && half->all.stage() == AllCovers::Stage::Off) start_all(*half);
        update_covers();
    }
    static size_t known_without(const Half& half, int platform) {
        const auto found = half.notes.without.find(platform);
        return found == half.notes.without.end() ? 0 : found->second;
    }
    void stop_all(Half& half) {
        half.all.stop();
        half.nowhere = half.ended = false;
        if (half.want.value) change(half.want, false, half.wantAll);
    }
    // The count is over. While the other one loads it waits for that.
    void go_all(Half& half) {
        firstHalf_ = loads(other_of(half)) ? &other_of(half) : &half;
        half.all.go();
    }
    // After each step.
    void all_changed(Half& half) {
        const AllCovers::Stage stage = half.all.stage();
        const int now = stage == AllCovers::Stage::Done ? 0 : stage == AllCovers::Stage::Loading ? percent_of(half) : half.notes.percent;
        if (std::exchange(half.notes.percent, now) != now) half.notesToWrite = true;
        if (half.all.going() || stage == AllCovers::Stage::Off || stage == AllCovers::Stage::Counted) return;
        half.ended = true;
        if (stage == AllCovers::Stage::Done && half.want.value) change(half.want, false, half.wantAll);
        update_covers();
        if (&half != &listsHalf_) return;
        // The consoles that had no list when they were looked through.
        for (const Console& console : consoles_)
            if (playable(console)) look_through(console.platform);
    }

    // These lock. For the Jobs thread, after all else: one step of a count, first for the page on which the player waits.
    bool next_count_of_all() {
        std::optional<ConsolesPage::Count> count;
        Half* half = nullptr;
        std::string origin;
        int run = 0, visit = 0;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!held_.empty()) return false;
            visit = ownVisit_;
            origin = account_now().origin;
            if (const ConsolesPage* shown = own_page<ConsolesPage>()) count = shown->to_count();
            for (Half* const one : {&listsHalf_, &coversHalf_}) {
                if (count) break;
                if (one->all.stage() == AllCovers::Stage::Counted) {
                    go_all(*one);
                    all_changed(*one);
                    update_covers();
                    return true;
                }
                const std::optional<int> console = one->all.to_count(seconds_());
                if (!console) continue;
                count = {*console, one == &listsHalf_};
                half = one;
                run = one->all.run();
            }
            if (!count) return false;
        }
        std::optional<size_t> saved;
        if (!count_saved(*count, origin, saved)) return true;  // the next step goes on with it
        if (!half) return count_for_page(*count, saved, visit);
        const std::lock_guard<Lock> guard(lock_);
        if (run != half->all.run()) return true;
        if (saved) half->all.counted(*saved);
        else half->all.count_failed(seconds_());
        if (!saved) all_changed(*half);
        return true;
    }
    // One step. False when there are more. saved stays without a value when the drive can't be read.
    bool count_saved(const ConsolesPage::Count& count, const std::string& origin, std::optional<size_t>& saved) {
        if (count.lists) {
            if (lists_.read_on(origin, count.platform)) return false;
            if (!lists_.known(origin, count.platform)) return true;
            saved = lists_.count(origin, count.platform);
            if (*saved > 0 && !lists_.has_all_orders(origin, count.platform)) --*saved;  // so that the console isn't done
            return true;
        }
        const std::string console = std::to_string(count.platform);
        if (read_about_covers(origin, console)) return false;
        const SavedCovers::Known look = saved_.look(origin, {console, ""});
        if (look == SavedCovers::Known::Unread) return false;  // it came back just now
        if (look != SavedCovers::Known::Away) saved = saved_.saved(origin, console);
        return true;
    }
    // visit: the value of ownVisit_ when the page wanted it.
    bool count_for_page(const ConsolesPage::Count& count, const std::optional<size_t>& saved, int visit) {
        const uint64_t eachCover = saved_.usual_bytes();
        const std::lock_guard<Lock> guard(lock_);
        ConsolesPage* const shown = own_page<ConsolesPage>();
        if (!shown || visit != ownVisit_) return true;
        if (!saved) {
            shown->count_failed();
            return true;
        }
        shown->measured(freeForAll_, eachCover);
        shown->counted(count, *saved, known_without(coversHalf_, count.platform));
        if (shown->take_ready()) later([this, visit] { ask_for_all(visit); });
        return true;
    }
    // Locks. For jobs.
    void measure_for_page() {
        uint64_t free = 0;
        if (files_.free_bytes(games_drive(), free) != FileResult::Ok) free = 0;
        const uint64_t eachCover = saved_.usual_bytes();
        const std::lock_guard<Lock> guard(lock_);
        freeForAll_ = free;
        if (ConsolesPage* shown = own_page<ConsolesPage>()) shown->measured(free, eachCover);
    }
    // Locks. The last step before all of them are loaded. visit: as above.
    void ask_for_all(int visit) {
        measure_for_page();
        const std::lock_guard<Lock> guard(lock_);
        after_question([this, visit] {
            ConsolesPage* const shown = own_page<ConsolesPage>();
            if (!shown || visit != ownVisit_ || !shown->take_request()) return;
            std::optional<Missing> lists = shown->lists(), covers = shown->covers();
            if (lists) lists->perHour = listsHalf_.notes.perHour;
            if (covers) covers->perHour = coversHalf_.notes.perHour;
            if (covers && covers->count == 0 && (lists || covers->without == 0)) {
                if (!lists) return shown->tell("All covers of these consoles are saved already.");
                covers.reset();
            }
            const bool both = shown->of() == ConsolesPage::Of::Both, onlyLists = only_lists_fit(lists, covers, freeForAll_);
            std::string text = all_question(lists, covers, freeForAll_, games_drive());
            const bool loadsCovers = covers && !onlyLists;
            ask(both ? "Download all lists and covers?" : lists ? "Download all game lists?" : "Download all covers?", std::move(text),
                {{"Not now", nullptr}, {onlyLists ? "Only the lists" : "Download", [this, both, loadsLists = lists.has_value(), loadsCovers, onlyLists] {
                      const ConsolesPage* const page = own_page<ConsolesPage>();
                      if (!page) return;
                      std::optional<std::set<int>> chosen;
                      if (const std::vector<int> ticked = page->ticked(); !page->all_ticked()) chosen.emplace(ticked.begin(), ticked.end());
                      close_own();
                      if (loadsLists) go_with(listsHalf_, chosen, true);
                      if (loadsCovers || (both && !onlyLists)) go_with(coversHalf_, chosen, loadsCovers);
                      update_covers();
                  }}});
        });
    }
    // These consoles from now on. One that loads goes on when they are the same.
    void go_with(Half& half, std::optional<std::set<int>> chosen, bool load) {
        const auto hidden = [this](int platform) {
            const auto shown = consoles_.begin() + shown_consoles();
            return std::find_if(consoles_.begin(), shown, [&](const Console& console) { return console.platform.id == platform; }) == shown;
        };
        // What was ticked and isn't on Home now stays ticked.
        if (chosen && half.notes.chosen)
            for (const int platform : *half.notes.chosen)
                if (hidden(platform)) chosen->insert(platform);
        const bool same = chosen == half.notes.chosen;
        half.notes.chosen = std::move(chosen);
        half.notesToWrite = half.notesToWrite || !same;
        // One that had none of its consoles can have one now.
        if (half.all.going() || (half.nowhere && !load) ? same : !load) return;
        half.notes.percent = 0;
        half.notesToWrite = true;
        change(half.want, true, half.wantAll);
        start_all(half);
    }
    // For the Covers thread, as the next ones, so that none of it keeps the player's own requests on the Jobs thread waiting.
    void load_page_of_covers(const AllCovers::Page& page, const Account& account, int run) {
        const auto wanted = [&] {
            const std::lock_guard<Lock> guard(lock_);
            return !stop_ && run == coversHalf_.all.run();
        };
        ReadPart read;
        Romm romm(*coversHttp_, account);
        const std::optional<Api> answer = ask_for_covers(
            [&] { return read_games(romm, {.first = page.first, .query = {.platformIds = {page.platform}, .files = false}}, wanted, read); });
        if (!answer) return;
        std::vector<std::string> missing;
        size_t without = 0;
        bool away = false;
        for (const std::optional<Rom>& rom : read.roms) {
            if (!rom || rom->cover.empty()) {
                ++without;
                continue;
            }
            const CoverName name = cover_name(rom->cover);
            while (read_about_covers(account.origin, name.console)) {}
            const SavedCovers::Known known = saved_.look(account.origin, name);
            away = away || known == SavedCovers::Known::Away || known == SavedCovers::Known::Unread;
            if (known == SavedCovers::Known::Missing) missing.push_back(rom->cover);
        }
        if (*answer == Api::SignedOut) refuse(account.token);
        const std::lock_guard<Lock> guard(lock_);
        if (run != coversHalf_.all.run()) return;
        if (*answer != Api::Ok) coversHalf_.all.page_failed(AllCovers::Failure::Server, seconds_());
        else if (away) coversHalf_.all.page_failed(AllCovers::Failure::Saving, seconds_());
        else coversHalf_.all.page_came(read.total, std::move(missing), without);
        note_page(coversHalf_);
        all_changed(coversHalf_);
    }
    void load_page_of_lists(const AllCovers::Page& page, const Account& account, int run) {
        const auto wanted = [&] {
            const std::lock_guard<Lock> guard(lock_);
            return !stop_ && run == listsHalf_.all.run();
        };
        Romm romm(*coversHttp_, account);
        size_t came = 0;
        bool noOrders = false, prepares = false;
        Parts::Saved saved = Parts::Saved::Ok;
        const std::optional<Api> answer = ask_for_covers([&]() -> std::optional<Api> {
            if (walk_.run != run || walk_.platform != page.platform)
                walk_ = {.run = run, .platform = page.platform, .consoles = walk_.run == run && walk_.consoles};
            if (walk_.step != Walk::Games) {
                prepares = true;
                return prepare_console(romm, account, run, saved, noOrders);
            }
            return store_games(romm, page, account, run, wanted, saved, came);
        });
        if (!answer) return;
        if (*answer == Api::SignedOut) refuse(account.token);
        const std::lock_guard<Lock> guard(lock_);
        AllCovers& all = listsHalf_.all;
        if (run != all.run()) return;
        if (noOrders) all.no_orders();
        else if (*answer != Api::Ok) all.page_failed(AllCovers::Failure::Server, seconds_());
        else if (saved == Parts::Saved::NoRoom) all.no_room();
        else if (saved == Parts::Saved::Failed) all.page_failed(AllCovers::Failure::Saving, seconds_());
        else if (prepares) all.step_came();
        else all.page_came(static_cast<int>(walk_.ids.size()), {}, 0, came);
        note_page(listsHalf_);
        all_changed(listsHalf_);
    }
    // One write of the lists' walk. False when it is no longer wanted.
    template <typename Save>
    bool save_of_all(const Save& save, const Account& account, int run, Parts::Saved& result) {
        const Saving saving(*this, account, &listsHalf_, run);
        if (!saving) return false;
        const Parts::Saved saved = save();
        was_saved(listsHalf_, saved);
        if (saved != Parts::Saved::TooLong) result = saved;
        return true;
    }
    // Before the first games of a console: what Home needs, its six orders, and what has changed in the games that are saved. One
    // request, or a few small ones, each time. After a failure it goes on with the same one.
    std::optional<Api> prepare_console(Romm& romm, const Account& account, int run, Parts::Saved& saved, bool& noOrders) {
        const std::string& origin = account.origin;
        const int console = walk_.platform;
        while (!stop_ && lists_.read_on(origin, console)) {}
        if (!lists_.known(origin, console)) return saved = Parts::Saved::Failed, Api::Ok;
        const auto save = [&](const auto& write) { return save_of_all(write, account, run, saved); };
        switch (walk_.step) {
            case Walk::Home: {
                if (!save([&] { return lists_.mend(origin, console); })) return {};
                if (saved != Parts::Saved::Ok) return Api::Ok;
                const std::optional<Api> home = store_home(romm, console, account, run, saved);
                if (home == Api::Ok && saved == Parts::Saved::Ok) walk_.step = Walk::Orders;
                return home;
            }
            case Walk::Orders: {
                const Sort sort = allSorts[walk_.orders];
                std::optional<RomOrder> order;
                const Api api = romm.order(console, sort, order);
                if (api == Api::Ok && !order) {
                    noOrders = true;
                    const std::lock_guard<Lock> guard(lock_);
                    noOrders_ = true;
                }
                if (api != Api::Ok || !order) return api;
                if (sort == Sort::NameUp) lists_.keep_only(origin, console, order->ids);
                if (!save([&] { return lists_.save_order(origin, console, sort, *order); })) return {};
                if (saved != Parts::Saved::Ok) return Api::Ok;
                if (sort == Sort::NameUp) walk_.ids = std::move(order->ids);
                if (++walk_.orders == std::size(allSorts)) walk_.step = Walk::Look;
                return Api::Ok;
            }
            case Walk::Look: {
                walk_.changes.emplace(changes_of(origin, console));
                if (lists_.count(origin, console) > 0) return walk_.step = Walk::Changed, Api::Ok;
                std::string since;
                const Api api = romm.newest_change(console, since);
                if (api == Api::BadReply) return walk_.step = Walk::Changed, Api::Ok;  // that finds out which game can't be read
                if (api != Api::Ok) return api;
                if (!since.empty() && !save([&] { return save_changes(origin, console, {}, since); })) return {};
                if (saved == Parts::Saved::Ok) walk_.step = Walk::Games;
                return Api::Ok;
            }
            case Walk::Changed: {
                Changes changes = *walk_.changes;
                std::vector<Rom> roms;
                std::vector<int> unread;
                const Api api = changes.next(romm, console, roms, unread);
                if (api != Api::Ok) return api;
                if (!save([&] { return save_changes(origin, console, roms, changes.since(), unread); })) return {};
                if (saved != Parts::Saved::Ok) return Api::Ok;
                if (changes.done()) walk_.step = Walk::Games;
                walk_.changes = std::move(changes);
                return Api::Ok;
            }
            case Walk::Games: break;
        }
        return Api::Ok;
    }
    // The consoles, once in each run because Home doesn't always save them, and this one's icon.
    std::optional<Api> store_home(Romm& romm, int console, const Account& account, int run, Parts::Saved& saved) {
        std::vector<Platform> found;
        if (!walk_.consoles || !lists_.consoles(account.origin, found)) {
            if (const Api api = romm.platforms(found); api != Api::Ok) return api;
            if (!save_of_all([&] { return lists_.save_consoles(account.origin, found); }, account, run, saved)) return {};
            if (saved != Parts::Saved::Ok) return Api::Ok;
            walk_.consoles = true;
        }
        const auto platform = std::ranges::find(found, console, &Platform::id);
        if (platform == found.end()) return Api::Ok;
        const std::string name = Console{*platform, ""}.icon();
        std::string png;
        if (lists_.icon(account.origin, name, png)) return Api::Ok;
        const Api api = romm.icon(*platform, png);
        if (api == Api::NoMemory) return Api::Ok;
        if (api != Api::Ok && api != Api::BadReply) return api;
        if (!save_of_all([&] { return lists_.save_icon(account.origin, name, api == Api::Ok ? png : ""); }, account, run, saved)) return {};
        return Api::Ok;
    }
    // The games of one page. came: how many weren't here.
    std::optional<Api> store_games(Romm& romm, const AllCovers::Page& page, const Account& account, int run, const std::function<bool()>& wanted,
                                   Parts::Saved& saved, size_t& came) {
        while (!stop_ && lists_.read_on(account.origin, page.platform)) {}  // another program can have changed the files
        const int total = static_cast<int>(walk_.ids.size());
        const int first = std::min(page.first, total), end = std::min(first + AllCovers::perPage, total);
        std::vector<int> missing;
        for (int i = first; i < end; ++i) {
            const int id = walk_.ids[static_cast<size_t>(i)];
            if (!lists_.holds(account.origin, page.platform, id)) missing.push_back(id);
        }
        came = missing.size();
        std::vector<Rom> loaded;
        const std::optional<Api> api = read_these(romm, missing, wanted, loaded);
        if (api != Api::Ok) return api;
        if (!save_of_all([&] { return lists_.save_games(account.origin, page.platform, loaded); }, account, run, saved)) return {};
        return Api::Ok;
    }
    // For the Covers thread, after all else.
    bool next_of_all() {
        if (!packCover_) return false;
        Rom rom;
        std::optional<AllCovers::Page> page;
        Account account;
        int run = 0;
        bool lists = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!held_.empty() || !covers_go_on()) return false;
            const AllCovers& all = running().all;
            lists = &all == &listsHalf_.all;
            page = all.wanted_page(seconds_());
            const std::string* const cover = all.wanted_cover(seconds_());
            if (!page && !cover) return false;
            if (cover) rom.cover = *cover;
            account = account_now();
            run = all.run();
        }
        if (page && lists) return load_page_of_lists(*page, account, run), true;
        if (page) return load_page_of_covers(*page, account, run), true;
        using Failure = AllCovers::Failure;
        std::optional<Failure> failure;
        bool noRoom = false, none = false;
        // Another program can have changed the files, and then they are read again.
        if (read_about_covers(account.origin, cover_name(rom.cover).console)) return true;
        // The player can have seen it since its page came.
        if (saved_.look(account.origin, cover_name(rom.cover)) != SavedCovers::Known::Here) {
            std::string file;
            const Api api = ask_for_covers([&] { return Romm(*coversHttp_, account).cover(rom, file); });
            if (coverCounts_) count_fetched(api);
            const bool png = is_png(file);
            bool later = false;
            if (api == Api::Ok) {
                file = packCover_(file, later);
                if (later) failure = Failure::Own;
            } else if (api == Api::Busy || api == Api::NoMemory) {
                failure = Failure::Own;
            } else if (api != Api::BadReply) {
                failure = Failure::Server;
            }
            // Without a picture it is done too, and only the next "Download all" asks for it again.
            none = !failure && !png && file.empty();
            if (api == Api::Ok && !later && !none) {
                const Saving saving(*this, account, &coversHalf_, run);
                if (!saving) return true;  // after a sleep it is loaded again
                const SavedCovers::Saved result = save_cover(account.origin, rom.cover, file, SavedCovers::From::All);
                noRoom = result == SavedCovers::Saved::NoRoom;
                if (result == SavedCovers::Saved::Failed) failure = Failure::Saving;
            }
        }
        const std::lock_guard<Lock> guard(lock_);
        if (!noRoom && !failure && !none) notSaved_.erase(rom.cover);  // the player may be near it
        if (run != coversHalf_.all.run()) return true;
        if (noRoom) coversHalf_.all.no_room();
        else if (failure) coversHalf_.all.cover_failed(*failure, seconds_());
        else if (none) coversHalf_.all.cover_missing();
        else coversHalf_.all.cover_came();
        all_changed(coversHalf_);
        return true;
    }
    // The server refused the sign-in: tick asks for another one, as it does for the queue.
    void refuse(const std::string& token) {
        const std::lock_guard<Lock> guard(accountLock_);
        refusedToken_ = token;
    }

    // For deleting covers: until the app is to close, and then for some seconds more.
    std::function<bool()> until_closed() {
        return [this, since = std::optional<uint64_t>()]() mutable {
            if (!stop_) return true;
            const uint64_t now = seconds_();
            if (!since) since = now;
            return now - *since < closingSeconds;
        };
    }
    // Doesn't throw. For the Jobs thread, after a disconnect.
    void delete_old_covers() {
        std::string origin;
        {
            const std::lock_guard<Lock> guard(lock_);
            origin.swap(coversToDelete_);
        }
        if (origin.empty()) return;
        bool all = false;
        try {
            all = lists_.remove_server(origin, until_closed());
            for (const Half* const half : {&listsHalf_, &coversHalf_}) all = files_.remove(notes_path(data_folder(), half->name, origin)) && all;
            all = saved_.remove_server(origin, until_closed()) && all;
        } catch (const std::exception&) {
            // They stay, and the rows for deleting find them.
        }
        if (!all && log_) log_("FAIL deleting the server's lists and covers", 0);
    }

    // ---- The page about covers. These need lock_ held.

    void save_lists(bool save) {
        listsHalf_.save.value = save;
        update_covers();
    }
    void save_covers(bool save) {
        coversHalf_.save.value = save;
        update_covers();
    }
    void want_lists(bool want) { listsHalf_.want.value = want; }
    void want_covers(bool want) { coversHalf_.want.value = want; }
    void open_covers(CoversPage::Of of = CoversPage::Of::Both) {
        own_.push_back(std::make_unique<CoversPage>(of, games_drive(), [this](CoversChoice choice) { choose_covers(choice); }));
        update_covers();
        // Again for a part whose size isn't known: the stick can have been away.
        if (of == CoversPage::Of::Both || !(of == CoversPage::Of::Lists ? listsHalf_ : coversHalf_).used) later([this] { count_used(); });
    }
    // Locks. For jobs: it can take a moment.
    void count_used() {
        const bool lists = lists_.count_used(), covers = saved_.count();
        const uint64_t listsUsed = lists_.used(), coversUsed = saved_.used();
        const std::lock_guard<Lock> guard(lock_);
        listsHalf_.used = lists ? std::optional(listsUsed) : std::nullopt;
        coversHalf_.used = covers ? std::optional(coversUsed) : std::nullopt;
        update_covers();
    }
    std::string why_all_waits(const AllCovers& all) const {
        if (all.stage() != AllCovers::Stage::Loading) return {};
        if (to_go(items_) > 0) return "It waits until your games are downloaded.";
        if (!held_.empty()) return held_;
        if (!all.pauses_at(seconds_())) return {};
        return all.failure() == AllCovers::Failure::Saving
                   ? about_drive("Nothing can be saved on the memory stick now. It tries again soon.", games_drive())
                   : "The server doesn't answer. It tries again soon.";
    }
    SavedNow now_of(const Half& half) const {
        return {.save = half.save.value, .all = half.all.stage(), .left = half.all.left(), .total = half.all.total(),
                .percent = half.all.going() ? percent_of(half) : 0, .time = half.pace.left(), .after = loads(half) && &running() != &half,
                .waits = why_all_waits(half.all), .nowhere = half.nowhere, .noRoom = half.noRoom && half.save.value, .used = half.used};
    }
    void update_covers() {
        for (const auto& own : own_)  // the first one shows again after that of a part
            if (auto* shown = dynamic_cast<CoversPage*>(own.get())) shown->update({now_of(listsHalf_), now_of(coversHalf_)});
    }
    void choose_covers(CoversChoice choice) {
        CoversPage* const shown = own_page<CoversPage>();
        if (!shown) return;
        // Also on the first page, below that of a part: what it told is over.
        for (const auto& own : own_)
            if (auto* page = dynamic_cast<CoversPage*>(own.get())) page->tell("");
        switch (choice) {
            case CoversChoice::OpenLists: return open_covers(CoversPage::Of::Lists);
            case CoversChoice::OpenCovers: return open_covers(CoversPage::Of::Covers);
            case CoversChoice::AllOfBoth: return choose_all_of_both(*shown);
            case CoversChoice::SaveLists: return choose_saving(listsHalf_);
            case CoversChoice::SaveCovers: return choose_saving(coversHalf_);
            case CoversChoice::AllLists: return choose_all(listsHalf_, *shown);
            case CoversChoice::AllCovers: return choose_all(coversHalf_, *shown);
            case CoversChoice::DeleteLists:
                return ask_to_delete(listsHalf_, "Delete the saved game lists?", "Your games and covers stay. Without the server there are no lists then.",
                                     "The saved game lists are deleted.", "Some game lists couldn't be deleted.");
            case CoversChoice::DeleteCovers:
                return ask_to_delete(coversHalf_, "Delete the saved covers?", "Your games stay. Covers that you look at are downloaded again.",
                                     "The saved covers are deleted.", "Some covers couldn't be deleted.");
        }
    }
    // Only for what comes while the player browses. One that loads all of them goes on.
    void choose_saving(Half& half) {
        half.noRoom = false;
        change(half.save, !half.save.value, half.saveThem);
    }
    void choose_all(Half& half, CoversPage& shown) {
        if (half.all.going() || half.nowhere) stop_all(half);
        else choose_consoles(shown, &half == &listsHalf_ ? ConsolesPage::Of::Lists : ConsolesPage::Of::Covers);
        update_covers();
    }
    // Only a way to choose the two together.
    void choose_all_of_both(CoversPage& shown) {
        if (!listsHalf_.all.going() || !coversHalf_.all.going()) return choose_consoles(shown, ConsolesPage::Of::Both);
        // One of them can be done before the player has answered.
        const auto stop = [this] {
            for (Half* const half : {&listsHalf_, &coversHalf_})
                if (half->all.going()) stop_all(*half);
            update_covers();
        };
        ask("Stop both downloads?", "What is saved already stays.", {{"Go on", nullptr}, {"Stop", stop}});
    }
    // Opens the page for it, with what was ticked the last time. When the two differ, that for both begins with all.
    void choose_consoles(CoversPage& shown, ConsolesPage::Of of) {
        if (shown_consoles() == 0) return shown.tell(noConsolesYet);
        const Half& half = of == ConsolesPage::Of::Covers ? coversHalf_ : listsHalf_;
        if (half.notesOf.empty() || (of == ConsolesPage::Of::Both && coversHalf_.notesOf.empty())) {
            later([this] {
                read_notes(account_now().origin);
                const std::lock_guard<Lock> guard(lock_);
                start_wanted();
                const bool read = !listsHalf_.notesOf.empty() && !coversHalf_.notesOf.empty();
                const bool wanted = any_going() || listsHalf_.nowhere || coversHalf_.nowhere;
                // Else the player has to choose once more.
                if (CoversPage* const page = own_page<CoversPage>(); page && read && wanted) page->tell("");
            });
            return shown.tell(about_drive("The memory stick can't be read now. Try again.", games_drive()));
        }
        std::vector<ConsoleChoice> consoles;
        bool differ = false;
        for (int i = 0; i < shown_consoles(); ++i) {
            const Platform& platform = consoles_[static_cast<size_t>(i)].platform;
            consoles.push_back({platform.id, platform.name, static_cast<size_t>(platform.romCount), half.notes.chose(platform.id)});
            differ = differ || listsHalf_.notes.chose(platform.id) != coversHalf_.notes.chose(platform.id);
        }
        if (of == ConsolesPage::Of::Both && differ)
            for (ConsoleChoice& console : consoles) console.ticked = true;
        freeForAll_ = 0;
        const auto go = [this] { later([this, visit = ownVisit_] { ask_for_all(visit); }); };
        own_.push_back(std::make_unique<ConsolesPage>(of, std::move(consoles), games_drive(), listBytes, go));
        ++ownVisit_;
        later([this] { measure_for_page(); });
    }
    // Only this half: the other's files and its download stay as they are.
    void ask_to_delete(Half& half, std::string title, const std::string& what, const char* done, const char* failed) {
        ask(std::move(title), (half.used ? "They take " + size_text(*half.used) + about_drive(" on the memory stick. ", games_drive()) : "") + what,
            {{"Keep them", nullptr}, {"Delete", [this, &half, done, failed] {
                  later([this, &half, done, failed] {
                      const bool all = &half == &listsHalf_ ? lists_.remove_all(until_closed()) : saved_.remove_all(until_closed());
                      if (stop_) return;  // counting them can take a moment, and nobody would see it
                      count_used();
                      const std::lock_guard<Lock> guard(lock_);
                      // The player can be on the page of the other one now. Then the first page tells it.
                      for (auto own = own_.rbegin(); own != own_.rend(); ++own)
                          if (auto* page = dynamic_cast<CoversPage*>(own->get()); page && page->about(&half == &listsHalf_))
                              return page->tell(all ? done : failed);
                  });
                  stop_all(half);
                  half.noRoom = false;
                  update_covers();
              }}});
    }
#else
    static bool covers_ready() { return true; }
    static bool all_ended() { return false; }
    static bool next_from_copy(Worker) { return false; }
    static bool next_from_server() { return false; }
    static bool server_is_silent() { return false; }
    static void ask_lists_again() {}
    static bool copy_waits() { return false; }
    static bool show_saved_consoles(int, const std::string&) { return false; }
    static void read_notes(const std::string&) {}
    static bool next_notes() { return false; }
    static void ask_for_consoles() {}
    static void save_consoles(const Account&, const std::vector<Platform>&) {}
    static bool saved_icon(const Account&, const std::string&, std::string&) { return false; }
    static void save_icon(const Account&, const std::string&, const std::string&) {}
    static bool ask_about_games(std::vector<Rom>&, int, LeftOut&) { return true; }
    static bool next_saved_cover(Worker) { return false; }
    static bool next_old_covers() { return false; }
    static std::string unpacked(const std::string& saved, bool&) { return saved; }
    static bool save_seen_cover(const Account&, const std::string&, const std::string&) { return false; }
    static void delete_old_covers() {}
    static bool next_count_of_all() { return false; }
    static bool next_change() { return false; }
    static bool next_to_filter() { return false; }
    static bool next_my_games() { return false; }
    static bool my_games() { return false; }
    static bool is_favourite(const Rom&) { return false; }
    static void learn_from_server(const Rom&) {}
    static bool next_favourites() { return false; }
    static bool next_about() { return false; }
    static bool next_collections() { return false; }
    static void fill_my_games() {}
    static void open_my_games() {}
    static bool next_deleted() { return false; }
    static bool next_records() { return false; }
    static void note_answer() {}
    static bool next_of_all() { return false; }
    static bool covers_go_on() { return false; }
    static void open_covers() {}
    static bool next_update() { return false; }
    static bool walk_again() { return false; }
    static void open_updates() {}
    static void update_covers() {}
#endif
    void count_fetched(Api api) {
        coverCounts_->add(api == Api::Ok        ? CoverCounts::Fetched
                          : api == Api::Offline ? CoverCounts::Offline
                                                : CoverCounts::Failed);
    }

    bool next_icon() {
        std::vector<Platform> wanted;  // the most important one first
        const auto name_of = [](const Platform& platform) { return Console{platform, ""}.icon(); };
        int tries = 0;
        bool silent = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (screen_ != Screen::Home) return false;
            std::vector<const Console*> near = consoles_by_distance();
            if (near.size() > iconsKept) near.resize(iconsKept);
            for (const Console* console : near)
                if (!icons_.contains(console->icon()) && !noIcon_.contains(console->icon())) wanted.push_back(console->platform);
            tries = iconTries_;
            silent = server_is_silent();
        }
        if (wanted.empty()) return false;
        const Account account = account_now();
        PictureFile picture;
        const auto saved = std::ranges::find_if(wanted, [&](const Platform& one) { return saved_icon(account, name_of(one), picture.file); });
        if (saved == wanted.end() && silent) return false;
        const Platform& platform = saved == wanted.end() ? wanted[0] : *saved;
        const std::string name = name_of(platform);
        Api api = picture.file.empty() ? Api::BadReply : Api::Ok;
        if (saved == wanted.end()) {
            api = ask_for_covers([&] { return Romm(*coversHttp_, account).icon(platform, picture.file); });
            if (api == Api::Ok || api == Api::BadReply) save_icon(account, name, picture.file);
        }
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
        for (int i = 0; i < count; ++i) {
            const int place = i + own_tiles();
            const Console& console = consoles_[static_cast<size_t>(i)];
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
        bool known = false;
#ifdef RB_PSP
        std::vector<Item> items;
#endif
        try {
#ifdef RB_PSP
            items = queue_.items();
#endif
            known = files_.free_bytes(drive(), bytes) == FileResult::Ok;
        } catch (const std::exception&) {
            known = false;
        }
        const std::lock_guard<Lock> guard(lock_);
        freeBytes_ = known ? bytes : 0;
#ifdef RB_PSP
        looks_.spaceRead = known;
        try {
            if (known) measure_room(items, bytes);
        } catch (const std::exception&) {
            // The next reading tries it again.
        }
#endif
    }

    // The covers to have here, the most urgent first: of the page on top, then of the library.
    std::vector<std::string> covers_near() const {
        std::vector<std::string> covers;
        size_t bytes = 0;
        const auto add = [&](const std::string& cover) { add_cover(covers, bytes, cover); };
#ifdef RB_PSP
        if (queueGame_) add(queueGame_->game.rom.cover);
        if (screen_ == Screen::Home && continue_) add(continue_->cover);
#endif
        if (place_ == MenuPlace::Downloads) {
            const Page& page = pages_[static_cast<size_t>(Screen::Downloads)];
            const size_t end = std::min(page.first + rowsShown, page.rows.size());
            for (size_t away = 0; away < rowsShown; ++away) {
                if (page.cursor + away < end) add(page.rows[page.cursor + away].cover);
                if (away > 0 && page.cursor >= page.first + away) add(page.rows[page.cursor - away].cover);
            }
        }
        if (screen_ == Screen::Game) add(library_.game.rom.cover);
        if (list_open() && (sideMenu || !asList_.value))
            for (const int place : sideMenu ? games_.pictures() : games_.pictures_around(coversAhead, coversBehind)) add(games_.at(place)->rom.cover);
        return covers;
    }
    // near, and those after them.
    std::vector<std::string> covers_to_read(std::vector<std::string> near) const {
        if (list_open() && !asList_.value)
            for (const int place : games_.pictures_around(coversAhead + coversReadAhead, 0))
                if (const std::string& cover = games_.at(place)->rom.cover; !cover.empty() && !std::ranges::contains(near, cover))
                    near.push_back(cover);
        return near;
    }
    // While there is room. bytes: what those before it take, or can take once they are here.
    void add_cover(std::vector<std::string>& covers, size_t& bytes, const std::string& cover) const {
        if (cover.empty() || covers.size() >= coversKept || std::ranges::contains(covers, cover)) return;
        const auto here = covers_.find(cover);
        const size_t size = here == covers_.end() ? largestCover : here->second.file.size();
        if (size > coverMemory - std::min(bytes, coverMemory)) return;
        bytes += size;
        covers.push_back(cover);
    }
    // Whether some of them are still to come that will be asked for by themselves.
    bool covers_come() const {
        const std::vector<std::string> near = covers_near();
        for (size_t i = 0; i < near.size(); ++i)
            if (!covers_.contains(near[i]) && (i < coversAsked || !notSaved_.contains(near[i]))) return true;
        return false;
    }
    // These, and as long as there is room those that are here of the games around the cursor: the other view needs them.
    std::vector<std::string> covers_kept(std::vector<std::string> covers) const {
        if (!list_open()) return covers;
        size_t bytes = 0;
        for (const std::string& cover : covers)
            if (const auto here = covers_.find(cover); here != covers_.end()) bytes += here->second.file.size();
            else bytes += largestCover;
        const int most = static_cast<int>(coversKept);
        for (int away = 1; away <= most; ++away)
            for (const int place : {games_.cursor() - away, games_.cursor() + away})
                if (const Game* game = games_.at(place); game && covers_.contains(game->rom.cover)) add_cover(covers, bytes, game->rom.cover);
        return covers;
    }
    void drop_far_covers(const std::vector<std::string>& near) {
        const std::vector<std::string> kept = covers_kept(near);
        std::erase_if(covers_, [&](const auto& cover) { return !std::ranges::contains(kept, cover.first); });
        std::erase_if(notSaved_, [&](const auto& cover) { return !std::ranges::contains(near, cover.first); });
        if (packed_.empty()) return;
        const std::vector<std::string> read = covers_to_read(near);
        std::erase_if(packed_, [&](const auto& cover) { return !std::ranges::contains(read, cover.first); });
    }
    bool cover_ready(const std::string& cover) const {
        const auto found = covers_.find(cover);
        return found != covers_.end() && !found->second.file.empty();
    }

    // What is on the PSP's memory stick, for jobs. Nothing when none of these is a game that Stick finds. again: the player
    // can have changed it since the last scan.
    const Stick* stick_for([[maybe_unused]] const std::vector<Rom>& roms, [[maybe_unused]] bool again) {
#ifdef RB_PSP
        if (!stick_for_psp(roms)) return nullptr;
        scan_stick(again);
        return &stick_;
#else
        return nullptr;
#endif
    }
#ifdef RB_PSP
    // While it exists somebody looks through the stick, see Updater.
    struct StickWalk {
        Updater& updater;
        const bool may;
        explicit StickWalk(Updater& of) : updater(of), may(of.begin_walk()) {}
        ~StickWalk() {
            if (may) updater.end_walk();
        }
        StickWalk(const StickWalk&) = delete;
        StickWalk& operator=(const StickWalk&) = delete;
    };
    // For Jobs: what couldn't be looked at during an update.
    bool walk_again() {
        if (!walkMissed_ || updater_.writes()) return false;
        walkMissed_ = false;
        try {
            look_at_games_again();
        } catch (const std::exception&) {
            walkMissed_ = true;
            throw;
        }
        return true;
    }
    // As the last scan has left it.
    const Stick* stick_for_psp(const std::vector<Rom>& roms) const {
        const bool any = std::ranges::any_of(roms, [](const Rom& rom) { return rom.platformSlug == "psp" || rom.platformSlug == "psx"; });
        return any ? &stick_ : nullptr;
    }
    // at: the drive, or the one where new games go.
    // It ends between two folders when the player wants to play, and begins again after that.
    // Not while an update writes: then what the last scan saw is all there is, and walk_again comes back to it.
    void scan_stick(bool again, std::string at = {}) {
        if (at.empty()) at = drive();
        Folders folders = folders_;
        folders.drive = std::move(at);
        stickWaits_ = false;
        if (!again && stickScanned_ && folders.drive == stickDrive_) return;
        const StickWalk walk(updater_);
        if (!walk.may) {
            stickWaits_ = walkMissed_ = true;
            if (folders.drive != stickDrive_) stickScanned_ = false;
            return;
        }
        while (again || !stickScanned_ || folders.drive != stickDrive_) {
            again = false;
            stickDrive_ = folders.drive;
            const int64_t start = milliseconds();
            stickScanned_ = stick_.scan(folders, giveWay_);
            stickTried_ = !stickScanned_ && !giveWay_;
            if (log_ && stickScanned_) log_("memory stick looked through in ms:", milliseconds() - start);
            if (log_ && stickTried_) log_("memory stick not read fully, games found:", static_cast<long long>(stick_.games().size()));
            // Play's own look isn't interrupted for another Play: the player has left its page.
            if (stickScanned_ && !std::exchange(ownWhole_, true)) {
                const std::lock_guard<Lock> guard(lock_);
                seek_own_games();
            }
            if (stickScanned_ || stickTried_ || playing_ || !do_play_jobs()) return;
        }
    }
#endif
    // Where new games go.
    std::string drive() const { return folders_.drive.empty() ? games_drive() : folders_.drive; }
    // For jobs. Before a look at the drive: the ids that the EBOOTs of these had when they were downloaded.
    void tell_disc_ids([[maybe_unused]] const std::string& origin, [[maybe_unused]] std::vector<Rom>& roms) {
#ifdef RB_PSP
        keep_new_records();
        for (Rom& rom : roms) discIds_.tell(origin, rom);
#endif
    }
#ifdef RB_PSP
    // Those of the downloads that have finished, because the player can remove them from the list. What isn't saved now, because the PSP
    // is about to sleep or the stick is away, is with the next look, and next_records tries it again.
    void keep_new_records() {
        std::vector<DiscId> fresh;
        std::vector<PlacedFile> placed;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (newDiscIds_.empty() && newPlaced_.empty() && !recordsWait_) return;
            recordsWait_ = true;  // also when something throws
            recordsAgain_ = seconds_() + recordSeconds;
            fresh = newDiscIds_;
            placed = newPlaced_;
        }
        for (const DiscId& one : fresh) discIds_.learn(one);
        for (const PlacedFile& one : placed) placed_.learn(one);
        {
            const std::lock_guard<Lock> guard(lock_);
            newDiscIds_.erase(newDiscIds_.begin(), newDiscIds_.begin() + static_cast<std::ptrdiff_t>(fresh.size()));
            newPlaced_.erase(newPlaced_.begin(), newPlaced_.begin() + static_cast<std::ptrdiff_t>(placed.size()));
            recordsWait_ = !records_saved();
            if (!held_.empty()) recordsAgain_ = 0;
            if (!recordsWait_ || !held_.empty()) return;
            savesRecords_ = true;  // so that holding waits
        }
        struct Done {
            std::atomic<bool>& saves;
            ~Done() { saves = false; }
        } const done{savesRecords_};
        discIds_.save();
        placed_.save();
        const std::lock_guard<Lock> guard(lock_);
        recordsWait_ = !records_saved();
    }
    bool records_saved() const { return discIds_.saved() && placed_.saved(); }
    // Locks. As soon as a download has finished, whatever the player looks at.
    bool next_records() {
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!held_.empty() || (recordsWait_ ? seconds_() < recordsAgain_ : newDiscIds_.empty() && newPlaced_.empty())) return false;
        }
        keep_new_records();
        return true;
    }
    // Before the app closes. Doesn't throw.
    void write_records() {
        try {
            keep_new_records();
        } catch (const std::exception&) {
            // The finished download is still in the queue's list, unless the player has just taken it out.
        }
    }
#endif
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
        offer.keep = plan_batch(roms, folders_, files_, queued, false, origin, keepZips, stick, !listsWhatDoesntFit, same_ids());
        if (!offer.keep.existing.empty())
            offer.replace = plan_batch(roms, folders_, files_, queued, true, origin, keepZips, stick, !listsWhatDoesntFit, same_ids());
#ifndef RB_PSP
        const auto all = [&](const BatchPlan& plan, bool replaces) -> std::shared_ptr<const RoomWish> {
            if (plan.noSpace.empty()) return {};
            BatchPlan whole = plan_batch(roms, folders_, files_, queued, replaces, origin, keepZips, stick, true, same_ids());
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
#ifdef RB_PSP
        if (copy_.stage == Copy::Failed) copy_.stage = Copy::Ask;
        looks_.again = 0;
        looks_.stuck = false;
#endif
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
            add(library_.game);
        }
        for (const auto& [id, licences] : games) {
            const std::set<int> here = licences_here(licences);
            const std::lock_guard<Lock> guard(lock_);
            games_.each([&](Game& game) {
                if (game.rom.id == id) game.licencesHere = here;
            });
            if (library_.game.rom.id == id) library_.game.licencesHere = here;
        }
        const std::lock_guard<Lock> guard(lock_);
        list_open_games();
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
            case MenuPlace::Downloads:
                if (underGame_) return screen_;
                return game_is_open() ? Screen::QueueGame : Screen::Downloads;
            case MenuPlace::Settings: return Screen::Settings;
            case MenuPlace::Home: break;
        }
#ifdef RB_PSP
        if (continued_ && screen_ == Screen::Home) return Screen::Continue;
#endif
        return screen_;
    }
    Kind kind(Screen screen) const {
        switch (screen) {
            case Screen::Pairing: return Kind::Pairing;
            case Screen::Home:
            case Screen::Continue: return Kind::Home;
            case Screen::Games: return Kind::Library;
            case Screen::Game:
            case Screen::QueueGame: return Kind::Game;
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
#ifdef RB_PSP
        if (screen == Screen::QueueGame) {
            queueGame_->busy = false;
            queueGame_->offer.reset();
            page(screen).message.clear();
            return queueGame_->visit = ++lastVisit_;
        }
        if (screen == Screen::Continue) {
            continued_->busy = false;
            page(screen).message.clear();
            return continued_->visit = ++lastVisit_;
        }
        if (screen != Screen::Home) continued_.reset();
#endif
        screen_ = screen;
        busy_ = false;
        look_.reset();
        offerThere_.reset();
        page(screen).message.clear();
        return visit_ = ++lastVisit_;
    }
    // The page to which this visit belongs, when the player is still there.
    std::optional<Screen> screen_of(int visit) const {
        if (visit == visit_) return screen_;
#ifdef RB_PSP
        if (queueGame_ && visit == queueGame_->visit) return Screen::QueueGame;
        if (continued_ && visit == continued_->visit) return Screen::Continue;
#endif
        return {};
    }
    // The same, with this message until the job is done. The job gets the number of the visit. When it throws, nothing has
    // changed.
    // play: see play_first.
    void wait_for(Screen screen, std::string message, std::function<void(int visit)> job, [[maybe_unused]] bool play = false) {
        std::function<void()> now = [job = std::move(job), visit = lastVisit_ + 1] { job(visit); };
#ifdef RB_PSP
        if (play) play_first(std::move(now));
        else later(std::move(now));
#else
        later(std::move(now));
#endif
        go_to(screen);
        page(screen).message = std::move(message);
#ifdef RB_PSP
        if (screen == Screen::QueueGame) {
            queueGame_->busy = true;
            return;
        }
        if (screen == Screen::Continue) {
            continued_->busy = true;
            return;
        }
#endif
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
#ifdef RB_PSP
        if (screen == Screen::Continue) return key_on_continue(key, repeated);
#endif
        if (screen == Screen::Home && !consoles_.empty()) page(Screen::Home).message.clear();  // a notice over the tiles
        if (key == Key::PreviousTab || key == Key::NextTab) {
            // On these L and R page.
            if (screen != Screen::Games && screen != Screen::Game && screen != Screen::QueueGame) change_tab(key == Key::NextTab);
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
#ifdef RB_PSP
            if (screen == Screen::Game || screen == Screen::QueueGame) return move_in_game(screen, key);
#endif
            if (key == Key::Left) return open_menu();
            if (key != Key::Right) move_in_page(screen, key == Key::Up ? -1 : 1);
            return;
        }
#ifdef RB_PSP
        if ((key == Key::Previous || key == Key::Next) && (screen == Screen::Game || screen == Screen::QueueGame)) return move_in_game(screen, key);
#endif
        if ((key == Key::Previous || key == Key::Next) && screen != Screen::Games && screen != Screen::Home)
            return move_in_page(screen, key == Key::Previous ? -listStep : listStep);
        switch (screen) {
            case Screen::Address: return key_on_address(key);
            case Screen::Pairing: return key_on_pairing(key);
            case Screen::Home: return key_on_home(key);
            case Screen::Continue: return;  // above
            case Screen::Games: return key_on_games(key);
            case Screen::Game:
            case Screen::QueueGame: return key_on_game(key);
            case Screen::Downloads: return key_on_downloads(key);
            case Screen::Settings: return key_on_settings(key);
            case Screen::Sort: return key_on_sort(key);
#ifdef RB_PSP
            case Screen::Options: return;  // it has a page of its own for this
#else
            case Screen::Options: return key_on_options(key);
#endif
            case Screen::Summary: return key_on_summary(key);
            case Screen::Question: return key_on_question(key);
            case Screen::Own: return;  // above
        }
    }
    void move_in_page(Screen screen, int by) {
        if (screen == Screen::Game || screen == Screen::QueueGame) game_page_of(screen).moved = true;
        move_in_list(page(screen), by);
    }
    void key_on_own(Key key) {
        OwnPage& own = *own_.back();
        if (key == Key::Up || key == Key::Down) return own.move(key == Key::Up ? -1 : 1);
        if (key == Key::Previous || key == Key::Next) return own.move(key == Key::Previous ? -listStep : listStep);
        if (key == Key::Back) {
            if (!own.can_close()) return;
            const OwnPage::Action action = own.leave();
            close_own();
            if (action) action();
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
#ifdef RB_PSP
        continued_.reset();
#endif
        drop_queue_game();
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
        if (game_is_open()) {  // they are below it, as the player left them
            drop_queue_game();
            return refresh();
        }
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
        if (packCover_) own.push_back({coversText, all_left_text()});
        if (startsGames_) own.push_back({playText});
        own.push_back({showAllText, showAll ? "On" : "Off"});
        if (updater_.on()) own.push_back({updatesText});  // view adds how it is
        if (collections_.refused()) own.push_back({.text = "Collections", .detail = "Pair again to see them", .kind = RowKind::Fact});
        own.push_back({disconnectText});
        own.push_back({.text = "Version", .detail = appVersion, .kind = RowKind::Fact});
        return own;
#endif
        std::vector<Row> rows = {{serverText, shown_server(account_now().origin)},
                                 {"Version", appVersion},
                                 {showAllText, showAll ? "On" : "Off"}};
        if (canKeepZips) rows.push_back({deleteZipsText, keepZips ? "Off" : "On"});
#ifndef RB_PSP
        rows.push_back({emulatorsText});
#endif
        rows.push_back({reportText});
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
        const int count = tiles_on_home();
        if (homeCursor_ >= count) {
            homeCursor_ = harmless_tile();
            homeFirst_ = 0;
        }
        const int lastRow = std::max(count - 1, 0) / tileColumns * tileColumns;
        homeFirst_ = std::min(homeFirst_, std::max(lastRow - tilesShown + tileColumns, 0));
#ifdef RB_PSP
        for (Half* const half : {&listsHalf_, &coversHalf_})
            if (half->all.going()) start_all(*half);  // other consoles now
        start_wanted();
#endif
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
        if (key == Key::Ok && on_setting(coversText)) return open_covers();
        if (key == Key::Ok && on_setting(playText)) return open_play_settings();
        if (key == Key::Ok && on_setting(updatesText)) return open_updates();
        if (key == Key::Ok && on_setting(networkText)) return chooseNetwork_();
        if (key == Key::Ok && on_setting(showAllText)) return change(showAll_, !showAll_.value, &Work::show_all);
        if (key == Key::Ok && on_setting(deleteZipsText)) return change(keepZips_, !keepZips_.value, &Work::keep_zips);
#ifndef RB_PSP
        if (key == Key::Ok && on_setting(serverText)) return open_server();
        if (key == Key::Ok && on_setting(emulatorsText)) return open_emulators();
        if (key == Key::Ok && on_setting(reportText)) return save_report();
#endif
        // Another server on a PSP too: there the first line says which one it is.
        if (key != Key::Ok || (!on_setting(disconnectText) && (sideMenu || !on_setting(serverText)))) return;
        ask("Disconnect from RomM?",
            "This " RB_DEVICE " is signed out of " + shown_server(account_now().origin) +
                (sideMenu ? ". Games on this " RB_DEVICE " stay, and unfinished downloads wait until you pair again."
                          : about_drive(". Games on the " RB_STORAGE " stay. Unfinished downloads wait until you pair again.", drive())),
            {{"Stay connected", nullptr}, {"Disconnect", [this] { disconnect(); }}});
    }

#ifndef RB_PSP
    // ---- The programs that the player has set, see play_with.hpp

    // These two lock, and are for the Jobs thread.
    void load_play_choices() {
        {
            const std::lock_guard<Lock> guard(lock_);
            if (playChoices_.known()) return;
        }
        const std::optional<std::string> file = read_play_choices(files_);
        const std::lock_guard<Lock> guard(lock_);
        if (file) playChoices_.take(*file);
    }
    // After a failure it is tried again with the next change, and when the app closes. Doesn't throw.
    void save_play_choices() {
        try {
            {
                const std::lock_guard<Lock> guard(lock_);
                if (!playChoices_.changed()) return;
            }
            load_play_choices();
            std::optional<std::string> text;
            uint32_t version = 0;
            {
                const std::lock_guard<Lock> guard(lock_);
                version = playChoices_.version();
                text = playChoices_.to_write();
            }
            if (!text || !write_play_choices(files_, *text)) return;
            const std::lock_guard<Lock> guard(lock_);
            playChoices_.written(version);
        } catch (const std::exception&) {
            // out of memory
        }
    }
    void set_program(const std::string& slug, const std::string& id) {
        later([this] { save_play_choices(); });  // does nothing when the next line throws
        playChoices_.choose(slug, id);
    }
    // ---- The emulators, see emulators_page.hpp

    // Takes the lock.
    void learn_emulators() {
        Emulators found = load_emulators(files_);
        const std::lock_guard<Lock> guard(lock_);
        emulators_ = std::move(found);
    }
    // Needs lock_ held.
    std::string program_of(const std::string& slug) const {
        const std::string set = program_name(emulators_.all, playChoices_.of(slug));
        return set.empty() ? std::string(played_with(slug)) : set;
    }
    void open_emulators() {
        later([this, visit = ownVisit_] { look_for_emulators(visit); });
        own_.push_back(std::make_unique<EmulatorsPage>([this](const EmulatorConsole& console) {
            own_.push_back(std::make_unique<EmulatorPage>(console, [this, slug = console.slug](const std::string& id) {
                set_program(slug, id);
                if (EmulatorPage* const page = own_page<EmulatorPage>()) {
                    page->set(id);
                    tell_emulators(*page);
                }
            }, [this](const std::vector<BiosFile>& files) { fetch_bios(files); }));
        }));
        page(Screen::Settings).message.clear();
    }
    void tell_emulators(const EmulatorPage& page) {
        if (EmulatorsPage* const list = own_page<EmulatorsPage>()) list->change(page.console());
    }
    // For the Jobs thread. visit: ownVisit_ when the page was opened.
    void look_for_emulators(int visit) {
        load_play_choices();
        learn_emulators();
        const Account account = account_now();
        std::vector<Emulator> all;
        std::string problem;
        std::vector<EmulatorConsole> consoles;
        {
            const std::lock_guard<Lock> guard(lock_);
            all = emulators_.all;
            problem = emulators_.problem;
            for (const Console& console : consoles_)
                if (needs_program(console.platform.slug) && !std::ranges::contains(consoles, console.platform.slug, &EmulatorConsole::slug))
                    consoles.push_back({.platform = console.platform.id, .slug = console.platform.slug, .name = console.platform.name,
                                        .set = playChoices_.of(console.platform.slug)});
        }
        std::vector<Firmware> server;
        const Api api = Romm(*jobsHttp_, account).firmware(server);
        if (api == Api::SignedOut) problem = "This " RB_DEVICE " may not read your BIOS files. To allow it, disconnect and pair again.";
        else if (api != Api::Ok) problem = "RomM's BIOS files couldn't be loaded. " + problem_text(api, account.origin);
        for (EmulatorConsole& console : consoles) {
            if (stop_) return;
            console.programs = installed_for(files_, all, console.slug);
            if (!console.set.empty() && !std::ranges::contains(console.programs, console.set, &Program::id)) {
                console.gone = program_name(all, console.set);
                if (console.gone.empty()) console.gone = "The chosen emulator";
            }
            console.bios = bios_files(bios_for(files_, console.programs), server, console.platform);
        }
        const std::lock_guard<Lock> guard(lock_);
        EmulatorsPage* const shown = own_page<EmulatorsPage>();
        if (shown && visit == ownVisit_) shown->fill(std::move(consoles), std::move(problem));
    }
    void fetch_bios(const std::vector<BiosFile>& files) {
        EmulatorPage* const shown = own_page<EmulatorPage>();
        if (!shown || files.empty()) return;
        later([this, visit = ownVisit_, files] {
            size_t saved = 0;
            std::string problem;
            for (const BiosFile& file : files) {
                {
                    const std::lock_guard<Lock> guard(lock_);
                    EmulatorPage* const page = own_page<EmulatorPage>();
                    if (stop_ || !page || visit != ownVisit_) return;  // the player has left it
                    page->fetching(file.wanted.name);
                }
                std::string data;
                const Account account = account_now();
                const Api api = Romm(*jobsHttp_, account).firmware_file(*file.server, data, &stop_);
                if (api == Api::BadReply) {
                    problem = file.wanted.name + " didn't arrive as RomM describes it. Scan it in RomM again.";
                    continue;
                }
                if (api != Api::Ok) {
                    problem = problem_text(api, account.origin);
                    break;
                }
                if (!save_bios(files_, file.wanted.path, data)) {
                    problem = file.wanted.name + " couldn't be saved.";
                    continue;
                }
                ++saved;
                const std::lock_guard<Lock> guard(lock_);
                if (EmulatorPage* const page = own_page<EmulatorPage>(); page && visit == ownVisit_) {
                    page->arrived(file.wanted.path);
                    tell_emulators(*page);
                }
            }
            const std::lock_guard<Lock> guard(lock_);
            EmulatorPage* const page = own_page<EmulatorPage>();
            if (!page || visit != ownVisit_) return;
            page->done(!problem.empty() ? problem : saved == 1 ? "The BIOS file is on this " RB_DEVICE " now." : "The BIOS files are on this " RB_DEVICE " now.");
        });
        shown->fetching(files[0].wanted.name);
    }

    // ---- The player's server has another address. Only on a PS3: on a PSP the saved lists and covers have the address in their
    // folder's name.

    void open_server() {
        own_.push_back(std::make_unique<ServerPage>(shown_address(account_now().origin), [this] {
            keyboard_ = Keyboard{"The new address of your RomM server", shown_address(account_now().origin)};
            if (ServerPage* const shown = own_page<ServerPage>(); shown && shown->waits()) {
                ++ownVisit_;  // ends the one that is being tried: its question would come under the keyboard
                shown->tell("");
            }
        }));
        page(Screen::Settings).message.clear();
    }
    // visit: ownVisit_ when the page began to wait. Needs lock_ held.
    ServerPage* server_page(int visit) const { return visit == ownVisit_ ? own_page<ServerPage>() : nullptr; }

    void look_for_new_server(const std::string& address) {
        if (address.empty()) return;
        ServerPage& shown = *own_page<ServerPage>();
        const bool schemeGiven = address.find("://") != address.npos;
        const std::string origin = origin_of(schemeGiven ? address : "https://" + address), now = account_now().origin;
        const std::string other = schemeGiven ? "" : origin_of("http://" + address);
        std::string text;
        if (origin.empty()) text = "This isn't an address the " RB_DEVICE " can use: " + address;
        else if (origin == now || other == now) text = "That is the address it already uses.";
        if (!text.empty()) {
            ++ownVisit_;  // for one that is being tried
            return shown.tell(std::move(text));
        }
        text = "Connecting to " + shown_server(origin);
        later([this, origin, other, visit = ownVisit_ + 1] { find_new_server(origin, other, visit); });
        ++ownVisit_;
        shown.wait(std::move(text));
    }
    // Asks without the sign-in, because it can be anybody's server. httpOrigin: tried when there is no answer, unless empty.
    void find_new_server(std::string origin, const std::string& httpOrigin, int visit) {
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!server_page(visit)) return;
        }
        std::string version;
        Romm first(*jobsHttp_, {origin, "", "", installId_, 0});
        Api api = first.version(version);
        const bool noName = first.name_missing();
        if (api == Api::Offline && !httpOrigin.empty() && (!noName || may_be_a_home_name(origin))) {
            const Api second = Romm(*jobsHttp_, {httpOrigin, "", "", installId_, 0}).version(version);
            if (second != Api::Offline) {
                api = second;
                origin = httpOrigin;
            }
        }
        const std::lock_guard<Lock> guard(lock_);
        ServerPage* const shown = server_page(visit);
        if (!shown) return;
        if (api != Api::Ok) return shown->tell(new_server_problem(api, noName, origin, version));
        std::string text = "RomM answers at " + shown_address(origin) + ". If you go on, the " RB_DEVICE " sends its sign-in there, to see whether it is the server that you paired with. " +
                           "Do that only if this server is yours.";
        if (origin.starts_with("http:")) text += " It uses HTTP: anyone on your network can read what the " RB_DEVICE " sends, including its sign-in to RomM.";
        shown->tell("");
        after_question([this, origin, visit, text = std::move(text)] {
            if (server_page(visit)) ask("Is this your server?", text, {{"Go back", nullptr}, {"It is mine", [this, origin] { try_new_server(origin); }}});
        });
    }
    void try_new_server(const std::string& origin) {
        ServerPage* const shown = own_page<ServerPage>();
        if (!shown) return;
        std::string text = "Signing in at " + shown_server(origin);
        later([this, origin, visit = ownVisit_ + 1] { move_to_server(origin, visit); });
        ++ownVisit_;
        shown->wait(std::move(text));
    }
    void move_to_server(const std::string& origin, int visit) {
        const Account old = account_now();
        Account account = old;
        account.origin = origin;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!server_page(visit)) return;
        }
        // An answer means that this server knows the sign-in, so it is the same one.
        std::vector<Platform> found;
        const Api api = Romm(*jobsHttp_, account).platforms(found);
        {
            const std::lock_guard<Lock> guard(lock_);
            ServerPage* const shown = server_page(visit);
            if (!shown || account_now() != old) return;
            if (api != Api::Ok)
                return shown->tell((api == Api::SignedOut ? "This server doesn't know the " RB_DEVICE "'s sign-in, so it isn't the one you paired with. "
                                                            "To use it, disconnect first and pair again."
                                                          : problem_text(api, origin)) + " Nothing has changed.");
        }
        const bool saved = save_moved_server(files_, {old.origin, origin}) && save_account(files_, account);
        const std::lock_guard<Lock> guard(lock_);
        if (account_now() != old) return;  // disconnected: the next job deletes the file
        if (!saved) {
            if (ServerPage* const shown = server_page(visit)) shown->tell("The " RB_DEVICE " couldn't save the new address. Nothing has changed.");
            return;
        }
        std::string text = "Your server is now at " + shown_address(origin);
        typed_ = shown_address(origin);
        {
            const std::lock_guard<Lock> account_guard(accountLock_);
            account_ = std::move(account);
            queueToken_.clear();
            refusedToken_.clear();  // that was the old address
            connection_ = Connection::Good;
        }
        askedAgainFor_.clear();
        // After the account, so that the queue never asks the old address for something of the new one.
        queue_.move_server(old.origin, origin);
        queue_.network_back();
        movedToDelete_ = true;
        ps3gbaLook_ = ps3gbaGo_ = true;
        close_all_own();
        forget_offers();
        show_home("");
        list_settings();
        page(Screen::Settings).message = std::move(text);
        refresh();
    }
    // At the start. The PS3 can have been switched off before queue.tsv had the new address.
    void follow_server(const std::optional<MovedServer>& moved, const std::string& origin) {
        if (moved && moved->to == origin) queue_.move_server(moved->from, moved->to);
        movedToDelete_ = true;
    }
    bool next_moved() {
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!movedToDelete_ || !queue_.saved()) return false;
            movedToDelete_ = false;
        }
        files_.remove(moved_server_path());
        return true;
    }

    // ---- Play, see play_ps3.hpp. The app only says what it wants to start: the shell ends the app and does it.

    // Only a game that is wholly here.
    bool can_play(const GamePage& shown, const Item* queued) const {
        return startsGames_ && !queued && shown.game.onThisPs3 && can_start(shown.game.rom.platformSlug);
    }
    // Does `job` on the Jobs thread, and then `done` with what it gave, on the same page. Not when the player has gone on.
    template <typename Job, typename Done>
    void look_for_play(std::string message, Job job, Done done) {
        wait_for(Screen::Game, std::move(message), [this, job = std::move(job), done = std::move(done)](int visit) {
            const auto found = job();
            const std::lock_guard<Lock> guard(lock_);
            if (visit != visit_) return;
            go_to(Screen::Game);
            done(found);
        });
    }
    void play(const GamePage& shown) {
        const auto look = [this, rom = shown.game.rom, placed = place(shown.game.rom, folders_), other = shown.game.otherName] {
            return find_game_files(files_, rom, placed, other);
        };
        look_for_play("Looking for the game", look, [this, rom = shown.game.rom](const GameFiles& found) {
            if (found.files.empty()) {
                page(Screen::Game).message = found.problem;
            } else if (found.files.size() == 1) {
                choose_program(rom, found.files[0]);
            } else {
                own_.push_back(std::make_unique<PlayPage>(rom.name, found.files, [this, rom](const GameFile& file) {
                    close_own();
                    if (open_screen() == Screen::Game) choose_program(rom, file);
                }));
            }
        });
    }
    // The one of the setting, or the only one. Else the player says which.
    void choose_program(const Rom& rom, const GameFile& file) {
        if (!needs_program(rom.platformSlug)) return prepare_start(rom, file, {});
        const auto look = [this, rom, file] {
            load_play_choices();
            learn_emulators();
            std::string set;
            std::vector<Emulator> all;
            {
                const std::lock_guard<Lock> guard(lock_);
                set = playChoices_.of(rom.platformSlug);
                all = emulators_.all;
            }
            return find_programs(files_, all, rom, file, set);
        };
        look_for_play("Looking for your emulators", look, [this, rom, file](const Programs& found) {
            const std::string set = playChoices_.of(rom.platformSlug);
            const auto chosen = std::ranges::find(found.programs, set, &Program::id);
            if (found.programs.empty()) {
                page(Screen::Game).message = found.problem;
            } else if (chosen != found.programs.end()) {
                prepare_start(rom, file, *chosen);
            } else if (set.empty() && found.programs.size() == 1) {
                prepare_start(rom, file, found.programs[0]);
            } else {
                own_.push_back(std::make_unique<PlayWithPage>(rom.name, found, set, [this, rom, file](const Program& program, PlayWithPage::For what) {
                    close_own();
                    if (open_screen() != Screen::Game) return;
                    if (what == PlayWithPage::For::Console) set_program(rom.platformSlug, program.id);
                    prepare_start(rom, file, program);
                }));
            }
        });
    }
    void prepare_start(const Rom& rom, const GameFile& file, const std::optional<Program>& program) {
        look_for_play("Looking for the game", [this, rom, file, program] { return how_to_start(files_, rom, file, program ? &*program : nullptr); },
                      [this](const HowToStart& how) {
                          if (!how.problem.empty()) page(Screen::Game).message = how.problem;
                          else ask_before_start(how);
                      });
    }
    void ask_before_start(const HowToStart& how) {
        std::string text = how.hint;
        if (to_go(items_) > 0) text += std::string(text.empty() ? "" : " ") + stopsDownloads;
        if (text.empty()) return end_for(how);
        ask("Play " + how.start.game + "?", std::move(text), {{"Back", nullptr}, {"Play", [this, how] { end_for(how); }}});
    }
    void end_for(const HowToStart& how) {
        if (open_screen() != Screen::Game) return;
        const auto tell = [this, how] { return how.webman.empty() ? std::string() : ask_webman(files_, *jobsHttp_, seconds_, how.webman); };
        look_for_play("Starting " + how.start.game, tell, [this, start = how.start](const std::string& problem) {
            page(Screen::Game).message = problem.empty() ? "Starting " + start.game : problem;
            if (problem.empty()) start_ = start;
        });
    }

    // ---- The problem report

    void save_report() {
        if (reporting_) return;
        std::string text = "Saving the problem report";
        later([this] { write_report(); });
        page(Screen::Settings).message = std::move(text);
        reporting_ = true;
    }
    void write_report() {
        struct Done {
            Work& work;
            ~Done() {
                const std::lock_guard<Lock> guard(work.lock_);
                work.reporting_ = false;
            }
        };
        std::string text;
        {
            const Done done{*this};
            text = save_report_now();
        }
        const std::lock_guard<Lock> guard(lock_);
        page(Screen::Settings).message = std::move(text);
    }
    // What to tell the player.
    std::string save_report_now() {
        const Account account = account_now();
        ProblemReport report;
        std::vector<std::string> secrets = {account.token, account.deviceId, installId_, shown_address(account.origin), host_of(account.origin)};
        {
            const std::lock_guard<Lock> guard(lock_);
            report.consoles = consoles_.size();
            report.playable = static_cast<size_t>(std::ranges::count_if(consoles_, playable));
            report.settings = {{"show all consoles", showAll_.value ? "yes" : "no"},
                               {"keep zips", keepZips_.value ? "yes" : "no"},
                               {"games as a list", asList_.value ? "yes" : "no"},
                               {"sort", sort_text(sort_.value)}};
        }
        report.signedIn = !account.token.empty();
        report.https = account.origin.starts_with("https:");
        report.line = queue_.line();
        report.items = queue_.items();
        uint64_t free = 0;
        if (files_.free_bytes(std::string(data_folder()), free) == FileResult::Ok) report.freeBytes = free;
        if (report.signedIn) report.server = Romm(*jobsHttp_, {account.origin, "", "", installId_, 0}).version(report.romm);
        for (const char* name : {"app.old2.log", "app.old.log", "app.log"}) {
            std::string log = end_of(std::string(data_folder()) + "/" + name);
            if (!log.empty()) report.logs.emplace_back(name, std::move(log));
        }
        const std::string content = report_text(report, secrets);
        for (char port = '0'; port < '8'; ++port) {
            const std::string drive = std::string("/dev_usb00") + port, path = drive + "/" + reportName;
            std::vector<std::string> names;
            if (files_.list(drive, names) != FileResult::Ok) continue;
            if (files_.remove(path) && files_.append(path, content) && files_.flush(path))
                return std::string("The report is on the USB drive, as ") + reportName + ". It has no address, names or sign-in.";
        }
        const std::string path = std::string(data_folder()) + "/" + reportName;
        if (!files_.write_atomic(path, content)) return "The " RB_DEVICE " couldn't save the report.";
        return "The report is on this " RB_DEVICE ": " + path + ". With a USB drive in the " RB_DEVICE ", it is saved there instead.";
    }
    // The last part of a log, from the start of a line on.
    std::string end_of(const std::string& path) {
        constexpr uint64_t most = 48 << 10;
        uint64_t size = 0;
        if (files_.size(path, size) != FileResult::Ok) return {};
        const uint64_t from = size > most ? size - most : 0;
        std::string text(static_cast<size_t>(size - from), '\0');
        size_t got = 0;
        if (files_.read(path, from, text.data(), text.size(), got) != FileResult::Ok) return {};
        text.resize(got);
        if (from > 0) text.erase(0, text.find('\n') + 1);
        return text;
    }
    static std::string host_of(const std::string& origin) {
        const std::string server = shown_server(origin);
        return server.substr(0, server.starts_with('[') ? server.find(']') + 1 : server.find(':'));
    }
#else
    static bool next_moved() { return false; }
#endif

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
        std::string kept = address;
        answers_.clear();  // a question about the address before
        typed_ = address;
        const bool schemeGiven = address.find("://") != address.npos;
        const std::string origin = origin_of(schemeGiven ? address : "https://" + address);
        show_address(origin.empty() ? "This isn't an address the " RB_DEVICE " can use: " + address : "");
        if (origin.empty()) later([this] { write_address(); });
        else connect(screen_, origin, schemeGiven ? "" : origin_of("http://" + address));
        addressToWrite_ = std::move(kept);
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
            write_address();  // first, because the server can take long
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
            // Without its name the server isn't there over HTTP either.
            else if (api == Api::Offline && !httpOrigin.empty() && (!romm.name_missing() || may_be_a_home_name(origin)))
                after_question([this, origin, httpOrigin] { ask_for_http(origin, httpOrigin); });
            else if (found && (api == Api::BadReply || api == Api::SignedOut))
                message = "The server didn't give a code for pairing.";
            else
                message = new_server_problem(api, romm.name_missing(), origin, version);
        });
        pairing_.reset();
        pairOrigin_ = std::move(copy);
    }

    void show_code(const std::string& origin, PairCode code) {
        if (screen_ == Screen::Address) page(Screen::Pairing).title = "Pair with RomM";
        go_to(Screen::Pairing);
        set_rows(page(Screen::Pairing),
                 {{sideMenu ? "Open this page on a phone or computer" : "Scan this, or open this page on a phone or computer",
                   shown_address(code.pageWithCode)},  // without its code RomM's page can't do anything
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
        homeTouched_ = false;
        forget_library();
        drop_queue_game();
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
#ifdef RB_PSP
                const bool dropped = drop_collections(account.origin);  // before the account, for a start after a power loss
#endif
                const bool saved = save_account(files_, account);
                {
                    const std::lock_guard<Lock> guard(lock_);
                    accountToDelete_ = false;
                    if (coversToDelete_ == account.origin) coversToDelete_.clear();
                    if (visit == visit_) {
                        set_account(account);
#ifdef RB_PSP
                        leave_server();
                        collections_.begin(dropped);
                        show_own_tiles();
#endif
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
        std::string address = shown_address(old.origin), kept = address, origin = old.origin;
        list_address(address);
        wait_for(Screen::Address, "Disconnecting", [this, old](int visit) {
            write_address();
            const Api told = Romm(*jobsHttp_, old).disconnect();
            const bool deleted = delete_account(files_);
            delete_old_covers();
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
#ifdef RB_PSP
        leave_server();
        coversToDelete_ = std::move(origin);
        homeTouched_ = false;
        for (Half* const half : {&listsHalf_, &coversHalf_}) {
            stop_all(*half);
            half->used.reset();
            half->notesOf.clear();
            half->notes = {};
        }
#endif
        forget_library();
        drop_queue_game();
        place_ = MenuPlace::Home;
        inMenu_ = false;
        forget_offers();
        pairing_.reset();
        typed_ = std::move(address);
        addressToWrite_ = std::move(kept);
    }

    // ---- Home and the games of a console

    // at: the page that asked.
    void show_problem(Api api, Screen at) {
        if (api == Api::SignedOut) return after_question([this] { sign_in_again(); });
        page(at).message = problem_text(api, account_now().origin);
    }

    // The selection ends here too.
    void close_library() {
        close_list();
        selected_.clear();
        leftOut_.clear();
#ifdef RB_PSP
        left_ = {};
        orderSeen_.reset();
#endif
        covers_.clear();
        notSaved_.clear();
        packed_.clear();
        search_.clear();
#ifdef RB_PSP
        filter_ = {};  // filters_ keeps it
        local_.open(0);
        looks_ = {.away = looks_.away};
        values_ = {};
#endif
    }
    // What the player asked for stays: Home also loads again while the pairing lasts. See forget_offers.
    void forget_library() {
        underGame_.reset();
        close_library();
        // The app's own tiles stay, and so does a cursor on them.
        if (!homeTouched_) homeCursor_ = 0;
        else if (homeCursor_ >= own_tiles()) homeCursor_ = harmless_tile();
        homeFirst_ = 0;
        consoles_.clear();
#ifndef RB_PSP
        shelfCursor_ = -1;
        collections_.clear();
#endif
        icons_.clear();
        noIcon_.clear();
        ++iconTries_;
#ifdef RB_PSP
        consolesKnown_ = consolesFromCopy_ = consolesAsked_ = noOrders_ = silent_ = homeChanged_ = false;
        collections_.ask_again();  // the tile stays until there is an answer
        copyNote_.clear();
#endif
    }

    // notice: shown over the consoles, until the next key.
    void show_home(const std::string& notice) {
        std::string title = sideMenu ? "Your consoles" : appName;
        wait_for(Screen::Home, "Loading the consoles", [this, notice, returns = networkReturns_](int visit) {
#ifdef RB_PSP
            try {
                learn_my_games();
            } catch (const std::exception&) {  // out of memory. The consoles are there without them
                const std::lock_guard<Lock> guard(lock_);
                no_index_now();
            }
#endif
            if (!is_current(visit)) return;
            read_notes(account_now().origin);
            if (show_saved_consoles(visit, notice)) return ask_for_consoles();
            std::vector<Platform> found;
            const Account account = account_now();
            const Api api = Romm(*jobsHttp_, account).platforms(found);
            if (api == Api::Ok) save_consoles(account, found);
            const std::lock_guard<Lock> guard(lock_);
            if (visit != visit_) return;
            go_to(Screen::Home);
            // The network came back meanwhile, so another try can work.
            if (!sideMenu && api != Api::Ok && api != Api::SignedOut && returns != networkReturns_) return show_home(notice);
            if (api != Api::Ok) return show_problem(api, screen_);
            note_answer();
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
#ifdef RB_PSP
        consolesKnown_ = true;
        for (const Console& console : consoles_) {
            if (!playable(console) || my_.seen[console.platform.id] == console.platform.romCount) continue;
            my_.seen[console.platform.id] = console.platform.romCount;
            look_through(console.platform);
        }
        if (ownGames_.known()) tell_consoles();
        start_wanted();
#endif
    }

    static bool playable(const Console& console) { return console.why.empty(); }
    // How many of consoles_ Home has, from the first one on.
    int shown_consoles() const {
        return static_cast<int>(showAll_.value ? std::ssize(consoles_) : std::ranges::count_if(consoles_, playable));
    }

    // Tiles that aren't a console's come first, only on a PSP: see home_row.hpp.
#ifdef RB_PSP
    int own_tiles() const { return homeRow_.size(); }
    // Where the cursor may go by itself: X there starts no game.
    int harmless_tile() const { return homeRow_.place_of(HomeTile::MyGames); }
    void put_home_cursor(HomeCursor to) {
        homeCursor_ = to.place;
        homeFirst_ = to.first;
    }
#else
    static constexpr int own_tiles() { return 0; }
    static constexpr int harmless_tile() { return 0; }
#endif
    int tiles_on_home() const { return own_tiles() + shown_consoles(); }
    // Null on another tile.
    const Console* console_at_cursor() const {
        return homeCursor_ < own_tiles() || homeCursor_ >= tiles_on_home() ? nullptr : &consoles_[static_cast<size_t>(homeCursor_ - own_tiles())];
    }

    void add_tiles(View& view) const {
        const int count = tiles_on_home();
        view.total = count;
        view.first = homeFirst_;
        if (count == 0) return;
        view.cursor = homeCursor_ - homeFirst_;
#ifndef RB_PSP
        for (const char* name : {"On this " RB_DEVICE, "Favourites", "Collections"}) view.shelf.push_back({.name = name, .detail = ""});
        if (shelfCursor_ >= 0) {
            view.shelfCursor = shelfCursor_;
            view.cursor = -1;
        }
#endif
        for (int place = homeFirst_; place < std::min(homeFirst_ + tilesShown, count); ++place) {
#ifdef RB_PSP
            if (homeRow_.has(place)) {
                view.tiles.push_back(own_tile(homeRow_.at(place)));
                continue;
            }
#endif
            const Console& console = consoles_[static_cast<size_t>(place - own_tiles())];
            const auto icon = icons_.find(console.icon());
            const bool here = icon != icons_.end() && !icon->second.failed;
            const bool none = noIcon_.contains(console.icon()) || (icon != icons_.end() && icon->second.failed);
            view.tiles.push_back({.name = console.platform.name,
                                  .detail = games_text(static_cast<size_t>(console.platform.romCount)),
                                  .icon = none ? "" : console.icon(),
                                  .iconReady = here,
                                  .usable = console.why.empty()});
#ifndef RB_PSP
            if (console.why.empty()) view.tiles.back().program = program_of(console.platform.slug);
#endif
        }
        if (!sideMenu) return;  // the free space is there
        view.detail = on_shelf() ? "" : console_at_cursor()->why;
        if (!view.detail.empty() && !in_menu()) return;
        size_t games = 0;
        for (const Console& console : consoles_) games += static_cast<size_t>(console.platform.romCount);
        const size_t shown = static_cast<size_t>(count), hidden = consoles_.size() - shown;
        view.detail = consoles_text(shown) + ", " + (hidden > 0 ? std::to_string(hidden) + " hidden" : games_text(games));
    }

    void move_in_home(Key key) {
        homeTouched_ = true;
        const int count = tiles_on_home();
        if (count == 0) {
            if (key == Key::Left) open_menu();
            return;
        }
        const sbui::Move move = key == Key::Up     ? sbui::Move::Up
                                : key == Key::Down ? sbui::Move::Down
                                : key == Key::Left ? sbui::Move::Left
                                                   : sbui::Move::Right;
#ifndef RB_PSP
        if (on_shelf()) {
            if (move == sbui::Move::Up) return;
            if (move == sbui::Move::Down) {
                // The console below it, in the first row.
                homeCursor_ = std::min(shelfCursor_ * tileColumns / shelfButtons, count - 1);
                homeFirst_ = 0;
                shelfCursor_ = -1;
                return;
            }
            const int button = sbui::grid_move(shelfCursor_, shelfButtons, shelfButtons, move);
            if (button < 0) return open_menu();
            shelfCursor_ = button;
            return;
        }
        if (move == sbui::Move::Up && homeCursor_ < tileColumns) {
            shelfCursor_ = homeCursor_ * shelfButtons / tileColumns;
            return;
        }
#endif
        const int next = sbui::grid_move(homeCursor_, count, tileColumns, move);
        if (next < 0) return open_menu();
        homeCursor_ = next;
        const int row = next - next % tileColumns;
        homeFirst_ = std::clamp(homeFirst_, std::max(row - tilesShown + tileColumns, 0), row);
    }

    void key_on_home(Key key) {
        if (key == Key::Downloads) return open_downloads();
        if (key == Key::Back) return open_menu();
#ifdef RB_PSP
        if (key == Key::Ok && homeRow_.has(homeCursor_)) return open_own_tile(homeRow_.at(homeCursor_));  // also while the consoles are on their way
#endif
        if (busy_) return;
        if (key == Key::Search && shown_consoles() > 0) keyboard_ = Keyboard{searchAll, ""};
        if (key == (sideMenu ? Key::Ok : Key::Select) && shown_consoles() == 0) return show_home("");
        if (key != Key::Ok || shown_consoles() == 0) return;
#ifdef RB_PSP
        if (std::exchange(homeChanged_, false)) return;
#endif
#ifndef RB_PSP
        if (on_shelf()) return open_shelf();
#endif
        const Console& console = *console_at_cursor();
        if (console.why.empty()) show_games(console.platform, "", Source());
    }

#ifdef RB_PSP
    static constexpr bool on_shelf() { return false; }
#else
    // ---- The row above the consoles

    static constexpr int shelfButtons = 3;
    bool on_shelf() const { return shelfCursor_ >= 0; }

    void open_shelf() {
        if (shelfCursor_ == 2) return open_collections({});
        const bool here = shelfCursor_ == 0;
        show_games({.id = 0, .slug = "", .name = here ? "On this " RB_DEVICE : "Favourites", .romCount = 0}, "", Source{here ? Source::Here : Source::Favourites});
    }

    // chosen: the one that the player comes back from. Then the list is still known.
    void open_collections(std::optional<CollectionId> chosen) {
        const bool known = chosen && !collections_.empty();
        if (!known) later([this, visit = ownVisit_] { ask_for_collections(visit); });
        own_.push_back(std::make_unique<CollectionsPage>([this](const Collection& one) {
            Platform all{.id = 0, .slug = "", .name = one.name, .romCount = 0};
            const Source source{Source::Collection, one.id};
            close_all_own();
            show_games(std::move(all), "", source);
        }));
        if (known) own_page<CollectionsPage>()->fill(collections_, chosen, "");
    }
    void ask_for_collections(int visit) {
        const Account account = account_now();
        std::vector<Collection> found;
        const Api api = Romm(*jobsHttp_, account).collections(found);
        std::string problem;
        if (api == Api::SignedOut) problem = "This " RB_DEVICE " may not see your collections. To allow it, disconnect in Settings and pair again.";
        else if (api != Api::Ok) problem = "Your collections couldn't be loaded. " + problem_text(api, account.origin);
        const std::lock_guard<Lock> guard(lock_);
        CollectionsPage* const shown = own_page<CollectionsPage>();
        if (!shown || visit != ownVisit_) return;
        collections_ = found;
        shown->fill(std::move(found), {}, std::move(problem));
    }

    // The part of the list "On this PS3". The first time, it looks for all games of the server on the drive, page by page. An
    // answer without a value: the player has left the list. Only for the Jobs thread.
    std::optional<Api> read_here(Romm& romm, const WantedPart& part, ReadPart& read) {
        std::string origin = account_now().origin;
        if (here_.origin != origin || here_.consoles != part.query.platformIds)
            here_ = {.origin = origin, .consoles = part.query.platformIds};
        while (!here_.done) {
            ReadPart some;
            const std::optional<Api> answer =
                read_games(romm, {.first = here_.next, .query = {.platformIds = here_.consoles}}, [&] { return of_use(part); }, some);
            if (answer != Api::Ok) return answer;
            std::vector<Rom> roms;
            for (std::optional<Rom>& rom : some.roms)
                if (rom && !std::ranges::contains(here_.roms, rom->id, &Rom::id)) roms.push_back(std::move(*rom));
            keep_those_here(origin, roms);
            std::ranges::move(roms, std::back_inserter(here_.roms));
            here_.next += GameList::perLoad;
            here_.done = here_.next >= some.total;
            {
                const std::lock_guard<Lock> guard(lock_);
                hereSeen_ = here_.done ? std::pair(0, 0) : std::pair(here_.next, some.total);
            }
            if (!of_use(part)) return {};
        }
        // What was downloaded or deleted since then.
        if (here_.visit != part.visit) {
            {
                const std::lock_guard<Lock> guard(lock_);
                for (const Item& item : items_)
                    if (item.state == State::Ready && item.origin == origin && !is_licence_only(item) &&
                        !std::ranges::contains(here_.roms, item.rom.id, &Rom::id)) {
                        here_.roms.push_back(item.rom);
                        if (here_.roms.back().files.empty())
                            for (const auto& [file, to] : item.place.files) here_.roms.back().files.push_back(file);
                    }
            }
            keep_those_here(origin, here_.roms);
            std::ranges::stable_sort(here_.roms, {}, [](const Rom& rom) { return lower(rom.name); });
            here_.visit = part.visit;
        }
        const std::string wanted = lower(part.query.search);
        for (const Rom& rom : here_.roms) {
            if (!lower(rom.name).contains(wanted)) continue;
            if (read.total >= part.first && read.total < part.first + GameList::perLoad) read.roms.push_back(rom);
            ++read.total;
        }
        return Api::Ok;
    }
    void keep_those_here(const std::string& origin, std::vector<Rom>& roms) {
        tell_disc_ids(origin, roms);
        const BatchPlan plan = plan_batch(roms, folders_, files_, {}, false, {}, false, stick_for(roms, false), false, same_ids());
        std::erase_if(roms, [&](const Rom& rom) {
            return !std::ranges::contains(plan.existing, rom.id, &Rom::id) && !plan.otherNames.contains(rom.id);
        });
    }
#endif

    // Whether the games are what a search over all consoles found.
    bool all_consoles() const { return platform_.id == 0; }
    bool search_everywhere() const { return all_consoles() && source_.kind == Source::Console; }

#ifdef RB_PSP
    bool collection_open() const { return all_consoles() && source_.kind == Source::Collection; }
    // Where the copy has the open list.
    ListOf open_list() const { return collection_open() ? ListOf(source_.collection, source_.made) : ListOf(platform_.id); }
#else
    static constexpr bool collection_open() { return false; }
#endif
    // A collection always has RomM's order by name on a PSP.
    Sort sort_for([[maybe_unused]] const Source& source) const {
#ifdef RB_PSP
        if (source.kind == Source::Collection) return Sort::NameUp;
#endif
        return sort_.value;
    }

    // Whether games_ is in use, also when something else is on top of it.
    bool list_open() const {
        const Screen screen = underGame_ ? underGame_->screen : screen_;
        return screen == Screen::Games || screen == Screen::Game;
    }

    void close_list() {
#ifdef RB_PSP
        if (list_open()) look_through(platform_);  // the player can have seen only the first of its games
#endif
        ++listVisit_;
#ifdef RB_PSP
        listOpened_ = 0;
        filterLog_.close(looks_.away);
#endif
        games_ = GameList();
        listProblem_.clear();
#ifdef RB_PSP
        copy_ = {};
        local_.close_list();
        looks_.stuck = false;
#endif
        sorting_ = false;
        arrived_.clear();  // the look at the drive that comes with each part finds what is there
    }

    // The games of a console that a search finds, or all without one, from the first one. The Jobs thread sees by itself
    // which parts are missing.
    // Without a source it is the one before.
    void show_games(Platform platform, std::string search, std::optional<Source> newSource = {}) {
        const Source source = newSource.value_or(source_);
        std::string title = search.empty() ? platform.name : sideMenu ? platform.name + ", search: " + search : "Search: " + search;
        const Sort sort = sort_for(source);
        const bool byName = platform.id >= 0 && (sort == Sort::NameUp || sort == Sort::NameDown);
        GameList games(search.empty() && byName && source.kind != Source::Here);
        games.shape(shape());
        std::vector<int> asked;
        if (platform.id != 0) {
            asked = {platform.id};  // of My games nothing is asked
        } else if (source.kind == Source::Here) {
            for (const Console& console : consoles_)
                if (playable(console)) asked.push_back(console.platform.id);
            if (asked.empty()) games.put(0, {});
        } else if (const auto count = static_cast<size_t>(shown_consoles()); count < consoles_.size() && (sideMenu || source.kind != Source::Collection)) {
            for (size_t i = 0; i < count; ++i) asked.push_back(consoles_[i].platform.id);
            if (asked.empty()) games.put(0, {});  // nothing to find, and without a number the server looks everywhere
        }
#ifdef RB_PSP
        GameFilter filter = platform.id <= 0 ? GameFilter() : filter_of(platform.id);
#endif
        close_list();
        platform_ = std::move(platform);
        source_ = source;
        platformsAsked_ = std::move(asked);
        search_ = std::move(search);
        games_ = std::move(games);
#ifdef RB_PSP
        if (!asList_.value) listOpened_ = milliseconds();
        filter_ = std::move(filter);
        local_.open(std::max(platform_.id, 0));
        choose_locally();
        filterLog_.open(filter_.count(), milliseconds());
        looks_.spaceAgain = looks_.again = 0;
        spaceWanted_ = spaceWanted_ || filter_.fits;  // before the games are looked at
        if (my_games()) {
            copy_.stage = Copy::Here;
            list_my_games_now();
        } else if ((platform_.id != 0 || collection_open()) && !noOrders_) {
            if (whole_list()) copy_.stage = Copy::Open;
            else if (filter_.any()) copy_.stage = Copy::Ask;
        }
#endif
        page(Screen::Games).title = std::move(title);
        go_to(Screen::Games);
    }

    std::optional<WantedPart> wanted_part() const {
        const std::optional<int> first = list_open() && listProblem_.empty() && !copy_waits() ? games_.wanted() : std::nullopt;
        if (!first) return {};
        WantedPart part{listVisit_, networkReturns_, *first, {platformsAsked_, search_, sort_for(source_), games_.letters_wanted()}};
#ifdef RB_PSP
        if (cannot_filter()) return {};
        part.query.filter = filter_.server;
#else
        part.here = source_.kind == Source::Here;
        part.query.filter.favourites = source_.kind == Source::Favourites;
#endif
        if (source_.kind == Source::Collection) part.query.collection = source_.collection;
        return part;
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

    // Only for the Jobs thread.
    SameIds* same_ids() {
#ifdef RB_PSP
        return nullptr;
#else
        if (std::string origin = account_now().origin; origin != idsOrigin_) {
            sameIds_.forget_games();  // another server numbers its games anew
            idsOrigin_ = std::move(origin);
        }
        return &sameIds_;
#endif
    }
    static std::optional<OtherName> other_name(const BatchPlan& plan, int id) {
        const auto found = plan.otherNames.find(id);
        return found == plan.otherNames.end() ? std::nullopt : std::optional(found->second);
    }
    // Asks the server and looks at the drive, so only for the Jobs thread.
    void load(const WantedPart& part) {
        ReadPart read;
        Romm romm(*jobsHttp_, account_now());
        const auto ask = [&] {
#ifndef RB_PSP
            if (part.here) return read_here(romm, part, read);
#endif
            return read_games(romm, part, [&] { return of_use(part); }, read);
        };
        const std::optional<Api> answer = ask();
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
        std::set<std::string> arrived;
        {
            const std::lock_guard<Lock> guard(lock_);
            arrived = arrived_;
        }
        tell_disc_ids(account_now().origin, roms);
        // With an empty queue this only finds out what is on the drive.
        const Stick* stick = stick_for(roms, false);
        const BatchPlan here = plan_batch(roms, folders_, files_, {}, false, {}, false, stick, false, same_ids());
        const bool sure = saw_all(stick);
        GamePart loaded{.games = {}, .total = read.total, .letters = {}};
        if (part.query.letters) loaded.letters = std::move(read.letters);
        for (std::optional<Rom>& rom : read.roms) {
            std::optional<Game>& game = loaded.games.emplace_back();
            if (!rom) continue;
            game = Game{.rom = std::move(*rom)};
            game->rom.files = std::ranges::find(roms, game->rom.id, &Rom::id)->files;  // with their ids
            game->onThisPs3 = std::ranges::contains(here.existing, game->rom.id, &Rom::id);
            game->otherName = other_name(here, game->rom.id);
            find_on_stick(*game, stick, here);
            game->licences = licences_of(game->rom);
            game->licencesHere = licences_here(game->licences);
        }

#ifdef RB_PSP
        if (Looked looked{.sure = sure, .there = here.spaceKnown && drive_is_there()}; looked.there) {
            for (const std::optional<Game>& game : loaded.games)
                if (game) looked.games.emplace(game->rom.id, *game);
            {
                const std::lock_guard<Lock> guard(lock_);
                if (part.visit == listVisit_)
                    for (const Rom& rom : roms) learn_from_server(rom);  // before My games has the newest
            }
            note_my_games(looked, account_now().origin);
        }
#endif

        const std::lock_guard<Lock> guard(lock_);
        note_answer();
        if (part.visit != listVisit_) return;
        freeBytes_ = here.freeBytes;
        for (std::optional<Game>& game : loaded.games)
            if (game) measure(*game);
        games_.put(part.first, std::move(loaded));
        for (const Rom& rom : roms) {
            const std::string id = std::to_string(rom.id);
            if (sure && arrived.contains(id)) arrived_.erase(id);
        }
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
#ifdef RB_PSP
        if (cannot_filter() || (filter_.any() && games_.total() == 0)) return filter_message();
        if (my_games() && games_.total() == 0) return my_games_message();
#endif
        if (games_.total() == 0) {
            if (!search_.empty()) return "No games found.";
            switch (source_.kind) {
                case Source::Here: return "No game from your RomM server is on this " RB_DEVICE " yet.";
                case Source::Favourites: return "No favourites for these consoles yet. Mark games as favourites in RomM.";
                case Source::Collection: return !sideMenu ? "This collection has no games." : "This collection has no games for these consoles.";
                case Source::Console: return "This console has no games.";
            }
        }
        if (!games_missing()) return "";
#ifndef RB_PSP
        if (listProblem_.empty() && source_.kind == Source::Here)
            return "Looking for your games on this " RB_DEVICE + (hereSeen_.second > 0 ? ": " + std::to_string(hereSeen_.first) + " of " + games_text(static_cast<size_t>(hereSeen_.second)) : "");
#endif
        return listProblem_.empty() ? "Loading the games" : listProblem_;
    }

    const GameShape& shape() const { return asList_.value ? listShape : coverShape; }
    void show_as_list(bool list) {
        asList_.value = list;
        games_.shape(shape());
        fill_my_games();
#ifdef RB_PSP
        if (list) listOpened_ = 0;
#endif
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
        fill_my_games();
        if (!sideMenu && !asList_.value && coverCounts_)
            if (const Game* game = games_.at(games_.cursor()); game && !game->rom.cover.empty())
                coverCounts_->add_visit(cover_ready(game->rom.cover));
        if (games_.cursor() / GameList::perLoad != before && !copy_waits()) listProblem_.clear();
        if (!busy_) page(Screen::Games).message.clear();  // it stands where the game's name belongs
    }

    void key_on_games(Key key) {
        if (key == Key::Back) {
            if (search_.empty() || search_everywhere()) return leave_games();
            return show_games(platform_, "");
        }
        if (key == Key::Search) {
            keyboard_ = Keyboard{search_everywhere() ? searchAll : my_games() ? "Search " + lower(platform_.name) : "Search " + short_console(platform_.name),
                                 search_};
            return;
        }
        if (key == Key::ChangeView) return change(asList_, !asList_.value, &Work::show_as_list);
#ifdef RB_PSP
        if (key == Key::Sort && my_games()) return open_my_filter();
        if (key == Key::Sort && collection_open()) return select_all();
        if (key == Key::Sort && !all_consoles()) return open_filter();
#endif
        if (key == Key::Sort && source_.kind == Source::Here) return;  // it is always by name
        if (key == Key::Sort) return open_sort();
        if (key == Key::Downloads && selected_.empty()) return open_downloads();
        if (key == Key::Next || key == Key::Previous || key == Key::NextLetter || key == Key::PreviousLetter)
            return move_in_games(key);
        if (busy_) return;
#ifdef RB_PSP
        if (key == Key::Downloads && any_ticked_here()) return open_ticked();
#endif
        if (key == Key::Downloads) return choose(roms_selected(), From::Selection);
#ifdef RB_PSP
        // The press was meant for what was there a moment ago, also when that was the last one.
        if ((key == Key::Ok || key == Key::Select) && games_.cursor_changed()) return games_.cursor_seen();
        if (!games_.at(games_.cursor()) && (key == Key::Ok || key == Key::Select)) {
            const auto [ok, square] = without_games();
            const Without what = key == Key::Ok ? ok : square;
            if (what == Without::Clear) return clear_filters();
            if (filter_.any() && games_.total() == 0) {
                if (what == Without::TryAgain) try_failed_again();
                return;
            }
        }
#endif
        if (games_.total() == 0 && key == Key::Ok) return show_games(platform_, search_);
        if (games_missing() && key == Key::Ok) try_failed_again();
        if ((key == Key::Ok || key == Key::Select) && games_.cursor_changed()) return games_.cursor_seen();
        const Game* chosen = games_.at(games_.cursor());
        if (!chosen) return;
        const Game& game = *chosen;
        if (key == Key::Select) {
#ifdef RB_PSP
            if (is_own(game.rom)) return;  // there is nothing to do with several of them
            if (std::string why; collection_open() && !supported(game.rom.platformSlug, why)) {
                page(Screen::Games).message = std::move(why);
                return;
            }
#endif
            if (std::erase_if(selected_, [&](const Game& other) { return other.rom.id == game.rom.id; }) == 0) {
#ifdef RB_PSP
                if (selected_.empty()) left_.whole = false;
#endif
                selected_.push_back(game);
#ifdef RB_PSP
                std::erase(left_.unread, game.rom.id);  // it can be read after all
#endif
            }
        } else if (key == Key::Ok) {
#ifdef RB_PSP
            if (game.rom.id == surpriseId) {
                const int id = surprise_.pick(games_.ids());
                std::optional<Game> found = my_game(id);
                if (!found) return;
                try {
                    open_game(std::move(*found));
                } catch (...) {
                    // Too little memory for its rows, which come later, or for the page.
                    if (screen_ == Screen::Game) surprise_.opened(id);
                    throw;
                }
                return surprise_.opened(id);
            }
#endif
            open_game(game);
        }
    }
    // Its page, over the list.
    void open_game(Game game) {
        page(Screen::Game) = {game.rom.name, "", {}, 0};
        library_ = {.game = std::move(game)};
        go_to(Screen::Game);
        refresh();  // lists the files, with the newest state of its download
    }

    // The consoles are still there.
    void leave_games() {
        close_library();
        go_to(Screen::Home);
#ifdef RB_PSP
        if (consoles_.empty() && !(consolesKnown_ && source_.kind == Source::Collection)) return show_home("");  // they were still on their way, or didn't come
#endif
        try_icons_again();
        if (source_.kind == Source::Collection) open_collections(source_.collection);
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

    // The download of the page's game, or of its licence, while it isn't finished.
    const Item* queued_game(const GamePage& shown) const {
        const std::string id = std::to_string(shown.game.rom.id), origin = origin_of_page(shown);
        const auto found = std::ranges::find_if(items_, [&](const Item& item) {
            return game_id(item) == id && item.origin == origin && item.state != State::Ready;
        });
        return found == items_.end() ? nullptr : &*found;
    }

    // The one that the player sees, or that is under what is on top of it.
#ifdef RB_PSP
    bool game_is_open() const { return queueGame_.has_value(); }  // from Downloads
    void drop_queue_game() { queueGame_.reset(); }
    GamePage& shown_game() { return queueGame_ ? *queueGame_ : library_; }
    const GamePage& game_page_of(Screen screen) const {
        return screen == Screen::QueueGame ? static_cast<const GamePage&>(*queueGame_) : screen == Screen::Continue ? *continued_ : library_;
    }
    GamePage& game_page_of(Screen screen) { return const_cast<GamePage&>(std::as_const(*this).game_page_of(screen)); }
    bool is_busy(Screen screen) const {
        return screen == Screen::QueueGame ? queueGame_->busy : screen == Screen::Continue ? continued_->busy : busy_ && screen == screen_;
    }
    bool still_asks(Screen screen) const {
        return screen == Screen::QueueGame && queueGame_->says.stage == ServerSays::Asking && page_of(screen).message.empty();
    }
    std::string origin_of_page(const GamePage& shown) const {
        return queueGame_ && &shown == &*queueGame_ ? queueGame_->origin : account_now().origin;
    }
    // Those that came while this page wasn't on top.
    std::optional<Offer>& offer_of(Screen screen) {
        return screen == Screen::QueueGame ? queueGame_->offer : screen == Screen::Downloads ? offerInDownloads_ : offerThere_;
    }
#else
    static bool game_is_open() { return false; }
    static void drop_queue_game() {}
    GamePage& shown_game() { return library_; }
    const GamePage& game_page_of(Screen) const { return library_; }
    GamePage& game_page_of(Screen) { return library_; }
    bool is_busy(Screen screen) const { return busy_ && screen == screen_; }
    static bool still_asks(Screen) { return false; }
    std::string origin_of_page(const GamePage&) const { return account_now().origin; }
    std::optional<Offer>& offer_of(Screen screen) { return screen == Screen::Downloads ? offerInDownloads_ : offerThere_; }
#endif

    // Those that are open, with the newest state.
    void list_open_games() {
        if (screen_ == Screen::Game) list_files(library_);
#ifdef RB_PSP
        if (queueGame_) list_files(*queueGame_);
#endif
    }
    void list_files(GamePage& shown) {
#ifdef RB_PSP
        list_game(shown);
#else
        const Game& game = shown.game;
        const Placement placed = place(game.rom, folders_), wanted = place(chosen(game.rom), folders_);
        const Item* queued = queued_game(shown);
        // What is in the queue can't be changed here.
        const bool choice = !queued && has_choice(placed);
        const auto out = leftOut_.find(game.rom.id);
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
        if (can_play(shown, queued)) {
            rows.push_back({.text = "Play", .kind = RowKind::Button});
            gameRows.push_back({GameRow::Play});
        }
        if (queued) {
            rows.push_back(timed_row(*queued, whole_, speeds_, speed_, stalled_));
            rows.back().text = "In your downloads";
            gameRows.push_back({GameRow::Queued});
        } else if (game.downloadable) {
            const bool onlyLicence = only_licences(wanted);
            const uint64_t licences = size_of(missing_licences(game, wanted));
            if (licences > 0 && (game.onThisPs3 || onlyLicence)) {
                rows.push_back({.text = licenceButton, .detail = size_text(licences), .kind = RowKind::Button});
                gameRows.push_back({GameRow::Licence});
            }
            if (!onlyLicence) {
                time = expected(wanted, speeds_);
                rows.push_back({.text = game.onThisPs3 ? "Download again" : "Download",
                                .detail = size_text(game.bytes),
                                .kind = RowKind::Button});
                gameRows.push_back({GameRow::Download});
            }
            if (game.onThisPs3) {
                const std::string& how = (onlyLicence ? placed : wanted).whenReady;
                if (game.otherName && game.otherName->installed)
                    note = "This game is installed on this " RB_DEVICE ". Start it from the home screen.";
                else
                    note = "This game is on this " RB_DEVICE + (game.otherName ? " as " + game.otherName->name : "") + "." + (how.empty() ? "" : " " + how);
                howIsSaid = true;
            }
            if (onlyLicence && licences == 0)
                note += std::string(note.empty() ? "" : " ") + licenceIsHere;
        } else {
            note = why_not(game.rom, wanted);
        }
        if (underGame_ && !underGame_->loaded) note = "The game couldn't be loaded. Go back and open it again.";
        const auto add_fact = [&](const char* name, const std::string& value, const std::string& hint) {
            rows.push_back({.text = name, .detail = value, .note = hint, .kind = RowKind::Fact});
            gameRows.push_back({GameRow::Fact});
        };
        add_fact("Console", game.rom.console.empty() && !underGame_ ? platform_.name : game.rom.console, "");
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
        show_game_rows(shown, std::move(rows), std::move(gameRows), std::move(note));
#endif
    }
#ifndef RB_PSP
    // gameRows: one for each row.
    void show_game_rows(GamePage& shown, std::vector<Row> rows, std::vector<GameRow> gameRows, std::string note) {
        Page& on = page(shown.screen);
        const bool any = at_row(shown);
        const GameRow before = any ? shown.rows[on.cursor] : GameRow{GameRow::Fact};
        shown.rows = std::move(gameRows);
        shown.note = std::move(note);
        // The cursor stays on its row, although others can have come or gone above it. From a button that is gone it goes to
        // what is in its place.
        if (any) {
            const auto same = std::ranges::find_if(shown.rows, [&](const GameRow& row) {
                return before.file != 0 ? row.file == before.file : row.kind == before.kind;
            });
            if (same != shown.rows.end()) on.cursor = static_cast<size_t>(same - shown.rows.begin());
            else if (before.file == 0) on.cursor = 0;
        }
        set_rows(on, std::move(rows));
    }
#endif

    // Whether the page's cursor is on a row.
    bool at_row(const GamePage& shown) const { return page_of(shown.screen).cursor < shown.rows.size(); }

    // Of those the player wants.
    static Placement missing_licences(const Game& game, Placement wanted) {
        std::erase_if(wanted.files, [&](const auto& file) {
            return !is_licence(file.second) || game.licencesHere.contains(file.first.id);
        });
        return wanted;
    }

    void download_licence() {
        Rom rom = chosen(library_.game.rom);
        const Placement wanted = missing_licences(library_.game, place(rom, folders_));
        for (RomFile& file : rom.files)
            file.leftOut = std::ranges::none_of(wanted.files, [&](const auto& other) { return other.first.id == file.id; });
        choose({std::move(rom)}, From::Licence);
    }

    void toggle_file(int file) {
        if (choiceChanged_ != 0) follow_choice();
        std::set<int>& out = leftOut_[library_.game.rom.id];
        if (out.erase(file) == 0) {
            const Placement placed = place(library_.game.rom, folders_);
            if (out.size() + 1 == placed.files.size()) {
                page(Screen::Game).message = "At least one file has to stay.";
                return;
            }
            out.insert(file);
        }
        choiceChanged_ = library_.game.rom.id;
        page(Screen::Game).message.clear();
        follow_choice();
        list_files(library_);
    }
    // The sizes of the game after toggle_file.
    void follow_choice() {
        const auto again = [this](Game& game) {
            if (game.rom.id == choiceChanged_) measure(game);
        };
        again(library_.game);
        games_.each(again);
        std::ranges::for_each(selected_, again);
        choiceChanged_ = 0;
    }

    // The first button of the page. Start does the same as that one.
    static std::optional<GameRow::Kind> button(const GamePage& shown) {
        for (const GameRow& row : shown.rows)
            if (row.kind == GameRow::Licence || row.kind == GameRow::Download) return row.kind;
        return {};
    }
    void press_button(const GamePage& shown, GameRow::Kind kind) {
        if (kind == GameRow::Play) return play(shown);
#ifdef RB_PSP
        if (kind == GameRow::Delete) return delete_shown(shown);
        if (kind == GameRow::About) return own_.push_back(std::make_unique<AboutPage>(shown.game.rom.name, shown.about.known, textLines_));
        if (kind == GameRow::Program) {
            set_program_of_game({.game = kept_key(shown)});
            return;
        }
#endif
        if (kind == GameRow::Licence) download_licence();
        if (kind == GameRow::Download) choose({chosen(shown.game.rom)}, From::GamePage);
    }

    void key_on_game(Key key) {
        const GamePage& shown = shown_game();
        const bool fromDownloads = game_is_open();
        if (fromDownloads && (key == Key::Downloads || key == Key::Back)) return open_downloads();
        if (key == Key::Downloads && (!sideMenu || !button(shown))) return open_downloads();  // on a PSP only X downloads
        if (key == Key::Back) {
            if (underGame_) return close_game_of_download(false);
            go_to(Screen::Games);
            return;
        }
        // The page of a download has this row before the server has answered.
        if (underGame_ && key == Key::Ok && at_row(shown) && shown.rows[page(shown.screen).cursor].kind == GameRow::Queued)
            if (const Item* queued = queued_game(shown)) return show_download(queued->id);
        if (is_busy(shown.screen)) return;
#ifdef RB_PSP
        if (key == Key::Select) return change_favourite(shown);
        if (key == Key::Ok && shown.pause > 0) return;
#endif
        if (key == Key::Downloads) return press_button(shown, *button(shown));
        if (!at_row(shown) || (key != Key::Ok && key != Key::Select)) return;
        const GameRow row = shown.rows[page(shown.screen).cursor];
        if (row.kind == GameRow::Choice) return toggle_file(row.file);
        if (key != Key::Ok) return;
        if (row.kind != GameRow::Queued) return press_button(shown, row.kind);
        if (fromDownloads) return open_downloads();
        if (const Item* queued = queued_game(shown)) show_download(queued->id);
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
        later([this, visit = lastVisit_ + 1, id = game.rom.id] { load_game_of_download(visit, id); });
        // Nothing throws from here until all of it is changed.
        underGame_ = UnderGame{screen_, std::move(page(Screen::Game)), std::move(library_), std::move(offerThere_), downloadsFrom_,
                               std::move(id)};
        keep_look();
        page(Screen::Game) = std::move(shown);
        library_ = {.game = std::move(game)};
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
            here = plan_batch({rom}, folders_, files_, {}, false, {}, false, nullptr, false, same_ids());
            game = Game{.rom = std::move(rom)};
            game.onThisPs3 = !here.existing.empty();
            game.otherName = other_name(here, game.rom.id);
            game.licences = licences_of(game.rom);
            game.licencesHere = licences_here(game.licences);
        }

        const std::lock_guard<Lock> guard(lock_);
        if (visit != visit_) return;
        if (gone) page(Screen::Game).message = "This game is no longer on the server.";
        else if (api != Api::Ok) show_problem(api, Screen::Game);
        if (visit != visit_) return;  // it is the page for signing in now
        if (api == Api::Ok) {
            measure(game);
            if (game.rom.console.empty()) game.rom.console = library_.game.rom.console;
            Page shown{game.rom.name, "", {}};
            page(Screen::Game) = std::move(shown);  // with the cursor on the first button
            library_.rows.clear();
            library_.game = std::move(game);  // its note stays until the rows are listed
            underGame_->loaded = true;
            freeBytes_ = here.freeBytes;
            // It finished some time ago, and its files were deleted since.
            if (finishedBefore && !library_.game.onThisPs3) arrived_.erase(item);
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
        choiceChanged_ = library_.game.rom.id;  // the player can have left out files, also of a game in the list
        UnderGame under = std::move(*underGame_);
        underGame_.reset();
        page(Screen::Game) = std::move(under.page);
        library_ = std::move(under.library);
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
        const bool again = findsGamesHere && from == From::GamePage && shown_game().game.onThisPs3;
        auto kept = std::make_shared<bool>(false);
        LeftOut first;
#ifdef RB_PSP
        if (from == From::Selection && left_.whole) {
            first.whole = true;
            if (all_selected()) first.notSelected = not_selected_text(left_.consoles, left_.unread.size());
        }
#endif
        wait_for(game_is_open() ? Screen::QueueGame : screen_, about_drive("Looking at the " RB_STORAGE, drive()),
                 [this, from, again, kept, first = std::move(first), roms = std::move(roms), origin = account_now().origin](int visit) mutable {
            const auto wanted = [&] {
                const std::lock_guard<Lock> guard(lock_);
                return screen_of(visit) || *kept;
            };
            const Account account = account_now();
            LeftOut leftOut = first;
            if (!ask_about_games(roms, visit, leftOut)) return;
            if (roms.empty()) {
                const std::lock_guard<Lock> guard(lock_);
                const std::optional<Screen> at = screen_of(visit);
                if (!at) return;
                go_to(*at);
                offer_of(*at) = Offer{.from = from, .origin = origin, .leftOut = std::move(leftOut)};
                return show_waiting_offer(true);
            }
            for (Rom& rom : roms) {
                if (!wanted()) return;
                if (!read_disc_ids(rom, account)) break;
            }
            if (!wanted()) return;
            Offer offer = look(roms, from, origin);
            offer.leftOut = std::move(leftOut);
            // For "Download again" the game is looked for once more: it can have been moved.
            Game here;
            if constexpr (findsGamesHere) here = found_again(roms.at(0), offer);
            offer.replacing = again && here.onThisPs3 && !here.hereElsewhere;
            find_room(offer);
            if (from == From::Licence) look_for_licences();  // it can have come since the page was opened
            const std::lock_guard<Lock> guard(lock_);
            const std::optional<Screen> at = screen_of(visit);
            const bool one = from == From::GamePage || from == From::Licence || (!sideMenu && roms.size() == 1);
            const bool starts = one && !needs_room(offer) && offer.clear() && !offer.remind;
            if (!at) {
                // Another page is open now. It stays, and a question waits until the player is in Downloads.
                const Account now = account_now();
                if (!*kept || !has_menu() || now.origin != origin || now.token != account.token) return;
                if (starts) return start(offer, {});
                kept_.push_back(std::move(offer));
                return show_waiting_offer(true);
            }
            go_to(*at);
            freeBytes_ = offer.keep.freeBytes;
            if (from == From::Licence && !offer.keep.unsupported.empty()) {
                page(*at).message = licenceIsHere;
                return;
            }
            if (findsGamesHere && from == From::GamePage && !offer.replacing && !offer.keep.existing.empty()) {
                // It has come since the page was opened. Now its button says so.
                GamePage& shown = game_page_of(*at);
                shown.game.rom = std::move(here.rom);  // with the ids that were read, so that a later look finds it too
                take_place(shown.game, here);
                list_files(shown);
                page(*at).message = "This game is already on this " RB_DEVICE ".";
                return;
            }
            if (starts) return start(offer, *at);
            offer_of(*at) = std::move(offer);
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
    // Where it is, from the same game after a look.
    static void take_place(Game& game, const Game& now) {
        game.onThisPs3 = now.onThisPs3;
        game.herePath = now.herePath;
        game.hereBytes = now.hereBytes;
        game.hereElsewhere = now.hereElsewhere;
        game.hereAsZip = now.hereAsZip;
        game.zipDiffers = now.zipDiffers;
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
        const Screen on = open_screen();
        if (on == Screen::Downloads && !offerInDownloads_ && !kept_.empty()) {
            offerInDownloads_ = std::move(kept_.front());
            kept_.erase(kept_.begin());
        }
        std::optional<Offer>& waiting = offer_of(on);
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
        const std::vector<std::string> unread = names_of(offer.leftOut.unread);
        std::ranges::move(left_out_rows(unread, offer.leftOut.gone), std::back_inserter(rows));
        shown.message = left_out_text(unread, offer.leftOut.gone, offer.leftOut.notSelected);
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
            rows.push_back({.text = offer.keep.otherNames.empty() ? "Replace the games that are already on this " RB_DEVICE
                                                                 : "Download again what is already on this " RB_DEVICE,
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
                return started(offer, open_screen());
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

    // at: the page that it was asked for on, or nothing when the player has left that since.
    void start(Offer& offer, std::optional<Screen> at) {
        add_to_queue(offer);
        started(offer, at);
    }
    void add_to_queue(Offer& offer) {
        std::vector<Item> items = offer.plan().start;
        offer.added.reserve(offer.added.size() + items.size());
        std::set<std::string> added(offer.added.begin(), offer.added.end());
        resume_if_nothing_waits();
        for (Item& item : items) {
            if (added.contains(item.id)) continue;
            item.origin = offer.origin;  // so that the queue doesn't have to ask for the account
            std::string id = item.id;
            std::vector<Item> one;
            one.push_back(std::move(item));
            queue_.add(std::move(one));
            offer.added.push_back(std::move(id));  // has its room already, so it can't throw
            added.insert(offer.added.back());
        }
    }
    void started(const Offer& offer, std::optional<Screen> at) {
        if (offer.remind) later([this] { files_.write_atomic(remindedPath_, "1\n"); });
        // Those that couldn't be checked stay for another try.
        if (offer.from == From::Selection) {
            std::set<int> unread;
            for (const Rom& rom : offer.leftOut.unread) unread.insert(rom.id);
            std::erase_if(selected_, [&](const Game& game) { return !unread.contains(game.rom.id); });
        }
        // What waited for Downloads is asked there, and that page stays with its way back.
        if (at && *at != Screen::Downloads && offer.from != From::Retry && top() == *at && !in_menu()) open_downloads();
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
        [[maybe_unused]] bool newlyPlaced = false;
        for (const Item& item : items) {
            if (item.state != State::Ready) continue;
            if (std::ranges::none_of(items_, [&](const Item& was) {
                    return was.id == item.id && was.state == State::Ready;
                })) {
                if (item.origin == origin) arrived_.insert(item.id);  // of only a licence, this is no game's id
#ifdef RB_PSP
                std::ranges::move(disc_ids_of(item), std::back_inserter(newDiscIds_));
                newlyPlaced = true;
                if (item.origin == origin && origin == my_.origin) my_.fresh.push_back(rom_of(item));
                if (my_.gaveUp) seek_own_games();
                if (item.origin == origin && local_.used()) looks_.newHere.push_back(rom_of(item));
#endif
                spaceWanted_ = ps3gbaLook_ = ps3gbaGo_ = true;
                lookAgain = lookAgain || findsGamesHere || item.rom.platformSlug == "ps3";
            }
        }
#ifdef RB_PSP
        if (newlyPlaced) std::ranges::move(queue_.placed(), std::back_inserter(newPlaced_));
        hear_of_deleted();
#endif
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
            if (!arrived_.contains(std::to_string(game.rom.id))) return;
            game.onThisPs3 = true;
            game.otherName.reset();  // now it has its own name
        };
        games_.each(mark);
        mark(library_.game);
#ifdef RB_PSP
        std::ranges::for_each(selected_, mark);
        if (queueGame_ && queueGame_->origin == origin) mark(queueGame_->game);
#endif
        if (choiceChanged_ != 0) follow_choice();
        list_open_games();
        update_options();
#ifdef RB_PSP
        update_covers();
        want_space();
        choose_continue();
        if (packCover_ && (any_going() || all_ended())) list_settings();
#endif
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
#ifdef RB_PSP
        key_on_tab_downloads(key);
#else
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
#endif
    }

#ifndef RB_PSP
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
#endif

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
                // One with another name isn't in its way.
                const bool free = offer->keep.existing.empty() || !offer->keep.otherNames.empty();
                if (same_files(now, item.place, findsGamesHere) && (item.replace || free)) offer.reset();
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
            } else if (offer->clear() && !needs_room(*offer)) start(*offer, Screen::Downloads);
            else if (!offer_ || offer_->from != From::Retry) offerInDownloads_ = std::move(offer);
            show_waiting_offer(true);
            refresh();
        });
        page(Screen::Downloads).message = std::move(message);
        if (!sideMenu) refresh();  // there is one row less below it
    }

    // ---- Making room. Its page is in room_page.hpp; here is what joins it to the queue, the drive and the server. What both
    // consoles do is first; the rest is different, because a PSP looks at its games at other times too.

    // The one that is nearest to the top.
    template <typename Kind>
    Kind* own_page() const {
        for (auto own = own_.rbegin(); own != own_.rend(); ++own)
            if (auto* found = dynamic_cast<Kind*>(own->get())) return found;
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
#ifdef RB_PSP
        serverCheck_.ask_placed([this](int rom, const Installed& game) { return has_placed(rom, game); });
#endif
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
        for (Item& item : items) item.rom.console = console_of(item.rom);
    }

    void finish_view(View& view, Screen screen) const {
        const std::string free = freeBytes_ > 0 ? size_text(freeBytes_) + " free" : "";
        view.detail = view.detail.empty() ? page_of(screen).detail : view.detail;
        if (screen == Screen::Home || screen == Screen::Settings || screen == Screen::Summary) view.detail = free;
        if (screen == Screen::Own && own_page<FirstFoldersPage>()) view.detail = free;
        if (screen == Screen::Game) view.detail = short_console(library_.game.rom.console.empty() ? platform_.name : library_.game.rom.console);
        if (screen == Screen::QueueGame) view.detail = short_console(console_of(queueGame_->game.rom));
        if (screen == Screen::Games) view.title = short_console(view.title);
        if (screen == Screen::Game || screen == Screen::QueueGame) {
            const Page& page = page_of(screen);
            const size_t first = page.cursor - std::min(page.cursor, rowsAround), end = std::min(page.cursor + rowsAround + 1, page.rows.size());
            view.rows.assign(page.rows.begin() + static_cast<std::ptrdiff_t>(first), page.rows.begin() + static_cast<std::ptrdiff_t>(end));
            view.first = static_cast<int>(first);
            view.cursor = page.cursor < end && takes_cursor(page.rows[page.cursor]) ? static_cast<int>(page.cursor - first) : -1;
        }
        for (Tile& tile : view.tiles) tile.name = short_console(tile.name);
        if (screen == Screen::Downloads) {
            view.detail = downloads_text(items_, progress());
            const bool nothing = items_.empty() && held_.empty() && !changes_are_lost();
            view.warns = !nothing && !view.message.empty() && page_of(screen).message.empty();
        }
        if (screen == Screen::Own) view.warns = own_.back()->warns();
        view.working = to_go(items_) > 0 ? queue_.line() != Line::SignedOut : covers_go_on();
#ifdef RB_PSP
        view.working = view.working || updating();
#endif
        view.asks = screen == Screen::Question;
        if (screen == Screen::Settings && networkName_)
            for (Row& row : view.rows)
                if (row.text == networkText) row.detail = networkName_();
#ifdef RB_PSP
        if (screen == Screen::Settings && updater_.on())
            for (Row& row : view.rows)
                if (row.text == updatesText) row.detail = update_state(updater_.state());
#endif
    }

    // The shell shows its battery on Downloads.
    std::string tab_bar(Screen screen) const {
        switch (screen) {
            case Screen::Address:
            case Screen::Pairing: return any_unfinished() ? "Your downloads are kept and go on after pairing." : "";
            case Screen::Home:
            case Screen::Continue: {
                const Console* console = console_at_cursor();
                if (console && !console->why.empty()) return console->why;
                const size_t left = to_go(items_);
                if (left > 0 && !held_.empty()) return held_;
                if (std::string text = unsaved_text(); !text.empty()) return text;
                if (left == 0 && !copyNote_.empty()) return copyNote_;
                if (left == 0) {
                    std::string text = all_left_text();
                    if (text.empty()) text = update_note();
                    // Its tile has little room for it.
                    return text.empty() && homeRow_.has(homeCursor_) && homeRow_.at(homeCursor_) == HomeTile::Continue ? continue_->name : text;
                }
                return std::to_string(left) + (left == 1 ? " download left" : " downloads left");
            }
            case Screen::Games:
            case Screen::Sort: {
                uint64_t bytes = 0;
                for (const Game& game : selected_) bytes += game.bytes;
                if (std::string text = unsaved_text(); selected_.empty() && !text.empty()) return text;
                if (selected_.empty()) return games_.total() > 0 && walking() != Walking::No ? walk_text() : my_games() ? "" : copyNote_;
                return selection_text(selected_.size(), bytes, {});
            }
            case Screen::Game:
            case Screen::QueueGame: return freeBytes_ > 0 ? size_text(freeBytes_) + " free" : "";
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
            case Screen::Continue:
                if (continued_->starts) break;
                if (continued_->busy) {
                    add(Key::Back, "Back");
                    break;
                }
                [[fallthrough]];
            case Screen::Home:
                if (homeRow_.has(homeCursor_)) add(Key::Ok, homeRow_.at(homeCursor_) == HomeTile::Continue ? "Play" : "Open");
                if (console_at_cursor() && console_at_cursor()->why.empty()) add(Key::Ok, "Open");
                if (!busy_ && shown_consoles() == 0) add(Key::Select, "Try again");
                if (shown_consoles() > 0) add(Key::Search, "Search all");
                add(Key::NextTab, "Menu");
                add(Key::Downloads, "Downloads");
                break;
            case Screen::Games:
                if (games_.at(games_.cursor())) {
                    add(Key::Ok, "Open");
                    if (!is_own(games_.at(games_.cursor())->rom)) add(Key::Select, "Select");
                } else {
                    const auto [ok, square] = without_games();
                    if (ok != Without::Nothing) add(Key::Ok, ok == Without::TryAgain ? "Try again" : "Clear filters");
                    if (square != Without::Nothing) add(Key::Select, "Clear filters");
                }
                if (!selected_.empty()) add(Key::Downloads, any_ticked_here() ? "Download or delete" : "Download");
                if (collection_open() && games_.ordered() && games_.total() > 0) add(Key::Sort, all_selected() ? "Select none" : "Select all");
                add(Key::Search, search_.empty() ? "Search" : "New search");
                if (!games_.letters().empty()) add(Key::NextLetter, "Letter");
                add(Key::Back, "Back");
                add(Key::ChangeView, asList_.value ? "Covers" : "List");
                if (!collection_open()) add(Key::Sort, all_consoles() ? "Sort" : "Filter");
                if (games_.total() > shape().page()) add(Key::Next, "Page");
                if (selected_.empty()) add(Key::Downloads, "Downloads");
                break;
            case Screen::Game:
            case Screen::QueueGame:
                if (const GamePage& shown = game_page_of(screen); at_row(shown)) {
                    const GameRow::Kind kind = shown.rows[page.cursor].kind;
                    if (kind == GameRow::Play) add(Key::Ok, "Play");
                    if (kind == GameRow::Queued) add(Key::Ok, "Open Downloads");
                    if (kind == GameRow::Program) add(Key::Ok, "Take back");
                    if (kind == GameRow::About) add(Key::Ok, "About");
                    if (kind == GameRow::Delete) add(Key::Ok, "Delete from this " RB_DEVICE);
                    if (kind == GameRow::Download) add(Key::Ok, shown.game.onThisPs3 ? "Download again" : "Download");
                }
                if (page.rows.size() > 1) add(Key::Next, "Page");  // the layout leaves it out when all of them are drawn
                add(Key::Back, "Back");
                if (can_be_favourite(game_page_of(screen))) add(Key::Select, is_marked(game_page_of(screen)) ? "Remove favourite" : "Favourite");
                add(Key::Downloads, "Downloads");
                break;
            case Screen::Downloads:
                if (page.cursor < items_.size()) {
                    const Item& item = items_[page.cursor];
                    if (item.state == State::Ready) {
                        add(Key::Ok, "Game page");
                        add(Key::Select, "Options");
                    } else {
                        add(Key::Ok, "Options");
                    }
                    if (unfinished(item)) add(Key::Select, item.state == State::Paused ? "Resume" : "Pause");
                    if (can_go_to_top(item)) add(Key::Search, "To the top");
                }
                if (std::ranges::contains(items_, State::Ready, &Item::state)) add(Key::ChangeView, "Clear finished");
                add(Key::NextTab, "Menu");
                add(Key::Back, downloads_go_back() ? "Back" : "Home");
                break;
            case Screen::Settings:
                if (on_setting(disconnectText)) add(Key::Ok, "Choose");
                else if (on_setting(coversText) || on_setting(playText) || on_setting(updatesText)) add(Key::Ok, "Open");
                else if (page.cursor < page.rows.size()) add(Key::Ok, "Change");
                add(Key::NextTab, "Menu");
                add(Key::Back, "Home");
                add(Key::Downloads, "Downloads");
                break;
            case Screen::Own:
                keys = own_.back()->keys();
                if (own_.back()->can_close() && !std::ranges::contains(keys, Key::Back, &std::pair<Key, std::string>::first)) add(Key::Back, "Back");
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
    // For jobs. Whether a game that a look with this didn't find isn't there.
    bool saw_all(const Stick* stick) const { return !stick || stickScanned_; }
    // For jobs, after a look at the stick. plan: what that found.
    void find_on_stick(Game& game, const Stick* stick, const BatchPlan& plan) const {
        const Installed* found = stick && game.onThisPs3 ? stick->find(game.rom) : nullptr;
        game.herePath = found ? found->path : "";
        const auto zip = plan.onlyZip.find(game.rom.id);
        game.hereAsZip = zip != plan.onlyZip.end() && can_start(game.rom.platformSlug);
        game.hereBytes = found ? found->bytes : game.hereAsZip ? zip->second.bytes : 0;
        game.zipDiffers = game.hereAsZip && zip->second.bytes > 0 && zip->second.bytes != zip->second.served;
        game.hereElsewhere = found ? is_elsewhere(*found, place(game.rom, folders_)) : plan.otherEnding.contains(game.rom.id);
    }

    void move_in_game(Screen screen, Key key) {
        Page& on = page(screen);
        const size_t before = on.cursor;
        move_on_game_page(on, key);
        game_page_of(screen).moved = true;
        if (on.cursor != before) game_page_of(screen).pause = 0;  // the player has seen it
    }

    void list_game(GamePage& shown) {
        std::vector<Row> rows;
        std::vector<GameRow> gameRows;
        const Item* queued = queued_game(shown);
        const bool own = queueGame_ && &shown == &*queueGame_;
        const bool offered = !own || queueGame_->says.offered();
        const PlayChoices::OfGame* const set = needs_program(shown.game.rom.platformSlug) ? playChoices_.of_game(kept_key(shown), shown.game.rom.platformSlug) : nullptr;
        const std::string program = set ? set->name : "";
        if (is_own(shown.game.rom)) own_game_page(shown.game, can_play(shown, nullptr), program, rows, gameRows);
        else game_page(shown.game, place(shown.game.rom, folders_), queued, progress(), expected_speed(), offered, can_play(shown, queued),
                  deleting_.has(shown.game.rom.id, origin_of_page(shown)), program, shown.about.known.any(), rows, gameRows);
        Page& on = page(shown.screen);
        const KeptCursor kept = keep_cursor(shown.rows, on.cursor, shown.moved, gameRows);
        std::string note = own ? missing_text(queueGame_->says, queueGame_->origin) : "";
        // From here on nothing needs memory: what the page shows and what its rows do have to belong together.
        // A press that was meant for what was there until a moment ago does nothing, for 1 to 2 seconds.
        if (kept.other) shown.pause = 2;
        shown.rows = std::move(gameRows);
        shown.note = std::move(note);
        on.cursor = kept.row;
        set_rows(on, std::move(rows));
    }

    // ---- RomM's collections, see collections.hpp

    // chosen: the one that the player comes back from. Else the server is asked again, while those that are known are there already.
    void open_collections(std::optional<CollectionId> chosen) {
        if (!chosen) collections_.ask_again();
        auto shown = std::make_unique<CollectionsPage>([this](const Collection& one) {
            Platform all{.id = 0, .slug = "", .name = one.name, .romCount = 0};
            Source source{Source::Collection, one.id, one.made};
            close_all_own();
            show_games(std::move(all), "", std::move(source));
        });
        shown->fill(collections_.all(), chosen, "");
        own_.push_back(std::move(shown));
    }
    // For the Jobs thread, locks. False when there is nothing to do.
    bool next_collections() {
        const Account account = account_now();
        Collections::Step step;
        {
            const std::lock_guard<Lock> guard(lock_);
            const uint64_t now = seconds_();
            if (account.token.empty() || myGamesWait_ || !held_.empty()) return false;
            step = collections_.next(now);
            if (step == Collections::Step::None) return false;
            if (step == Collections::Step::Ask && (!consolesKnown_ || consolesFromCopy_ || server_is_silent())) return false;
            collections_.tried(step, now);
            if (step == Collections::Step::Show) show_collections();
        }
        if (step == Collections::Step::Look) look_for_collections(account);
        if (step == Collections::Step::Ask) ask_for_collections(account);
        if (step == Collections::Step::Save) save_collections(account);
        return true;
    }
    void look_for_collections(const Account& account) {
        std::vector<Collection> found;
        const bool sure = lists_.collections(account.origin, found) || on_own_drive();
        const std::lock_guard<Lock> guard(lock_);
        if (account.token != account_now().token || (!sure && (!consolesKnown_ || consolesFromCopy_))) return;  // else the server has them
        collections_.looked(std::move(found));
        show_collections();
    }
    void ask_for_collections(const Account& account) {
        std::vector<Collection> found;
        bool notAllowed = false, cut = false;
        const Api api = Romm(*jobsHttp_, account).collections(found, &notAllowed, &cut);
        // Another failure says nothing, and nothing changes. When the whole sign-in is refused, the consoles tell the player.
        if (api != Api::Ok && !notAllowed) {
            if (api == Api::BadReply && log_) log_("FAIL RomM's answer about the collections can't be used", 0);
            const std::lock_guard<Lock> guard(lock_);
            if (api == Api::BadReply && account.token == account_now().token) collections_.of_no_use();
            return;
        }
        const std::lock_guard<Lock> guard(lock_);
        if (account.token != account_now().token) return;
        if (notAllowed) collections_.refuse();
        else collections_.answered(std::move(found), cut);
        show_collections();
    }
    void save_collections(const Account& account) {
        std::vector<Collection> now;
        bool drops = false, unsaved = false, cut = false, save = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            now = collections_.all();
            drops = collections_.drops();
            unsaved = collections_.unsaved();
            cut = collections_.cut();
            save = listsHalf_.save.value && !collections_.refused();
        }
        if (drops && !drop_collections(account.origin)) return;
        const bool done = unsaved && delete_lists(account, [&] { return lists_.keep_collections(account.origin, now, cut, save); });
        const std::lock_guard<Lock> guard(lock_);
        if (account.token == account_now().token) collections_.saved(done);
    }
    // For the Jobs thread: what is kept of all collections of this server. False when something can be left.
    bool drop_collections(const std::string& origin) noexcept {
        try {
            return delete_lists(account_now(), [&] { return lists_.keep_collections(origin, {}, false, false); });
        } catch (const std::exception&) {
            return false;
        }
    }
    // Also when nothing new is to be saved.
    template <typename Delete>
    bool delete_lists(const Account& account, const Delete& deletes) {
        const Saving saving(*this, account, savesList_, true);
        if (!saving || !on_own_drive()) return false;
        const bool done = deletes();
        const uint64_t used = lists_.used();
        const std::lock_guard<Lock> guard(lock_);
        if (listsHalf_.used) listsHalf_.used = used;
        return done;
    }
    // Needs lock_ held. When it throws, it is done again a moment later, and until then no page has what isn't there any more.
    void show_collections() {
        close_lost_collection();
        show_own_tiles();
        CollectionsPage* const shown = own_page<CollectionsPage>();
        try {
            if (shown) shown->fill(collections_.all(), {}, collections_.refused() ? notAllowedText : "");
            if (place_ == MenuPlace::Settings) list_settings();
        } catch (...) {
            if (shown) shown->forget();
            throw;
        }
        collections_.shown();
    }
    static constexpr const char notAllowedText[] = "This PSP may not see your collections any more. Pair again to see them.";

    // Locks.
    void ask_for_collections_again() {
        const std::lock_guard<Lock> guard(lock_);
        collections_.ask_again();
    }

    // The next ones need lock_ held.

    // Another order than the one before is another version of the collection: what was selected or asked for in that one doesn't count.
    void take_collection(RomOrder order, std::vector<Game> more) {
        const std::pair now(order.ids.size(), sum_of({reinterpret_cast<const char*>(order.ids.data()), order.ids.size() * sizeof(int)}));
        const bool other = orderSeen_ && orderSeen_ != now;
        std::string note = other && (!selected_.empty() || (busy_ && screen_ == Screen::Games)) ? "The collection has changed. Select the games again." : "";
        // One that was found by a search, before this was here.
        const bool first = !orderSeen_ && !selected_.empty();
        std::vector<int> ids;
        if (first) ids = order.ids;
        games_.order(std::move(order), std::move(more));
        // Nothing throws from here.
        orderSeen_ = now;
        if (other) drop_selection();
        if (!note.empty()) page(Screen::Games).message = std::move(note);
        std::ranges::sort(ids);
        if (first) std::erase_if(selected_, [&](const Game& game) { return !std::ranges::binary_search(ids, game.rom.id); });
    }
    // Also what the player is asked about it, and what a job does with it.
    void drop_selection() noexcept {
        selected_.clear();
        left_ = {};
        const bool onTop = open_screen() == Screen::Games;
        if (screen_ == Screen::Games) go_to(Screen::Games);
        if (onTop) close_what_is_asked();
    }
    // Over the open list or its game. A question with one answer only tells the player something.
    void close_what_is_asked() noexcept {
        if (answers_.size() > 1) {
            answers_.clear();
            afterQuestion_ = nullptr;  // of the visit before
        }
        close_all_own();
        offer_.reset();
    }
    // The open one is gone, is another one now, or may not be seen any more.
    void close_lost_collection() {
        if (!list_open() || !collection_open() || !collections_.lost(source_.collection, source_.made)) return;
        const bool refused = collections_.refused();
        if (open_screen() == screen_) {
            keyboard_.reset();
            close_what_is_asked();
        }
        close_library();
        go_to(Screen::Home);
        try_icons_again();
        page(Screen::Home).message = refused ? notAllowedText : "This collection isn't in RomM any more.";
    }

    // Whether there is nothing left to select in the open collection.
    bool all_selected() const {
        return collection_open() && !selected_.empty() && selected_.size() + left_.consoles + left_.unread.size() >= static_cast<size_t>(std::max(games_.total(), 0));
    }
    // Of a collection: all games that this PSP can use, or none when all of them are selected.
    void select_all() {
        if (busy_ || !games_.ordered() || games_.total() <= 0) return;
        if (all_selected()) {
            page(Screen::Games).message.clear();
            left_ = {};
            return selected_.clear();
        }
        const std::vector<int>& ids = games_.ids();
        wait_for(Screen::Games, selecting_text(0, ids.size()), [this, ids, list = open_list()](int visit) { select_these(ids, list, visit); });
    }
    static std::string selecting_text(size_t done, size_t all) { return "Selecting the games: " + std::to_string(done) + " of " + games_text(all); }
    // For the Jobs thread, locks. Nothing is selected when the player goes back meanwhile, or when the server can't give a game that isn't
    // saved.
    void select_these(const std::vector<int>& ids, const ListOf& list, int visit) {
        const Account account = account_now();
        const auto goes_on = [&] { return is_current(visit) && !stop_; };
        Romm romm(*jobsHttp_, account);
        while (!stop_ && lists_.read_on(account.origin, list)) {}
        std::vector<Game> chosen;
        chosen.reserve(ids.size());
        LeftUnselected left{.whole = true};
        for (size_t at = 0; at < ids.size(); at += static_cast<size_t>(GameList::perLoad)) {
            if (!goes_on()) return;
            const std::vector<int> some(ids.begin() + static_cast<std::ptrdiff_t>(at),
                                        ids.begin() + static_cast<std::ptrdiff_t>(std::min(at + static_cast<size_t>(GameList::perLoad), ids.size())));
            std::vector<Rom> roms, loaded;
            std::vector<int> unsaved;
            std::vector<std::optional<Rom>> saved = lists_.games(account.origin, list, some);
            for (size_t i = 0; i < some.size(); ++i) {
                if (saved[i]) roms.push_back(std::move(*saved[i]));
                else unsaved.push_back(some[i]);
            }
            const std::optional<Api> api = read_these(romm, unsaved, goes_on, loaded);
            if (!api) return;
            if (*api != Api::Ok) {
                const std::lock_guard<Lock> guard(lock_);
                if (visit != visit_) return;
                go_to(Screen::Games);
                if (*api == Api::SignedOut) return show_problem(*api, Screen::Games);
                page(Screen::Games).message = "The games couldn't be selected. " + problem_text(*api, account.origin);
                return;
            }
            if (!goes_on()) return;
            save_seen_games(account, list, loaded);
            std::ranges::move(loaded, std::back_inserter(roms));
            for (const int id : some)
                if (!std::ranges::contains(roms, id, &Rom::id)) left.unread.push_back(id);
            left.consoles += std::erase_if(roms, [](const Rom& rom) {
                std::string why;
                return !supported(rom.platformSlug, why);
            });
            Looked looked = look_for(roms, account.origin, true);
            const std::lock_guard<Lock> guard(lock_);
            if (visit != visit_ || stop_) return;
            for (Rom& rom : roms) {
                const int id = rom.id;
                Game game = as_game(std::move(rom));
                if (looked.there) looked.tell(game, id);
                chosen.push_back(std::move(game));
            }
            page(Screen::Games).message = selecting_text(at + some.size(), ids.size());
        }
        const std::lock_guard<Lock> guard(lock_);
        if (visit != visit_) return;
        go_to(Screen::Games);
        page(Screen::Games).message = not_selected_text(left.consoles, left.unread.size());
        selected_ = std::move(chosen);
        left_ = std::move(left);
    }

    // ---- "About" of the game whose page is open, see about.hpp. Its page shows what the copy has, and then what the server says.

    // Needs lock_ held. The page with this visit, also below a question; for 0 the one that is open. Null without one.
    GamePage* page_with_about(int visit) {
        GamePage* const top = queueGame_ ? &*queueGame_ : screen_ == Screen::Game ? &library_ : nullptr;
        if (visit == 0 || (top && top->about.visit == visit)) return top;
        return library_.about.visit == visit ? &library_ : nullptr;
    }
    // Needs lock_ held.
    void show_about(GamePage& shown, RomAbout about) {
        const bool other = about.any() != shown.about.known.any();
        std::swap(shown.about.known, about);
        if (!other) return;
        try {
            list_game(shown);
        } catch (...) {
            std::swap(shown.about.known, about);  // it is shown the next time
            throw;
        }
    }
    static constexpr uint64_t aboutPause = 60;  // seconds, after the server gave no answer
    bool next_about() {
        enum { Look, Ask, Save } step;
        int visit = 0;
        Rom rom{};
        std::string origin;
        Account account;
        RomAbout known;
        {
            const std::lock_guard<Lock> guard(lock_);
            GamePage* const shown = textLines_ && held_.empty() ? page_with_about(0) : nullptr;
            if (!shown || shown->game.rom.id <= 0) return false;
            GamePage::About& about = shown->about;
            const uint64_t now = seconds_();
            const auto comes = [&](uint64_t time) { return now >= time || time > now + aboutPause; };  // also after the clock was set
            origin = origin_of_page(*shown);
            account = account_now();
            if (!about.looked && comes(about.look)) step = Look;
            else if (!about.asked && comes(about.ask) && origin == account.origin && !account.token.empty() && !server_is_silent()) step = Ask;
            else if (about.unsaved && comes(about.save)) step = Save;
            else return false;
            // What fails, or needs more memory than there is, isn't done again at once.
            (step == Look ? about.look : step == Ask ? about.ask : about.save) = now + (step == Ask ? aboutPause : walkSeconds);
            if (about.visit == 0) about.visit = ++aboutVisits_;
            visit = about.visit;
            const Rom& open = shown->game.rom;
            rom = {.id = open.id, .name = "", .platformSlug = open.platformSlug, .cover = "", .files = {}, .fsName = open.fsName};
            if (step == Save) known = about.known;
        }
        if (step == Look) look_for_about(visit, origin, rom);
        else if (step == Ask) ask_about(visit, account, rom);
        else save_about(visit, account, rom, known);
        return true;
    }
    void look_for_about(int visit, const std::string& origin, const Rom& rom) {
        RomAbout found;
        bool there = on_own_drive();
        const bool known = there && lists_.about(origin, rom, found);
        there = known || (there && on_own_drive());
        const std::lock_guard<Lock> guard(lock_);
        GamePage* const shown = page_with_about(visit);
        if (!shown || !there) return;
        if (known && !shown->about.asked) show_about(*shown, std::move(found));
        shown->about.looked = true;
    }
    void ask_about(int visit, const Account& account, const Rom& rom) {
        RomAbout found;
        bool gone = false;
        const Api api = Romm(*jobsHttp_, account).about(rom, found, gone);
        const std::lock_guard<Lock> guard(lock_);
        GamePage* const shown = page_with_about(visit);
        if (!shown || account.token != account_now().token) return;
        if (api == Api::SignedOut) return after_question([this] { sign_in_again(); });
        if (api != Api::Ok || gone) {  // the copy is all there is
            shown->about.asked = api == Api::Ok || api == Api::BadReply;  // that one would come again
            return;
        }
        const bool differs = !shown->about.looked || found != shown->about.known;
        show_about(*shown, std::move(found));
        shown->about.asked = true;
        shown->about.unsaved = differs;
    }
    void save_about(int visit, const Account& account, const Rom& rom, const RomAbout& known) {
        const bool done = !saves_lists() || (on_own_drive() && save_seen([&] { return lists_.save_about(account.origin, rom, known); }, account));
        const std::lock_guard<Lock> guard(lock_);
        if (GamePage* const shown = page_with_about(visit); shown && done) shown->about.unsaved = false;
    }

    // ---- Play, see play.hpp. The app only says what it wants to start: the shell ends the app and does it.

    // Only a game that is wholly here, or its zip.
    bool can_play(const GamePage& shown, const Item* queued) const {
        return startsGames_ && !queued && shown.game.is_here() && can_start(shown.game.rom.platformSlug) &&
               !deleting_.has(shown.game.rom.id, origin_of_page(shown));
    }
    // Does `job` on the Jobs thread, and then `done` with what it gave, on the same page. Not when the drive was out or the player has
    // gone on.
    template <typename Job, typename Done>
    void look_for_play(Screen screen, Job job, Done done) {
        wait_for(screen, about_drive("Looking at the " RB_STORAGE, drive()), [this, job = std::move(job), done = std::move(done)](int visit) {
            bool there = drive_is_there();  // without it every file seems to exist
            const auto found = [&] {
                try {
                    return job();
                } catch (const std::exception&) {
                    const std::lock_guard<Lock> guard(lock_);
                    if (screen_of(visit)) throw;
                    return decltype(job())();  // the player has gone on, perhaps to another game, and that one hasn't failed
                }
            }();
            there = there && drive_is_there();
            const std::lock_guard<Lock> guard(lock_);
            const std::optional<Screen> at = screen_of(visit);
            if (!at) return;
            go_to(*at);
            // What the server said meanwhile was dropped, because this was another visit.
            if (*at == Screen::QueueGame && queueGame_->says.stage == ServerSays::Asking)
                later([this, now = queueGame_->visit] { learn_about_queue_game(now); });
            if (!there) page(*at).message = about_drive("The " RB_STORAGE " can't be read now.", drive());
            else if (top() == *at) done(*at, found);
        }, true);
    }
    void play(const GamePage& shown) {
        if (std::string why = updater_.start_waits(); !why.empty()) {
            page(shown.screen).message = std::move(why);
            return;
        }
        const auto find = [this, rom = shown.game.rom, placed = place(shown.game.rom, folders_), path = shown.game.herePath, own = shown.game.ownFile] {
            if (!own.empty()) return find_own_file(files_, own);
            if (!stickScanned_ && stick_for_psp({rom})) {
                // Where it was before is mostly enough, and to look through all of the stick takes long.
                Stick one(files_);
                if (!path.empty()) one.look_at(path);
                if (GameFiles found = find_game_files(files_, rom, placed, one.find(rom)); !found.files.empty()) return found;
            }
            stickWaits_ = false;
            const Stick* stick = stick_for({rom}, false);
            GameFiles found = find_game_files(files_, rom, placed, stick ? stick->find(rom) : nullptr);
            if (found.files.empty() && stickWaits_) found.problem = notFoundInUpdate;
            return found;
        };
        // From Home it is another file when its size is another one: a page was opened after a look at the stick, but there the PSP can have
        // slept since. An EBOOT is known by the size of its whole folder, which isn't looked at here.
        const GameFile known{shown.game.herePath, shown.screen == Screen::Continue ? shown.game.hereBytes : 0};
        const auto look = [this, find, known] {
            GameFiles found = find();
            if (known.bytes > 0 && found.files.size() == 1 && same_name(found.files[0].path, known.path) && found.files[0].bytes != known.bytes)
                found = {.files = {}, .problem = changed_text(files_, known)};
            return found;
        };
        look_for_play(shown.screen, look, [this, rom = shown.game.rom](Screen at, const GameFiles& found) {
            if (found.files.empty() && found.problem == notFoundInUpdate) {
                page(at).message = notFoundInUpdate;
            } else if (found.files.empty()) {
                say_it_is_gone(at, rom, found.problem);
            } else if (const GameFile* const file = at == Screen::Continue ? same_file(rom.files.size() <= 1, found.files, continued_->file) : found.files.size() == 1 ? &found.files[0] : nullptr) {
                choose_program(at, rom, *file);
            } else {
                own_.push_back(std::make_unique<PlayPage>(rom.name, found.files, [this, at, rom](const GameFile& file) {
                    close_own();
                    if (open_screen() == at) choose_program(at, rom, file);
                }));
            }
        });
    }
    // Needs lock_ held.
    std::string program_for(const std::string& game, const std::string& slug) const {
        const PlayChoices::OfGame* const own = playChoices_.of_game(game, slug);
        return own ? own->id : playChoices_.of(slug);
    }
    // The one of the setting, or the only one. Else the player says which.
    void choose_program(Screen screen, const Rom& rom, const GameFile& file) {
        if (!needs_program(rom.platformSlug)) return prepare_start(screen, rom, file, {});
        // "Continue" takes the one of the last time, whatever the setting says since.
        const std::string last = screen == Screen::Continue ? continued_->program : "";
        const std::string game = kept_key(game_page_of(screen));
        const auto look = [this, rom, file, last, game] {
            load_play_choices();
            std::string set = last;
            if (set.empty()) {
                const std::lock_guard<Lock> guard(lock_);
                set = program_for(game, rom.platformSlug);
            }
            return find_programs(files_, coreInfos_, rom, file, set);
        };
        look_for_play(screen, look, [this, rom, file, last, game](Screen at, const Programs& found) {
            const std::string set = last.empty() ? program_for(game, rom.platformSlug) : last;
            const auto chosen = std::ranges::find(found.programs, set, &Program::id);
            if (found.programs.empty()) {
                page(at).message = found.problem;
            } else if (chosen != found.programs.end()) {
                prepare_start(at, rom, file, *chosen);
            } else if (set.empty() && found.programs.size() == 1 && !found.programs[0].risky) {
                prepare_start(at, rom, file, found.programs[0]);
            } else {
                own_.push_back(std::make_unique<PlayWithPage>(rom.name, found, set, [this, at, rom, file, game](const Program& program, PlayWithPage::For what) {
                    close_own();
                    if (open_screen() != at) return;
                    if (what == PlayWithPage::For::Game) {
                        // The game doesn't start, so that the player sees why.
                        if (std::string why = set_program_of_game({game, program.id, program.name, rom.platformSlug}); !why.empty()) {
                            page(at).message = std::move(why);
                            return;
                        }
                    }
                    if (what == PlayWithPage::For::Console) {
                        set_program(rom.platformSlug, program.id);
                        set_program_of_game({.game = game});  // else that one would still come first
                    }
                    prepare_start(at, rom, file, program);
                }));
            }
        });
    }
    void prepare_start(Screen screen, const Rom& rom, const GameFile& file, const std::optional<Program>& program) {
        look_for_play(screen, [this, rom, file, program] { return how_to_start(files_, rom, file, program ? &*program : nullptr); },
                      [this, program](Screen at, const std::expected<GameStart, std::string>& start) {
                          if (!start) return void(page(at).message = start.error());
                          GameStart now = *start;
                          if (program) now.program = program->id;
                          ask_about_memory(at, now);
                      });
    }
    void say_it_is_gone(Screen at, const Rom& rom, const std::string& problem) {
        page(at).message = at == Screen::Continue ? with_name(problem, rom.name) : problem;
        if (at == Screen::Continue) go_on_after(rom.id);
        look_after_gone_game();
    }
    // Its file isn't there any more, or is another one, so what the pages say of this game is wrong, and perhaps of others.
    void look_after_gone_game() {
        later([this] { look_at_games_again(); });
        check_my_games();
    }
    void ask_about_memory(Screen screen, const GameStart& start) {
        if (start.kind != StartKind::RetroArch || !extraMemoryOff_ || !extraMemoryOff_()) return ask_about_downloads(screen, start);
        ask("Play " + start.game + "?", memoryIsOff, {{"Back", nullptr}, {"Play anyway", [this, screen, start] { ask_about_downloads(screen, start); }}});
    }
    void ask_about_downloads(Screen screen, const GameStart& start) {
        if (to_go(items_) == 0 && !any_going()) return end_for(screen, start);
        ask("Play " + start.game + "?", stopsDownloads, {{"Back", nullptr}, {"Play", [this, screen, start] { end_for(screen, start); }}});
    }
    // The questions can have taken a while, so the file is looked at once more.
    void end_for(Screen screen, const GameStart& start) {
        if (open_screen() != screen) return;
        look_for_play(screen, [this, file = start.from] { return changed_text(files_, file); }, [this, start](Screen at, const std::string& why) {
            if (why.empty()) {
                const std::string game = kept_key(game_page_of(at));
                std::string text = "Starting " + start.game;
                if (std::string waits = updater_.begin_start(); !waits.empty()) {
                    page(at).message = std::move(waits);
                    return;
                }
                try {
                    play_first([this, now = start, game]() mutable { note_and_start(now, game); });
                } catch (const std::exception&) {
                    updater_.end_start();
                    throw;
                }
                page(at).message = std::move(text);
                if (at == Screen::Continue) continued_->busy = continued_->starts = true;
                return;
            }
            say_it_is_gone(at, Rom(game_page_of(at).game.rom), why);
        });
    }

    // ---- Updates of the app, see updater.hpp

    // These four lock.
    bool work_on_update() {
        if (!updater_.on()) return false;
        queueRuns_ = true;  // as in run_queue: so holding waits for the last step, which can't be stopped
        const bool waits = updater_.work(*queueHttp_, queueStop_, [this] {
            const std::lock_guard<Lock> guard(lock_);
            return held_;
        });
        queueRuns_ = false;
        return waits;
    }
    bool next_update() {
        if (!updater_.on()) return false;
        bool tidies = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            tidies = std::exchange(tidyNow_, false);
        }
        if (tidies) updater_.tidy();
        if (!updater_.ask_server(*jobsHttp_)) return false;
        const std::lock_guard<Lock> guard(lock_);
        update_updates();
        return true;
    }

    // The rest needs lock_ held.
    bool updating() const { return updater_.on() && updater_.state().stage == Updater::Stage::Working; }
    void second_for_updates() {
        if (!updater_.on()) return;
        // Not at once: this version has to show first that it runs. A few times, because the stick can be away.
        if (tidies_ > 0 && lastSecond_ >= tidyAt_) {
            tidyNow_ = true;
            tidyAt_ = lastSecond_ + tidySeconds;
            --tidies_;
        }
        // The network is there when the player's own server has answered.
        if (!updatesAsked_ && serverAnswered_ && updatesByItself_.known && updatesByItself_.value) {
            updatesAsked_ = true;
            const Updater::State now = updater_.state();
            if (now.stage == Updater::Stage::Idle && !now.newest) updater_.check(true);
        }
        update_updates();
    }
    void look_for_updates(bool byItself) {
        updatesByItself_.value = byItself;
        update_updates();
    }
    // One line on Home, until the player has seen the page.
    std::string update_note() const {
        if (!updater_.on() || updatesSeen_) return {};
        const Updater::State now = updater_.state();
        return now.stage == Updater::Stage::Available ? "Version " + now.version + " is here. See Settings." : "";
    }
    void update_updates() {
        for (const auto& own : own_)
            if (auto* page = dynamic_cast<UpdatesPage*>(own.get())) page->update({updater_.state(), updatesByItself_.value, startsGames_});
        if (!own_page<UpdatesPage>() || top() != Screen::Own) return;
        const Updater::State now = updater_.state();
        updatesSeen_ = updatesSeen_ || now.stage == Updater::Stage::Available;
        if (now.stage != Updater::Stage::Installed || restartAsked_ || !startsGames_) return;
        ask_to_start_again(now);
        restartAsked_ = true;
    }
    void open_updates() {
        own_.push_back(std::make_unique<UpdatesPage>(std::string(appVersion) + ", " + updater_.channel(), [this](UpdateChoice choice) { choose_update(choice); }));
        updater_.check(false);
        update_updates();
    }
    // Why an update can't begin now.
    std::string update_waits() const {
        if (!held_.empty()) return held_;
        if (to_go(items_) > 0) return "Wait until your downloads are done, or pause them.";
        if (deleting_.any()) return "Wait until the games are deleted.";
        return updater_.why_not();
    }
    void choose_update(UpdateChoice choice) {
        UpdatesPage* const shown = own_page<UpdatesPage>();
        if (!shown) return;
        shown->tell("");
        switch (choice) {
            case UpdateChoice::Check: updater_.check(false); break;
            case UpdateChoice::Stop:
                if (updater_.state().stage == Updater::Stage::Checking) updater_.stop_check();
                else updater_.cancel();
                break;
            case UpdateChoice::ByItself: return change(updatesByItself_, !updatesByItself_.value, &Work::look_for_updates);
            case UpdateChoice::Restart: return ask_to_start_again(updater_.state());
            case UpdateChoice::Install: {
                if (std::string why = update_waits(); !why.empty()) return shown->tell(std::move(why));
                const Updater::State now = updater_.state();
                ask("Update to " + now.version + "?", update_question(now), {{"Later", nullptr}, {"Update", [this] { install_update(); }}});
                break;
            }
        }
        update_updates();
    }
    void install_update() {
        // The question can have been open for long.
        if (std::string why = update_waits(); why.empty()) updater_.install();
        else if (UpdatesPage* const shown = own_page<UpdatesPage>()) shown->tell(std::move(why));
        update_updates();
    }
    void ask_to_start_again(const Updater::State& now) {
        std::string text = now.stage != Updater::Stage::Installed ? "The new version is there. This is the one from before."
                           : !now.message.empty()                 ? now.message
                                                                  : "Version " + now.version + " is installed.";
        if (to_go(items_) > 0 || any_going()) text += " Downloads stop, and go on after the start.";
        ask(std::string("Start ") + appName + " again?", std::move(text), {{"Later", nullptr}, {"Start again", [this] { start_again(); }}});
    }
    void start_again() {
        const std::string program = updater_.program();
        if (std::string why = updater_.start_waits(); !why.empty()) {
            if (UpdatesPage* const shown = own_page<UpdatesPage>()) shown->tell(std::move(why));
            return;
        }
        start_ = GameStart{.kind = StartKind::Self, .apitype = program.starts_with("ef0:") ? 0x152 : 0x141, .file = program, .key = "game",
                           .arguments = program, .game = appName, .from = {.path = program}};
    }

    // ---- The programs that the player has set, see play_with.hpp

    // These two lock, and are for the Jobs thread.
    void load_play_choices() {
        {
            const std::lock_guard<Lock> guard(lock_);
            if (playChoices_.known()) return;
        }
        if (!on_own_drive()) return;
        const std::optional<std::string> file = read_play_choices(files_);
        const std::lock_guard<Lock> guard(lock_);
        if (file) choiceLeftOut_ = !playChoices_.take(*file);
    }
    void set_program(const std::string& slug, const std::string& id) {
        later([this] { save_my_games(true); });  // does nothing when the next line throws
        playChoices_.choose(slug, id);
    }
    // Why it can't be kept, for the player. Empty when it is.
    std::string set_program_of_game(PlayChoices::OfGame one) {
        later([this] { save_my_games(true); });
        std::string why = playChoices_.choose_for_game(std::move(one));
        choiceLeftOut_ = false;
        list_open_games();
        return why;
    }
    // Those on Home that need a program, and those with a setting.
    std::vector<PlayConsole> consoles_to_play() const {
        std::vector<PlayConsole> consoles;
        const auto add = [&](const std::string& slug, const std::string& name) {
            if (needs_program(slug) && !std::ranges::contains(consoles, slug, &PlayConsole::slug))
                consoles.push_back({.slug = slug, .name = name, .set = playChoices_.of(slug)});
        };
        for (const Console& console : consoles_) add(console.platform.slug, console.platform.name);
        for (const std::string& slug : playChoices_.consoles()) add(slug, std::string(console_name(slug)));
        return consoles;
    }
    void open_play_settings() {
        later([this, visit = ownVisit_] {
            const bool before = drive_is_there();
            load_play_choices();
            std::vector<PlayConsole> consoles;
            bool homeLoaded = false;
            {
                const std::lock_guard<Lock> guard(lock_);
                consoles = consoles_to_play();
                homeLoaded = !consoles_.empty();
            }
            std::vector<std::string> slugs;
            for (const PlayConsole& console : consoles) slugs.push_back(console.slug);
            auto programs = programs_of(files_, coreInfos_, slugs);
            for (PlayConsole& console : consoles) {
                console.programs = std::move(programs[console.slug]);
                if (!console.set.empty() && !std::ranges::contains(console.programs, console.set, &Program::id))
                    console.gone = program_name(files_, coreInfos_, console.set);
            }
            const bool there = before && drive_is_there();
            const std::lock_guard<Lock> guard(lock_);
            PlaySettingsPage* const shown = own_page<PlaySettingsPage>();
            if (!shown || visit != ownVisit_) return;
            if (!there) return shown->fail(about_drive("The " RB_STORAGE " can't be read now.", drive()));
            shown->fill(std::move(consoles), homeLoaded);
        });
        own_.push_back(std::make_unique<PlaySettingsPage>(drive(), [this](const PlayConsole& console) {
            own_.push_back(std::make_unique<PickProgramPage>(console, [this, slug = console.slug](const std::string& id) {
                set_program(slug, id);
                close_own();
                if (PlaySettingsPage* const list = own_page<PlaySettingsPage>()) list->set(slug, id);
            }));
        }));
    }

    // ---- Deleting games that are here, see delete_game.hpp. Nothing goes without a question.

    // Whether this app has put the game there, from the server of this account.
    bool has_placed(int rom, const Installed& game) {
        const std::string file = game.kind == OnStick::Eboot ? game.path + "/EBOOT.PBP" : game.path;
        uint64_t bytes = 0;
        if (files_.size(file, bytes) != FileResult::Ok) return false;
        const PlacedFile one{rom, account_now().origin, file, bytes};
        return std::ranges::contains(queue_.placed(), one) || placed_.has(one);
    }
    // What of these can be deleted now, for look_for_play.
    std::vector<NamedRemoval> plan_removals(std::vector<Rom> roms, const std::string& origin) {
        tell_disc_ids(origin, roms);
        const Stick* stick = stick_for(roms, false);
        const std::vector<Item> items = queue_.items();
        const std::vector<Deletion> ticked = queue_.deletions();
        const std::vector<PlacedFile> now = queue_.placed();
        const auto placed = [&](const PlacedFile& file) { return std::ranges::contains(now, file) || placed_.has(file); };
        std::vector<NamedRemoval> found;
        for (Rom& rom : roms) {
            Removal removal = plan_removal(files_, rom, origin, {folders_, stick, saw_all(stick), placed, items, ticked});
            found.push_back({std::move(rom), std::move(removal)});
        }
        return found;
    }
    void delete_shown(const GamePage& shown) {
        const bool gone = game_is_open() && queueGame_->says.stage == ServerSays::Gone;
        look_for_play(shown.screen, [this, rom = shown.game.rom, origin = origin_of_page(shown)] { return plan_removals({rom}, origin); },
                      [this, gone](Screen at, const std::vector<NamedRemoval>& found) { ask_to_delete_one(at, found.at(0), gone); });
    }
    // From Downloads, also without a server. What the queue knows of the game is enough.
    void delete_finished(const Item& item) {
        if (deleting_.has(item.rom.id, item.origin)) return;
        later([this, rom = rom_of(item), origin = item.origin] {
            bool there = drive_is_there();  // without it every file seems to exist
            const std::vector<NamedRemoval> found = plan_removals({rom}, origin);
            there = there && drive_is_there();
            const std::lock_guard<Lock> guard(lock_);
            page(Screen::Downloads).message.clear();
            refresh();
            if (top() != Screen::Downloads || in_menu()) return;  // the player has gone on
            if (there) ask_to_delete_one(Screen::Downloads, found.at(0), false);
            else tell_about_deleting(why_it_stays({rom, {.stays = Stays::Unread}}, drive()));
        });
        page(Screen::Downloads).message = about_drive("Looking at the " RB_STORAGE, drive());
        refresh();
    }
    void ask_to_delete_one(Screen screen, const NamedRemoval& found, bool gone) {
        const Removal& removal = found.removal;
        if (removal.stays == Stays::No) return ask_to_delete(question_for(found, gone, drive()), {found});
        // A message in Downloads would stand there for good.
        if (screen == Screen::Downloads) tell_about_deleting(why_it_stays(found, drive()));
        else page(screen).message = stays_text(removal.stays, removal.path, drive());
        if (removal.stays == Stays::NotHere || removal.stays == Stays::Changed) look_after_gone_game();
    }
    bool any_ticked_here() const {
        return std::ranges::any_of(selected_, [](const Game& game) { return game.is_here(); });
    }
    void open_ticked() {
        const auto here = std::ranges::count_if(selected_, [](const Game& game) { return game.is_here(); });
        const auto then = [this](void (Work::*what)()) {
            return [this, what] {
                close_own();
                if (open_screen() == Screen::Games && !selected_.empty()) (this->*what)();
            };
        };
        own_.push_back(std::make_unique<TickedPage>(selected_.size(), static_cast<size_t>(here), then(&Work::download_ticked), then(&Work::delete_ticked)));
    }
    void download_ticked() { choose(roms_selected(), From::Selection); }
    void delete_ticked() {
        // Without what the player left out of a download: all that is here of a game goes.
        std::vector<Rom> roms = roms_selected();
        std::set<int> here;
        for (const Game& game : selected_)
            if (game.is_here()) here.insert(game.rom.id);
        std::erase_if(roms, [&](const Rom& rom) { return !here.contains(rom.id); });
        const size_t ticked = selected_.size(), leftOut = ticked - roms.size();
        look_for_play(Screen::Games, [this, roms = std::move(roms), origin = account_now().origin] {
                          std::vector<NamedRemoval> found = plan_removals(roms, origin);
                          count_files_once(found);
                          return found;
                      },
                      [this, ticked, leftOut](Screen at, const std::vector<NamedRemoval>& found) {
                          if (ticked == 1 && found.size() == 1) return ask_to_delete_one(at, found[0], false);
                          DeleteQuestion question = question_for(found, leftOut, drive());
                          std::vector<NamedRemoval> go = that_go(found);
                          if (!go.empty()) return ask_to_delete(std::move(question), std::move(go));
                          tell_about_deleting(std::move(question));
                      });
    }
    // A second press of X finds "Keep" chosen, so only the player's way to the other answer deletes.
    void ask_to_delete(DeleteQuestion question, std::vector<NamedRemoval> games) {
        ask(std::move(question.title), std::move(question.message),
            {{"Keep", nullptr}, {"Delete", [this, games = std::move(games)] { delete_now(games); }}}, std::move(question.detail), std::move(question.rows));
        start_at_first_answer();
    }
    void tell_about_deleting(DeleteQuestion question) {
        ask(std::move(question.title), std::move(question.message), {{"Go back", nullptr}}, "", std::move(question.rows));
        start_at_first_answer();
    }
    // Also below a list of games, which the player can look through from there.
    void start_at_first_answer() {
        Page& shown = page(Screen::Question);
        shown.answers = answers_.size();
        shown.cursor = shown.rows.size() - answers_.size();
        scroll(shown);
    }
    void delete_now(const std::vector<NamedRemoval>& games) {
        Deleting deleting = deleting_;
        deleting.begin(games);
        if (open_screen() == Screen::Games) page(Screen::Games).message = "Deleting " + games_text(games.size());
        std::vector<GameToDelete> parts;
        for (const NamedRemoval& one : games)
            if (!deleting_.has(one.rom.id, one.removal.game.origin)) parts.push_back(one.removal.game);
        const std::set<int> going = deleting.ids(account_now().origin);
        queue_.delete_games(std::move(parts));
        // Nothing throws from here until both know it.
        deleting_ = std::move(deleting);
        deletedOn_ = open_screen();
        deletedFrom_ = visit_of(deletedOn_);
        std::erase_if(selected_, [&](const Game& game) { return going.contains(game.rom.id); });
        list_open_games();
        choose_continue();
    }
    int visit_of(Screen screen) const { return screen == Screen::QueueGame ? queueGame_->visit : visit_; }

    // For refresh: what the queue has done since.
    void hear_of_deleted() {
        if (deleting_.any() && deleting_.heard().empty()) deleting_.hear(queue_.take_deleted());
        if (!answers_.empty() || keyboard_) return;
        const std::optional<Deleting::Report> report = deleting_.report();
        if (!report) return;
        const Screen open = open_screen();
        if (open == deletedOn_ && visit_of(open) == deletedFrom_ && open != Screen::Downloads) page(open).message = gone_text(*report);
        if (report->stayed.empty()) return;
        tell_about_deleting(stayed_question(*report, drive()));
    }
    // For the Jobs thread, before the stick forgets the files. The other games in the list whose file went: RomM can have it twice, or
    // only its disc id says that it is theirs too. Puts them with the roms to look at.
    std::set<int> went_along(const std::vector<DeletedGame>& heard, std::vector<std::pair<std::string, std::vector<Rom>>>& roms) {
        std::set<int> along;
        std::vector<Rom> more;
        const std::lock_guard<Lock> guard(lock_);
        const std::string origin = account_now().origin;
        std::vector<GameKey> keys;
        for (const auto& [from, games] : roms)
            for (const Rom& rom : games)
                if (std::ranges::contains(heard, true, [&](const DeletedGame& one) { return one.rom == rom.id && one.origin == from && !one.gone.empty(); }))
                    keys.push_back(key_of(rom));
        const auto look = [&](const Game& game) {
            if (!game.is_here() || along.contains(game.rom.id)) return;
            if (std::ranges::any_of(heard, [&](const DeletedGame& one) { return one.rom == game.rom.id && one.origin == origin; })) return;
            const Installed* file = stick_.find(game.rom);
            const bool went = file && std::ranges::any_of(heard, [&](const DeletedGame& one) {
                                  return std::ranges::any_of(one.gone, [&](const std::string& path) { return same_name(path, file->path); });
                              });
            if (!went && std::ranges::none_of(keys, [&](const GameKey& key) { return same_game(key, key_of(game.rom)); })) return;
            along.insert(game.rom.id);
            more.push_back(game.rom);
        };
        games_.each(look);
        std::ranges::for_each(selected_, look);
        look(library_.game);
        if (more.empty()) return along;
        auto of_it = std::ranges::find(roms, origin, &std::pair<std::string, std::vector<Rom>>::first);
        if (of_it == roms.end()) of_it = roms.insert(roms.end(), {origin, {}});
        std::ranges::move(more, std::back_inserter(of_it->second));
        return along;
    }
    // For the Jobs thread. Locks. Makes the marks, the filter and the free space right, with a look only at these games.
    bool next_deleted() {
        std::vector<DeletedGame> heard;
        std::vector<std::pair<std::string, std::vector<Rom>>> roms;  // by their server
        {
            const std::lock_guard<Lock> guard(lock_);
            heard = deleting_.heard();
            if (heard.empty() || !held_.empty()) return false;
            for (const DeletedGame& game : heard)
                if (!std::ranges::contains(roms, game.origin, &std::pair<std::string, std::vector<Rom>>::first))
                    roms.emplace_back(game.origin, deleting_.roms_heard(game.origin));
        }
        keep_new_records();
        const std::set<int> along = went_along(heard, roms);
        for (const DeletedGame& game : heard) {
            for (const std::string& path : game.gone) {
                stick_.forget(path);
                placed_.forget(path);
            }
            // The last scan was wrong about these, or it isn't known what is left of them.
            if (game.stays != Stays::No && game.stays != Stays::Download && game.stays != Stays::Ticked) stickScanned_ = stickTried_ = false;
        }
        for (auto& [origin, games] : roms) {
            const Looked looked = look_for(std::move(games), origin);
            const std::lock_guard<Lock> guard(lock_);
            const bool here = origin == account_now().origin;
            const auto tell = [&](Game& game) {
                const auto of_it = [&](const DeletedGame& one) { return one.rom == game.rom.id && one.origin == origin; };
                const auto one = std::ranges::find_if(heard, of_it);
                if (one == heard.end() && !(here && along.contains(game.rom.id))) return;
                if (looked.there) looked.tell(game, game.rom.id);
                else if (one != heard.end() && one->stays == Stays::No) take_place(game, Game());
            };
            if (here) {
                for (const DeletedGame& game : heard)
                    if (game.origin == origin && !game.gone.empty()) arrived_.erase(std::to_string(game.rom));
                for (const int rom : along) arrived_.erase(std::to_string(rom));
                games_.each(tell);
                std::ranges::for_each(selected_, tell);
                std::erase_if(selected_, [&](const Game& game) { return along.contains(game.rom.id) && !game.is_here(); });
                tell(library_.game);
                if (local_.used() && learn(looked)) show_matching();
            }
            if (queueGame_ && queueGame_->origin == origin) tell(queueGame_->game);
            if (looked.free) freeBytes_ = *looked.free;
        }
        const std::lock_guard<Lock> guard(lock_);
        if (!records_saved()) {
            recordsWait_ = true;
            recordsAgain_ = 0;
        }
        check_my_games();  // others can have had the same file
        deleting_.taken(heard.size());
        spaceWanted_ = true;
        refresh();
        return true;
    }

    // Empty when it isn't known.
    std::string console_of(const Rom& rom) const {
        if (!rom.console.empty()) return rom.console;
        const auto found = std::ranges::find(consoles_, rom.platformSlug, [](const Console& one) { return one.platform.slug; });
        return found == consoles_.end() ? "" : found->platform.name;
    }

    // ---- The page of a game that was opened from Downloads. First it has what the queue knows, then what the saved lists do, and then
    // what the server says. All of its other work is that of a library's game.

    void open_queue_game(const Item& item) {
        const Account account = account_now();
        QueueGame fresh;
        fresh.screen = Screen::QueueGame;
        fresh.game.rom = rom_of(item);
        fresh.game.rom.cover = cover_of(item);
        fresh.game.onThisPs3 = item.state == State::Ready;  // until the look at the drive
        fresh.origin = item.origin;
        if (item.origin != account.origin || account.token.empty()) fresh.says.stage = ServerSays::OtherServer;
        fresh.visit = lastVisit_ + 1;
        measure(fresh.game);
        Page empty = {fresh.game.rom.name, "", {}, 0};
        later([this, visit = fresh.visit] { learn_about_queue_game(visit); });
        queueGame_ = std::move(fresh);
        ++lastVisit_;
        page(Screen::QueueGame) = std::move(empty);
        list_files(*queueGame_);
    }
    // When there was no answer.
    void ask_again_for_queue_game() {
        if (queueGame_->says.stage != ServerSays::NoAnswer) return;
        later([this, visit = queueGame_->visit] { learn_about_queue_game(visit); });
        queueGame_->says.stage = ServerSays::Asking;
        list_files(*queueGame_);
    }
    // For the Jobs thread. visit: of the page that asked.
    void learn_about_queue_game(int visit) {
        Rom rom;
        std::string origin;
        std::vector<int> consoles;
        bool asks = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!queueGame_ || visit != queueGame_->visit) return;
            rom = queueGame_->game.rom;
            origin = queueGame_->origin;
            asks = queueGame_->says.stage == ServerSays::Asking;
            for (const Console& console : consoles_)
                if (console.platform.slug == rom.platformSlug) consoles.push_back(console.platform.id);
        }
        if (!asks) return look_at_queue_game(visit);
        for (const int console : consoles) {
            while (!stop_ && is_current(visit) && lists_.read_on(origin, console)) {}
            const std::vector<std::optional<Rom>> found = lists_.games(origin, console, {rom.id});
            if (found.empty() || !found[0]) continue;
            const std::lock_guard<Lock> guard(lock_);
            if (!queueGame_ || visit != queueGame_->visit) return;
            take_for_queue_game(*found[0]);
            queueGame_->says.saved = true;
            list_files(*queueGame_);
            break;
        }
        look_at_queue_game(visit);
        int returns = 0;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!queueGame_ || visit != queueGame_->visit) return;
            returns = networkReturns_;
        }
        std::vector<Rom> fresh;
        std::vector<int> unread;
        Romm romm(*jobsHttp_, account_now());
        const std::optional<Api> api = read_these(romm, {rom.id}, [&] { return is_current(visit); }, fresh, &unread);
        if (!api) return;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (*api == Api::Ok) note_answer();
            if (!queueGame_ || visit != queueGame_->visit) return;
            if (*api == Api::SignedOut) return after_question([this] { sign_in_again(); });
            note_what_server_says(*api, fresh, unread);
            if (returns != networkReturns_) ask_again_for_queue_game();  // the network came back meanwhile
            take_fresh(fresh, false);  // also where the list has it
        }
        if (!fresh.empty()) look_at_queue_game(visit);
    }
    // These two need lock_ held, and the page.
    void note_what_server_says(Api api, const std::vector<Rom>& fresh, const std::vector<int>& unread) {
        ServerSays& says = queueGame_->says;
        if (api == Api::Ok && !unread.empty()) api = Api::BadReply;
        if (api != Api::Ok) says = {.stage = ServerSays::NoAnswer, .api = api, .saved = says.saved};
        else says.stage = fresh.empty() ? ServerSays::Gone : ServerSays::Here;
        list_files(*queueGame_);
    }
    void take_for_queue_game(Rom rom) {
        Game& game = queueGame_->game;
        if (game.rom.id != rom.id) return;
        keep_disc_ids(game.rom, rom);
        game.rom = std::move(rom);
        measure(game);
    }
    // For jobs: where the game is on the stick.
    void look_at_queue_game(int visit) {
        Rom rom;
        std::string origin;
        bool arrived = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!queueGame_ || visit != queueGame_->visit) return;
            rom = queueGame_->game.rom;
            origin = queueGame_->origin;
            arrived = queueGame_->origin == account_now().origin && arrived_.contains(std::to_string(rom.id));
        }
        const int id = rom.id;
        const Looked looked = look_for({std::move(rom)}, origin);
        const std::lock_guard<Lock> guard(lock_);
        if (!queueGame_ || visit != queueGame_->visit) return;
        if (looked.there) {
            looked.tell(queueGame_->game, id);
            if (arrived && looked.sure) arrived_.erase(std::to_string(id));
        }
        list_files(*queueGame_);
    }

    // What a look at the stick found.
    struct Looked {
        std::map<int, Game> games = {};  // by id; without what isn't about the stick
        bool sure = false;               // of what isn't there
        bool there = false;              // the drive, before the look and after it. Without it every file seems to exist: use nothing
        std::optional<uint64_t> free = {};
        void tell(Game& game, int id) const {
            const auto now = games.find(id);
            if (now != games.end() && (sure || !game.onThisPs3)) take_place(game, now->second);
        }
    };
    // For jobs. origin: of the server that the roms are from.
    // patient: a stick that couldn't be read fully isn't read again until something on it has changed or another look needs it.
    Looked look_for(std::vector<Rom> roms, const std::string& origin, bool patient = false) {
#ifdef RB_PSP
        std::erase_if(roms, [](const Rom& rom) { return is_own(rom); });  // see next_own_games
#endif
        tell_disc_ids(origin, roms);
        const Stick* stick = patient && stickTried_ ? stick_for_psp(roms) : stick_for(roms, false);
        const BatchPlan here = plan_batch(roms, folders_, files_, {}, false, {}, false, stick, true, same_ids());
        Looked looked{.sure = saw_all(stick)};
        looked.there = here.spaceKnown && drive_is_there();
        if (here.spaceKnown) looked.free = here.freeBytes;
        for (Rom& rom : roms) {
            const int id = rom.id;
            Game& game = looked.games[id] = {.rom = std::move(rom)};
            game.onThisPs3 = std::ranges::contains(here.existing, id, &Rom::id);
            game.otherName = other_name(here, id);
            find_on_stick(game, stick, here);
        }
        note_my_games(looked, origin);
        return looked;
    }
    // For the part of a filter that only this PSP can answer. Needs lock_ held. False when the look proves nothing.
    bool learn(const Looked& looked) {
        if (!looked.there) {
            looks_.away = true;
            looks_.again = seconds_() + walkSeconds;
            return false;
        }
        std::vector<LocalFilter::Found> found;
        for (const auto& [id, game] : looked.games) found.push_back({game.rom, game.is_here(), need_of(game.rom)});
        local_.found(found, looked.sure);
        if (looked.sure) local_.look_again_at_unsure();
        return true;
    }
    // For jobs: what is on the stick has changed, or where games go. Looks again for the games that are here.
    // changed: false when only the games in the list are others.
    void look_at_games_again(bool changed = true) {
        std::vector<Rom> roms;
        std::set<std::string> arrived;
        int visit = 0, console = 0;
        {
            const std::lock_guard<Lock> guard(lock_);
            console = local_.used() ? local_.console() : 0;
            looks_.missed = looks_.missed || (changed && console != 0);
            games_.each([&](const Game& game) { roms.push_back(game.rom); });
            if (screen_ == Screen::Game) roms.push_back(library_.game.rom);
            if (queueGame_) visit = queueGame_->visit;
            arrived = arrived_;
        }
        if (changed) stickScanned_ = stickTried_ = false;
        if (!roms.empty()) {
            const Looked looked = look_for(std::move(roms), account_now().origin);
            const std::lock_guard<Lock> guard(lock_);
            const auto take = [&](Game& game) { looked.tell(game, game.rom.id); };
            if (looked.there) {
                games_.each(take);
                take(library_.game);
#ifdef RB_PSP
                std::ranges::for_each(selected_, take);
#endif
                for (const std::string& id : arrived) arrived_.erase(id);
            }
            if (looked.free) freeBytes_ = *looked.free;
            if (console != 0 && console == local_.console() && learn(looked)) show_matching();
            list_open_games();
        }
        if (changed) look_at_found_games_again();
        if (changed && visit != 0) look_at_queue_game(visit);
        if (changed) plan_room_again();
    }
    // Two seconds after the queue has begun to delete one, because it takes a moment.
    void look_for_deleted_games() {
        const size_t ticked = queue_.deletions().size();
        if (ticked < ticked_) deletedAt_ = lastSecond_;
        ticked_ = ticked;
        if (!deletedAt_ || lastSecond_ - *deletedAt_ < 2) return;
        later([this] { look_at_games_again(); });
        check_my_games();
        deletedAt_.reset();
        spaceWanted_ = true;
    }

    // ---- Home's own tiles, and "Continue": see home_row.hpp and continue_game.hpp. These need lock_ held.

    Tile own_tile(HomeTile tile) const {
        if (tile == HomeTile::MyGames) return {.name = "My games", .detail = my_games_text(), .symbol = RowIcon::List};
        if (tile == HomeTile::Favourites) return {.name = "Favourites", .detail = games_text(favouriteIds_.size()), .symbol = RowIcon::Star};
        if (tile == HomeTile::Collections) return {.name = "Collections", .detail = collections_text(collections_.all().size()), .symbol = RowIcon::Stack};
        continueSeen_ = std::min(continueSeen_ + 1, seenLongEnough);
        return {.name = "Continue", .detail = continue_->name, .symbol = RowIcon::Play, .cover = continue_->cover, .coverReady = cover_ready(continue_->cover)};
    }
    void open_own_tile(HomeTile tile) {
        homeTouched_ = true;
        if (tile == HomeTile::MyGames) return open_my_games();
        if (myGamesWait_) return;
        if (tile == HomeTile::Favourites) return show_games({.id = favouritesId, .slug = "", .name = "Favourites", .romCount = 0}, "", Source());
        if (tile == HomeTile::Collections) return open_collections({});
        // The press can still have been meant for what was there a moment ago.
        if (continueSeen_ < seenLongEnough) return;
        const Played* const last = played_at(played_, continue_->turn);
        std::optional<Game> game = my_game(continue_->id);
        if (!last || !game) return;
        ContinuedGame now;
        now.screen = Screen::Continue;
        now.game = std::move(*game);
        now.file = last->file;
        now.program = last->program;
        continued_ = std::move(now);
        play(*continued_);
    }
    // While it looks at the stick, and while Home says what came of it. Any key but X ends that.
    void key_on_continue(Key key, bool repeated) {
        if (continued_->busy && key == Key::Ok) return;
        if (continued_->starts) return;
        const bool said = continued_->busy || !page(Screen::Continue).message.empty();
        continued_.reset();
        if (key != Key::Back || !said) key_on_page(key, repeated);
    }
    // After anything has changed in played_, myGames_ or ownGames_.
    void list_started() {
        if (!myGames_.known() || myGamesWait_) return;
        started_ = started_games(played_, myGames_, ownGames_);
        choose_continue(true);
    }
    // The first one that is still here. Quick, unless it is another one than before.
    // again: what is known of it can be new.
    void choose_continue(bool again = false) {
        if (myGamesWait_) return;
        const std::string origin = account_now().origin;
        const auto is_out = [&](const Started& one) {
            if (continueGone_.contains(one.id)) return true;
            if (one.id < 0) return false;
            // As on its page: not while it is deleted or downloaded once more.
            return deleting_.has(one.id, origin) || std::ranges::any_of(items_, [&](const Item& item) {
                       return item.state != State::Ready && item.origin == origin && item.rom.id == one.id;
                   });
        };
        std::optional<ContinueTile> next;
        if (startsGames_)
            for (const Started& one : started_) {
                if (is_out(one)) continue;
                if (!again && continue_ && continue_->id == one.id) return;
                const std::optional<Game> game = one.id < 0 ? ownGames_.game(one.id) : myGames_.game(one.id);
                if (!game || !game->is_here() || !can_start(game->rom.platformSlug)) continue;
                next = {one.id, one.turn, game->rom.name, game->rom.cover};
                break;
            }
        if (!next && !continue_) return;
        if (!next || !continue_ || next->id != continue_->id) continueSeen_ = 0;
        continue_ = std::move(next);
        show_own_tiles();
    }
    struct ContinueTile {
        int id;
        uint32_t turn;
        std::string name, cover;
    };
    // After each change of continue_, favouriteIds_ or collections_.
    void show_own_tiles() noexcept {
        HomeTiles tiles{};
        if (continue_) tiles.add(HomeTile::Continue);
        tiles.add(HomeTile::MyGames);
        if (!favouriteIds_.empty()) tiles.add(HomeTile::Favourites);
        if (!collections_.all().empty()) tiles.add(HomeTile::Collections);
        put_home_cursor(homeRow_.show(tiles, {homeCursor_, homeFirst_}, shown_consoles(), homeTouched_));
    }
    // This one can't be started, so the next one has its turn. It comes back when a look finds it again.
    void go_on_after(int id) {
        continueGone_.insert(id);
        choose_continue();
    }

    // ---- My games: what is on this PSP over all consoles, see my_games.hpp. It is a list as that of a console, but all of it comes from
    // memory. These need lock_ held.

    // The favourites are such a list too, of games that needn't be on this PSP.
    bool my_games() const { return platform_.id < 0; }
    bool favourites_open() const { return platform_.id == favouritesId; }
    void open_my_games() {
        if (my_.gaveUp) seek_own_games();
        show_games({.id = myGamesId, .slug = "", .name = "My games", .romCount = 0}, "", Source());
    }
    // Of all of them. Empty while nobody knows it.
    std::string my_games_text() const {
        if (myGamesWait_) return "";
        if (my_.away) return "Can't be read";
        if (!myGames_.known()) return "";
        const size_t games = myGames_.size() + ownGames_.shown();
        return games == 0 ? "No games yet" : games_text(games);
    }
    RomOrder my_order() const {
        if (my_.away) return {};
        const std::map<int, uint32_t> turns = played_.turns(myGames_.server());
        const std::map<std::string, uint32_t> files = ownGames_.shown() > 0 ? played_.turns_of_files() : std::map<std::string, uint32_t>();
        const auto turn_of = [&](int id) -> uint32_t {
            if (id < 0) {
                const auto turn = files.empty() ? files.end() : files.find(name_key(ownGames_.file(id)));
                return turn == files.end() ? 0 : turn->second;
            }
            const auto turn = turns.find(id);
            return turn == turns.end() ? 0 : turn->second;
        };
        if (favourites_open()) return myGames_.order(mySort_.value, my_filter(), search_, turn_of, &moreFavourites_, only_favourites());
        RomOrder order = myGames_.order(mySort_.value, my_filter(), search_, turn_of, &ownGames_, myFilter_.favourites ? only_favourites() : nullptr);
        Surprise::add_row(order);
        return order;
    }
    // Of the one of these lists that is open.
    const MyFilter& my_filter() const { return favourites_open() ? favouriteFilter_ : myFilter_; }
    MyFilter& my_filter() { return favourites_open() ? favouriteFilter_ : myFilter_; }
    std::function<bool(int)> only_favourites() const {
        return [this](int id) { return is_favourite(id); };
    }
    std::optional<Game> my_game(int id) const {
        if (myGamesWait_) return {};
        if (id == surpriseId) return Game{.rom = {.id = id, .name = surpriseText, .platformSlug = "", .cover = "", .files = {}}};
        std::optional<Game> game = id < 0 ? ownGames_.game(id) : myGames_.game(id);
        if (!game && id > 0)
            if (std::optional<Rom> rom = favourites_.rom(myGames_.server(), id)) game = Game{.rom = std::move(*rom)};
        if (game) measure(*game);
        return game;
    }
    void fill_my_games() {
        if (!my_games()) return;
        while (const auto wanted = games_.wanted_from_copy()) {
            std::vector<std::optional<Game>> games;
            for (const int id : wanted->ids) games.push_back(my_game(id));
            games_.put(*wanted, std::move(games), {});
        }
    }
    // The open list, once something is different.
    void list_my_games() {
        if (!my_games() || !list_open() || myGamesWait_ || (!myGames_.known() && !my_.away)) return;
        RomOrder order = my_order();
        if (!games_.ordered() || order.ids != games_.ids() || order.letters != games_.letters()) order_my_games(std::move(order));
        games_.each([&](Game& game) {
            if (std::optional<Game> now = my_game(game.rom.id)) game = std::move(*now);
        });
        fill_my_games();
        if (!my_.away)
            std::erase_if(selected_, [&](const Game& game) { return !(favourites_open() ? is_favourite(game.rom.id) : myGames_.has(game.rom.id)); });
    }
    // The cursor begins on the first game, right below "Surprise me".
    void order_my_games(RomOrder order) {
        const bool begins = games_.total() < 1;
        games_.order(std::move(order));
        if (begins && games_.total() > 0 && games_.ids().front() == surpriseId) games_.move(sbui::Move::Down);
    }
    // Of a list that was just made.
    void list_my_games_now() {
        if (myGamesWait_ || (!myGames_.known() && !my_.away)) return;
        order_my_games(my_order());
        fill_my_games();
    }
    void sort_my_games(MySort sort) {
        mySort_.value = sort;
        list_my_games();
    }
    // Why the list is empty.
    std::string my_games_message() const {
        if (myGamesWait_) return about_drive("Looking for your games on the memory stick", drive());
        if (my_.away) return about_drive("The memory stick can't be read now.", drive());
        if (!search_.empty()) return "No games found.";
        if (my_filter().any()) return "No game matches the filters.\nHold SELECT to change them.";
        if (favourites_open()) return "There are no favourites yet.\nPress Square on a game's page to add it.";
        if (looks_for_my_games()) return about_drive("Looking for your games on the memory stick", drive());
        return "There is no game on this PSP yet.\nThe games that you download will be here, also without Wi-Fi.";
    }
    bool looks_for_my_games() const { return !my_.fresh.empty() || !my_.consoles.empty() || my_.seek || my_.seeks; }
    void open_my_filter() {
        if (myGamesWait_) return;
        const bool favourites = favourites_open();
        own_.push_back(std::make_unique<MyFilterPage>(
            platform_.name, !favourites, MyView{mySort_.value, my_filter()},
            favourites ? myGames_.consoles(&moreFavourites_, only_favourites()) : myGames_.consoles(&ownGames_),
            [this](const MyFilterPage::Values& all) {
                own_.push_back(std::make_unique<PickPage>(all.title, all.names, all.chosen, [this, all](size_t place) {
                    close_own();
                    if (MyFilterPage* const page = own_page<MyFilterPage>()) page->picked(all, place);
                }));
            },
            [this](const MyView& chosen) {
                if (chosen.sort != mySort_.value) change(mySort_, chosen.sort, &Work::sort_my_games);
                my_filter() = chosen.filter;
                show_games(platform_, search_);  // from its first game
            }));
    }
    // Something on the stick is different now, or can be: they are looked at again, after all that the player waits for.
    void check_my_games() {
        myGames_.look_again();
        seek_own_games();
    }
    // Somebody asks for the search, so what went wrong before doesn't count any more.
    void seek_own_games() {
        my_.seek = true;
        my_.seekTries = 0;
        my_.gaveUp = false;
    }
    // The same, and games that nobody knew of can be there too. For jobs.
    void look_for_my_games() {
        check_my_games();
        through_ = {};
        my_.consoles.clear();
        for (const Console& console : consoles_)
            if (playable(console)) my_.consoles.push_back(console.platform);
    }
    void look_through(const Platform& console) {
        if (console.id > 0 && !std::ranges::contains(my_.consoles, console.id, &Platform::id)) my_.consoles.push_back(console);
    }

    // These lock, and are for the Jobs thread, the only one that changes what is known of them.

    // What the files say: before the first consoles, so that the number is on Home at once.
    void learn_my_games() {
        const std::string from = account_now().origin;
        bool other = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            other = myGames_.server() != server_mark(from) || my_.origin != from;  // or the memory was too short to begin
            if (!other && std::exchange(myGamesWait_, false)) {  // it is the same one again
                list_favourites();
                list_started();
            }
        }
        if (other) {
            save_my_games();  // those of the server before
            through_ = {};
            const std::lock_guard<Lock> guard(lock_);
            const bool foreign = my_.foreign;
            begin_my_games(from);
            my_.foreign = foreign;
            myFilter_ = favouriteFilter_ = {};
            myGamesWait_ = false;
            list_favourites();
        }
        learn_played();
        learn_favourites();
        load_play_choices();
        read_index();
    }
    // Needs lock_ held. There is another account, or none: what is known of games is about the server before, so nothing of it can be opened
    // until learn_my_games has run, and that waits for what the Jobs thread does now.
    void leave_server() noexcept {
        {
            const std::lock_guard<Lock> guard(accountLock_);
            if (my_.origin.empty() || my_.origin == account_.origin) return;
        }
        myGamesWait_ = true;
        favouriteIds_.clear();
        collections_.clear();
        started_.clear();
        continued_.reset();
        continue_.reset();
        continueSeen_ = 0;
        show_own_tiles();
    }
    // Needs lock_ held.
    void begin_my_games(const std::string& from) {
        finder_.stop();
        myGames_.begin(server_mark(from));
        ownGames_.begin(server_mark(from));
        my_ = {.origin = from, .woke = my_.woke, .seek = true, .again = my_.again};
        for (const Item& item : items_)
            if (item.state == State::Ready && item.origin == from) my_.fresh.push_back(rom_of(item));
        started_.clear();
        continueGone_.clear();
        choose_continue();
        list_favourites();
    }
    void learn_favourites() {
        {
            const std::lock_guard<Lock> guard(lock_);
            if (favourites_.known()) return;
        }
        if (!on_own_drive()) return;
        const std::optional<std::string> found = read_favourites(files_);
        if (!found) return;
        Favourites all;
        all.take(*found);  // this looks at each of them, so nobody waits for it
        const std::lock_guard<Lock> guard(lock_);
        favouritesStale_ = true;
        favourites_ = std::move(all);
        list_favourites();
    }
    // For jobs, locks. When they couldn't be read, or it couldn't be told whose they are. False when there is nothing to do.
    bool learn_notes_again() {
        {
            const std::lock_guard<Lock> guard(lock_);
            const uint64_t now = seconds_();
            if (my_.origin.empty() || my_.foreign || !held_.empty() || (played_.known() && favourites_.known())) return false;
            if (now < notesAgain_ && notesAgain_ <= now + walkSeconds) return false;
            notesAgain_ = now + walkSeconds;
        }
        learn_played();
        learn_favourites();
        return true;
    }
    void learn_played() {
        {
            const std::lock_guard<Lock> guard(lock_);
            if (played_.known()) return;
        }
        if (!on_own_drive()) return;
        const std::optional<std::string> found = read_played(files_);
        const std::lock_guard<Lock> guard(lock_);
        if (!found) return;
        played_.take(*found);
        list_started();
    }
    // The file of My games. When it can't be read, that is tried again later, and until then nothing is written over it.
    void read_index() {
        std::string server;
        bool foreign = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (myGames_.known()) return;
            server = myGames_.server();
            foreign = my_.foreign;
        }
        const int64_t start = milliseconds();
        // What another drive says isn't about this one's games. The looks find those that it has. When it can't be told whose this is, or it
        // was changed for another one just now, it is as if they couldn't be read.
        std::optional<std::string> found, own;
        if (const std::optional<bool> ours = own_drive(); ours && *ours == foreign) {
            // meet_drive_again comes first
        } else if (foreign) {
            found = own = "";
        } else if (ours) {
            found = read_my_games(files_, server);
            own = read_own_games(files_);
        }
        // Home can be loaded again many times in that time. After the clock was set back, the time to wait for is far away.
        if (const uint64_t now = seconds_(); (!found || !own) && drive_is_there() && (now >= unreadAgain_ || unreadAgain_ > now + walkSeconds)) {
            unreadAgain_ = now + walkSeconds;
            if (++unreadTries_ >= mostUnreadTries)  // the looks find them again
                for (std::optional<std::string>* const file : {&found, &own})
                    if (!*file) file->emplace();
        }
        const bool all = found && own;
        if (all) unreadTries_ = 0;
        const std::lock_guard<Lock> guard(lock_);
        if (all) {
            favouritesStale_ = true;
            myGames_.take(*found);
            ownGames_.take(*own);
            ownGames_.settle(myGames_);
            std::erase_if(my_.fresh, [&](const Rom& rom) { return myGames_.has(rom.id); });
            my_.away = false;
            list_favourites();
            list_started();
        } else {
            no_index_now();
        }
        if (log_ && all) {
            log_("my games, saved:", static_cast<long long>(myGames_.size()));
            log_("and not RomM's:", static_cast<long long>(ownGames_.shown()));
            log_("they were read in ms:", milliseconds() - start);
        }
    }
    // Needs lock_ held.
    void no_index_now() {
        my_.away = true;
        my_.again = seconds_() + walkSeconds;
        list_my_games();
    }
    // The drive was away, or the PSP slept: it can be another one now. The looks at another one take away what isn't on it, so the file of
    // the own one is read again when that is back.
    void meet_drive_again() {
        if (!drive_is_there()) return;
        const std::optional<bool> own = own_drive();
        stickScanned_ = stickTried_ = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            const bool foreign = !own.value_or(!my_.foreign);
            if (!foreign && my_.foreign) begin_my_games(my_.origin);
            if (foreign) myGames_.forget_marks();
            my_.foreign = foreign;
        }
        learn_played();
        learn_favourites();
        load_play_choices();
        read_index();
        const std::lock_guard<Lock> guard(lock_);
        if (!myGames_.known()) return;
        my_.woke = my_.away = false;
        continueGone_.clear();
        choose_continue();
        look_for_my_games();
        list_my_games();
        my_.again = 0;
    }

    // From each look at the stick, whatever it was for.
    void note_my_games(const Looked& looked, const std::string& from) {
        const auto differs = [&](const auto& one) {
            const bool has = myGames_.has(one.first);
            return one.second.is_here() ? !has : has && looked.sure;
        };
        bool asks = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!myGames_.known() || from != my_.origin) return;
            if (!looked.there) return no_index_now();
            asks = std::ranges::any_of(looked.games, differs);
        }
        // Which of the player's own files these are: the server has them.
        std::vector<std::pair<int, int>> files;
        if (ownGames_.size() > 0 || finder_.running()) {
            RommFiles romms;
            for (const auto& [id, game] : looked.games) {
                romms.add(game, folders_);
                finder_.learn(game, folders_);
            }
            files = ownGames_.files_of(romms);
        }
        // Nobody says when the stick is changed for another one while the PSP is awake.
        const std::optional<bool> own = asks ? own_drive() : std::nullopt;
        const std::lock_guard<Lock> guard(lock_);
        if (asks && (!own || *own == my_.foreign)) {
            my_.woke = true;  // meet_drive_again comes first
            my_.unsure = !own;
            return;
        }
        bool changed = !files.empty(), renamed = false;
        const bool unsettled = std::exchange(my_.unsettled, true);  // when something below throws
        std::vector<int> ids;
        ownGames_.claim(files);
        for (const auto& [id, game] : looked.games) {
            ids.push_back(id);
            if (is_favourite(id)) renamed = learn_favourite(game.rom) || renamed;
            if (game.is_here()) {
                Game kept = game;
                kept.rom.cover = cover_without_server(from, kept.rom.cover);
                const bool isNew = myGames_.put(kept, console_name_of(game.rom));
                if (isNew) continueGone_.erase(id);
                changed = changed || isNew;
            } else if (looked.sure && myGames_.drop(id)) {
                changed = true;
                if (ownGames_.drop_rom(id)) seek_own_games();  // another file of the game can still be there
                through_.sure = false;  // the list that is looked through now can have it, and that is past it
            }
        }
        myGames_.looked_at(ids);
        if (changed) return settle_my_games();
        if (renamed) list_my_games();
        my_.unsettled = unsettled;
    }
    // Needs lock_ held. Which of the player's own files are a game of RomM's that is listed: what was played stays with that.
    void settle_my_games() {
        my_.unsettled = favouritesStale_ = true;  // when this throws, it is done again
        my_.settled = seconds_();
        ownGames_.settle(myGames_);
        // It is the same game, also for the next "Surprise me".
        if (const int rom = surprise_.last() < 0 ? ownGames_.rom_of(surprise_.last()) : 0; rom > 0 && myGames_.has(rom)) surprise_.opened(rom);
        std::set<std::string_view> own;
        for (const Played& one : played_.games())
            if (is_own_key(one.game)) own.insert(path_of_key(one.game));
        const std::vector<std::string> favourites = favourites_.own();
        for (const std::string& key : favourites) own.insert(path_of_key(key));
        for (const PlayChoices::OfGame& one : playChoices_.games())
            if (is_own_key(one.game)) own.insert(path_of_key(one.game));
        std::vector<std::pair<std::string, int>> joined;
        if (!own.empty())
            ownGames_.each_of_romm([&](std::string_view path, int rom) {
                if (const std::string key = name_key(std::string(path)); myGames_.has(rom) && own.contains(key)) joined.emplace_back(own_key(key), rom);
            });
        for (const auto& [game, rom] : joined) {
            const std::string key = game_key(myGames_.server(), rom);
            played_.join(game, key);
            playChoices_.join(game, key, std::string(myGames_.slug_of(rom)));
            if (favourites_.has(game))
                if (std::optional<Game> now = myGames_.game(rom)) {
                    now->rom.cover = cover_without_server(my_.origin, now->rom.cover);
                    favourites_.join(game, key, now->rom);
                }
        }
        list_favourites();
        list_started();
        my_.unsettled = false;
    }

    // ---- The favourites, see favourites.hpp. These need lock_ held.

    bool is_favourite(int id) const { return std::ranges::binary_search(favouriteIds_, id); }
    // In a list, whose games are all of the server that is paired, or the player's own.
    bool is_favourite(const Rom& rom) const {
        return is_favourite(rom.id) && (is_own(rom) || favourites_.is(game_key(myGames_.server(), rom.id), rom.platformSlug));
    }
    // Whether the lists of favourites have it. The number alone isn't enough: My games can have another game with it.
    bool is_listed(int id, const std::string& key) const { return favourites_.is(key, id > 0 ? myGames_.slug_of(id) : ""); }
    // For the filter of a console's list, in which that number can be another game's too.
    std::vector<int> favourites_of_console() const {
        std::vector<int> ids = favouriteIds_;
        std::erase_if(ids, [&](int id) { return id > 0 && !favourites_.is(game_key(myGames_.server(), id), platform_.slug); });
        return ids;
    }
    // On a page: that game can be of another server. The star, what Square says and what it does all ask this.
    bool is_marked(const GamePage& shown) const { return favourites_.is(kept_key(shown), shown.game.rom.platformSlug); }
    // What the game of a page is known by in the app's files.
    std::string kept_key(const GamePage& shown) const {
        const Game& game = shown.game;
        return is_own(game.rom) ? own_key(game.herePath) : game_key(server_mark(origin_of_page(shown)), game.rom.id);
    }
    // Until the file was read nobody knows.
    bool can_be_favourite(const GamePage& shown) const {
        return favourites_.known() && (is_own(shown.game.rom) ? !shown.game.herePath.empty() : shown.game.rom.id > 0);
    }
    void change_favourite(const GamePage& shown) {
        if (!can_be_favourite(shown)) return;
        const std::string key = kept_key(shown);
        Page& on = page(shown.screen);
        std::string message;
        later([this] { save_my_games(true); });  // does nothing when something below throws
        const bool marked = is_marked(shown), stale = std::exchange(favouritesStale_, true);  // until all that comes from them has changed too
        if (marked) {
            favourites_.remove(key);
        } else {
            Rom rom = shown.game.rom;
            // From Downloads, before the server has said what it has.
            const Item* const item = rom.files.empty() ? queued_game(shown) : nullptr;
            if (item) rom.files = item->rom.files;
            rom.console = console_name_of(rom);
            rom.cover = cover_without_server(origin_of_page(shown), rom.cover);
            favourites_.remove(key);  // a game that had this number before
            message = favourites_.add(key, rom);
        }
        on.message = std::move(message);
        favouritesStale_ = !show_change(shown, key) || stale;
    }
    // The change of one of them, without a look through all games, because the player waits for it. False when more has to change: that is
    // left to the Jobs thread, see next_favourites.
    bool show_change(const GamePage& shown, const std::string& key) {
        const int id = shown.game.rom.id;
        if (myGamesWait_) return false;
        if (is_own(shown.game.rom)) {
            if (!ownGames_.is_shown(id) || ownGames_.key(id) != key) return false;
        } else if (!key.starts_with(myGames_.server() + ":")) {
            return true;  // no list has it
        }
        const bool now = is_listed(id, key);
        const auto place = std::ranges::lower_bound(favouriteIds_, id);
        const bool before = place != favouriteIds_.end() && *place == id;
        if (now && !before) favouriteIds_.insert(place, id);
        if (!now && before) favouriteIds_.erase(place);
        show_own_tiles();
        return my_games() ? !favourites_open() && !my_filter().favourites : !filter_.favourites;
    }
    // For jobs, locks. What a change of the favourites has left to do, also after the memory was too short for it.
    bool next_favourites() {
        const std::lock_guard<Lock> guard(lock_);
        const uint64_t now = seconds_();
        if (!favouritesStale_ || (now < favouritesAgain_ && favouritesAgain_ <= now + walkSeconds)) return false;
        try {
            list_favourites();
        } catch (const std::exception&) {
            favouritesAgain_ = now + walkSeconds;  // the other jobs go on meanwhile
            return false;
        }
        return true;
    }
    bool learn_favourite(const Rom& now, bool newest = false) {
        Rom rom = now;
        rom.console = console_name_of(rom);
        rom.cover = cover_without_server(my_.origin, rom.cover);
        return favourites_.learn(game_key(myGames_.server(), rom.id), rom, newest);
    }
    // What the server has just said of a game. It can have given the number of a favourite to another one.
    void learn_from_server(const Rom& rom) {
        if (myGamesWait_ || !favourites_.has(game_key(myGames_.server(), rom.id)) || !learn_favourite(rom, true)) return;
        favouritesStale_ = my_.unsettled = true;  // one of the player's own files can have waited for this, see Favourites::join
    }
    // After anything has changed in favourites_, myGames_ or ownGames_: which ones of them can be shown.
    void list_favourites() {
        favouritesStale_ = true;  // when this throws, it is done again
        std::vector<int> ids;
        if (!myGamesWait_) ids = favourites_.ids(myGames_.server());
        std::erase_if(ids, [&](int id) { return !is_listed(id, game_key(myGames_.server(), id)); });
        if (const std::vector<std::string> own = favourites_.own(); !own.empty() && !myGamesWait_)
            ownGames_.each_shown([&](const MoreGames::More& one) {
                if (std::ranges::binary_search(own, ownGames_.key(one.id))) ids.push_back(one.id);
            });
        std::ranges::sort(ids);
        favouriteIds_ = std::move(ids);
        show_own_tiles();
        if (!my_games() && filter_.favourites) {
            choose_locally();
            show_matching();
        }
        list_my_games();
        favouritesStale_ = false;
    }

    // Needs lock_ held.
    std::string console_name_of(const Rom& rom) const {
        const auto found = std::ranges::find(consoles_, rom.platformSlug, [](const Console& one) { return one.platform.slug; });
        if (found != consoles_.end()) return found->platform.name;
        return !rom.console.empty() ? rom.console : std::string(console_name(rom.platformSlug));
    }

    // Home does it at once. When the memory was too short for it, it is tried again here.
    bool learn_later() {
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!myGamesWait_ || account_now().origin.empty() || !has_menu()) return false;
            if (seconds_() < my_.again && my_.again <= seconds_() + walkSeconds) return false;
            my_.again = seconds_() + walkSeconds;
        }
        learn_my_games();
        return true;
    }
    // One step of what is behind all that the player waits for: new games are looked for, those that are known are looked at once more,
    // and a console's saved list is looked through when its games on the stick have changed. In the end all of it is saved.
    bool next_my_games() {
        if (learn_later() || learn_notes_again()) return true;
        std::vector<Rom> roms;
        size_t fresh = 0;
        bool meets = false, seeks = false, searches = false;
        std::string from;
        {
            const std::lock_guard<Lock> guard(lock_);
            // When the clock was set back, the time to wait for is far away.
            if (my_.origin.empty() || !held_.empty() || !has_menu() || (seconds_() < my_.again && my_.again <= seconds_() + walkSeconds)) return false;
            meets = my_.away || my_.woke || !myGames_.known();
            from = my_.origin;
            if (!meets) {
                const bool mayWalk = !updater_.writes();
                for (const Rom& rom : my_.fresh)
                    if (mayWalk && roms.size() < lookedAtOnce) roms.push_back(rom);
                fresh = roms.size();
                const std::vector<int> ids = fresh > 0 || !mayWalk ? std::vector<int>() : myGames_.to_look_at(lookedAtOnce);
                for (const int id : ids)
                    if (std::optional<Game> game = myGames_.game(id)) roms.push_back(std::move(game->rom));
                if (roms.empty()) myGames_.looked_at(ids);
                if (my_.unsettled && my_.settled != seconds_()) settle_my_games();
                // A download that only waits for the network, or for the player, leaves the stick alone.
                const bool quiet = (to_go(items_) == 0 || queue_.line() != Line::Running) && mayWalk;
                seeks = (my_.seek || my_.seeks) && quiet;
                // A console whose list is still to come would be passed over.
                searches = !my_.consoles.empty() && quiet && !listsHalf_.all.going();
                if (roms.empty() && !seeks && !searches && !myGames_.changed() && !ownGames_.changed() && !notes_changed()) return false;
            }
            my_.again = seconds_() + walkSeconds;  // unless all goes well
        }
        if (meets) {
            meet_drive_again();
            const std::lock_guard<Lock> guard(lock_);
            return my_.again == 0;
        }
        bool well = true;
        std::optional<StickWalk> walk;
        if (!roms.empty() || seeks || searches) {
            walk.emplace(updater_);
            if (!walk->may) return true;  // an update has begun just now: they are still to be done
        }
        if (!roms.empty()) well = look_for(std::move(roms), from, true).there;
        else if (seeks) well = next_own_games();
        else if (searches) well = look_through_next(from);
        else well = save_my_games();
        const std::lock_guard<Lock> guard(lock_);
        if (well && fresh > 0 && !my_.woke) my_.fresh.erase(my_.fresh.begin(), my_.fresh.begin() + static_cast<std::ptrdiff_t>(std::min(fresh, my_.fresh.size())));
        if (well && !std::exchange(my_.unsure, false)) my_.again = 0;
        return true;
    }
    // One step of looking for the games that aren't RomM's, see own_finder.hpp. False when the drive was away.
    bool next_own_games() {
        try {
            return look_for_own_games();
        } catch (const std::exception&) {
            // Out of memory, perhaps with only a part of what the step has found: from the start, once there is more. When that doesn't
            // help, what comes after it has its turn: the looks through the lists, and saving.
            const std::lock_guard<Lock> guard(lock_);
            my_.gaveUp = ++my_.seekTries >= mostSeekTries;
            end_own_games(!my_.gaveUp);
            throw;
        }
    }
    // Needs lock_ held.
    void end_own_games(bool again) {
        finder_.stop();
        my_.seeks = false;
        my_.seek = my_.seek || again;
    }
    bool look_for_own_games() {
        bool begins = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            begins = std::exchange(my_.seek, false);
            my_.seeks = true;
        }
        if (begins) {
            ownWhole_ = true;
            if (!stickTried_) scan_stick(false);
            ownWhole_ = stickScanned_;
            finder_.begin(stick_, stickScanned_, consoles_to_seek());
        }
        const OwnFinder::Change change = finder_.step(ownGames_, myGames_, folders_);
        const bool there = drive_is_there(), differs = !change.gone.empty() || !change.fresh.empty();
        const std::optional<bool> own = there && differs ? own_drive() : std::nullopt;
        const std::lock_guard<Lock> guard(lock_);
        if (!there) return end_own_games(true), no_index_now(), false;
        if (differs && (!own || *own == my_.foreign)) {  // as in note_my_games
            end_own_games(true);
            my_.woke = true;
            my_.unsure = !own;
            return true;
        }
        // To sort the list takes long, and the page waits for it: once a second is enough, see next_my_games.
        my_.unsettled = my_.unsettled || differs;
        ownGames_.drop(change.gone);
        for (const auto& [game, rom] : change.fresh) {
            if (!ownGames_.has_room_for(game)) {
                finder_.stop();  // nor for those after it
                break;
            }
            if (rom == 0 && !game.other) look_through_again(game.slug);
            ownGames_.put(game, rom);
        }
        const bool done = !finder_.running();
        if (done) {
            end_own_games(false);
            tell_consoles();
        }
        if (done || !change.gone.empty()) settle_my_games();
        if (done) {
            look_at_own_page();
            my_.seekTries = 0;
        }
        return true;
    }
    // Needs lock_ held. There is a new file for this console: whether the server has it is only known after another look through its list.
    void look_through_again(const std::string& slug) {
        ownGames_.set_listed(slug, false);
        myGames_.forget_mark(slug);
        for (const Console& console : consoles_) {
            if (console.platform.slug != slug || !playable(console)) continue;
            if (through_.console == console.platform.id) through_ = {};
            look_through(console.platform);
        }
    }
    // Locks. Those whose games need an emulator: first those of the server, because two can have one folder.
    std::vector<OwnGames::Console> consoles_to_seek() {
        const std::lock_guard<Lock> guard(lock_);
        std::vector<OwnGames::Console> consoles;
        const auto add = [&](const std::string& slug, const std::string& name, const std::string& folder) {
            if (needs_program(slug) && !std::ranges::contains(consoles, slug, &OwnGames::Console::slug)) consoles.push_back({slug, name, folder});
        };
        for (const Console& console : consoles_)
            add(console.platform.slug, console.platform.name, console_folder(console.platform.slug, console.platform.folder, folders_));
        // Without the server's list, as it was the last time.
        if (consoles_.empty())
            for (const OwnGames::Console& console : ownGames_.consoles()) {
                const auto chosen = folders_.retro.find(console.slug);
                add(console.slug, console.name, chosen == folders_.retro.end() || chosen->second.empty() ? console.folder : chosen->second);
            }
        for (const std::string& slug : retro_slugs()) add(slug, std::string(console_name(slug)), console_folder(slug, "", folders_));
        for (const OwnGames::Console& console : consoles) ownGames_.set_console(console);
        for (const auto& [slug, name] : {std::pair("psp", "PlayStation Portable"), std::pair("psx", "PlayStation")}) {
            const auto found = std::ranges::find(consoles_, slug, [](const Console& one) { return one.platform.slug; });
            if (found != consoles_.end()) ownGames_.set_console({slug, found->platform.name, ""});
            else if (!std::ranges::contains(ownGames_.consoles(), slug, &OwnGames::Console::slug)) ownGames_.set_console({slug, name, ""});
        }
        return consoles;
    }
    // Needs lock_ held. Of a console that the server doesn't have, no game is in RomM. Of one that is still looked through, nobody knows.
    void tell_consoles() {
        if (consoles_.empty()) return;
        for (const OwnGames::Console& console : std::vector(ownGames_.consoles())) {
            const auto found = std::ranges::find(consoles_, console.slug, [](const Console& one) { return one.platform.slug; });
            if (found == consoles_.end()) ownGames_.set_listed(console.slug, true);
            else if (std::ranges::contains(my_.consoles, found->platform.id, &Platform::id) && myGames_.mark_of(found->platform.id) == 0)
                ownGames_.set_listed(console.slug, false);
        }
    }
    // Needs lock_ held. The open page of such a game, whose file can be gone.
    void look_at_own_page() {
        if (screen_ != Screen::Game || !is_own(library_.game.rom)) return;
        Game& game = library_.game;
        std::optional<Game> now = ownGames_.game(game.rom.id);
        if (now) game = std::move(*now);
        else game.onThisPs3 = false;
        list_open_games();
    }
    // What a console has on the stick. 0: nothing.
    uint32_t mark_now(const Platform& console) {
        std::vector<std::string> here;
        const std::string folder = console_folder(console.slug, console.folder, folders_);
        if (zip_endings(console.slug).empty()) {
            const std::vector<Rom> one = {{.id = 0, .name = "", .platformSlug = console.slug, .cover = "", .files = {}}};
            if (const Stick* stick = stickTried_ ? stick_for_psp(one) : stick_for(one, false)) {
                for (const Installed& game : stick->games()) here.push_back(game.path + " " + std::to_string(game.bytes));
                for (const Stick::Other& other : stick->others())
                    if (!is_this_app(files_, other.path).value_or(true)) here.push_back(other.path);  // an update changes those
            }
        } else {
            files_.list(folder, here);
        }
        if (here.empty()) return 0;
        uint32_t sum = sum_of(folder + "\n");
        for (const std::string& name : here) sum = sum_of(name + "\n", sum);
        return std::max<uint32_t>(sum, 1);
    }
    // False when the drive was away.
    bool look_through_next(const std::string& from) {
        Platform console{};
        {
            const std::lock_guard<Lock> guard(lock_);
            console = my_.consoles.front();
        }
        const auto done = [&](bool all) {
            const std::lock_guard<Lock> guard(lock_);
            if (all) {
                myGames_.set_mark(console.id, console.slug, through_.mark);
                ownGames_.set_listed(console.slug, through_.complete);
                list_my_games();
            }
            through_ = {};
            std::erase_if(my_.consoles, [&](const Platform& one) { return one.id == console.id; });
            if (my_.consoles.empty()) list_my_games();
        };
        if (through_.console != console.id) {
            through_ = {.console = console.id, .mark = mark_now(console)};
            if (through_.mark == 0) done(false);
            return true;
        }
        if (!through_.begun) {
            if (lists_.read_on(from, console.id)) return true;  // a part of it in each step
            const size_t games = lists_.count(from, console.id);
            through_.begun = true;
            through_.mark = std::max<uint32_t>(sum_of(std::to_string(games), through_.mark), 1);
            bool same = games == 0;
            {
                const std::lock_guard<Lock> guard(lock_);
                // own-games.dat forgets with another server which lists were looked through.
                same = same || (through_.mark == myGames_.mark_of(console.id) && ownGames_.listed(console.slug));
            }
            if (same) return done(false), true;
            RomOrder order;
            const bool known = std::ranges::any_of(allSorts, [&](Sort sort) { return lists_.order(from, console.id, sort, order); });
            if (!known) return done(false), true;
            const std::lock_guard<Lock> guard(lock_);
            std::erase_if(order.ids, [&](int id) { return myGames_.has(id); });
            through_.ids = std::move(order.ids);
        }
        const size_t count = std::min(through_.ids.size(), lookedAtOnce);
        const std::vector<int> ids(through_.ids.end() - static_cast<std::ptrdiff_t>(count), through_.ids.end());
        std::vector<Rom> roms;
        for (std::optional<Rom>& rom : lists_.games(from, console.id, ids))
            if (rom) roms.push_back(std::move(*rom));
        through_.complete = through_.complete && roms.size() == ids.size();
        if (!roms.empty()) {
            const Looked looked = look_for(std::move(roms), from, true);
            if (!looked.there) return false;  // they are looked for again
            through_.sure = through_.sure && looked.sure;
        }
        // Without it nothing could be read, from the list or from the stick.
        if (!drive_is_there()) return through_ = {}, false;
        through_.ids.resize(through_.ids.size() - count);
        if (through_.ids.empty()) done(through_.sure);
        return true;
    }

    // Whether it is the drive that the app was started from: nothing about its games belongs on another one. Nothing when that can't be
    // read now.
    std::optional<bool> own_drive() {
        char id[64];
        size_t got = 0;
        const FileResult result = files_.read(install_id_path(), 0, id, sizeof id, got);
        if (result == FileResult::Failed) return {};
        const std::string_view now(id, got);
        // The drive had none at the start, and was full, for example.
        if (idUnwritten_ && !valid_install_id(now)) {
            idUnwritten_ = !files_.write_atomic(install_id_path(), installId_);
            return !idUnwritten_ || drive_is_there() ? std::optional(true) : std::nullopt;
        }
        // At the start it couldn't be read, so installId_ is only for this run.
        if (std::exchange(idUnread_, false)) driveId_ = now;
        return result == FileResult::Ok && now == (driveId_.empty() ? installId_ : driveId_);
    }
    // The one rule for all that the app keeps about games: it is only read from the own drive, and only written there. So each file is asked
    // about right before that, whatever was known a moment ago.
    bool on_own_drive() { return own_drive().value_or(false); }
    // Needs lock_ held. What the app keeps about games, whichever are here. What was chosen for Play can be there before its file was read.
    bool notes_changed() const {
        return (played_.known() && played_.changed()) || (favourites_.known() && favourites_.changed()) || playChoices_.changed();
    }
    // One of those files. Locks, and doesn't throw. unsaved: whether the player has to know that it isn't there yet.
    template <typename Kept, typename Write>
    bool save_note(Kept& kept, bool& unsaved, Write write) {
        bool well = false;
        uint32_t version = 0;
        try {
            std::optional<std::string> content;
            {
                const std::lock_guard<Lock> guard(lock_);
                if (!kept.changed()) return !(unsaved = false);
                version = kept.version();
                content = kept.to_write();
            }
            well = content && on_own_drive() && write(files_, std::move(*content));
        } catch (const std::exception&) {
            well = false;  // out of memory
        }
        const std::lock_guard<Lock> guard(lock_);
        if (well) kept.written(version);
        unsaved = !well;
        return well;
    }
    // Needs lock_ held.
    std::string unsaved_text() const {
        if (favouritesUnsaved_ && choicesUnsaved_) return "Favourites and the choice of emulator aren't saved yet.";
        return favouritesUnsaved_ ? "Favourites aren't saved yet." : choicesUnsaved_ ? "The choice of emulator isn't saved yet."
                                     : choiceLeftOut_ ? "There was no room for the last choice of emulator." : "";
    }
    // What was played, the favourites, and which games are here. False when something couldn't be written, so that it is tried again. Writes nothing
    // while the PSP is about to sleep.
    bool save_my_games(bool onlyNotes = false) {
        bool saves = false;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!held_.empty() && !stop_) return true;
            saves = !onlyNotes && myGames_.known() && (myGames_.changed() || ownGames_.changed());
            if (!saves && !notes_changed()) return true;
            savesRecords_ = true;  // so that holding waits
        }
        struct Done {
            std::atomic<bool>& saves;
            ~Done() { saves = false; }
        } const done{savesRecords_};
        const std::optional<bool> own = own_drive();  // first, because packing thousands of games takes long
        std::optional<std::string> games, others;
        std::string server;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!own || !*own) {
                favouritesUnsaved_ = favourites_.known() && favourites_.changed();
                choicesUnsaved_ = playChoices_.changed();
            }
            if (own && *own == my_.foreign) {  // it was changed for another one, and nobody has said so: meet_drive_again comes first
                my_.woke = true;
                if (!*own) return true;
                saves = false;
            }
            if (!own || !*own) return false;
        }
        // The small ones first and each by itself: a failure of one, or too little memory for the large ones, doesn't keep back the others.
        bool playedUnsaved = false;
        const bool playedWell = !played_.known() || save_note(played_, playedUnsaved, write_played);
        const bool favouritesWell = save_note(favourites_, favouritesUnsaved_, write_favourites);
        try {
            load_play_choices();  // what was chosen before the file could be read is only a part of it
        } catch (const std::exception&) {
            // Then it isn't written.
        }
        const bool choicesWell = save_note(playChoices_, choicesUnsaved_, write_play_choices);
        {
            const std::lock_guard<Lock> guard(lock_);
            if (saves && myGames_.changed()) games = myGames_.to_write();
            if (saves && ownGames_.changed()) others = ownGames_.to_write();
            server = myGames_.server();
        }
        const auto written = [this](std::optional<std::string>& content, const auto& write) {
            try {
                return !content || (on_own_drive() && write(std::move(*content)));
            } catch (const std::exception&) {
                return false;
            }
        };
        const bool gamesWell = written(games, [&](std::string text) { return write_my_games(files_, server, std::move(text)); });
        const bool othersWell = written(others, [&](std::string text) { return write_own_games(files_, std::move(text)); });
        const std::lock_guard<Lock> guard(lock_);
        if (games) myGames_.written(gamesWell);
        if (others) ownGames_.written(othersWell);
        return playedWell && favouritesWell && choicesWell && gamesWell && othersWell;
    }
    // Before the app closes. Doesn't throw.
    void write_my_games_at_end() {
        try {
            save_my_games();
        } catch (const std::exception&) {
            // The next start finds the games again. The rest is there: it was written first.
        }
    }
    // The player waits for the game, so it starts whatever happens here.
    void note_and_start(GameStart& start, const std::string& game) {
        try {
            learn_played();  // when the file couldn't be read before
            {
                const std::lock_guard<Lock> guard(lock_);
                played_.started({.game = game, .when = seconds_(), .file = start.from.path, .program = start.program});
            }
            save_my_games(true);
        } catch (const std::exception&) {
            // Then nobody knows that it was played.
        }
        leaves_ = true;
        const std::lock_guard<Lock> guard(lock_);
        start_ = std::move(start);
    }

    // ---- Downloads

    void key_on_tab_downloads(Key key) {
        if (key == Key::Back) return close_downloads();
        if (key == Key::ChangeView) return clear_finished();
        if (items_.empty()) return;
        const Item item = items_[page(Screen::Downloads).cursor];
        const bool finished = item.state == State::Ready;
        if (key == Key::Ok && finished) {
            open_queue_game(item);
        } else if (key == Key::Ok || (key == Key::Select && finished)) {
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
            case Option::GamePage: {
                const auto now = std::ranges::find(items_, item.id, &Item::id);
                if (now != items_.end()) open_queue_game(*now);
                return;
            }
            case Option::Remove: queue_.remove(item.id); break;
            case Option::Delete: return delete_finished(item);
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
            offer.room = room_for({.items = in_queue_order(plan.start), .skipped = skipped, .drive = drive(), .leftOut = left_out_text(names_of(offer.leftOut.unread), offer.leftOut.gone, offer.leftOut.notSelected)}, plan.freeBytes);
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
                if (room && room->outdated()) room->fail(about_drive("The " RB_STORAGE " isn't there.", wish.drive));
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
                local_.look_again_at_all();
                look_for_my_games();
                list_open_games();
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
            local_.look_again_at_all();
            look_for_my_games();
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
        shown->wait(drive());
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
        std::string looked = drive();
        if (choice.what == FolderChoice::Drive) {
            const std::string other(choice.folder == gameDrives[0] ? gameDrives[1] : gameDrives[0]);
            looked = other;
            later([this, other, visit = ownVisit_] {
                Folders found = find_folders(files_, other, &stop_);
                {
                    const std::lock_guard<Lock> guard(lock_);
                    if (visit != ownVisit_ || !own_page<FoldersPage>()) return;
                    use_folders(std::move(found));
                }
                update_folders(visit, about_drive("The folders were looked up again on the memory stick.", other));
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
        shown->wait(looked);
    }
#else
    static void ask_for_folders() {}
    static void open_folders() {}
    static void open_play_settings() {}
    static void find_on_stick(Game&, const Stick*, const BatchPlan&) {}
    static bool saw_all(const Stick*) { return true; }
    void look_at_games_again() { look_for_licences(); }
    static void update_options() {}
    static bool changes_are_lost() { return false; }
    static std::string next_try_text() { return {}; }
    static void name_consoles(std::vector<Item>&) {}
    static std::string time_for(const Game&) { return {}; }
    static std::string in_list(const Item& item) { return item_state(item); }
    static void finish_view(View&, Screen) {}
    static std::string tab_bar(Screen) { return {}; }
    static std::vector<std::pair<Key, std::string>> tab_keys(Screen) { return {}; }
#endif

    // ---- What the View adds

#ifdef RB_PSP
    static bool shows_room() { return false; }
#else
    bool shows_room() const { return own_page<RoomPage>() != nullptr; }
#endif
    // One page, without what is below or on top of it.
    View view_of(Screen screen) const {
        View view;
#ifdef RB_PSP
        if (screen == Screen::Continue) {
            view = view_of(Screen::Home);
            view.keys = tab_keys(screen);
            if (const std::string& message = page_of(screen).message; !message.empty()) {
                view.message = message;
                view.waiting = is_busy(screen);
            }
            return view;
        }
#endif
        const Page& page = page_of(screen);
        const std::string origin = account_now().origin;
        view.kind = kind(screen);
        if (sideMenu && has_menu()) {
            for (const auto& [place, text] : menuPlaces)
                view.menu.push_back({text, place == MenuPlace::Downloads ? static_cast<int>(to_go(items_)) : 0});
            view.place = static_cast<int>(shows_room() ? MenuPlace::Downloads : place_);  // the page for making room is for those
            view.inMenu = in_menu();
            view.who = shown_server(origin);
            view.connection = connection_;
        }
        view.title = page.title;
        view.message = screen == Screen::Downloads ? downloads_message() : page.message;
        const bool game = screen == Screen::Game || screen == Screen::QueueGame;
        if (game && view.message.empty()) view.message = game_page_of(screen).note;
#ifdef RB_PSP
        if (game && view.message.empty()) view.message = unsaved_text();
#endif
        if (screen == Screen::Home && view.message.empty() && !busy_ && !consoles_.empty() && shown_consoles() == 0)
            view.message = "Your RomM server has no games for this " RB_DEVICE ".\nSettings can show all consoles.";
        if (screen == Screen::Address && view.message.empty())
            view.message = "Type the address of your RomM server, for example romm.example.com";
        if (!sideMenu && screen == Screen::Pairing && view.message.empty() && pairing_) view.message = "Waiting for you to allow it";
        view.waiting = is_busy(screen) || still_asks(screen) || (screen == Screen::Own && own_.back()->waiting());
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
#ifdef RB_PSP
        if (screen == Screen::Home) homeChanged_ = false;
#endif
        if (screen == Screen::Downloads) view.detail = queue_text(items_);
        if (screen == Screen::Own) {
            view.detail = page.detail;
            view.space = own_.back()->space();
        }
        if (screen == Screen::Games) {
            games_.cursor_seen();
            const int first = games_.first(), total = std::max(games_.total(), 0);
            for (int place = first; place < std::min(first + shape().shown, total); ++place) view.cells.push_back(cell_at(place, origin));
            view.asList = asList_.value;
            view.first = first;
            view.total = total;
            if (total > 0) {
                view.cursor = games_.cursor() - first;
                view.detail = games_text(shown_games());
            }
            for (const Letter& letter : games_.letters()) view.letters += letter.name;
            view.letter = games_.letter();
            view.fromZ = !my_games() && sort_for(source_) == Sort::NameDown;
            if (view.message.empty()) {
                view.message = games_message();
                view.waiting = games_missing() && listProblem_.empty();
#ifdef RB_PSP
                view.waiting = (view.waiting && !cannot_filter()) || (total == 0 && walking() == Walking::Goes);
                if (my_games() && games_.total() == 0) view.waiting = !my_.away && search_.empty() && !my_filter().any() && !favourites_open() && looks_for_my_games();
#endif
            }
#ifdef RB_PSP
            if (my_games() && my_filter().any() && total > 0) view.detail = filter_text(my_filter(), short_console(my_filter().console)) + ": " + view.detail;
            if (filter_.any() && games_.total() >= 0) {
                view.detail = filter_text(filter_) + ": " + (walking() == Walking::No ? games_text(static_cast<size_t>(total))
                                                                                    : number_text(static_cast<size_t>(total)) + " so far");
            }
#endif
        }
        if (game) view.cells.push_back(cell(game_page_of(screen).game));
#ifdef RB_PSP
        if (game) view.cells.back().favourite = is_marked(game_page_of(screen));
#endif
        if (screen == Screen::Pairing && pairing_) view.qr = shown_address(pairing_->code.pageWithCode);
        view.bar = bar(screen);
        view.keys = keys(screen);
        if (!sideMenu) finish_view(view, screen);
        return view;
    }

    // The games in the list.
    size_t shown_games() const {
        const auto total = static_cast<size_t>(std::max(games_.total(), 0));
#ifdef RB_PSP
        if (my_games() && total > 0 && games_.ids().front() == surpriseId) return total - 1;
#endif
        return total;
    }
    // origin: of the server that is paired.
    Cell cell_at(int place, const std::string& origin) const {
        if (!games_.loaded(place)) return {.loaded = false};
        const Game* game = games_.at(place);
        if (!game) return {.name = "This game can't be shown"};
        Cell result = cell(*game);
#ifdef RB_PSP
        if (game->rom.id == surpriseId) return {.id = surpriseId, .name = surpriseText, .state = asList_.value ? "" : "Opens one of these games"};
        if (is_own(game->rom)) {
            result.state = game->notInRomm ? notInRommText : "On this " RB_DEVICE;
            result.size = game->hereBytes > 0 ? size_text(game->hereBytes) : "";
            return result;
        }
#endif
        if (!asList_.value && sideMenu) return result;
        if (const Item* item = download_of(*game, origin)) {
            result.state = in_list(*item);
            result.inDownloads = true;
        } else if (game->is_here()) {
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
                .onThisPs3 = game.is_here(),
                .selected = std::ranges::any_of(selected_, [&](const Game& g) { return g.rom.id == game.rom.id; }),
                .console = all_consoles() || my_games() ? short_console(game.rom.console) : "",
                .time = time_for(game),
                .favourite = is_favourite(game.rom)};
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
            case Screen::Continue:
            case Screen::Game:
            case Screen::QueueGame:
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
                if (console_at_cursor() && (on_shelf() || console_at_cursor()->why.empty())) add(Key::Ok, "Open");
                if (shown_consoles() > 0) add(Key::Search, "Search all");
                add(Key::Back, "Menu");
                return keys;
            case Screen::Settings:
                if (on_setting(serverText) || on_setting(showAllText) || on_setting(deleteZipsText)) add(Key::Ok, "Change");
                if (on_setting(emulatorsText)) add(Key::Ok, "Open");
                if (on_setting(reportText)) add(Key::Ok, "Save");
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
                if (source_.kind != Source::Here) add(Key::Sort, "Sort");
                if (games_.total() > shape().page()) add(Key::Next, "Page");
                if (!games_.letters().empty()) add(Key::NextLetter, "Letter");
                // Without a selection Start opens Downloads here too. The bar has no room to say so.
                if (!selected_.empty()) add(Key::Downloads, "Download");
                add(Key::Back, !search_.empty() && !search_everywhere() ? "End the search" : source_.kind == Source::Collection ? "Collections" : "Home");
                return keys;
            case Screen::Game:
                if (at_row(library_)) {
                    const GameRow::Kind kind = library_.rows[at].kind;
                    if (kind == GameRow::Play) add(Key::Ok, "Play");
                    if (kind == GameRow::Choice) add(Key::Select, "Choose");
                    if (kind == GameRow::Queued) add(Key::Ok, "Open Downloads");
                    if (kind == GameRow::Licence || kind == GameRow::Download) add(Key::Ok, "Download");
                }
                add_pages();
                add(Key::Back, "Back");
                if (!button(library_)) break;
                add(Key::Downloads, *button(library_) == GameRow::Licence ? licenceButton : "Download");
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
            case Screen::Continue:
            case Screen::QueueGame: return keys;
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
    static constexpr char reportName[] = "RomMBridge-report.txt";
    static constexpr char emulatorsText[] = "Emulators and BIOS files";  // only on a PS3
    static constexpr char reportText[] = "Save a problem report";  // only on a PS3
    // These are only on a PSP.
    static constexpr char networkText[] = "Wi-Fi connection";
    static constexpr char whenDoneText[] = "When downloads are done";
    static constexpr char foldersText[] = "Folders";
    static constexpr char coversText[] = "Lists and covers";
    static constexpr char playText[] = "Play with";
    static constexpr int myGamesId = -1, favouritesId = -2;  // of platform_ while one of these lists is open; no console has them
    static constexpr char updatesText[] = "App updates";
    static constexpr uint64_t tidySeconds = 20;
    static inline const std::string searchAll = "Search all consoles";

    Files& files_;
    // Written when the player has seen the reminder about the automatic power-off.
    const std::string remindedPath_ = std::string(data_folder()) + "/reminded.txt";
    const std::function<uint64_t()> seconds_;
    const std::unique_ptr<Http> jobsHttp_, coversHttp_, queueHttp_;
    // Only the Jobs thread changes it, with lock_ held, so that thread may read it without. It changes only on a PSP.
    Folders folders_;
#ifdef RB_PSP
    // These are for the Jobs thread.
    Stick stick_{files_};
    DiscIds discIds_{files_, std::string(data_folder()) + "/eboot-ids.tsv"};
    PlacedFiles placed_{files_, std::string(data_folder()) + "/placed.tsv"};
    SavedCovers saved_{files_, std::string(data_folder()) + "/covers", seconds_};  // for any thread, see there
    SavedLists lists_{files_, std::string(data_folder()) + "/lists", seconds_};    // the same
    bool stickScanned_ = false;  // all of it, and nothing is known to have changed since
    bool stickTried_ = false;    // that didn't work, and nothing is known to have changed since
    std::string stickDrive_;     // the drive of the last scan
    bool playing_ = false;       // a job of playJobs_ runs
    bool stickWaits_ = false;    // the last look at the stick had to be without a scan, because of an update
    bool walkMissed_ = false;    // the same, since walk_again
    bool leaves_ = false;        // a game is to start, so nothing that was interrupted for it goes on
    // The console whose saved list is looked through for My games.
    struct Through {
        int console = 0;
        uint32_t mark = 0;           // see MyGames::mark_of. Of the stick alone until it has begun
        bool begun = false;          // the list's index was read
        std::vector<int> ids = {};   // of the games that are still to be looked for
        bool sure = true;            // all of the stick could be read
        bool complete = true;        // each game of the list was in it
    } through_;
    static constexpr int mostUnreadTries = 6, mostSeekTries = 3;
    int unreadTries_ = 0;       // so often the file of My games couldn't be read
    uint64_t unreadAgain_ = 0;  // the second from which on another try counts
    const std::function<void(const char*, long long)> log_;
    FilterLog filterLog_;  // needs lock_ held
    std::optional<GameStart> start_;  // the same: what take_start gives
#else
    // These two are for the Jobs thread: what the last look at the drive found that may be deleted, and whether that was all.
    std::vector<Installed> removable_;
    bool allRemovable_ = false;
    bool movedToDelete_ = false;  // the file of moved_server.hpp, once queue.tsv has the new address
    bool reporting_ = false;
    std::optional<Ps3Start> start_;  // needs lock_ held: what take_start gives
#endif
    ServerCheck serverCheck_;  // for the Jobs thread
    std::atomic<bool> stop_ = false;
    std::atomic<bool> giveWay_ = false;  // what the Jobs thread waits for is to end: for stop or for playJobs_. Only on a PSP
    std::atomic<bool> roomStop_ = false;  // the look at the drive for making room is to end; only on a PS3
    std::atomic<bool> queueStop_ = false;  // also while hold wants it
    std::atomic<bool> queueRuns_ = false;  // Queue::run is working
    std::atomic<bool> savesCover_ = false;  // see Saving; only on a PSP
    std::atomic<bool> savesList_ = false;   // the same on the Jobs thread
    std::atomic<bool> savesNotes_ = false;  // the same for WalkNotes
    std::atomic<bool> savesRecords_ = false;  // the same for DiscIds
    std::atomic<bool> coversAsk_ = false;   // the Covers thread waits for the server
    std::atomic<bool> queueDone_ = false;  // the last run that had something to do ended by itself; only on a PSP

    mutable Lock accountLock_;
    Account account_;
    std::atomic<Connection> connection_ = Connection::Unknown;  // with that server; changes only under accountLock_
    std::string queueToken_, refusedToken_;  // the last one the queue got, and the last one of those that was refused

#ifdef RB_PSP
    Surprise surprise_;      // needs lock_ held
    bool idUnread_ = false;  // for the Jobs thread, once the app is made
    bool idUnwritten_ = false;  // the same: there was none, and no room for it
    std::string driveId_;    // the same: what the file says since then
#endif
    const std::string installId_;
    Lease lease_;
    Queue queue_;  // has its own lock
    const std::function<std::string()> networkName_;  // these two are for the main thread, see Outside
    const std::function<void()> chooseNetwork_;
    const std::function<std::string(std::string_view)> smallCover_;  // see Outside
    CoverCounts* const coverCounts_;
    const std::function<std::string(const std::string&, bool&)> packCover_, unpackCover_;  // see Outside
    const bool startsGames_;                        // the same
#ifdef RB_PSP
    const std::function<bool()> extraMemoryOff_;    // the same
    Updater updater_;  // has its own locks
    const TextLines textLines_;  // see Outside
    int aboutVisits_ = 0;        // needs lock_ held
#endif

    mutable Lock lock_;
    std::deque<std::function<void()>> jobs_;
#ifdef RB_PSP
    std::deque<std::function<void()>> playJobs_;  // see play_first
#endif
    bool accountToDelete_ = false;  // a job is to disconnect, and hasn't deleted the account file yet
    std::string coversToDelete_;    // the origin of the server whose saved covers go with it; only on a PSP
    int lastVisit_ = 0;             // no two visits have the same number, also not of two pages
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
    std::optional<std::string> addressToWrite_;  // typed_, until a job has written it
    std::optional<Pairing> pairing_;

    std::vector<Console> consoles_;  // all with games, first those that the PS3 can play
    Remembered<bool> showAll_{.path = std::string(data_folder()) + "/consoles.txt",
                              .lines = {{false, "playable\n"}, {true, "all\n"}}};
    Remembered<bool> keepZips_{.path = std::string(data_folder()) + "/keep-zips.txt",
                               .lines = {{false, "delete\n"}, {true, "keep\n"}},
                               .known = !canKeepZips};  // without the setting the file is never read, and no zip stays
    int homeCursor_ = 0, homeFirst_ = 0;        // places among Home's tiles
    bool homeTouched_ = false;                  // the player has used the cursor there
#ifndef RB_PSP
    int shelfCursor_ = -1;                      // in the row above them; -1 when the cursor isn't there
    std::vector<Collection> collections_;       // that the page Collections had last
    std::pair<int, int> hereSeen_ = {};         // of the look for the games on this PS3: how many of how many. Zeros when it doesn't go on
    // What that look found. Only for the Jobs thread. It stays until the app ends, so a second look is quick.
    struct HereGames {
        std::string origin = {};
        std::vector<int> consoles = {};
        int next = 0;  // the place in all games of these consoles where it goes on
        bool done = false;
        int visit = 0;  // of the list that it was last brought up to date for
        std::vector<Rom> roms = {};
    } here_;
#endif
    std::map<std::string, PictureFile> icons_;  // by Console::icon, at most iconsKept
    std::set<std::string> noIcon_;              // those that the server doesn't have. Never written to the drive
    int iconTries_ = 0;                         // another one each time that failed icons may be asked for again
    Source source_ = {};   // of the list; where it isn't Console, platform_ only has the title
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
    // Those of covers_near that aren't on the drive; only on a PSP. With a second: nobody knows, because the drive was away, and from then
    // on it is looked at again.
    std::map<std::string, uint64_t> notSaved_;
    std::map<std::string, std::string> packed_;  // those that were read with another one and have still to be unpacked; only on a PSP
    // For the Covers thread. Look: there can be new games for ps3gba. Go: it may ask the server for their covers.
    bool ps3gbaLook_ = false, ps3gbaGo_ = false;
    std::vector<Finished> ps3gbaGames_;  // those that need a cover, the next one last
    std::set<Finished> ps3gbaDone_;      // those that have a cover, or for which one try failed
    bool ps3gbaRefused_ = false;         // the last request for a cover
    std::vector<Game> selected_;
#ifdef RB_PSP
    // Of the last time that all games of a collection were selected: those that weren't.
    struct LeftUnselected {
        bool whole = false;  // until none is selected
        size_t consoles = 0;
        std::vector<int> unread = {};
    } left_;
    std::optional<std::pair<size_t, uint32_t>> orderSeen_;  // how many games the open collection's order had the last time, and their sum
    Collections collections_;
#endif
    std::map<int, std::set<int>> leftOut_;  // game -> its packages and licences that the player doesn't want
    uint64_t freeBytes_ = 0;                // 0 when it isn't known
    bool spaceWanted_ = false;              // the Jobs thread is to look it up, after all else
    GamePage library_;                      // for Screen::Game
#ifdef RB_PSP
    std::optional<QueueGame> queueGame_;  // for Screen::QueueGame, only while place_ is Downloads
#endif
    int choiceChanged_ = 0;          // the game whose sizes don't follow leftOut_ yet
    // Ids of the items that finished since this list was opened, until a look at the drive has found out whether they are there.
    std::set<std::string> arrived_;
#ifdef RB_PSP
    std::vector<DiscId> newDiscIds_;     // of the downloads that have finished, until discIds_ has them
    std::vector<PlacedFile> newPlaced_;  // the same for placed_
    bool recordsWait_ = false;           // these two have something that isn't saved
    uint64_t recordsAgain_ = 0;          // the second for trying that again
    Deleting deleting_;
    Screen deletedOn_ = Screen::Home;  // where the player said so
    int deletedFrom_ = 0;              // the number of that visit
#endif

    std::optional<OptionsCard> options_;  // while the card is open, over Downloads
    std::optional<UnderGame> underGame_;  // while screen_ is the page of a download's game

    std::optional<Offer> offer_;  // while the summary is open
    // Those that came while their page wasn't on top: that of screen_, which go_to drops, and Downloads.
    std::optional<Offer> offerThere_, offerInDownloads_;
    std::vector<Offer> kept_;     // of pages that the player has left since. They wait for Downloads, one after the other
    std::shared_ptr<bool> look_;  // while choose looks for screen_: see keep_look
    std::vector<Choice> choices_;

    std::vector<std::unique_ptr<OwnPage>> own_;  // the pages of their own that are open, the one on top last
#ifndef RB_PSP
    SameIds sameIds_{files_};  // these two only for the Jobs thread
    std::string idsOrigin_;    // the server of the games in it
#endif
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
    MyGames myGames_;            // only the Jobs thread changes these three
    OwnGames ownGames_;          // the others on the stick
    PlayedGames played_;
    Favourites favourites_;
    std::vector<int> favouriteIds_;  // of those that can be shown, sorted: see list_favourites
    bool favouritesStale_ = false;   // these, the tile or an open list aren't as favourites_ says: see next_favourites
    uint64_t favouritesAgain_ = 0;   // after a failure not before this
    uint64_t notesAgain_ = 0;        // the same for reading them and what was played
    bool myGamesWait_ = false;       // what is known of games and favourites is about the server before: see leave_server
    const MoreFavourites moreFavourites_{favourites_, myGames_, ownGames_};
    HomeRow homeRow_;            // Home's tiles that aren't a console's
    std::vector<Started> started_;  // which "Continue" can start, the last one first
    std::set<int> continueGone_;    // of those, the ones that couldn't be started because their file was gone
    std::optional<ContinueTile> continue_;  // there when homeRow_ has its tile
    static constexpr int seenLongEnough = 3;
    mutable int continueSeen_ = 0;  // so many Views had this game, at most those. The shell asks for ten in a second
    std::optional<ContinuedGame> continued_;  // for Screen::Continue
    Remembered<MySort> mySort_{.path = std::string(data_folder()) + "/my-games-sort.txt",
                               .lines = {{MySort::Played, "played\n"}, {MySort::Name, "name\n"}, {MySort::Console, "console\n"}}};
    MyFilter myFilter_, favouriteFilter_;  // until the app closes
    struct {
        std::string origin = {};              // of the server that myGames_ is about
        std::vector<Rom> fresh = {};          // of downloads that have finished, until they were looked for
        std::vector<Platform> consoles = {};  // whose saved lists have to be looked through
        std::map<int, int> seen = {};         // how many games a console had when it came to those
        bool away = false;                    // the drive was, at the last look. Until it is back nobody knows what is here
        bool woke = false;                    // the PSP slept, or something else says that the drive can be another one
        bool unsure = false;                  // whose drive it is couldn't be read at the last look, so the next step waits
        bool seek = false;                    // the games that aren't RomM's are to be looked for
        bool seeks = false;                   // that goes on, see finder_
        int seekTries = 0;                    // so often in a row the memory was too short for it
        bool gaveUp = false;                  // too often, so it waits until something asks for it: see seek_own_games
        bool unsettled = false;               // it has found some that the list doesn't show yet
        uint64_t settled = 0;                 // the second when the list was made the last time
        bool foreign = false;                 // it is, so myGames_ is about that one, and nothing is written
        uint64_t again = 0;                   // the second for the next step, after one that didn't go well
    } my_;
    OwnFinder finder_{files_};   // only for the Jobs thread, as the next one
    bool ownWhole_ = true;       // its last scan of the stick saw all. If not, the next one that does lets it look again
    Remembered<bool> updatesByItself_{.path = std::string(data_folder()) + "/updates.txt", .lines = {{true, "look\n"}, {false, "don't look\n"}}, .value = true};
    bool serverAnswered_ = false;  // since the start
    bool updatesAsked_ = false;    // by itself, since the network came
    bool updatesSeen_ = false;     // the player knows of the one that is there
    bool restartAsked_ = false;
    bool tidyNow_ = false;         // the Jobs thread is to look for what an update has left
    uint64_t tidyAt_ = 0;          // the second for the next time
    int tidies_ = 5;               // how many more
#endif
    PlayChoices playChoices_;    // which program starts the games of a console
#ifndef RB_PSP
    Emulators emulators_;        // the list
#else
    bool favouritesUnsaved_ = false, choicesUnsaved_ = false;  // the last try failed: see unsaved_text
    bool choiceLeftOut_ = false;  // one that was made before the file could be read, and there it had no room
    CoreInfos coreInfos_;        // only for the Jobs thread
    Folders chosenFolders_;      // what folders_ is or will be
    bool foldersKnown_ = false;  // the player has seen the page about them, or can have
    bool foldersUnread_ = false;  // their file couldn't be read, and the player hasn't chosen others since
    bool keepFolders_ = false;    // they have, so the file isn't written: the older choices in it would be gone
    bool bothDrives_ = false;    // a drive can be chosen in Settings
    Half listsHalf_{.save = {.path = std::string(data_folder()) + "/save-lists.txt", .lines = {{true, "save\n"}, {false, "don't save\n"}}, .value = true},
                    .want = {.path = std::string(data_folder()) + "/all-lists.txt", .lines = {{false, "no\n"}, {true, "yes\n"}}},
                    .saveThem = &Work::save_lists,
                    .wantAll = &Work::want_lists,
                    .name = "lists"};
    Half coversHalf_{.save = {.path = std::string(data_folder()) + "/save-covers.txt", .lines = {{true, "save\n"}, {false, "don't save\n"}}, .value = true},
                     .want = {.path = std::string(data_folder()) + "/all-covers.txt", .lines = {{false, "no\n"}, {true, "yes\n"}}},
                     .saveThem = &Work::save_covers,
                     .wantAll = &Work::want_covers,
                     .name = "covers"};
    Half* firstHalf_ = &listsHalf_;  // see running
    uint64_t freeForAll_ = 0;        // for ConsolesPage: free bytes on the drive, 0 when they aren't known
    // The list that is open, when it is one that is kept on the drive. Open: it is to be looked for there. Ask: the server is to be
    // asked for the order and the changes. Failed: it didn't answer. Off: the list comes from the server page by page.
    struct Copy {
        enum Stage { Off, Open, Ask, Here, Failed } stage = Off;
        bool reading = false;      // by one of the workers
        bool sure = false;         // the games in the copy are as the server has them
        std::set<int> old = {};    // except these
        std::optional<Changes> behind = {};  // while it isn't: the changes that next_change still has to get
        std::set<int> fresh = {};  // while it isn't: those that the server was asked for since the list was opened
    } copy_;
    std::map<std::pair<std::string, int>, GameFilter> filters_;  // by the server and the console, until the app closes
    GameFilter filter_;            // of the open list, empty for a search over all consoles
    LocalFilter local_;
    // How the look at the list's games goes, for local_.
    struct Looks {
        enum Why { Server, Memory } why = Server;  // the last thing that went wrong
        bool stuck = false;       // because of that, nothing more can be looked at before `again`
        bool away = false;        // the drive was, at the last look. Until it is back, nothing is looked at
        uint64_t again = 0;       // the second for trying it again
        uint64_t spaceAgain = 0;  // the same for the free space while the filter needs it
        bool spaceRead = true;    // that worked
        std::vector<std::string> queue = {};  // the ids in it when that was last wanted
        std::vector<Rom> newHere = {};  // the games of the downloads that have finished, until they were looked for
        bool missed = false;            // something on the drive has changed, and the games that are here weren't all looked for since
    } looks_;
    struct {
        int console = 0;
        RomValues all = {};
    } values_;  // that a filter can have for this console
    std::string copyNote_;           // that the server doesn't answer, over what the copy has
    bool silent_ = false;            // it is because the server can't be reached
    bool consolesKnown_ = false;     // they are listed, also when none has games
    bool consolesFromCopy_ = false;  // and the server hasn't said yet whether they are still right
    bool consolesAsked_ = false;     // it is asked for them just now
    bool noOrders_ = false;          // this RomM doesn't give the order of a whole console
    mutable bool homeChanged_ = false;  // another console is under Home's cursor than the player has seen
    uint64_t sinceSaved_ = 0;  // the second when the server last said until when a copy has all changes
    // The console that "Download all" for the game lists is at, and what comes next for it.
    struct Walk {
        int run = 0, platform = 0;
        enum Step { Home, Orders, Look, Changed, Games } step = Home;
        size_t orders = 0;                      // that are saved
        std::vector<int> ids = {};              // all of its games
        std::optional<Changes> changes = {};
        bool consoles = false;                  // they were saved in this run
    } walk_;
    int64_t aboutCoversTime_ = 0;    // milliseconds, for the log
    int64_t listOpened_ = 0;         // the same: when that was, until its first cover is here
    uint64_t oldCoversAgain_ = 0;    // the second for the next look at old parts; only for the Covers thread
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
#ifdef RB_PSP
std::optional<GameStart> App::take_start() { return work_->take_start(); }
#else
std::optional<Ps3Start> App::take_start() { return work_->take_start(); }
#endif

}  // namespace rb

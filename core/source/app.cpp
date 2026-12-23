#include "rb/app.hpp"

#include "app_text.hpp"
#include "lock.hpp"
#include "rb/account.hpp"
#include "rb/batch.hpp"
#include "rb/name.hpp"
#include "rb/places.hpp"
#include "rb/queue.hpp"
#include "rb/romm.hpp"
#include "rb/url.hpp"
#include "text.hpp"

#include <algorithm>
#include <deque>
#include <map>
#include <set>

namespace rb {
namespace {

// Written when the player has seen the reminder about the automatic power-off.
const std::string remindedPath = std::string(dataFolder) + "/reminded.txt";
constexpr uint64_t speedSeconds = 10;  // the speed shown is the average of this time

// The first five stay below the others: Downloads, Summary and Question open on top of them, in this order.
enum class Screen { Address, Pairing, Platforms, Games, Game, Downloads, Summary, Question };
constexpr size_t screenCount = 8;

struct Page {
    std::string title, message;
    std::vector<Row> rows;
    size_t cursor = 0;  // in rows, or in the games
};

struct Pairing {
    std::string origin;
    PairCode code;
    int interval = 0;
    uint64_t age = 0, sinceAnswer = 0;  // seconds
    bool asking = false;
};

struct Game {
    Rom rom;
    uint64_t bytes = 0;  // of what would be downloaded
    bool downloadable = false;
    bool onThisPs3 = false;
    std::set<int> licencesHere = {};  // its licence files that are on this PS3, by their id in RomM
};

// A row of a game's own page. file: its id, for the rows of files.
struct GameRow {
    enum Kind { Queued, Licence, Download, File, Choice } kind;  // Choice: a file that can be left out
    int file = 0;
};

enum class From { Selection, GamePage, Licence, Retry };
// What starting some games would do, for the player to agree with.
struct Offer {
    From from = From::Selection;
    std::string origin = {};
    BatchPlan keep = {}, replace = {};  // replace is empty when no game is there already
    std::vector<std::string> queued = {};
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
               x.second.name == y.second.name;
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

// One page of games. When it is too large for one reply it comes in smaller ones, and one game that is too large by itself
// is left out.
Api read_games(Romm& romm, int platform, const std::string& search, int first, RomPage& page, bool& leftOut) {
    int limit = gamesPerPage;
    for (int at = first, end = first + gamesPerPage; at < end;) {
        RomPage part;
        const Api api = romm.roms(platform, search, at, std::min(limit, end - at), part);
        if (api == Api::BadReply && limit > 1) {
            limit /= 2;
        } else if (api == Api::BadReply && !leftOut) {
            leftOut = true;
            ++at;
        } else if (api != Api::Ok) {
            return api;
        } else {
            page.total = part.total;
            end = std::min(end, part.total);
            if (part.items.empty()) break;
            at += static_cast<int>(part.items.size());
            std::ranges::move(part.items, std::back_inserter(page.items));
        }
    }
    return Api::Ok;
}

}  // namespace

// Which thread uses what:
//   - lock_ guards everything below it. It is never held during a file or network call.
//   - accountLock_ guards the account. It may be taken while lock_ is held, not the other way round.
//   - files_ belongs to the Jobs thread and the queue, and each Http to one thread.
// The main thread leaves work for the Jobs thread in jobs_. A job that belongs to what the screen shows keeps the number of
// that visit, and when the player has gone on meanwhile, its result is dropped.
// Methods that lock say so, except the public ones, which all do. The others need lock_ held.
class App::Work {
public:
    explicit Work(Outside outside)
        : files_(outside.files), seconds_(std::move(outside.seconds)), jobsHttp_(outside.http()),
          coversHttp_(outside.http()), queueHttp_(outside.http()), lease_(files_, "app", seconds_),
          queue_(files_, *queueHttp_, lease_, [this] { return account_for_queue(); }, std::move(outside.wait)),
          installId_(install_id(files_, outside.random)), lastSecond_(seconds_()) {
        page(Screen::Address).title = "Your RomM server";
        page(Screen::Downloads).title = "Downloads";
        if (!ready()) return;
        const auto stored = load_account(files_);
        const std::lock_guard<Lock> guard(lock_);
        if (stored) {
            set_account(*stored);
            show_platforms("");
        } else {
            show_address("");
        }
        refresh();
    }

    void key(Key key) {
        if (!ready()) return;
        const std::lock_guard<Lock> guard(lock_);
        if (keyboard_) {
            if (key == Key::Back) keyboard_.reset();
            return;
        }
        const Screen screen = top();
        if (key == Key::Up || key == Key::Down || key == Key::Left || key == Key::Right) {
            if (screen == Screen::Games) return move_in_grid(key);
            const int by = key == Key::Up || key == Key::Down ? 1 : rowsShown;
            return move_in_list(page(screen), key == Key::Up || key == Key::Left ? -by : by);
        }
        switch (screen) {
            case Screen::Address: return key_on_address(key);
            case Screen::Pairing: return key_on_pairing(key);
            case Screen::Platforms: return key_on_platforms(key);
            case Screen::Games: return key_on_games(key);
            case Screen::Game: return key_on_game(key);
            case Screen::Downloads: return key_on_downloads(key);
            case Screen::Summary: return key_on_summary(key);
            case Screen::Question: return key_on_question(key);
        }
    }

    void text(const std::string& text) {
        if (!ready()) return;
        const std::lock_guard<Lock> guard(lock_);
        if (!keyboard_) return;
        keyboard_.reset();
        if (screen_ == Screen::Games) {
            search_ = trimmed(text);
            show_games(0, 0);
        } else if (screen_ == Screen::Address) {
            use_address(trimmed(text));
        }
    }

    void cancel_text() {
        if (!ready()) return;
        const std::lock_guard<Lock> guard(lock_);
        keyboard_.reset();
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
        if (!answers_.empty()) return;  // the open question comes first
        const Account account = account_now();
        if (!account.token.empty() && account.token == refused_token() && account.token != askedAgainFor_) sign_in_again();
    }

    View view() const {
        View view;
        if (!ready()) {
            view.title = appName;
            view.message = std::string("The PS3 has no room left to run ") + appName + ". Close " + appName + " and start it again.";
            return view;
        }
        const std::lock_guard<Lock> guard(lock_);
        const Screen screen = top();
        const Page& page = pages_[static_cast<size_t>(screen)];
        view.title = page.title;
        view.message = screen == Screen::Downloads ? downloads_message() : page.message;
        if (screen == Screen::Game && view.message.empty()) view.message = gameNote_;
        if (screen == Screen::Address && view.message.empty())
            view.message = "Type the address of your RomM server, for example romm.example.com";
        view.waiting = busy_ && screen == screen_;
        view.keyboard = keyboard_;
        view.total = static_cast<int>(page.rows.size());
        if (!page.rows.empty()) {
            const size_t first = page.cursor / rowsShown * rowsShown;
            const size_t end = std::min(first + rowsShown, page.rows.size());
            view.rows.assign(page.rows.begin() + static_cast<std::ptrdiff_t>(first),
                             page.rows.begin() + static_cast<std::ptrdiff_t>(end));
            view.first = static_cast<int>(first);
            view.cursor = static_cast<int>(page.cursor - first);
        }
        if (screen == Screen::Games) {
            for (const Game& game : games_) view.cells.push_back(cell(game));
            if (!games_.empty()) view.cursor = static_cast<int>(page.cursor);
        }
        if (screen == Screen::Game) view.cells.push_back(cell(game_));
        if (screen == Screen::Pairing && pairing_) view.qr = shown_address(pairing_->code.pageWithCode);
        view.bar = bar(screen);
        view.keys = keys(screen);
        return view;
    }

    std::string cover(const std::string& cover) const {
        if (!ready()) return {};
        const std::lock_guard<Lock> guard(lock_);
        const auto found = covers_.find(cover);
        return found == covers_.end() ? "" : found->second;
    }

    bool work(Worker worker) {
        if (!ready()) return false;
        if (stop_) {
            if (worker == Worker::Jobs) finish_disconnect();
            return false;
        }
        switch (worker) {
            case Worker::Jobs: return next_job();
            case Worker::Covers:
                try {
                    return next_cover();
                } catch (const std::exception&) {
                    return false;  // out of memory: the next call tries again
                }
            case Worker::Downloads: break;
        }
        queue_.run(stop_);
        if (queue_.line() == Line::SignedOut) {
            const std::lock_guard<Lock> guard(accountLock_);
            refusedToken_ = queueToken_;
        }
        return false;
    }

    void network_back() { queue_.network_back(); }

    void stop() { stop_ = true; }

private:
    bool ready() const { return lock_.ready() && accountLock_.ready() && queue_.ready(); }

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
        queueToken_ = account_.token;
        return account_;
    }
    // The last token that the server refused for a download.
    std::string refused_token() const {
        const std::lock_guard<Lock> guard(accountLock_);
        return refusedToken_;
    }

    // ---- The threads' work. These lock.

    void later(std::function<void()> job) { jobs_.push_back(std::move(job)); }  // except this one

    bool next_job() {
        std::function<void()> job;
        {
            const std::lock_guard<Lock> guard(lock_);
            if (jobs_.empty()) return false;
            job = std::move(jobs_.front());
            jobs_.pop_front();
        }
        try {
            job();
        } catch (const std::exception&) {
            const std::lock_guard<Lock> guard(lock_);
            busy_ = false;
            if (pairing_) pairing_->asking = false;
            page(Screen::Downloads).message.clear();
            page(downloadsOpen_ ? Screen::Downloads : screen_).message = "The PS3 ran out of memory. Try again.";
        }
        return true;
    }

    // After stop there is no time to tell the server, but the next start must not be signed in again.
    void finish_disconnect() {
        {
            const std::lock_guard<Lock> guard(lock_);
            if (!accountToDelete_) return;
            accountToDelete_ = false;
        }
        delete_account(files_);
    }

    bool is_current(int visit) const {
        const std::lock_guard<Lock> guard(lock_);
        return visit == visit_;
    }

    bool next_cover() {
        Rom rom;
        {
            const std::lock_guard<Lock> guard(lock_);
            const auto wanted = std::ranges::find_if(games_, [&](const Game& game) {
                return !game.rom.cover.empty() && !covers_.contains(game.rom.cover);
            });
            if (wanted == games_.end()) return false;
            rom.cover = wanted->rom.cover;
        }
        // Without an answer the picture stays empty, and isn't asked for again while this page is shown.
        std::string picture;
        Romm(*coversHttp_, account_now()).cover(rom, picture);
        const std::lock_guard<Lock> guard(lock_);
        if (std::ranges::any_of(games_, [&](const Game& game) { return game.rom.cover == rom.cover; }))
            covers_[rom.cover] = std::move(picture);
        return true;
    }

    // Looks at the drive, so only for jobs.
    Offer look(const std::vector<Rom>& roms, From from, const std::string& origin) {
        Offer offer{.from = from, .origin = origin};
        const std::vector<Item> queued = queue_.items();
        offer.keep = plan_batch(roms, folders_, files_, queued, false, origin);
        if (!offer.keep.existing.empty()) offer.replace = plan_batch(roms, folders_, files_, queued, true, origin);
        offer.queued = offer.keep.queued;
        offer.remind = from != From::Licence && from != From::Retry && !files_.exists(remindedPath);
        return offer;
    }

    // Looks at the drive, so only for jobs.
    std::set<int> licences_here(const Rom& rom) {
        std::set<int> here;
        uint64_t size = 0;
        for (const auto& [file, to] : place(rom, folders_).files)
            if (is_licence(to) && files_.size(to.folder + "/" + to.name, size) == FileResult::Ok) here.insert(file.id);
        return here;
    }

    // For jobs. All games that are shown, because two can have the same licence. When a download has finished, this comes
    // after the job that loads the games, if that is still on its way.
    void look_for_licences() {
        std::map<int, Rom> roms;
        {
            const std::lock_guard<Lock> guard(lock_);
            const auto add = [&](const Game& game) { roms.emplace(game.rom.id, game.rom); };
            std::ranges::for_each(games_, add);
            add(game_);
        }
        for (const auto& [id, rom] : roms) {
            const std::set<int> here = licences_here(rom);
            const std::lock_guard<Lock> guard(lock_);
            for (Game& game : games_)
                if (game.rom.id == id) game.licencesHere = here;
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
        return downloadsOpen_ ? Screen::Downloads : screen_;
    }

    // Shows another screen, or the same one again. Results that are still on their way for the old one are dropped.
    int go_to(Screen screen) {
        screen_ = screen;
        busy_ = false;
        page(screen).message.clear();
        return ++visit_;
    }
    int go_to(Screen screen, std::string message) {
        const int visit = go_to(screen);
        page(screen).message = std::move(message);
        busy_ = true;
        return visit;
    }

    static void set_rows(Page& page, std::vector<Row> rows) {
        page.rows = std::move(rows);
        page.cursor = page.rows.empty() ? 0 : std::min(page.cursor, page.rows.size() - 1);
        if (page.cursor + 1 < page.rows.size() && page.rows[page.cursor].heading) ++page.cursor;
    }

    static void move_in_list(Page& page, int by) {
        const int size = static_cast<int>(page.rows.size()), step = by < 0 ? -1 : 1;
        for (int left = by * step; left > 0; --left) {
            int next = static_cast<int>(page.cursor) + step;
            while (next >= 0 && next < size && page.rows[static_cast<size_t>(next)].heading) next += step;
            if (next < 0 || next >= size) return;
            page.cursor = static_cast<size_t>(next);
        }
    }

    void open_downloads() {
        downloadsOpen_ = true;
        page(Screen::Downloads).message.clear();
        refresh();
    }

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
        if (const auto waiting = std::exchange(afterQuestion_, nullptr)) waiting();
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
        pairing_.reset();
        go_to(Screen::Address);
        page(Screen::Address).message = std::move(message);
        set_rows(page(Screen::Address), {{"Server address", typed_}});
    }

    void key_on_address(Key key) {
        if (key == Key::Downloads) return open_downloads();
        if (key == Key::Ok) {
            if (busy_) go_to(Screen::Address);  // the player wants another address than the one being tried
            keyboard_ = Keyboard{"The address of your RomM server, such as romm.example.com", typed_};
        }
        if (key == Key::Back && !account_now().token.empty()) show_platforms("");
    }

    void use_address(const std::string& address) {
        if (address.empty()) return;
        answers_.clear();  // a question about the address before
        typed_ = address;
        const bool schemeGiven = address.find("://") != address.npos;
        const std::string origin = origin_of(schemeGiven ? address : "https://" + address);
        show_address(origin.empty() ? "This isn't an address the PS3 can use: " + address : "");
        if (!origin.empty()) connect(origin, schemeGiven ? "" : origin_of("http://" + address));
    }

    void ask_for_http(const std::string& origin, const std::string& httpOrigin) {
        ask("Use HTTP?",
            shown_server(origin) + " doesn't answer over HTTPS. With HTTP, anyone on your network can read what the PS3 " +
                "sends, including its sign-in to RomM. Use it only on a network you trust.",
            {{"Go back", nullptr}, {"Use HTTP", [this, httpOrigin] { connect(httpOrigin, ""); }}});
    }

    // Asks the server for a code, on the screen that is open. httpOrigin: offered when there is no answer, unless empty.
    void connect(const std::string& origin, const std::string& httpOrigin) {
        pairing_.reset();
        pairOrigin_ = origin;
        const int visit = go_to(screen_, "Connecting to " + shown_server(origin));
        later([this, visit, origin, httpOrigin] {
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
        if (key == Key::Ok && !pairing_ && !busy_) connect(pairOrigin_, "");
    }

    // The server refused this PS3's sign-in.
    void sign_in_again() {
        const Account account = account_now();
        askedAgainFor_ = account.token;
        forget_library();
        downloadsOpen_ = false;
        offer_.reset();
        keyboard_.reset();
        typed_ = shown_address(account.origin);
        page(Screen::Pairing) = {"Sign in to RomM again", "", {}, 0};
        screen_ = Screen::Pairing;
        connect(account.origin, "");
    }

    void time_passed_for_pairing(uint64_t passed) {
        if (!pairing_) return;
        pairing_->age += passed;
        pairing_->sinceAnswer += passed;
        if (pairing_->age >= static_cast<uint64_t>(pairing_->code.expiresIn)) return end_code(codeExpired);
        if (pairing_->asking || pairing_->sinceAnswer < static_cast<uint64_t>(pairing_->interval)) return;
        pairing_->asking = true;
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
                        show_platforms(
                            saved ? "" : "The PS3 couldn't save the sign-in. After closing the app you have to pair again.");
                        return;
                    }
                }
                delete_account(files_);
            }
            // The player went back, so nobody would use this token again.
            Romm(*jobsHttp_, account).disconnect();
        });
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
        set_account({});
        accountToDelete_ = true;
        forget_library();
        typed_ = shown_address(old.origin);
        show_address("Disconnecting");
        later([this, visit = visit_, old] {
            const Api told = Romm(*jobsHttp_, old).disconnect();
            const bool deleted = delete_account(files_);
            const std::lock_guard<Lock> guard(lock_);
            accountToDelete_ = false;
            if (deleted && visit != visit_) return;
            const std::string byHand = " Delete this PS3's sign-in in RomM's settings.";
            page(Screen::Address).message = !deleted           ? "The sign-in couldn't be deleted from this PS3." + byHand
                                            : told != Api::Ok ? "Disconnected, but the server couldn't be told." + byHand
                                                              : "Disconnected";
        });
    }

    // ---- Platforms and games

    // For the screen that asked.
    void show_problem(Api api) {
        if (api == Api::SignedOut) return after_question([this] { sign_in_again(); });
        page(screen_).message = problem_text(api, account_now().origin);
    }

    // The selection ends here too.
    void forget_library() {
        platforms_.clear();
        games_.clear();
        selected_.clear();
        leftOut_.clear();
        covers_.clear();
        search_.clear();
    }

    // notice: shown when the list is there.
    void show_platforms(const std::string& notice) {
        pairing_.reset();
        forget_library();
        page(Screen::Platforms) = {"Platforms", "", {}, 0};
        const int visit = go_to(Screen::Platforms, "Loading the platforms");
        later([this, visit, notice] {
            if (!is_current(visit)) return;
            std::vector<Platform> found;
            const Api api = Romm(*jobsHttp_, account_now()).platforms(found);
            const std::lock_guard<Lock> guard(lock_);
            if (visit != visit_) return;
            go_to(Screen::Platforms);
            if (api != Api::Ok) return show_problem(api);
            list_platforms(std::move(found));
            page(Screen::Platforms).message = platforms_.empty() ? "RomM shows this PS3 no platforms." : notice;
        });
    }

    void list_platforms(std::vector<Platform> found) {
        std::string why;
        const auto others = std::ranges::stable_partition(found, [&](const Platform& p) { return supported(p.slug, why); });
        std::vector<Row> rows;
        for (auto platform = found.begin(); platform != found.end(); ++platform) {
            if (platform == others.begin()) {
                rows.push_back({.text = notSupported, .heading = true});
                platforms_.push_back({});
            }
            supported(platform->slug, why);
            rows.push_back({platform->name, games_text(static_cast<size_t>(platform->romCount)), why == notSupported ? "" : why});
            platforms_.push_back(*platform);
        }
        set_rows(page(Screen::Platforms), std::move(rows));
    }

    void key_on_platforms(Key key) {
        if (key == Key::Downloads) return open_downloads();
        if (key == Key::Select)
            return ask("Disconnect from RomM?",
                       "This PS3 is signed out of " + shown_server(account_now().origin) +
                           ". Games on this PS3 stay, and unfinished downloads wait until you pair again.",
                       {{"Stay connected", nullptr}, {"Disconnect", [this] { disconnect(); }}});
        if (key != Key::Ok || busy_) return;
        if (platforms_.empty()) return show_platforms("");
        std::string why;
        const Platform& chosen = platforms_[page(Screen::Platforms).cursor];
        if (!supported(chosen.slug, why)) return;
        platform_ = chosen;
        show_games(0, 0);
    }

    void show_games(int pageNumber, size_t cursor) {
        if (pageNumber == 0) total_ = search_.empty() ? platform_.romCount : 0;  // until RomM says it
        gamesPage_ = pageNumber;
        games_.clear();
        arrived_.clear();  // the look at the drive below finds what is there
        const int visit = go_to(Screen::Games, "Loading the games");
        page(Screen::Games).cursor = cursor;
        set_games_title();
        later([this, visit, platform = platform_.id, search = search_, first = pageNumber * gamesPerPage] {
            if (!is_current(visit)) return;
            RomPage found{};
            bool leftOut = false;
            Romm romm(*jobsHttp_, account_now());
            const Api api = read_games(romm, platform, search, first, found, leftOut);
            // With an empty queue this only finds out what is on the drive.
            const BatchPlan here = plan_batch(found.items, folders_, files_, {}, false);
            std::map<int, std::set<int>> licences;
            for (const Rom& rom : found.items) licences[rom.id] = licences_here(rom);

            const std::lock_guard<Lock> guard(lock_);
            if (visit != visit_) return;
            go_to(Screen::Games);
            if (api != Api::Ok) return show_problem(api);
            freeBytes_ = here.freeBytes;
            total_ = found.total;
            if (found.items.empty() && gamesPage_ > 0 && total_ > 0 && gamesPage_ >= page_count())
                return show_games(page_count() - 1, 0);  // there are fewer games than before
            for (Rom& rom : found.items) {
                Game game{.rom = std::move(rom)};
                game.onThisPs3 = std::ranges::any_of(here.existing, [&](const Rom& r) { return r.id == game.rom.id; });
                game.licencesHere = licences[game.rom.id];
                measure(game);
                games_.push_back(std::move(game));
            }
            std::erase_if(covers_, [&](const auto& cover) {
                return std::ranges::none_of(games_, [&](const Game& game) { return game.rom.cover == cover.first; });
            });
            Page& shown = page(Screen::Games);
            shown.cursor = games_.empty() ? 0 : std::min(shown.cursor, games_.size() - 1);
            if (leftOut) shown.message = "One game on this page is too large to show.";
            else if (games_.empty()) shown.message = search_.empty() ? "This platform has no games." : "No games found.";
            set_games_title();
            refresh();
        });
    }

    int page_count() const { return (total_ + gamesPerPage - 1) / gamesPerPage; }

    void set_games_title() {
        std::string& title = page(Screen::Games).title;
        title = platform_.name;
        if (!search_.empty()) title += ", search: " + search_;
        if (page_count() > 1) title += ", page " + std::to_string(gamesPage_ + 1) + " of " + std::to_string(page_count());
    }

    void move_in_grid(Key key) {
        size_t& at = page(Screen::Games).cursor;
        const bool forward = key == Key::Right || key == Key::Down, rows = key == Key::Up || key == Key::Down;
        const size_t step = rows ? gridColumns : 1, column = at % gridColumns;
        if (!games_.empty()) {
            const size_t last = games_.size() - 1;
            if (forward && at + step <= last) {
                at += step;
                return;
            }
            if (!forward && at >= step) {
                at -= step;
                return;
            }
            if (key == Key::Down && at / gridColumns < last / gridColumns) {
                at = last;
                return;
            }
        }
        const int next = gamesPage_ + (forward ? 1 : -1);
        if (next < 0 || next >= page_count()) return;
        const size_t lastRow = gamesPerPage - gridColumns;
        show_games(next, forward ? (rows ? column : 0) : rows ? lastRow + column : gamesPerPage - 1);
    }

    void key_on_games(Key key) {
        Page& shown = page(Screen::Games);
        if (key == Key::Back) {
            if (search_.empty()) return leave_games();
            search_.clear();
            return show_games(0, 0);
        }
        if (key == Key::Search) {
            keyboard_ = Keyboard{"Search " + platform_.name, search_};
            return;
        }
        if (key == Key::Downloads && selected_.empty()) return open_downloads();
        if (busy_) return;
        if (key == Key::Downloads) return choose(roms_selected(), From::Selection);
        if (games_.empty()) {
            if (key == Key::Ok) show_games(gamesPage_, shown.cursor);
            return;
        }
        const Game& game = games_[shown.cursor];
        if (key == Key::Select) {
            if (std::erase_if(selected_, [&](const Game& other) { return other.rom.id == game.rom.id; }) == 0)
                selected_.push_back(game);
        } else if (key == Key::Ok) {
            game_ = game;
            page(Screen::Game) = {game_.rom.name, "", {}, 0};
            gameRows_.clear();
            go_to(Screen::Game);
            refresh();  // lists the files, with the newest state of its download
        }
    }

    // The list of platforms is still there.
    void leave_games() {
        std::vector<Platform> platforms = std::move(platforms_);
        forget_library();
        platforms_ = std::move(platforms);
        go_to(Screen::Platforms);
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

    // In the order of RomM's list, which is by name.
    std::vector<Rom> roms_selected() const {
        std::vector<Rom> roms;
        for (const Game& game : selected_) roms.push_back(chosen(game.rom));
        std::ranges::stable_sort(roms, {}, [](const Rom& rom) { return lower(rom.name); });
        return roms;
    }

    // ---- One game. First what can be started or is going on, then the files.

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
        gameRows_.clear();
        gameNote_.clear();
        if (queued) {
            const Row state = item_row(*queued, speed_);
            rows.push_back({.text = "In your downloads", .detail = state.detail, .note = state.note, .percent = state.percent});
            gameRows_.push_back({GameRow::Queued});
        } else if (game_.downloadable) {
            const bool onlyLicence = only_licences(wanted);
            const uint64_t licences = size_of(missing_licences(wanted));
            if (licences > 0 && (game_.onThisPs3 || onlyLicence)) {
                rows.push_back({"Download the licence", size_text(licences)});
                gameRows_.push_back({GameRow::Licence});
            }
            if (!onlyLicence) {
                rows.push_back({game_.onThisPs3 ? "Download again" : "Download", size_text(game_.bytes)});
                gameRows_.push_back({GameRow::Download});
            }
            if (game_.onThisPs3) {
                const std::string& how = (onlyLicence ? placed : wanted).whenReady;
                gameNote_ = "This game is on this PS3." + (how.empty() ? "" : " " + how);
            }
            if (onlyLicence && licences == 0)
                gameNote_ += std::string(gameNote_.empty() ? "" : " ") + licenceIsHere;
        } else {
            gameNote_ = "This game can't be downloaded.";
        }
        for (const auto& [file, to] : placed.files) {
            const bool taken = out == leftOut_.end() || !out->second.contains(file.id);
            const bool mayLeave = choice && can_leave_out(to);
            const bool absent = known && !downloading.contains(file.id);
            rows.push_back({.text = to.name, .detail = absent ? "Not in this download" : size_text(file.size),
                            .tick = !mayLeave ? Tick::None : taken ? Tick::On : Tick::Off});
            gameRows_.push_back({mayLeave ? GameRow::Choice : GameRow::File, file.id});
        }
        for (const auto& [file, why] : placed.refused) {
            rows.push_back({file.name, why});
            gameRows_.push_back({GameRow::File, file.id});
        }
        // The cursor stays on its row, although others can have come or gone above it.
        if (before) {
            const auto same = std::ranges::find_if(gameRows_, [&](const GameRow& row) {
                return before->file != 0 ? row.file == before->file : row.kind == before->kind;
            });
            if (same != gameRows_.end()) page(Screen::Game).cursor = static_cast<size_t>(same - gameRows_.begin());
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
        std::set<int>& out = leftOut_[game_.rom.id];
        if (out.erase(file) == 0) {
            const Placement placed = place(game_.rom, folders_);
            if (out.size() + 1 == placed.files.size()) {
                page(Screen::Game).message = "At least one file has to stay.";
                return;
            }
            out.insert(file);
        }
        page(Screen::Game).message.clear();
        measure(game_);
        for (std::vector<Game>* list : {&games_, &selected_})
            for (Game& game : *list)
                if (game.rom.id == game_.rom.id) measure(game);
        list_files();
    }

    void key_on_game(Key key) {
        if (key == Key::Downloads) return open_downloads();
        if (key == Key::Back) {
            go_to(Screen::Games);
            return;
        }
        if (busy_ || !at_row() || (key != Key::Ok && key != Key::Select)) return;
        const GameRow row = gameRows_[page(Screen::Game).cursor];
        if (row.kind == GameRow::Choice) return toggle_file(row.file);
        if (key != Key::Ok) return;
        if (row.kind == GameRow::Licence) return download_licence();
        if (row.kind == GameRow::Download) return choose({chosen(game_.rom)}, From::GamePage);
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
        const int visit = go_to(screen_, "Looking at the PS3's drive");
        later([this, visit, from, roms = std::move(roms), origin = account_now().origin] {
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
            show_summary(std::move(offer));
        });
    }

    enum class Choice { Start, Replace, GoBack };

    void show_summary(Offer offer) {
        offer_ = std::move(offer);
        page(Screen::Summary) = {};
        if (offer_->remind)
            page(Screen::Summary).message =
                "Games download only while this app is open. Turn off the PS3's automatic power-off first, in Settings, "
                "Power Save Settings. Otherwise the PS3 can turn itself off before they are finished.";
        list_summary();
    }

    void list_summary() {
        const BatchPlan& plan = offer_->plan();
        std::vector<Row> rows;
        choices_.clear();
        if (!plan.start.empty()) {
            rows.push_back({"Download " + selection_text(plan.start.size(), plan.bytes, {})});
            choices_.push_back(Choice::Start);
        }
        if (!offer_->keep.existing.empty()) {
            rows.push_back({.text = "Replace the games that are already on this PS3",
                            .tick = offer_->replacing ? Tick::On : Tick::Off});
            choices_.push_back(Choice::Replace);
        }
        rows.push_back({"Go back"});
        choices_.push_back(Choice::GoBack);
        std::ranges::move(summary_rows(plan, offer_->queued), std::back_inserter(rows));
        page(Screen::Summary).title = plan.start.empty() ? "Nothing to download" : "Ready to download";
        set_rows(page(Screen::Summary), std::move(rows));
    }

    void key_on_summary(Key key) {
        size_t& at = page(Screen::Summary).cursor;
        if (key == Key::Back) offer_.reset();
        if (key != Key::Ok || at >= choices_.size()) return;
        switch (choices_[at]) {
            case Choice::GoBack: offer_.reset(); return;
            case Choice::Start: {
                Offer offer = std::move(*offer_);
                offer_.reset();
                return start(offer);
            }
            case Choice::Replace:
                offer_->replacing = !offer_->replacing;
                list_summary();
                at = static_cast<size_t>(std::ranges::find(choices_, Choice::Replace) - choices_.begin());
        }
    }

    void start(Offer& offer) {
        std::vector<Item> items = std::move(offer.plan().start);
        for (Item& item : items) item.origin = offer.origin;  // so that the queue doesn't have to ask for the account
        resume_if_nothing_waits();
        queue_.add(std::move(items));
        if (offer.remind) later([this] { files_.write_atomic(remindedPath, "1\n"); });
        if (offer.from == From::Selection) selected_.clear();
        if (offer.from != From::Retry) open_downloads();
        refresh();
        newOnesPaused_ = all_paused();
    }

    // ---- Downloads

    // Takes over the queue's state. Called each second and after a change by the player.
    void refresh() {
        Page& shown = page(Screen::Downloads);
        const std::string current = shown.cursor < items_.size() ? items_[shown.cursor].id : "";
        const std::vector<Item> before = std::exchange(items_, queue_.items());
        const auto same = std::ranges::find(items_, current, &Item::id);
        if (same != items_.end()) shown.cursor = static_cast<size_t>(same - items_.begin());

        speed_ = measure_speed();
        std::vector<Row> rows;
        for (const Item& item : items_) rows.push_back(item_row(item, speed_));
        set_rows(shown, std::move(rows));

        // Only what finished since the last time: a finished item stays in the list after its files were deleted.
        const std::string origin = account_now().origin;
        bool lookAgain = false;
        for (const Item& item : items_) {
            if (item.state != State::Ready) continue;
            if (std::ranges::none_of(before, [&](const Item& was) {
                    return was.id == item.id && was.state == State::Ready;
                })) {
                if (item.origin == origin) arrived_.insert(item.id);  // of only a licence, this is no game's id
                lookAgain = lookAgain || item.rom.platformSlug == "ps3";
            }
        }
        if (lookAgain) later([this] { look_for_licences(); });
        const auto mark = [&](Game& game) {
            if (arrived_.contains(std::to_string(game.rom.id))) game.onThisPs3 = true;
        };
        std::ranges::for_each(games_, mark);
        mark(game_);
        if (screen_ == Screen::Game) list_files();
    }

    // Of the item that is downloading, in bytes per second. 0 when it isn't known yet.
    uint64_t measure_speed() {
        const auto item = std::ranges::find(items_, State::Downloading, &Item::state);
        if (item == items_.end() || item->id != speedOf_ || (!samples_.empty() && item->done < samples_.back().second))
            samples_.clear();
        if (item == items_.end()) return 0;
        speedOf_ = item->id;
        if (samples_.empty() || samples_.back().first != lastSecond_) samples_.emplace_back(lastSecond_, item->done);
        while (samples_.size() > 2 && lastSecond_ - samples_.front().first > speedSeconds) samples_.pop_front();
        const auto [time, done] = samples_.front();
        return lastSecond_ > time ? (samples_.back().second - done) / (lastSecond_ - time) : 0;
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
        if (key == Key::Back) downloadsOpen_ = false;
        if (key == Key::Select && any_unfinished()) pause_or_resume_all();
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

    // The game may have changed on the server, so it is looked up again. When it is still the same, the queue goes on with
    // what it has.
    void retry(const Item& item) {
        page(Screen::Downloads).message = "Asking the server about " + item_name(item);
        later([this, item] {
            // Another press can have started it again already.
            if (std::ranges::none_of(queue_.items(), [&](const Item& now) {
                    return now.id == item.id && now.state == State::NeedsAttention;
                }))
                return;
            const Account account = account_now();
            Rom fresh;
            const bool known = !account.token.empty() && account.origin == item.origin &&
                               Romm(*jobsHttp_, account).rom(item.rom.id, fresh) == Api::Ok;
            std::optional<Offer> offer;
            if (known) {
                keep_chosen_files(item, fresh);
                offer = look({fresh}, From::Retry, item.origin);
                const Placement now = place(fresh, folders_);
                if (same_files(now, item.place) && (item.replace || offer->keep.existing.empty())) offer.reset();
                // Its licence is gone or no longer good. Trying again says so.
                if (is_licence_only(item) && now.files.empty()) offer.reset();
            }
            const std::lock_guard<Lock> guard(lock_);
            page(Screen::Downloads).message.clear();
            if (!offer) {
                resume_if_nothing_waits();
                queue_.resume(item.id);
            } else if (offer->clear()) start(*offer);
            else if (top() == Screen::Downloads) show_summary(std::move(*offer));
            refresh();
        });
    }

    // ---- What the View adds

    Cell cell(const Game& game) const {
        const auto cover = covers_.find(game.rom.cover);
        return {.id = game.rom.id,
                .name = game.rom.name,
                .size = game.downloadable ? size_text(game.bytes) : "Can't be downloaded",
                .cover = game.rom.cover,
                .coverReady = cover != covers_.end() && !cover->second.empty(),
                .onThisPs3 = game.onThisPs3,
                .selected = std::ranges::any_of(selected_, [&](const Game& g) { return g.rom.id == game.rom.id; })};
    }

    std::string bar(Screen screen) const {
        const auto free = freeBytes_ > 0 ? std::optional(freeBytes_) : std::nullopt;
        switch (screen) {
            case Screen::Platforms: return shown_server(account_now().origin);
            case Screen::Games: {
                uint64_t bytes = 0;
                for (const Game& game : selected_) bytes += game.bytes;
                return selection_text(selected_.size(), bytes, free);
            }
            case Screen::Game:
            case Screen::Summary: return selection_text(0, 0, free);
            case Screen::Address:
            case Screen::Pairing: return any_unfinished() ? "Your downloads are kept and go on after pairing." : "";
            case Screen::Downloads: return queue_text(items_);
            case Screen::Question: break;
        }
        return "";
    }

    std::vector<std::pair<Key, std::string>> keys(Screen screen) const {
        std::vector<std::pair<Key, std::string>> keys;
        const auto add = [&](Key key, const char* text) { keys.emplace_back(key, text); };
        const Page& page = pages_[static_cast<size_t>(screen)];
        const size_t at = page.cursor;
        switch (screen) {
            case Screen::Address:
                add(Key::Ok, "Type the address");
                if (!account_now().token.empty()) add(Key::Back, "Back");
                break;
            case Screen::Pairing:
                if (!pairing_ && !busy_) add(Key::Ok, "New code");
                add(Key::Back, "Another server");
                break;
            case Screen::Platforms:
                if (!busy_) add(Key::Ok, platforms_.empty() ? "Try again" : "Open");
                add(Key::Select, "Disconnect");
                break;
            case Screen::Games:
                if (!games_.empty()) add(Key::Ok, "Open");
                else if (!busy_) add(Key::Ok, "Try again");
                if (!games_.empty()) add(Key::Select, "Select");
                add(Key::Search, "Search");
                add(Key::Back, search_.empty() ? "Back" : "End the search");
                break;
            case Screen::Game:
                if (at_row()) {
                    const GameRow::Kind kind = gameRows_[at].kind;
                    if (kind == GameRow::Choice) add(Key::Select, "Choose");
                    if (kind == GameRow::Queued) add(Key::Ok, "Open Downloads");
                    if (kind == GameRow::Licence || kind == GameRow::Download) add(Key::Ok, "Download");
                }
                add(Key::Back, "Back");
                break;
            case Screen::Downloads:
                if (at < items_.size()) {
                    const State state = items_[at].state;
                    if (state == State::NeedsAttention) add(Key::Ok, "Try again");
                    else if (state != State::Ready) add(Key::Ok, state == State::Paused ? "Resume" : "Pause");
                    add(Key::Search, "Remove");
                }
                if (any_unfinished()) add(Key::Select, all_paused() ? "Resume all" : "Pause all");
                add(Key::Back, "Back");
                return keys;
            case Screen::Summary:
            case Screen::Question:
                if (screen == Screen::Question || at < choices_.size()) add(Key::Ok, "Choose");
                add(Key::Back, "Back");
                return keys;
        }
        add(Key::Downloads, screen == Screen::Games && !selected_.empty() ? "Download selected" : "Downloads");
        return keys;
    }

    static constexpr char codeExpired[] = "The code has expired. Get a new code to try again.";
    static constexpr char licenceIsHere[] = "Its licence is already on this PS3.";
    static constexpr char notSupported[] = "Not supported on this PS3 yet";

    Files& files_;
    const std::function<uint64_t()> seconds_;
    const std::unique_ptr<Http> jobsHttp_, coversHttp_, queueHttp_;
    const Folders folders_;
    std::atomic<bool> stop_ = false;

    mutable Lock accountLock_;
    Account account_;
    std::string queueToken_, refusedToken_;  // the last one the queue got, and the last one of those that was refused

    Lease lease_;
    Queue queue_;  // has its own lock
    const std::string installId_;

    mutable Lock lock_;
    std::deque<std::function<void()>> jobs_;
    bool accountToDelete_ = false;  // a job is to disconnect, and hasn't deleted the account file yet
    int visit_ = 0;
    Screen screen_ = Screen::Address;  // one of the first five
    bool downloadsOpen_ = false;
    bool busy_ = false;  // screen_ waits for a job
    std::array<Page, screenCount> pages_;
    std::optional<Keyboard> keyboard_;
    Answers answers_;  // not empty while a question is open
    std::function<void()> afterQuestion_;
    uint64_t lastSecond_;

    std::string typed_, pairOrigin_, askedAgainFor_;
    std::optional<Pairing> pairing_;

    std::vector<Platform> platforms_;  // one for each row; the heading's is empty
    Platform platform_{};
    std::string search_;
    int gamesPage_ = 0, total_ = 0;
    std::vector<Game> games_;  // of this page
    std::map<std::string, std::string> covers_;  // by Rom::cover, for games_ only; empty when there is no picture
    std::vector<Game> selected_;
    std::map<int, std::set<int>> leftOut_;  // game -> its packages and licences that the player doesn't want
    uint64_t freeBytes_ = 0;                // 0 when it isn't known
    Game game_{};
    std::vector<GameRow> gameRows_;  // one for each row of the game's page
    std::string gameNote_;           // the game page's message, when it has no other
    std::set<std::string> arrived_;  // ids of the items that finished since this page of games was asked for

    std::optional<Offer> offer_;  // while the summary is open
    std::vector<Choice> choices_;

    std::vector<Item> items_;  // one for each row of Downloads
    bool newOnesPaused_ = false;  // games were added while all was paused
    std::string speedOf_;
    uint64_t speed_ = 0;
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
bool App::work(Worker worker) { return work_->work(worker); }
void App::network_back() { work_->network_back(); }
void App::stop() { work_->stop(); }

}  // namespace rb

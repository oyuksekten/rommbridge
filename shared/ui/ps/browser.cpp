#include "browser.hpp"
#include <algorithm>

namespace rb::tv {
using Button = preview::Key;
static constexpr Panel blankPanel{};

bool Browser::start(const preview::Screens& screens) {
    if (active_ || screens.page() != preview::Page::Settings || screens.in_menu() || screens.row() ||
        screens.card() != preview::Card::None || !screens.can_pair()) return false;
    // Copy from static storage so resetting four panels needs no Browser-sized stack temporary.
    static constexpr Browser empty{};
    auto* storage = pages_;
    if (storage) storage->clear();
    auto api = storage_;
    *this = empty;
    storage_ = api;
    pages_ = storage;
    active_ = true;
    panel_.title = "Pair with RomM";
    origin_ = screens.server();
    panel_.who = screens.server().host;
    submit({Action::Start, screens.server(), screens.consoles() == 2});
    return true;
}

void Browser::submit(Request request) {
    request_ = request;
    queued_ = true;
    cached_ = false;
    if (pages_ && cacheOn_ && !loading_) {
        if (auto* page = pages_->find(request_)) {
            show(page->panel);
            cached_ = true;
            panel_.message = "Showing a recent page while RomM checks for changes...";
            return;
        }
    }
    if (request.action != Action::Poll) panel_.message =
        request.action == Action::Disconnect ? "Disconnecting..." : "Contacting RomM...";
}

bool Browser::take(Request& request, uint64_t now) {
    if (!queued_) return false;
    if (request_.action == Action::Start) started_ = now;
    request = request_;
    queued_ = false;
    sent_ = true;
    return true;
}

void Browser::end(const char* message) {
    // Copy from static storage so resetting four panels needs no Browser-sized stack temporary.
    static constexpr Browser empty{};
    auto* storage = pages_;
    if (storage) storage->clear();
    auto api = storage_;
    *this = empty;
    storage_ = api;
    pages_ = storage;
    if (!message) return;
    active_ = true;
    panel_.title = "RomM server";
    panel_.message = message;
    panel_.hint(Key::Back, "Connect");
}

void Browser::leave() {
    cancelling_ = true;
    panel_ = blankPanel;
    panel_.title = "RomM server";
    panel_.message = "Disconnecting...";
    if (!sent_) submit({Action::Disconnect});
}

void Browser::home() {
    panel_ = home_;
    mark();
    query_ = {};
    query_.order = order_;
    list_ = blankPanel;
}

int Browser::find(const Package& pkg) const {
    for (int i = 0; i < chosen_.size(); ++i) {
        const auto& item = chosen_[i].package;
        if (pkg.game == item.game && pkg.file == item.file) return i;
    }
    return -1;
}

void Browser::remove(int index) {
    for (int i = index + 1; i < chosen_.size(); ++i) chosen_[i - 1] = chosen_[i];
    --chosen_.count;
}

int Browser::favoriteIndex(int id) const {
    for (int i = 0; i < local_.favorites.size(); ++i)
        if (local_.favorites[i] == id) return i;
    return -1;
}

void Browser::restoreLists() {
    if (!storage_.read) return;
    durable_ = storage_.read(storage_.context, origin_.host, local_);
    if (!durable_) return;
    for (const auto& saved : local_.pending) {
        Choice item{};
        item.package = saved.package;
        item.console = saved.ps5 ? "PS5" : "PS4";
        item.title.format("Game %d", item.package.game);
        chosen_.add(item);
    }
}

bool Browser::saveLists(LocalLists& next) {
    if (!durable_ || !storage_.write(storage_.context, origin_.host, next)) return false;
    local_ = next;
    return true;
}

void Browser::toggleFavorite(int id) {
    LocalLists next = local_;
    auto& ids = next.favorites;
    const int i = favoriteIndex(id);
    if (i >= 0) {
        for (int j = i + 1; j < ids.size(); ++j) ids[j - 1] = ids[j];
        --ids.count;
    } else {
        if (ids.size() == 64) {
            panel_.message = "Favorites is full. Remove a game first.";
            return;
        }
        ids.add(id);
    }
    if (durable_ && !saveLists(next)) {
        panel_.message = "Could not save favorites. Reconnect to reload your lists.";
        return;
    }
    if (!durable_) local_ = next;
    if (panel_.kind == Kind::Library) {
        const int absolute = panel_.first + panel_.cursor;
        return favorites(std::max(0, std::min(absolute, ids.size() - 1)));
    }
    mark();
    panel_.message = durable_ ? (i >= 0 ? "Removed from local favorites." : "Added to local favorites.")
                              : (i >= 0 ? "Removed from session favorites." : "Added for this session only.");
}

void Browser::favorites(int index) {
    if (local_.favorites.empty()) {
        panel_ = blankPanel;
        panel_.kind = Kind::Library;
        panel_.title = "Favorites";
        panel_.who = home_.who;
        panel_.favoritesPage = true;
        panel_.message = "Open a game and press Triangle to add it here.";
        panel_.hint(Key::Back, "Home");
        mark();
        return;
    }
    Query q;
    for (const auto& tile : home_.tiles) (tile.ps5 ? q.ps5 : q.ps4) = tile.id;
    q.offset = index / 8 * 8;
    q.focus = index % 8;
    q.favoriteTotal = local_.favorites.size();
    for (int i = q.offset; i < q.favoriteTotal && i < q.offset + 8; ++i)
        q.ids.add(local_.favorites[i]);
    browse(q);
}

void Browser::transfers(const char* action) {
    if (!storage_.transfer) return;
    auto previous = progress_;
    if (!storage_.transfer(storage_.context, origin_.host, local_.revision, action, progress_)) {
        panel_.message = "Transfer service unavailable. Press Circle to go back.";
        return;
    }
    if (!monitor_) {
        monitor_ = true;
        lastProgress_ = 0;
        reviewIndex_ = std::max(0, panel_.first + panel_.cursor);
        previous = {};
    }
    panel_ = blankPanel;
    panel_.kind = Kind::Card;
    panel_.title = "Transfers";
    panel_.who = home_.who;
    panel_.hint(Key::Back, "Back");
    const std::string_view state = progress_.state;
    const bool active = state == "RUNNING" || state == "PAUSED";
    FileRow status;
    status.text = "Queue status";
    status.detail = progress_.state.c_str();
    panel_.rows.add(status);
    if (progress_.total) {
        FileRow file, amount, speed;
        file.text = "File";
        file.detail.format("%d of %d", progress_.file, progress_.count);
        panel_.rows.add(file);
        Label<40> sent, total;
        size_text(sent, progress_.bytes);
        size_text(total, progress_.total);
        amount.text = "Received";
        amount.detail.format("%s of %s", sent.c_str(), total.c_str());
        panel_.rows.add(amount);
        panel_.percent = int(100.0 * double(progress_.bytes) / double(progress_.total));
        if (state == "RUNNING" && lastProgress_ && progressTime_ > lastProgress_ &&
            progress_.bytes > previous.bytes && std::string_view(previous.state) == "RUNNING") {
            const auto rate = (progress_.bytes - previous.bytes) / (progressTime_ - lastProgress_);
            if (rate) {
                size_text(sent, rate);
                speed.text = "Speed and estimated time left";
                const auto seconds = (progress_.total - progress_.bytes) / rate;
                speed.detail.format("%s/s   /   %llu min %llu s", sent.c_str(),
                    static_cast<unsigned long long>(seconds / 60), static_cast<unsigned long long>(seconds % 60));
                panel_.rows.add(speed);
            }
        }
    }
    lastProgress_ = progressTime_;
    if (active) {
        panel_.hint(Key::Ok, state == "RUNNING" ? "Pause" : progress_.bytes ? "Resume" : "Start");
        panel_.hint(Key::Select, "Cancel transfer");
        panel_.message = "The PC service keeps working when you leave this screen.";
    } else if (state == "DONE") {
        panel_.message = "Transfer complete. No installation requested.";
        if (!local_.pending.empty()) panel_.hint(Key::Ok, "Prepare saved queue");
    } else if (local_.pending.empty()) panel_.message = "Check files and save your queue first.";
    else {
        panel_.hint(Key::Ok, "Prepare saved queue");
        panel_.message.format("Prepare the saved queue (%d files). Press Cross again to start.", local_.pending.size());
    }
}

void Browser::transferKey(Button key) {
    if (key == Button::Circle || key == Button::Options) {
        monitor_ = false;
        return review(reviewIndex_);
    }
    const std::string_view state = progress_.state;
    if (state == "RUNNING" || state == "PAUSED") {
        if (key == Button::Square) return transfers("CANCEL");
        if (key == Button::Cross) return transfers(state == "RUNNING" ? "PAUSE" : "RESUME");
    } else if (key == Button::Cross && !local_.pending.empty()) transfers("PREPARE");
}

void Browser::savePending() {
    LocalLists next = local_;
    next.pending = {};
    for (const auto& choice : chosen_) {
        if (choice.status != FileState::Available) {
            panel_.message = "Check all files before saving the queue.";
            return;
        }
        next.pending.add({choice.package, std::string_view(choice.console) == "PS5"});
    }
    if (!saveLists(next)) panel_.message = "Queue save failed. Reconnect to reload your lists.";
    else panel_.message = next.pending.empty() ? "Saved queue cleared." : "Queue saved. No downloads started.";
}

void Browser::mark() {
    panel_.favorites = local_.favorites.size();
    panel_.favorite = favoriteIndex(panel_.gameId) >= 0;
    panel_.durable = durable_;
    panel_.selected = chosen_.size();
    for (auto& entry : panel_.cells.items) {
        entry.chosen = 0;
        for (const auto& item : chosen_) if (item.package.game == entry.id) ++entry.chosen;
    }
    for (auto& row : panel_.rows.items) row.chosen = row.pkg.file && find(row.pkg) >= 0;
}

void Browser::select() {
    if (panel_.cursor < 0) return;
    panel_.message = {};
    const bool single = panel_.kind == Kind::Game;
    const auto& entry = single ? list_.cells[list_.cursor] : panel_.cells[panel_.cursor];
    const auto& file = panel_.rows[panel_.cursor];
    if (!single && entry.chosen) {
        for (int i = chosen_.size() - 1; i >= 0; --i)
            if (chosen_[i].package.game == entry.id) remove(i);
        return mark();
    }
    if (single) {
        const auto index = find(file.pkg);
        if (index >= 0) {
            remove(index);
            return mark();
        }
        if (!file.pkg.file) {
            panel_.message = "Choose an available package with a file ID.";
            return;
        }
    } else if (entry.individual || entry.packages.empty()) {
        panel_.message = entry.individual ? "Open this game and choose files individually." : "No available package.";
        return;
    }
    const int count = single ? 1 : entry.packages.size();
    if (count > 64 - chosen_.size()) {
        panel_.message = "Selection full. Open Options to remove a package.";
        return;
    }
    uint64_t bytes = 0;
    for (const auto& choice : chosen_) bytes += choice.package.bytes;
    for (int i = 0; i < count; ++i) {
        const auto& pkg = single ? file.pkg : entry.packages[i];
        if (pkg.bytes > UINT64_MAX - bytes) {
            panel_.message = "Combined package size is too large.";
            return;
        }
        bytes += pkg.bytes;
    }
    for (int i = 0; i < count; ++i)
        chosen_.add({single ? file.pkg : entry.packages[i], entry.name, entry.console});
    mark();
}

void Browser::checkNext() {
    const auto& choice = chosen_[checking_];
    Request job{Action::CheckFile};
    job.game = choice.package.game;
    job.expected = choice.package;
    for (const auto& shelf : home_.tiles)
        if (shelf.ps5 == (std::string_view(choice.console) == "PS5"))
            (shelf.ps5 ? job.query.ps5 : job.query.ps4) = shelf.id;
    review(checking_);
    submit(job);
    panel_.keys.count = 0;
    panel_.hint(Key::Back, "Stop");
    panel_.message.format("Checking RomM file details   /   %d of %d", checking_ + 1, chosen_.size());
}

void Browser::checkedFile(const Answer& reply) {
    auto& item = chosen_[checking_];
    item.status = reply.result == Result::Ok ? FileState::Available :
                  reply.result == Result::Retry ? FileState::Retry : FileState::Changed;
    if (item.status == FileState::Available) item.fileName = reply.panel.title;
    const int done = checking_ + 1;
    if (done < chosen_.size() && !stopChecks_) {
        ++checking_;
        return checkNext();
    }
    checking_ = -1;
    review(done - 1);
    if (stopChecks_) panel_.message = "Stopped. Press Cross to check the selection again.";
    else {
        int available = 0;
        for (const auto& choice : chosen_) if (choice.status == FileState::Available) ++available;
        panel_.message.format("%d of %d available in RomM. No files downloaded.", available, chosen_.size());
    }
}

void Browser::review(int index) {
    panel_ = blankPanel;
    panel_.kind = Kind::Downloads;
    panel_.title = "Selected packages";
    panel_.who = home_.who;
    panel_.total = chosen_.size();
    panel_.first = index / 8 * 8;
    panel_.cursor = panel_.total ? index % 8 : -1;
    uint64_t bytes = 0;
    for (const auto& item : chosen_) bytes += item.package.bytes;
    Label<40> size;
    size_text(size, bytes);
    panel_.detail.format("%d selected   /   %s", panel_.total, size.c_str());
    for (int i = panel_.first; i < panel_.total && i < panel_.first + 8; ++i) {
        const auto& item = chosen_[i];
        size_text(size, item.package.bytes);
        FileRow row;
        row.text = item.fileName.empty() ? item.title : item.fileName;
        if (item.status == FileState::Unchecked)
            row.detail.format("%s   /   File %d   /   %s", item.console.c_str(), item.package.file, size.c_str());
        else {
            const char* state = item.status == FileState::Available ? "Available" :
                                item.status == FileState::Retry ? "Retry" : "Check file";
            row.detail.format("%s   /   %s   /   %s", item.console.c_str(), state, size.c_str());
        }
        panel_.rows.add(row);
    }
    panel_.message = panel_.total ? "Review only. No transfers will start." : "Select games or individual packages with Square.";
    panel_.hint(Key::Back, "Back");
    if (panel_.total) {
        panel_.hint(Key::Select, "Remove");
        panel_.hint(Key::Ok, "Check files");
    }
    if (panel_.total > 8) panel_.hint(Key::Next, "Page");
    if (durable_ && storage_.transfer) panel_.hint(Key::ChangeView, "Transfers");
    if (durable_) panel_.hint(Key::Search, panel_.total ? "Save queue" : "Clear saved queue");
}

void Browser::reviewKey(Button key) {
    if (key == Button::Circle || key == Button::Options) {
        panel_ = beforeConfirm_;
        mark();
        return;
    }
    if (durable_ && key == Button::View) return transfers("STATUS");
    if (durable_ && key == Button::Triangle) return savePending();
    if (!panel_.total) return;
    if (key == Button::Cross) {
        checking_ = 0;
        stopChecks_ = false;
        for (int i = 0; i < chosen_.size(); ++i) {
            chosen_[i].status = FileState::Unchecked;
            chosen_[i].fileName = {};
        }
        return checkNext();
    }
    int index = panel_.first + panel_.cursor;
    if (key == Button::Square) remove(index);
    else if (key == Button::Up) --index;
    else if (key == Button::Down) ++index;
    else if (key == Button::L1) index -= 8;
    else if (key == Button::R1) index += 8;
    else return;
    review(std::max(0, std::min(index, chosen_.size() - 1)));
}

void Browser::hints() {
    mark();
    panel_.keys.count = 0;
    panel_.grid = grid_;
    panel_.order = query_.order;
    panel_.hint(Key::Back, "Home");
    if (panel_.favoritesPage) panel_.hint(Key::Search, "Remove favorite");
    else {
        panel_.hint(Key::Search, "Search");
        panel_.hint(Key::Sort, "Sort");
    }
    if (panel_.starts.size() > 1) panel_.hint(Key::NextLetter, "Letter");
    if (panel_.total > 8) panel_.hint(Key::Next, "Page");
    if (panel_.cursor >= 0) {
        panel_.hint(Key::Select, "Select");
        panel_.hint(Key::ChangeView, grid_ ? "List" : "Grid");
        panel_.hint(Key::Ok, "Open");
    }
}

void Browser::browse(Query query) {
    Request job{Action::List};
    job.query = query;
    submit(job);
}

void Browser::files(int first) {
    const auto& page = panel_.kind == Kind::Game ? list_ : panel_;
    const auto& entry = page.cells[page.cursor];
    Request job{Action::Details};
    job.game = entry.id;
    job.firstFile = first;
    job.query = query_;
    if (std::string_view(entry.console) == "PS4") job.query.ps5 = 0;
    else job.query.ps4 = 0;
    submit(job);
}

bool Browser::tick(uint64_t now) {
    if (monitor_ && now != progressTime_) {
        progressTime_ = now;
        transfers("STATUS");
        return true;
    }
    if (!active_ || panel_.kind != Kind::Pairing) return false;
    if (now >= expires_) {
        expired_ = true;
        leave();
        panel_.message = "The code expired.";
        return true;
    }
    if (!busy() && now >= nextPoll_) {
        submit({Action::Poll});
        return true;
    }
    return false;
}

void Browser::settings(int cursor, const char* message) {
    panel_ = blankPanel;
    panel_.kind = Kind::Card;
    panel_.title = "Library settings";
    panel_.who = home_.who;
    panel_.cursor = cursor;
    panel_.rows.add({"Keep recent pages in memory", cacheOn_ ? "On" : "Off"});
    for (const auto& shelf : home_.tiles) {
        FileRow row;
        row.text.format("Load %.120s", shelf.name.c_str());
        row.detail = cacheOn_ ? shelf.detail.c_str() : "Turn on recent pages first";
        panel_.rows.add(row);
    }
    FileRow clear;
    clear.text = "Clear recent pages";
    clear.detail.format("%d of %d pages", pages_->count, PageCache::capacity);
    panel_.rows.add(clear);
    panel_.message = message ? message : "Up to 64 pages stay in memory until disconnect. Games are never downloaded here.";
    panel_.hint(Key::Back, "Home");
    panel_.hint(Key::Ok, "Choose");
}

void Browser::settingsKey(Button key) {
    int& row = panel_.cursor;
    if (clearPending_) {
        if (key == Button::Square || key == Button::Circle) {
            if (key == Button::Square) pages_->clear();
            clearPending_ = false;
            settings(row, key == Button::Square ? "Recent pages cleared." : nullptr);
        }
        return;
    }
    if (key == Button::Circle) return home();
    if (key == Button::Up && row > 0) --row;
    if (key == Button::Down && row + 1 < panel_.rows.size()) ++row;
    if (key != Button::Cross) return;
    if (!row) {
        cacheOn_ = !cacheOn_;
        return settings(row);
    }
    if (row == panel_.rows.size() - 1) {
        clearPending_ = true;
        panel_.message = "Clear the game lists and file details held in memory?";
        panel_.keys.count = 0;
        panel_.hint(Key::Back, "Cancel");
        panel_.hint(Key::Select, "Clear");
        return;
    }
    if (!cacheOn_) return;
    const auto& shelf = home_.tiles[row - 1];
    Query q;
    (shelf.ps5 ? q.ps5 : q.ps4) = shelf.id;
    q.order = order_;
    loading_ = true;
    cancelLoad_ = false;
    panel_.keys.count = 0;
    panel_.hint(Key::Back, "Cancel");
    browse(q);
}

void Browser::loaded(const Answer& reply) {
    const int cursor = panel_.cursor;
    loading_ = false;
    if (cancelLoad_) return settings(cursor, "Stopped. Completed pages are still available.");
    if (reply.result != Result::Ok) return settings(cursor, "Could not load the next page. Try again.");
    auto q = request_.query;
    const int total = reply.panel.total;
    if (total > PageCache::capacity * 8)
        return settings(cursor, "This shelf exceeds 512 games. Browse it to keep recent pages instead.");
    pages_->save(request_, reply.panel);
    q.offset += reply.panel.cells.size();
    if (q.offset >= total) return settings(cursor, "Game list loaded for this session. Covers load in grid view.");
    loading_ = true;
    browse(q);
    panel_.message.format("Loading game list   /   %d of %d games", q.offset, total);
}

void Browser::worker_failed() {
    // No worker is running. Keep the signed-in session available for a disconnect retry.
    sent_ = queued_ = false;
    if (checking_ >= 0) {
        checking_ = -1;
        review(0);
        panel_.message = "Could not start the check. Press Cross to retry.";
        return;
    }
    if (loading_) {
        loading_ = false;
        return settings(panel_.cursor, "Could not start loading this shelf.");
    }
    if (request_.action == Action::Start) return end("Could not start pairing.");
    if (request_.action == Action::Disconnect) {
        panel_.message = "Could not start sign-out. Press Cross to retry.";
        return;
    }
    if (request_.action == Action::Poll) nextPoll_ += interval_;
    panel_.message = "Could not start the network request.";
}

void Browser::accept(const Answer& reply, uint64_t now) {
    if (!sent_) return;
    sent_ = false;
    const auto action = request_.action;
    if (action == Action::Disconnect) {
        if (reply.result != Result::Ok) return end("Local session cleared. Revoke this device in RomM.");
        return end(expired_ ? "The code expired. Pair again." : nullptr);
    }
    if (reply.result == Result::RevokeFailed) return end("Check this device in RomM and revoke its access.");
    if (cancelling_) return submit({Action::Disconnect});
    if (reply.result == Result::SignedOut) return end("RomM signed you out. Pair again.");
    if (action == Action::Start || action == Action::Poll) {
        if (reply.result == Result::DeviceUnavailable) return end("Could not create a device ID. Press Circle to return.");
        if (reply.result == Result::Denied) return end("Pairing was declined.");
        if (reply.result == Result::Expired) return end("The code expired. Pair again.");
        if (action == Action::Poll && (reply.result == Result::Pending || reply.result == Result::Slow ||
                                      reply.result == Result::Offline)) {
            if (reply.result == Result::Slow) interval_ += 5;
            nextPoll_ = now + interval_;
            panel_.message = reply.result == Result::Offline ? "Waiting for the server" : "Waiting for approval";
            return;
        }
        if (reply.result != Result::Ok) return end("Could not pair with this RomM server.");
        if (action == Action::Start) {
            interval_ = reply.interval;
            expires_ = started_ + reply.expires;
            nextPoll_ = now + interval_;
            panel_ = reply.panel;
            return;
        }
        if (now >= expires_) { expired_ = true; return leave(); }
        signedIn_ = true;
        restoreLists();
        panel_ = blankPanel;
        panel_.title = "Your consoles";
        panel_.hint(Key::Back, "Disconnect");
        panel_.hint(Key::Ok, "Retry");
        return submit({Action::Shelves});
    }

    if (action == Action::CheckFile) return checkedFile(reply);
    if (loading_) return loaded(reply);
    if (reply.result != Result::Ok) {
        if (cached_) {
            if (reply.result == Result::Retry || reply.result == Result::Offline) {
                panel_.message = "RomM unavailable. Showing a recent copy.";
                return;
            }
            pages_->clear();
            home();
        }
        panel_.message = reply.result == Result::Retry ? "Could not reach RomM. Try again." : "Could not read this page.";
        return;
    }
    if (action == Action::Shelves) {
        const int selected = home_.cursor >= 0 && home_.cursor < home_.tiles.size()
            ? home_.tiles[home_.cursor].id : -1;
        home_ = reply.panel;
        for (int i = 0; i < home_.tiles.size(); ++i)
            if (home_.tiles[i].id == selected) home_.cursor = i;
        if (pages_) {
            pages_->clear();
            home_.hint(Key::ChangeView, "Settings");
        }
        home_.hint(Key::Back, "Disconnect");
        if (home_.tiles.empty()) home_.hint(Key::Ok, "Refresh");
        else {
            home_.hint(Key::Select, "Refresh");
            home_.hint(Key::Search, "Search all");
            home_.hint(Key::Ok, "Open");
        }
        return home();
    }
    if (pages_ && cacheOn_) pages_->save(request_, reply.panel);
    show(reply.panel);
}

void Browser::show(const Panel& data) {
    const auto action = request_.action;
    if (action == Action::List) {
        panel_ = data;
        query_ = request_.query;
        const bool recent = home_.homeRow == Panel::HomeRow::Recent;
        if (panel_.title.empty()) {
            if (recent) panel_.title = query_.order == newestOrder ? "Recently added" : "All games";
            else panel_.title = home_.tiles[home_.cursor].name.c_str();
        }
        if (!recent && !panel_.favoritesPage) order_ = query_.order;
        if (!panel_.cells.empty()) panel_.cursor = std::min(query_.focus, panel_.cells.size() - 1);
        query_.focus = 0;
        hints();
    } else if (action == Action::Details) {
        if (panel_.kind == Kind::Library) {
            list_ = panel_;
            list_.message = {};
        }
        panel_ = data;
        panel_.hint(Key::Select, "Select");
        panel_.hint(Key::Search, "Favorite");
        mark();
    }
}

bool Browser::submit_text(std::string_view text) {
    if (!panel_.keyboard || text.size() >= sizeof draft_) return false;
    for (char c : text) if (c < 32 || c > 126) return false;
    std::fill_n(draft_, sizeof draft_, 0);
    std::copy(text.begin(), text.end(), draft_);
    press(Button::Options);
    return !panel_.keyboard;
}

void Browser::press(Button button) {
    if (!active_) return;
    if (cancelling_) {
        if (!busy() && button == Button::Cross) submit({Action::Disconnect});
        return;
    }
    if (busy()) {
        if (checking_ >= 0 && button == Button::Circle) {
            stopChecks_ = true;
            panel_.message = "Stopping after this file...";
        }
        if (loading_ && button == Button::Circle) {
            cancelLoad_ = true;
            panel_.message = "Stopping after the current request...";
        }
        if (button == Button::Circle && !signedIn_) leave();
        return;
    }
    if (!signedIn_) {
        if (button == Button::Circle) {
            if (panel_.kind == Kind::Pairing) leave();
            else end(nullptr);
        }
        return;
    }
    if (monitor_) return transferKey(button);
    if (panel_.kind == Kind::Card) return settingsKey(button);
    if (panel_.kind == Kind::Downloads) return reviewKey(button);
    if (confirm_) {
        if (button == Button::Square) return leave();
        if (button == Button::Circle || button == Button::Cross) {
            confirm_ = false;
            panel_ = beforeConfirm_;
        }
        return;
    }
    if (panel_.sorting >= 0) {
        int& row = panel_.sorting;
        if (button == Button::Up && row) --row;
        if (button == Button::Down && row + 1 < int(std::size(orders))) ++row;
        if (button == Button::Circle) row = -1;
        if (button == Button::Cross) {
            auto q = query_;
            q.order = row;
            row = -1;
            if (q.order != query_.order) {
                q.offset = 0;
                browse(q);
            }
        }
        return;
    }
    if (panel_.keyboard) {
        if (button == Button::Circle) panel_.keyboard.reset();
        else if (button == Button::Options) {
            panel_.keyboard.reset();
            Query q = query_;
            if (panel_.kind == Kind::Home) {
                if (!*draft_) return;
                for (const auto& tile : home_.tiles) (tile.ps5 ? q.ps5 : q.ps4) = tile.id;
            }
            if (!*draft_ && q.ps4 && q.ps5 && home_.homeRow != Panel::HomeRow::Recent) return home();
            q.offset = 0;
            std::memcpy(q.search, draft_, sizeof draft_);
            browse(q);
        } else preview::edit_search(button, draft_, option_);
        return;
    }
    if (button == Button::Circle) {
        if (panel_.kind == Kind::Game) {
            panel_ = list_;
            mark();
            if (panel_.favoritesPage && favoriteIndex(panel_.cells[panel_.cursor].id) < 0)
                return favorites(std::max(0, std::min(panel_.first + panel_.cursor, local_.favorites.size() - 1)));
        }
        else if (panel_.kind == Kind::Library) home();
        else {
            beforeConfirm_ = panel_;
            confirm_ = true;
            panel_ = blankPanel;
            panel_.title = "Disconnect from RomM?";
            panel_.message = "This ends your session. Selections will be cleared.";
            panel_.hint(Key::Back, "Cancel");
            panel_.hint(Key::Select, "Disconnect");
        }
        return;
    }
    if (button == Button::Options && (panel_.kind == Kind::Home || panel_.kind == Kind::Library || panel_.kind == Kind::Game)) {
        beforeConfirm_ = panel_;
        return review(0);
    }
    if (button == Button::Square && (panel_.kind == Kind::Library || panel_.kind == Kind::Game)) return select();
    if (panel_.kind == Kind::Rows || (panel_.kind == Kind::Home && panel_.tiles.empty())) {
        if (button == Button::Cross) submit({Action::Shelves});
        return;
    }
    if (button == Button::Triangle && panel_.kind == Kind::Game) return toggleFavorite(panel_.gameId);
    if (panel_.favoritesPage) {
        if (button == Button::Sort || panel_.cursor < 0) return;
        if (button == Button::Triangle) return toggleFavorite(panel_.cells[panel_.cursor].id);
    }
    if (button == Button::Triangle && (panel_.kind == Kind::Home || panel_.kind == Kind::Library)) {
        option_ = 0;
        std::memcpy(draft_, query_.search, sizeof draft_);
        panel_.keyboard = KeyboardTitle{panel_.kind == Kind::Home || (query_.ps4 && query_.ps5) ? "Search all" : "Search"};
        return;
    }
    auto& cursor = panel_.cursor;
    if (panel_.kind == Kind::Home) {
        if (button == Button::View && pages_) return settings(0);
        if (button == Button::Square) return submit({Action::Shelves});
        using Row = Panel::HomeRow;
        auto& row = panel_.homeRow;
        if (button == Button::Down && row != Row::Favorites) row = Row(int(row) + 1);
        if (button == Button::Up && row != Row::Consoles) row = Row(int(row) - 1);
        if (row == Row::Favorites && button == Button::Cross) return favorites(0);
        home_.homeRow = row;
        if (row == Row::Selection && button == Button::Cross) {
            beforeConfirm_ = panel_;
            return review(0);
        }
        if (row == Row::Recent && button == Button::Cross) {
            Query q;
            for (const auto& tile : home_.tiles) (tile.ps5 ? q.ps5 : q.ps4) = tile.id;
            q.order = newestOrder;
            return browse(q);
        }
        if (row != Row::Consoles) return;
        if (button == Button::Left && cursor > 0) --cursor;
        if (button == Button::Right && cursor + 1 < panel_.tiles.size()) ++cursor;
        home_.cursor = cursor;
        if (button == Button::Cross) {
            Query q;
            q.order = order_;
            const auto& shelf = panel_.tiles[cursor];
            (shelf.ps5 ? q.ps5 : q.ps4) = shelf.id;
            return browse(q);
        }
    } else if (panel_.kind == Kind::Library || panel_.kind == Kind::Game) {
        const bool game = panel_.kind == Kind::Game;
        const int count = game ? panel_.rows.size() : panel_.cells.size();
        if (!game && button == Button::View) {
            grid_ = !grid_;
            return hints();
        }
        const auto jump = [&](int absolute) {
            if (absolute < 0 || absolute >= panel_.total) return;
            auto q = query_;
            q.offset = absolute / 8 * 8;
            q.focus = absolute % 8;
            if (q.offset == panel_.first) cursor = q.focus;
            else if (panel_.favoritesPage) favorites(absolute);
            else browse(q);
        };
        if (!game && (button == Button::L2 || button == Button::R2)) {
            const int here = panel_.first + cursor;
            int target = -1;
            for (int first : panel_.starts) {
                if (button == Button::L2 && first < here) target = first;
                if (button == Button::R2 && first > here) { target = first; break; }
            }
            return jump(target);
        }
        if (!game && cursor >= 0) {
            const int here = panel_.first + cursor, step = grid_ ? 4 : 1;
            if (grid_ && button == Button::Left) return jump(here - 1);
            if (grid_ && button == Button::Right && here < panel_.total - 1) return jump(here + 1);
            if (button == Button::Up) return jump(here - step);
            if (button == Button::Down && here / step < (panel_.total - 1) / step)
                return jump(here + std::min(step, panel_.total - 1 - here));
        }
        if (game && button == Button::Up && cursor > 0) --cursor;
        if (game && button == Button::Down && cursor + 1 < count) ++cursor;
        if ((button == Button::L1 && panel_.first) || (button == Button::R1 && panel_.total - panel_.first > 8)) {
            const int first = panel_.first + (button == Button::R1 ? 8 : -8);
            if (game) return files(first);
            if (panel_.favoritesPage) return favorites(first);
            auto q = query_;
            q.offset = first;
            return browse(q);
        }
        if (!game && button == Button::Sort) {
            panel_.sorting = query_.order;
            return;
        }
        if (!game && button == Button::Cross && cursor >= 0) {
            if (panel_.cells[cursor].console.empty()) {
                panel_.message = "Game unavailable. Press Triangle to remove it.";
                return;
            }
            files(0);
        }
    }
}
}  // namespace rb::tv

#include "rb/tv_library.hpp"

#include "../source/app_text.hpp"

#include <algorithm>
#include <limits>

namespace rb::tv {
namespace {

bool on_console(const Platform& platform, PairDevice device) {
    return platform.slug == "ps4" || (device == PairDevice::Ps5 && platform.slug == "ps5");
}

bool package(const RomFile& file) {
    const auto& name = file.name;
    if (name.size() < 5) return false;
    const auto suffix = std::string_view(name).substr(name.size() - 4);
    return suffix[0] == '.' && (suffix[1] == 'p' || suffix[1] == 'P') && (suffix[2] == 'k' || suffix[2] == 'K') &&
           (suffix[3] == 'g' || suffix[3] == 'G');
}

// Sizes are of available single-file packages only. Their contents have not been checked.
bool describe(const Rom& game, Cell& cell) {
    uint64_t bytes = 0;
    for (const auto& file : game.files) {
        if (!package(file) || file.missing) continue;
        if (file.size > std::numeric_limits<uint64_t>::max() - bytes) return false;
        bytes += file.size;
    }
    cell.id = game.id;
    cell.name = game.name;
    cell.console = game.platformSlug == "ps4" ? "PS4" : "PS5";
    cell.size = bytes ? size_text(bytes) : "No available package";
    return true;
}

}  // namespace

void Library::clear() {
    pairing_ = {};
    account_ = {};
    platforms_.clear();
    query_ = {};
    game_ = {};
    tile_ = file_ = 0;
    view_ = {};
    list_ = {};
}

void Library::stopped(const char* reason) {
    clear();
    view_.title = "Pair with RomM";
    view_.message = reason;
}

void Library::failure(Api api) {
    if (api == Api::SignedOut) return stopped("Please pair with RomM again.");
    const char* message = "RomM returned an unexpected reply.";
    if (api == Api::Offline) message = "Could not reach RomM.";
    if (api == Api::BadCertificate) message = "Could not verify the server certificate.";
    if (api == Api::TooOld) message = "This app needs RomM 5.5.2 or newer.";
    if (api == Api::Busy) message = "RomM is busy. Try again later.";
    if (api == Api::NoMemory) message = "Not enough memory to open this page.";
    if (account_.token.empty()) return stopped(message);
    view_.message = message;
    view_.waiting = false;
}

Api Library::connect(std::string address, std::string installId, uint64_t now) {
    // Require an explicit disconnect before changing signed-in accounts.
    if (!account_.token.empty()) return Api::Busy;
    clear();
    const auto origin = origin_of(address);
    if (device_ == PairDevice::Native || !origin.starts_with("https://") || installId.empty() ||
        address.find_first_of("@?#") != address.npos || address.find('/', 8) < address.size() - 1) {
        stopped("Enter the HTTPS address of your RomM server.");
        return Api::BadReply;
    }
    account_.origin = origin;
    account_.installId = std::move(installId);
    Romm client(http_, account_);
    std::string version;
    Api result = client.version(version);
    if (result == Api::Ok) result = client.pair_start(pairing_, device_);
    if (result != Api::Ok) {
        failure(result);
        return result;
    }
    if (pairing_.page.find(pairing_.deviceCode) != std::string::npos ||
        pairing_.pageWithCode.find(pairing_.deviceCode) != std::string::npos ||
        pairing_.userCode.find(pairing_.deviceCode) != std::string::npos) {
        failure(Api::BadReply);
        return Api::BadReply;
    }
    started_ = lastPoll_ = now;
    interval_ = pairing_.interval;
    view_.kind = Kind::Pairing;
    view_.title = "Pair with RomM";
    view_.rows = {{"Open this page on a phone or computer", shown_address(pairing_.page)}, {"Code", pairing_.userCode}};
    view_.qr = shown_address(pairing_.pageWithCode);
    view_.keys = {{Key::Back, "Cancel"}};
    view_.waiting = true;
    view_.message = "Waiting for approval";
    return result;
}

void Library::tick(uint64_t now) {
    if (view_.kind != Kind::Pairing || now < lastPoll_) return;
    if (now - started_ >= static_cast<uint64_t>(pairing_.expiresIn)) return stopped("The code expired. Pair again.");
    if (now - lastPoll_ < interval_) return;
    lastPoll_ = now;
    Account approved;
    const auto state = Romm(http_, account_).pair_poll(pairing_, approved);
    switch (state) {
        case PairState::Denied: return stopped("Pairing was declined.");
        case PairState::Expired: return stopped("The code expired. Pair again.");
        case PairState::SlowDown: interval_ += 5; break;
        case PairState::Offline: view_.message = "Waiting for the server"; return;
        case PairState::Waiting: break;
        case PairState::Approved:
            account_ = std::move(approved);
            pairing_ = {};
            view_ = {};
            view_.title = "Your consoles";
            view_.keys = {{Key::Ok, "Retry"}};
            return home();
    }
    view_.message = "Waiting for approval";
}

void Library::home() {
    std::vector<Platform> incoming;
    const auto result = Romm(http_, account_).platforms(incoming);
    if (result != Api::Ok) return failure(result);
    std::vector<Platform> supported;
    for (auto& p : incoming) {
        if (!on_console(p, device_)) continue;
        if (std::ranges::any_of(supported, [&](const Platform& item) { return item.id == p.id || item.slug == p.slug; }))
            return failure(Api::BadReply);
        supported.push_back(std::move(p));
    }
    std::ranges::sort(supported, {}, &Platform::slug);
    platforms_ = std::move(supported);
    tile_ = 0;
    show_home();
}

void Library::show_home() {
    view_ = {};
    list_ = {};
    query_ = {};
    view_.kind = Kind::Home;
    view_.title = "Your consoles";
    view_.who = shown_server(account_.origin);
    view_.bar = "Read-only library";
    size_t total = 0;
    for (const auto& p : platforms_) {
        view_.tiles.push_back({p.name, games_text(p.romCount), p.slug});
        total += p.romCount;
    }
    view_.detail = games_text(total);
    if (platforms_.empty()) {
        view_.message = "No supported consoles found on this server.";
        view_.keys = {{Key::Ok, "Refresh"}};
        return;
    }
    view_.cursor = tile_;
    view_.keys = {{Key::Ok, "Open"}, {Key::Search, "Search all"}};
}

void Library::browse(RomQuery query, int offset) {
    // An empty filter means all consoles to RomM, including unsupported ones.
    if (query.platformIds.empty() || offset < 0) return;
    RomPage page{};
    const auto result = Romm(http_, account_).roms(query, offset, pageSize, page);
    if (result != Api::Ok) return failure(result);
    if (page.items.size() > pageSize || page.total < offset ||
        page.items.size() != static_cast<size_t>(std::min(pageSize, page.total - offset)))
        return failure(Api::BadReply);

    View next;
    next.kind = Kind::Library;
    next.asList = true;
    next.title = query.search.empty() ? platforms_[tile_].name : "Search results for " + query.search;
    next.detail = games_text(page.total);
    next.who = shown_server(account_.origin);
    next.bar = "Read-only library";
    next.first = offset;
    next.total = page.total;
    next.keys = {{Key::Back, "Home"}, {Key::Search, "Search"}, {Key::Sort, query.sort == Sort::NameUp ? "Z-A" : "A-Z"}};
    if (page.total > pageSize) next.keys.emplace_back(Key::Next, "Page");
    if (page.items.empty()) next.message = "No games found.";
    else {
        next.cursor = 0;
        next.keys.emplace_back(Key::Ok, "Open");
    }
    for (const auto& game : page.items) {
        const auto allowed = [&](const Platform& p) {
            return p.slug == game.platformSlug && std::ranges::find(query.platformIds, p.id) != query.platformIds.end();
        };
        if (!std::ranges::any_of(platforms_, allowed) ||
            std::ranges::any_of(next.cells, [&](const Cell& cell) { return cell.id == game.id; })) return failure(Api::BadReply);
        Cell cell;
        if (!describe(game, cell)) return failure(Api::BadReply);
        next.cells.push_back(std::move(cell));
    }
    query_ = std::move(query);
    view_ = std::move(next);
}

void Library::details() {
    const auto& selected = view_.cells[view_.cursor];
    Rom game;
    const auto result = Romm(http_, account_).rom(selected.id, game);
    if (result != Api::Ok) return failure(result);
    Cell cell;
    if (game.id != selected.id || game.platformSlug != (selected.console == "PS4" ? "ps4" : "ps5") || !describe(game, cell))
        return failure(Api::BadReply);
    list_ = std::move(view_);
    list_.message.clear();
    game_ = std::move(game);
    view_ = {};
    view_.kind = Kind::Game;
    view_.title = cell.name;
    view_.detail = cell.size;
    view_.cells.push_back(std::move(cell));
    view_.who = shown_server(account_.origin);
    view_.bar = "Read-only library";
    view_.keys = {{Key::Back, "Back"}};
    file_ = 0;
    show_files();
}

void Library::show_files() {
    view_.rows.clear();
    view_.total = static_cast<int>(game_.files.size());
    view_.cursor = view_.total ? file_ % pageSize : -1;
    view_.first = file_ / pageSize * pageSize;
    if (!view_.total) view_.message = "This game has no files.";
    for (int i = view_.first; i < std::min(view_.total, view_.first + pageSize); ++i) {
        const auto& f = game_.files[i];
        view_.rows.push_back({f.name, f.missing ? "Missing" : package(f) ? size_text(f.size) : "Other file"});
    }
}

void Library::search(std::string text) {
    if (platforms_.empty() || (view_.kind != Kind::Home && view_.kind != Kind::Library)) return;
    view_.keyboard.reset();
    RomQuery query;
    if (view_.kind == Kind::Home) {
        if (text.empty()) return;
        for (const auto& p : platforms_) query.platformIds.push_back(p.id);
    } else {
        if (text.empty() && query_.platformIds.size() != 1) return show_home();
        query = query_;
    }
    query.search = std::move(text);
    browse(std::move(query), 0);
}

void Library::key(Key key) {
    if (view_.keyboard) {
        if (key == Key::Back) view_.keyboard.reset();
        return;
    }
    if (view_.kind == Kind::Pairing && key == Key::Back) return stopped("Pairing cancelled.");
    if (account_.token.empty()) return;
    if (view_.kind == Kind::Rows && key == Key::Ok) return home();
    if (key == Key::Search && (view_.kind == Kind::Home || view_.kind == Kind::Library) && !platforms_.empty()) {
        const bool all = view_.kind == Kind::Home || query_.platformIds.size() > 1;
        view_.keyboard = Keyboard{all ? "Search all" : "Search", query_.search};
        return;
    }
    if (view_.kind == Kind::Home) {
        if (key == Key::Left && tile_) --tile_;
        if (key == Key::Right && tile_ + 1 < static_cast<int>(platforms_.size())) ++tile_;
        if (platforms_.empty()) {
            if (key == Key::Ok) home();
            return;
        }
        view_.cursor = tile_;
        if (key == Key::Ok) browse({.platformIds = {platforms_[tile_].id}}, 0);
    } else if (view_.kind == Kind::Library) {
        if (key == Key::Back) return show_home();
        if (key == Key::Next && view_.total - view_.first > pageSize) return browse(query_, view_.first + pageSize);
        if (key == Key::Previous && view_.first) return browse(query_, view_.first - pageSize);
        if (key == Key::Sort) {
            auto query = query_;
            query.sort = query.sort == Sort::NameUp ? Sort::NameDown : Sort::NameUp;
            return browse(std::move(query), 0);
        }
        if (view_.cursor < 0) return;
        if (key == Key::Up && view_.cursor > 0) --view_.cursor;
        if (key == Key::Down && view_.cursor + 1 < static_cast<int>(view_.cells.size())) ++view_.cursor;
        if (key == Key::Ok) details();
    } else if (view_.kind == Kind::Game) {
        if (key == Key::Back) {
            view_ = std::move(list_);
            game_ = {};
            return;
        }
        if (key == Key::Up && file_) --file_;
        if (key == Key::Down && file_ + 1 < view_.total) ++file_;
        show_files();
    }
}

Api Library::disconnect() {
    const auto result = account_.token.empty() ? Api::Ok : Romm(http_, account_).disconnect();
    clear();
    return result;
}

}  // namespace rb::tv

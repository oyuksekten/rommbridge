// The PS3's page for making room: what it says about each file, and its question.
#ifndef RB_PSP
#include "app_text.hpp"
#include "making_room.hpp"
#include "place_names.hpp"
#include "room_page.hpp"
#include "zip.hpp"

#include <algorithm>
#include <limits>
#include <utility>

namespace rb {
namespace {

constexpr uint64_t most = std::numeric_limits<uint64_t>::max();
uint64_t sum(uint64_t a, uint64_t b) { return a > most - b ? most : a + b; }

constexpr size_t rowsOnScreen = 5;

std::string file_name(const Installed& game) { return game.path.substr(game.path.rfind('/') + 1); }

// The names of the consoles that need an emulator. They are here too when the server can't be asked.
std::string console_name(std::string_view slug) {
    constexpr std::pair<std::string_view, std::string_view> names[] = {
        {"nes", "NES"},
        {"famicom", "Famicom"},
        {"fds", "Famicom Disk System"},
        {"snes", "Super Nintendo"},
        {"sfam", "Super Famicom"},
        {"gb", "Game Boy"},
        {"gbc", "Game Boy Color"},
        {"gba", "Game Boy Advance"},
        {"nds", "Nintendo DS"},
        {"virtualboy", "Virtual Boy"},
        {"pokemon-mini", "Pokémon mini"},
        {"genesis", "Mega Drive"},
        {"sms", "Master System"},
        {"gamegear", "Game Gear"},
        {"sg1000", "SG-1000"},
        {"segacd", "Mega-CD"},
        {"turbografx-cd", "PC Engine CD"},
        {"tg16", "PC Engine"},
        {"supergrafx", "SuperGrafx"},
        {"atari2600", "Atari 2600"},
        {"atari5200", "Atari 5200"},
        {"atari7800", "Atari 7800"},
        {"lynx", "Atari Lynx"},
        {"jaguar", "Atari Jaguar"},
        {"atari-st", "Atari ST"},
        {"neogeoaes", "Neo Geo"},
        {"neogeomvs", "Neo Geo"},
        {"arcade", "Arcade"},
        {"neo-geo-pocket", "Neo Geo Pocket"},
        {"neo-geo-pocket-color", "Neo Geo Pocket Color"},
        {"wonderswan", "WonderSwan"},
        {"wonderswan-color", "WonderSwan Color"},
        {"vectrex", "Vectrex"},
        {"odyssey-2", "Odyssey 2"},
        {"intellivision", "Intellivision"},
        {"amiga", "Amiga"},
        {"acpc", "Amstrad CPC"},
        {"zxs", "ZX Spectrum"},
    };
    for (const auto& [one, name] : names)
        if (one == slug) return std::string(name);
    return "Emulator";
}

// What the file is, and what becomes of it.
std::string about(const RoomRow& row) {
    const Installed& game = row.game;
    const std::string console = game.consoles.empty() ? "" : game.consoles.front();
    if (game.kind == OnStick::Package && game.installed) {
        const std::string text = "Package of an installed game. The game stays.";
        if (row.server == OnServer::Yes) return text;
        return text + (row.server == OnServer::No ? " The package isn't in RomM." : " It isn't known whether RomM has it.");
    }
    const std::string text = game.kind == OnStick::Package ? "Package, not installed."
                             : game.kind == OnStick::Disc  ? std::string(console == "ps3"   ? "PlayStation 3"
                                                                         : console == "psp" ? "PSP"
                                                                                            : "PlayStation") + " disc image."
                                                           : console_name(console) + " game.";
    switch (row.server) {
        case OnServer::Yes: return text + " Can be downloaded again.";
        case OnServer::No: return text + " Not in RomM: it would be gone for good.";
        case OnServer::OtherFormat:
        case OnServer::Unknown: break;
    }
    return text + " It isn't known whether RomM has it.";
}

// Short enough to stand beside the page's title.
std::string short_name(const std::string& name) {
    constexpr size_t longest = 36;
    if (name.size() <= longest) return name;
    size_t end = longest;
    while (end > 0 && (static_cast<unsigned char>(name[end]) & 0xc0) == 0x80) --end;
    while (end > 0 && name[end - 1] == ' ') --end;
    return name.substr(0, end) + "\u2026";
}

uint64_t missing(const RoomPlan& plan) {
    const uint64_t there = sum(plan.free, plan.chosen());
    return plan.needed > there ? plan.needed - there : 0;
}

// All that the games in this zip take, when it is here as a whole.
std::optional<uint64_t> size_inside(Files& files, const std::string& slug, const Place& place) {
    std::vector<ZipEntry> entries;
    if (list_zip(files, place.folder + "/" + place.name + ".part", entries) != Zip::Ok) return {};
    std::vector<std::string> names;
    for (const ZipEntry& one : entries) names.push_back(one.name);
    std::vector<Unpacked> chosen;
    choose_games(slug, place, names, chosen);
    uint64_t bytes = 0;
    for (const Unpacked& game : chosen) bytes = sum(bytes, entries[game.entry].size);
    return bytes;
}

// For the question's message, which is always in sight, unlike the names below it. total: of the ticked files.
std::string warning(size_t count, size_t total, const std::string& what) {
    if (count == 0) return {};
    return total == 1 ? " It isn't " + what : " " + std::to_string(count) + (count == 1 ? " isn't " : " aren't ") + what;
}

}  // namespace

bool add_unpacked(Files& files, std::vector<Item>& items) {
    bool guessed = false;
    for (Item& item : items) {
        if (item.state == State::Ready) continue;
        for (const auto& [file, place] : item.place.files) {
            if (!is_unpacked(place)) continue;
            std::optional<uint64_t> bytes;
            if (item.done > 0) bytes = size_inside(files, item.rom.platformSlug, place);
            guessed = guessed || !bytes;
            // Until the zip is here, the game is taken to need twice the zip's size.
            item.total = sum(item.total, bytes ? *bytes : sum(file.size, file.size));
        }
    }
    return guessed;
}

DeleteQuestion question_about(const RoomPlan& plan, bool guessed) {
    const size_t count = plan.order.size();
    const auto ticked = [&](OnServer server) {
        return static_cast<size_t>(std::ranges::count_if(plan.order, [&](size_t at) { return plan.rows[at].server == server; }));
    };
    DeleteQuestion question;
    question.title = "Delete " + (count == 1 ? file_name(plan.rows[plan.order[0]].game) : std::to_string(count) + " files") + "?";
    question.message = (count == 1 ? "1 file, " : std::to_string(count) + " files, ") + size_text(plan.chosen()) + "." +
                       warning(ticked(OnServer::No), count, "in RomM and would be gone for good.") +
                       warning(ticked(OnServer::Unknown), count, "known to be in RomM and may be gone for good.") +
                       (guessed ? " The space needed is only an estimate, so you may have to tick more later." : "") +
                       (count == 1 ? " It goes" : " Each one goes") +
                       " only when a download needs the space. This can't be undone. Your saves stay.";
    for (const auto& [server, text] : {std::pair{OnServer::No, "Not in RomM, so gone for good:"},
                                       std::pair{OnServer::Unknown, "It isn't known whether RomM has these. They may be gone for good:"}}) {
        bool any = false;
        for (const size_t at : plan.order) {
            const RoomRow& row = plan.rows[at];
            if (row.server != server) continue;
            if (!std::exchange(any, true)) question.rows.push_back({.text = text, .kind = RowKind::Heading, .tone = Tone::Warning});
            question.rows.push_back({.text = file_name(row.game), .detail = size_text(row.game.bytes)});
        }
    }
    return question;
}

RoomPage::RoomPage(RoomWish wish, RoomNow now, Ask ask, Go go)
    : wish_(std::move(wish)), plan_(std::move(now.plan)), taken_(now.taken), ask_(std::move(ask)), go_(std::move(go)) {
    page_.title = "Make room";
}

// What stands over the files, or in their place.
std::string RoomPage::note_for(const RoomNow& now) {
    if (now.plan.rows.empty() && now.plan.enough()) return now.guessed ? "There is probably enough space now." : "There is enough space now.";
    if (now.plan.rows.empty())
        return "Nothing on this PS3 can go to make room. Only packages, disc images and emulators' games are offered, and only when "
               "it is certain what they are." +
               std::string(now.whole ? "" : " Something on the drive couldn't be read.") +
               (now.known ? "" : " RomM hasn't answered yet, so packages that aren't installed are left out.");
    return "Tick what may be deleted. It goes only when a download needs the space." +
           std::string(now.whole ? "" : " Something on the drive couldn't be read, so files can be missing here.") +
           (now.guessed ? " The size of what is in a zip is estimated until the zip is here." : "");
}

// When it throws, nothing has changed: what the player sees and what is ticked always match.
void RoomPage::update(RoomNow now) {
    Page fresh{page_.title, note_for(now), {}};
    std::string note = fresh.message;
    fresh.cursor = page_.cursor;
    fresh.first = page_.first;
    if (page_.cursor < plan_.rows.size()) {
        const auto same = std::ranges::find(now.plan.rows, plan_.rows[page_.cursor].game.path, [](const RoomRow& row) { return row.game.path; });
        if (same != now.plan.rows.end()) fresh.cursor = static_cast<size_t>(same - now.plan.rows.begin());
    }
    const uint64_t more = now.plan.needed > now.plan.free ? now.plan.needed - now.plan.free : 0;
    const bool others = now.taken > spareBytes;
    if (more > 0)
        fresh.detail = (others                     ? "Your downloads need "
                        : wish_.items.size() == 1 ? short_name(item_name(wish_.items[0])) + " needs "
                                                   : games_text(wish_.items.size()) + " need ") + size_text(more) + " more";
    std::vector<Row> rows;
    for (const RoomRow& row : now.plan.rows)
        rows.push_back({.text = file_name(row.game),
                        .detail = size_text(row.game.bytes),
                        .note = about(row),
                        .tick = row.ticked ? Tick::On : Tick::Off,
                        .tone = row.server == OnServer::No ? Tone::Warning : Tone::Plain});
    set_rows(fresh, std::move(rows));
    page_ = std::move(fresh);
    plan_ = std::move(now.plan);
    note_ = std::move(note);
    taken_ = now.taken;
    guessed_ = now.guessed;
    outdated_ = waiting_ = false;
}

std::optional<SpaceBar> RoomPage::space() const {
    if (outdated_ || plan_.rows.empty()) return {};
    const uint64_t left = missing(plan_), more = plan_.needed > plan_.free ? plan_.needed - plan_.free : 0;
    return SpaceBar{.ticked = size_text(plan_.chosen()) + " ticked",
                    .state = left > 0   ? size_text(left) + " more needed"
                             : guessed_ ? "Probably enough space"
                                        : "Enough space",
                    .percent = left == 0 ? 100 : std::min(percent(more - left, more), 99),
                    .enough = left == 0 && !guessed_};
}

OwnPage::Keys RoomPage::keys() const {
    Keys keys;
    if (outdated_) return keys;
    if (!plan_.rows.empty()) keys.emplace_back(Key::Ok, "Tick");
    if (!plan_.rows.empty() || plan_.enough()) keys.emplace_back(Key::Select, "Continue");
    if (plan_.rows.size() > rowsOnScreen) keys.emplace_back(Key::Next, "Page");
    return keys;
}

OwnPage::Action RoomPage::press(Key key) {
    if (outdated_) return {};
    const size_t at = page_.cursor;
    if (key == Key::Ok && at < plan_.rows.size()) {
        std::string note = note_;
        const bool on = !plan_.rows[at].ticked;
        plan_.tick(at, on);
        // Nothing throws from here: the row shows what is ticked.
        page_.rows[at].tick = on ? Tick::On : Tick::Off;
        page_.message = std::move(note);
        return {};
    }
    if (key != Key::Select || (plan_.rows.empty() && !plan_.enough())) return {};
    if (!plan_.enough()) {
        page_.message = "Tick " + size_text(missing(plan_)) + " more to continue.";
        return {};
    }
    std::vector<Deletion> ticked = plan_.deletions();
    const bool deletes = !ticked.empty();
    std::function<void()> start = [go = go_, items = wish_.items, ticked = std::move(ticked)] { go(items, ticked); };
    if (!deletes) return start;
    return [ask = ask_, question = question_about(plan_, guessed_), start = std::move(start)] { ask(question, start); };
}

}  // namespace rb
#endif

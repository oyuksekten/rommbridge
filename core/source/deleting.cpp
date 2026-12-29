#include "deleting.hpp"

#ifdef RB_PSP
#include "app_text.hpp"
#include "making_room.hpp"
#include "place_names.hpp"
#include "psp_text.hpp"
#include "rb/console.hpp"

#include <algorithm>
#include <set>

namespace rb {
namespace {

constexpr size_t firstNames = 80;  // the letters for the names in a question about several games

// What stays, whatever is deleted.
const char* kept_text(bool ofPsp) { return ofPsp ? "Your saves stay, and so do installed updates and add-ons." : "Your saves and save states stay."; }

std::string_view name_of(std::string_view path) { return path.substr(path.rfind('/') + 1); }
bool is_named_like(const Rom& rom, std::string_view file) { return key_of_name(file).stem == key_of(rom).stem; }

// One row for each file that goes, or none when the game's name says it all.
void add_files(std::vector<Row>& rows, const NamedRemoval& one) {
    const std::vector<Deletion>& parts = one.removal.game.parts;
    if (parts.size() == 1 && is_named_like(one.rom, name_of(parts[0].path))) return;
    for (const Deletion& part : parts)
        rows.push_back({.text = std::string(name_of(part.path)), .detail = folder_text(std::string_view(part.path).substr(0, part.path.rfind('/')))});
}

}  // namespace

DeleteQuestion question_for(const NamedRemoval& one, bool gone, std::string_view drive) {
    const Removal& removal = one.removal;
    const size_t files = removal.game.parts.size();
    DeleteQuestion question;
    question.title = "Delete this game?";
    question.detail = "frees " + size_text(removal.bytes);
    question.message = about_drive(files > 1 ? "All " + std::to_string(files) + " files of " + one.rom.name + " go from the memory stick for good. "
                                             : one.rom.name + " goes from the memory stick for good. ", drive) + kept_text(of_psp(one.rom.platformSlug));
    add_files(question.rows, one);
    if (gone) question.rows.push_back({.text = "Not on RomM any more, so it is gone for good.", .kind = RowKind::Fact, .tone = Tone::Warning});
    else question.message += " You can download it again while RomM has it.";
    return question;
}

DeleteQuestion why_it_stays(const NamedRemoval& one, std::string_view drive) {
    DeleteQuestion question;
    question.title = "This game can't be deleted";
    question.message = one.rom.name + "\n" + stays_text(one.removal.stays, one.removal.path, drive);
    return question;
}

void count_files_once(std::vector<NamedRemoval>& games) {
    std::set<std::string> seen;
    for (NamedRemoval& one : games) {
        Removal& removal = one.removal;
        if (removal.stays != Stays::No) continue;
        std::erase_if(removal.game.parts, [&](const Deletion& part) {
            if (seen.insert(name_key(part.path)).second) return false;
            removal.bytes -= part.bytes;
            return true;
        });
        if (removal.game.parts.empty()) removal.stays = Stays::SameFile;
    }
    // Now all that goes is known. A file that keeps one game here can go with another one, which has its name.
    for (NamedRemoval& one : games)
        if (one.removal.stays != Stays::No && seen.contains(name_key(one.removal.path))) one.removal.stays = Stays::SameFile;
}

std::vector<NamedRemoval> that_go(std::vector<NamedRemoval> games) {
    std::erase_if(games, [](const NamedRemoval& one) { return one.removal.stays != Stays::No; });
    return games;
}

DeleteQuestion question_for(const std::vector<NamedRemoval>& games, size_t leftOut, std::string_view drive) {
    DeleteQuestion question;
    std::vector<std::string> names;
    std::vector<Row> stay;
    uint64_t bytes = 0;
    bool psp = false, retro = false, files = false;  // files: the list says more than the message
    for (const NamedRemoval& one : games) {
        const auto& [rom, removal] = one;
        if (removal.stays == Stays::NotHere) {
            ++leftOut;
        } else if (removal.stays == Stays::SameFile) {
            question.rows.push_back({.text = rom.name, .detail = stays_note(removal.stays)});
            files = true;
        } else if (removal.stays != Stays::No) {
            stay.push_back({.text = rom.name, .detail = stays_note(removal.stays)});
            const std::string_view file = name_of(removal.path);
            if (!file.empty() && !is_named_like(rom, file)) stay.push_back({.text = std::string(file)});
        } else {
            names.push_back(rom.name);
            bytes += removal.bytes;
            (of_psp(rom.platformSlug) ? psp : retro) = true;
            question.rows.push_back({.text = rom.name, .detail = size_text(removal.bytes)});
            const size_t before = question.rows.size();
            add_files(question.rows, one);
            files = files || question.rows.size() > before;
        }
    }
    const std::string away = leftOut == 0 ? "" : " " + games_text(leftOut) + (leftOut == 1 ? " that you ticked isn't" : " that you ticked aren't") + " on this " RB_DEVICE ".";
    if (names.empty()) {
        question.title = "No game can be deleted";
        question.message = (stay.empty() ? "None of them is here any more." : "These stay on the memory stick.") + (stay.empty() ? "" : away);
        question.message = about_drive(question.message, drive);
        question.rows = std::move(stay);
        return question;
    }
    const std::string some = names_text(names, firstNames);
    const bool all = some == names_text(names, std::string::npos);
    question.title = "Delete " + games_text(names.size()) + "?";
    question.detail = "frees " + size_text(bytes);
    question.message = about_drive(some + (names.size() == 1 ? " goes" : " go") + " from the memory stick for good. ", drive) +
                       (psp && retro ? "Your saves and save states stay, and so do installed updates and add-ons." : kept_text(psp)) + away;
    if (all && stay.empty() && !files) question.rows.clear();
    if (!stay.empty()) question.rows.push_back({.text = "These stay:", .kind = RowKind::Heading});
    std::ranges::move(stay, std::back_inserter(question.rows));
    return question;
}

TickedPage::TickedPage(size_t ticked, size_t here, std::function<void()> download, std::function<void()> remove)
    : download_(std::move(download)), remove_(std::move(remove)) {
    page_.title = games_text(ticked) + " ticked";
    const std::string some = here == ticked ? "" : std::to_string(here) + " of " + games_text(ticked);
    set_rows(page_, {{.text = "Download"}, {.text = "Delete from this " RB_DEVICE, .detail = some}});
}

std::vector<Deleting::One>::const_iterator Deleting::find(int rom, const std::string& origin) const {
    return std::ranges::find_if(waiting_, [&](const One& one) { return one.rom.id == rom && one.origin == origin; });
}
bool Deleting::has(int rom, const std::string& origin) const { return find(rom, origin) != waiting_.end(); }
std::set<int> Deleting::ids(const std::string& origin) const {
    std::set<int> all;
    for (const One& one : waiting_)
        if (one.origin == origin) all.insert(one.rom.id);
    return all;
}

void Deleting::begin(const std::vector<NamedRemoval>& games) {
    std::vector<One> all = waiting_;
    for (const NamedRemoval& one : games)
        if (!has(one.rom.id, one.removal.game.origin)) all.push_back({one.rom, one.removal.game.origin, one.removal.bytes});
    waiting_ = std::move(all);
}
std::vector<Rom> Deleting::roms_heard(const std::string& origin) const {
    std::vector<Rom> roms;
    for (const DeletedGame& game : heard_)
        if (const auto one = find(game.rom, game.origin); game.origin == origin && one != waiting_.end()) roms.push_back(one->rom);
    return roms;
}
void Deleting::taken(size_t count) {
    Report report = report_.value_or(Report());
    std::vector<One> left = waiting_;
    for (size_t i = 0; i < count; ++i) {
        const DeletedGame& game = heard_[i];
        const auto one = std::ranges::find_if(left, [&](const One& it) { return it.rom.id == game.rom && it.origin == game.origin; });
        if (one == left.end()) continue;
        if (game.stays == Stays::No) {
            report.gone.push_back(one->rom.name);
            report.bytes += one->bytes;
        } else {
            report.stayed.push_back({one->rom.name, game.stays, !game.gone.empty()});
        }
        left.erase(one);
    }
    report_ = std::move(report);
    waiting_ = std::move(left);
    heard_.erase(heard_.begin(), heard_.begin() + static_cast<std::ptrdiff_t>(count));
}
std::optional<Deleting::Report> Deleting::report() {
    if (any()) return {};
    return std::exchange(report_, std::nullopt);
}

std::string gone_text(const Deleting::Report& report) {
    if (report.gone.empty()) return "";
    return "Deleted " + (report.gone.size() == 1 ? report.gone[0] : games_text(report.gone.size())) + ", " + size_text(report.bytes) + " is free again";
}
DeleteQuestion stayed_question(const Deleting::Report& report, std::string_view drive) {
    DeleteQuestion question;
    const auto begun = [](const Deleting::Report::Stayed& one) { return one.begun ? std::string(" Some of its files are deleted.") : ""; };
    if (report.stayed.size() == 1 && report.gone.empty()) {
        const Deleting::Report::Stayed& one = report.stayed[0];
        question.title = "The game wasn't deleted";
        question.message = one.name + "\n" + stays_text(one.why, "", drive) + begun(one);
        return question;
    }
    question.title = games_text(report.stayed.size()) + (report.stayed.size() == 1 ? " wasn't deleted" : " weren't deleted");
    question.message = report.gone.empty() ? "No game was deleted." : gone_text(report) + ".";
    for (const Deleting::Report::Stayed& one : report.stayed)
        question.rows.push_back({.text = one.name, .detail = one.begun ? "partly deleted" : stays_note(one.why)});
    return question;
}

}  // namespace rb
#endif

#include "deleting.hpp"

#ifdef RB_PSP
#include "app_text.hpp"
#include "making_room.hpp"
#include "rb/console.hpp"

#include <algorithm>

namespace rb {
namespace {

// What stays, whatever is deleted.
const char* kept_text(bool ofPsp) { return ofPsp ? "Your saves stay, and so do installed updates and add-ons." : "Your saves and save states stay."; }

}  // namespace

DeleteQuestion question_for(const NamedRemoval& one, bool gone, std::string_view drive) {
    const Removal& removal = one.removal;
    const size_t files = removal.game.parts.size();
    DeleteQuestion question;
    question.title = "Delete this game?";
    question.detail = "frees " + size_text(removal.bytes);
    question.message = about_drive(files > 1 ? "All " + std::to_string(files) + " files of " + one.rom.name + " go from the memory stick for good. "
                                             : one.rom.name + " goes from the memory stick for good. ", drive) + kept_text(of_psp(one.rom.platformSlug));
    if (gone) question.rows.push_back({.text = "Not on RomM any more, so it is gone for good.", .kind = RowKind::Fact, .tone = Tone::Warning});
    else question.message += " You can download it again while RomM has it.";
    return question;
}

std::vector<Deleting::One>::const_iterator Deleting::find(int rom, const std::string& origin) const {
    return std::ranges::find_if(waiting_, [&](const One& one) { return one.rom.id == rom && one.origin == origin; });
}
bool Deleting::has(int rom, const std::string& origin) const { return find(rom, origin) != waiting_.end(); }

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

#ifndef RB_PSP
#include "emulators_page.hpp"

#include "app_text.hpp"
#include "rb/places.hpp"
#include "text.hpp"

#include <algorithm>

namespace rb {
namespace {

constexpr size_t belowMessage = 10;  // rows
constexpr char askEachTime[] = "Ask each time";

size_t to_come(const EmulatorConsole& console) { return static_cast<size_t>(std::ranges::count_if(console.bios, &BiosFile::can_come)); }
bool lacks_bios(const EmulatorConsole& console) {
    return std::ranges::any_of(console.bios, [](const BiosFile& file) { return file.wanted.needed && !file.wanted.here; });
}

std::string program_text(const EmulatorConsole& console) {
    if (!console.gone.empty()) return console.gone + ", not installed";
    if (console.programs.empty()) return "No emulator found";
    const auto set = std::ranges::find(console.programs, console.set, &Program::id);
    if (set != console.programs.end()) return set->name;
    return console.programs.size() == 1 ? console.programs[0].name : std::to_string(console.programs.size()) + " emulators";
}

}  // namespace

std::vector<BiosFile> bios_files(const std::vector<WantedBios>& wanted, const std::vector<Firmware>& server, int platform) {
    std::vector<BiosFile> files;
    for (const WantedBios& one : wanted) {
        BiosFile file{.wanted = one};
        for (const Firmware& found : server) {
            if (found.missing || !same_text(found.name, one.name)) continue;
            if (!file.server || (file.server->platform != platform && found.platform == platform)) file.server = found;
        }
        if (one.needed || one.here || file.server) files.push_back(std::move(file));
    }
    return files;
}

// ---- All consoles

EmulatorsPage::EmulatorsPage(std::function<void(const EmulatorConsole&)> open) : open_(std::move(open)) {
    page_.title = "Emulators and BIOS files";
    page_.message = "Looking for your emulators";
    waiting_ = true;
}
void EmulatorsPage::fill(std::vector<EmulatorConsole> consoles, std::string problem) {
    consoles_ = std::move(consoles);
    problem_ = std::move(problem);
    list();
    waiting_ = false;
}
void EmulatorsPage::change(const EmulatorConsole& changed) {
    for (EmulatorConsole& console : consoles_)
        if (console.slug == changed.slug) console = changed;
    list();
}
void EmulatorsPage::list() {
    std::vector<Row> rows;
    for (const EmulatorConsole& console : consoles_) {
        const size_t count = to_come(console);
        std::string note;
        if (lacks_bios(console)) note = count > 0 ? "A BIOS file is missing. RomM has it." : "A BIOS file is missing";
        else if (count > 0) note = count == 1 ? "1 more BIOS file on RomM" : std::to_string(count) + " more BIOS files on RomM";
        rows.push_back({.text = console.name, .detail = program_text(console), .note = std::move(note)});
    }
    page_.shown = belowMessage;
    page_.message = rows.empty() ? "No console on your server needs an emulator, or your consoles aren't loaded yet." : "";
    if (!problem_.empty()) page_.message = problem_;
    set_rows(page_, std::move(rows));
}
OwnPage::Action EmulatorsPage::press(Key key) {
    if (waiting_ || key != Key::Ok || page_.cursor >= consoles_.size()) return {};
    return [open = open_, console = consoles_[page_.cursor]] { open(console); };
}

// ---- One console

EmulatorPage::EmulatorPage(EmulatorConsole console, std::function<void(const std::string&)> choose, Fetch fetch)
    : console_(std::move(console)), choose_(std::move(choose)), fetch_(std::move(fetch)) {
    page_.title = console_.name;
    page_.shown = belowMessage;
    if (console_.programs.empty()) page_.message = "Install an emulator for this console first, such as " + std::string(played_with(console_.slug)) + ".";
    else if (!console_.gone.empty()) page_.message = console_.gone + " isn't installed now.";
    list();
}
void EmulatorPage::list() {
    std::vector<Row> rows;
    std::vector<Does> does;
    const auto add = [&](Row row, Does what = {}) {
        rows.push_back(std::move(row));
        does.push_back(what);
    };
    if (const size_t count = to_come(console_); count > 1) {
        uint64_t bytes = 0;
        for (const BiosFile& file : console_.bios)
            if (file.can_come()) bytes += file.server->size;
        add({.text = "Download all " + std::to_string(count) + " BIOS files", .detail = size_text(bytes), .kind = RowKind::Button}, {Does::All});
    }
    if (!console_.programs.empty()) {
        add({.text = "Play with", .kind = RowKind::Heading});
        const bool known = std::ranges::contains(console_.programs, console_.set, &Program::id);
        if (console_.programs.size() > 1) add({.text = askEachTime, .tick = known ? Tick::Off : Tick::On}, {Does::Choose, 0});
        for (size_t i = 0; i < console_.programs.size(); ++i) {
            const Program& program = console_.programs[i];
            const bool chosen = console_.programs.size() == 1 || program.id == console_.set;
            add({.text = program.name, .detail = program.opensGames ? "" : "You choose the game there", .tick = chosen ? Tick::On : Tick::Off},
                {Does::Choose, i + 1});
        }
    }
    if (!console_.bios.empty()) add({.text = "BIOS files", .kind = RowKind::Heading});
    for (size_t i = 0; i < console_.bios.size(); ++i) {
        const BiosFile& file = console_.bios[i];
        const std::string size = file.server ? size_text(file.server->size) : "";
        add({.text = file.wanted.name,
             .detail = file.wanted.here ? "On this PS3" : file.server ? "Download, " + size : "Not on your RomM server",
             .note = file.wanted.here ? "" : file.wanted.needed ? "Games don't start without it" : "Not needed for all games"},
            {file.can_come() ? Does::File : Does::Nothing, i});
    }
    does_ = std::move(does);
    set_rows(page_, std::move(rows));
}
void EmulatorPage::set(const std::string& id) {
    console_.set = id;
    console_.gone.clear();
    page_.message.clear();
    list();
}
void EmulatorPage::fetching(const std::string& name) {
    page_.message = "Downloading " + name;
    waiting_ = true;
}
void EmulatorPage::arrived(const std::string& path) {
    for (BiosFile& file : console_.bios)
        if (file.wanted.path == path) file.wanted.here = true;
    list();
}
void EmulatorPage::done(std::string message) {
    page_.message = std::move(message);
    waiting_ = false;
}
OwnPage::Keys EmulatorPage::keys() const {
    const Does* const does = here();
    if (waiting_ || !does || does->what == Does::Nothing) return {};
    return {{Key::Ok, does->what == Does::Choose ? "Choose" : "Download"}};
}
OwnPage::Action EmulatorPage::press(Key key) {
    const Does* const does = here();
    if (waiting_ || key != Key::Ok || !does || does->what == Does::Nothing) return {};
    if (does->what == Does::Choose) return [choose = choose_, id = does->at == 0 ? std::string() : console_.programs[does->at - 1].id] { choose(id); };
    std::vector<BiosFile> files;
    for (size_t i = 0; i < console_.bios.size(); ++i)
        if (console_.bios[i].can_come() && (does->what == Does::All || does->at == i)) files.push_back(console_.bios[i]);
    return [fetch = fetch_, files = std::move(files)] { fetch(files); };
}

}  // namespace rb
#endif

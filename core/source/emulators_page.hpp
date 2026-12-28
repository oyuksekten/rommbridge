// Settings > "Emulators and BIOS files" on a PS3: for each console the emulator that plays it, and the BIOS files that it looks for.
#pragma once
#ifndef RB_PSP
#include "emulators.hpp"
#include "own_page.hpp"
#include "rb/romm.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace rb {

struct BiosFile {
    WantedBios wanted = {};
    std::optional<Firmware> server = {};  // the one on RomM with this name
    bool can_come() const { return !wanted.here && server.has_value(); }
};
struct EmulatorConsole {
    int platform = 0;
    std::string slug = {}, name = {};
    std::vector<Program> programs = {};  // that are installed
    std::string set = {};                // the id that the player has chosen, or empty
    std::string gone = {};               // its name, when that one isn't installed
    std::vector<BiosFile> bios = {};
};
// Those that the installed emulators of the console look for. What isn't needed, isn't here and isn't on the server is left out.
// The server's files can be of any console, but one of this console comes first.
std::vector<BiosFile> bios_files(const std::vector<WantedBios>&, const std::vector<Firmware>&, int platform);

class EmulatorsPage final : public OwnPage {
public:
    explicit EmulatorsPage(std::function<void(const EmulatorConsole&)> open);
    // problem: for the player, or empty.
    void fill(std::vector<EmulatorConsole>, std::string problem);
    void change(const EmulatorConsole&);

    Keys keys() const override { return consoles_.empty() ? Keys() : Keys{{Key::Ok, "Open"}}; }
    Action press(Key) override;

private:
    void list();

    std::vector<EmulatorConsole> consoles_;
    std::string problem_;
    const std::function<void(const EmulatorConsole&)> open_;
};

// One of those consoles.
class EmulatorPage final : public OwnPage {
public:
    using Fetch = std::function<void(const std::vector<BiosFile>&)>;
    // choose: an empty id is for asking each time.
    EmulatorPage(EmulatorConsole, std::function<void(const std::string& id)> choose, Fetch);

    const EmulatorConsole& console() const { return console_; }
    void set(const std::string& id);
    // While files are fetched. Then the page can't be closed by a second press, but by Back.
    void fetching(const std::string& name);
    void arrived(const std::string& path);
    void done(std::string message);

    Keys keys() const override;
    Action press(Key) override;

private:
    struct Does {
        enum { Nothing, All, Choose, File } what = Nothing;
        size_t at = 0;  // in programs or bios; for Choose, 0 is asking each time
    };
    void list();
    const Does* here() const { return page_.cursor < does_.size() ? &does_[page_.cursor] : nullptr; }

    EmulatorConsole console_;
    const std::function<void(const std::string&)> choose_;
    const Fetch fetch_;
    std::vector<Does> does_;  // one for each row
};

}  // namespace rb
#endif

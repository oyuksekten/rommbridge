#include "../core/source/play_ps3.hpp"
#include "check.hpp"
#include "memory_files.hpp"

#include <string>
#include <vector>

using rb::GameFile;
using rb::HowToStart;
using rb::Net;
using rb::Rom;

namespace {

bool has(const std::string& text, const std::string& part) { return text.find(part) != text.npos; }

const std::string games = "/dev_hdd0/game/", core = games + "SSNE10001/USRDIR/cores/gambatte_libretro_psl1ght.SELF";

void put(MemoryFiles& files, const std::string& path, const std::string& data = "x") { files.files[path] = {data, data.size(), true}; }
Rom rom_of(const std::string& slug, std::vector<std::string> names, const std::string& titleId = "") {
    Rom rom{};
    rom.id = 1;
    rom.name = "Game";
    rom.platformSlug = slug;
    rom.titleId = titleId;
    int id = 1;
    for (std::string& name : names) {
        rb::RomFile file{};
        file.id = id++;
        file.name = std::move(name);
        file.size = 1;
        rom.files.push_back(std::move(file));
    }
    return rom;
}
std::vector<std::string> paths(MemoryFiles& files, const Rom& rom, const std::optional<rb::OtherName>& other = {}) {
    const rb::GameFiles found = rb::find_game_files(files, rom, rb::place(rom, {}), other);
    CHECK(found.files.empty() != found.problem.empty());
    std::vector<std::string> result;
    for (const GameFile& file : found.files) result.push_back(file.path);
    return result;
}

struct WebMan final : rb::Http {
    MemoryFiles& files;
    Net net;
    std::string request, url;
    explicit WebMan(MemoryFiles& f, Net n) : files(f), net(n) {}
    Net send(const rb::Request& asked, rb::Reply&) override {
        url = asked.url;
        if (const auto file = files.files.find(rb::webmanRequest); file != files.files.end()) request = file->second.data;
        return net;
    }
    rb::FetchEnd fetch(const rb::Fetch&, const rb::Sink&) override { return rb::FetchEnd::Offline; }
};

}  // namespace

TEST(files_of_a_game) {
    using Paths = std::vector<std::string>;
    MemoryFiles files;
    put(files, "/dev_hdd0/PS3ISO/Game.iso");
    put(files, "/dev_hdd0/PS3ISO/Other.iso");
    CHECK(paths(files, rom_of("ps3", {"Game.iso"})) == Paths{"/dev_hdd0/PS3ISO/Game.iso"});
    CHECK(paths(files, rom_of("ps3", {"New.iso"})).empty());
    CHECK(paths(files, rom_of("ps3", {"New.iso"}), rb::OtherName{false, "Other.iso"}) == Paths{"/dev_hdd0/PS3ISO/Other.iso"});
    // Only the .cue files of discs.
    for (const char* name : {"Game (Disc 1).cue", "Game (Disc 1).bin", "Game (Disc 2).cue", "Game (Disc 2).bin"}) put(files, "/dev_hdd0/PSXISO/" + std::string(name));
    CHECK((paths(files, rom_of("psx", {"Game (Disc 1).bin", "Game (Disc 1).cue", "Game (Disc 2).bin", "Game (Disc 2).cue"})) ==
           Paths{"/dev_hdd0/PSXISO/Game (Disc 1).cue", "/dev_hdd0/PSXISO/Game (Disc 2).cue"}));
}

TEST(an_installed_game) {
    MemoryFiles files;
    const Rom named = rom_of("ps3", {"game.pkg"}, "NPUB-00001"), unnamed = rom_of("ps3", {"game.pkg"});
    std::string package(0x100, '\0');
    package.replace(0x30, 36, "UP0000-NPUB00001_00-0000000000000000");
    put(files, "/dev_hdd0/packages/game.pkg", package);
    CHECK(paths(files, named).empty() && paths(files, unnamed).empty());
    put(files, games + "NPUB00001/USRDIR/EBOOT.BIN");
    CHECK(paths(files, named) == std::vector<std::string>{games + "NPUB00001"} && paths(files, unnamed) == paths(files, named));
    files.files.erase("/dev_hdd0/packages/game.pkg");
    CHECK(paths(files, named, rb::OtherName{true, ""}).size() == 1 && paths(files, unnamed).empty());
    const HowToStart how = rb::how_to_start(files, named, {.path = games + "NPUB00001", .name = "Game"}, nullptr);
    CHECK(how.problem.empty() && how.webman == "/play.ps3?NPUB00001" && how.start.program.empty() && how.start.game == "Game" && how.hint.empty());
}

TEST(a_disc) {
    MemoryFiles files;
    const std::string path = "/dev_hdd0/PS3ISO/A+B & 100% [x];y.iso";
    put(files, path);
    const HowToStart how = rb::how_to_start(files, rom_of("ps3", {}), {.path = path, .bytes = 1}, nullptr);
    CHECK(how.problem.empty() && how.webman == "/play.ps3/dev_hdd0/PS3ISO/A%2BB%20%26%20100%25%20%5Bx%5D%3By.iso");
    CHECK(!rb::how_to_start(files, rom_of("ps3", {}), {.path = path, .bytes = 2}, nullptr).problem.empty());
    put(files, "/dev_hdd0/PSPISO/a.iso");
    CHECK(has(rb::how_to_start(files, rom_of("psp", {}), {.path = "/dev_hdd0/PSPISO/a.iso", .bytes = 1}, nullptr).hint, "PSP Launcher"));
}

TEST(a_game_for_an_emulator) {
    MemoryFiles files;
    const Rom rom = rom_of("gb", {"game.gb"});
    const GameFile game = {.path = "/dev_hdd0/roms/game.gb", .bytes = 1, .name = "game.gb"};
    put(files, game.path);
    CHECK(has(rb::find_programs(files, rb::own_emulators(), rom, game, "").problem, "Install an emulator"));
    put(files, core);
    put(files, games + "PGBA00001/USRDIR/EBOOT.BIN");
    const rb::Programs found = rb::find_programs(files, rb::own_emulators(), rom, game, "core mgba");
    CHECK(found.programs.size() == 2 && found.problem.empty() && found.gone == "RetroArch: mGBA");
    const HowToStart own = rb::how_to_start(files, rom, game, &found.programs.at(0)), retro = rb::how_to_start(files, rom, game, &found.programs.at(1));
    CHECK(own.start.program.empty() && own.webman == "/play.ps3?PGBA00001" && has(own.hint, "Choose game.gb there"));
    CHECK(retro.start.program == core && retro.start.argument == game.path && retro.webman.empty() && retro.hint.empty());
    // One that does nothing without its BIOS.
    rb::Program needy = found.programs.at(1);
    needy.needs = {"boot.bin"};
    CHECK(has(rb::how_to_start(files, rom, game, &needy).problem, "needs the BIOS file boot.bin"));
    put(files, needy.system + "/boot.bin");
    CHECK(rb::how_to_start(files, rom, game, &needy).problem.empty());
}

TEST(what_webman_is_asked) {
    const auto clock = [] { return uint64_t{5}; };
    for (const Net net : {Net::Stopped, Net::Offline, Net::Ok}) {
        MemoryFiles files;
        WebMan webman(files, net);
        const std::string problem = rb::ask_webman(files, webman, clock, "/play.ps3?NPUB00001");
        CHECK(webman.request == "/play.ps3?NPUB00001" && webman.url.starts_with("http://127.0.0.1/"));
        CHECK(problem.empty() == (net == Net::Stopped));
        // Else webMAN would start the game at some later time.
        CHECK(files.files.contains(rb::webmanRequest) == (net == Net::Stopped));
    }
}

TEST_MAIN

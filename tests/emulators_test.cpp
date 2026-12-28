#include "../core/source/emulators_page.hpp"
#include "check.hpp"
#include "memory_files.hpp"
#include "rb/console.hpp"
#include "rb/places.hpp"

#include <set>
#include <string>
#include <vector>

using rb::Emulator;
using rb::Program;
using Names = std::vector<std::string>;

namespace {

bool has(const std::string& text, const std::string& part) { return text.find(part) != text.npos; }

const std::string games = "/dev_hdd0/game/", retro = games + "SSNE10001/USRDIR", old = games + "SSNE10000/USRDIR";

void put(MemoryFiles& files, const std::string& path, const std::string& data = "x") { files.files[path] = {data, data.size(), true}; }
Names names(const std::vector<Program>& programs) {
    Names result;
    for (const Program& one : programs) result.push_back(one.name);
    return result;
}
Names installed(MemoryFiles& files, const std::string& slug) { return names(rb::installed_for(files, rb::own_emulators(), slug)); }

}  // namespace

TEST(the_own_list) {
    int problems = -1;
    std::set<std::string> ids;
    for (const Emulator& one : rb::own_emulators()) {
        CHECK(ids.insert(one.id).second);
        CHECK((!one.core.empty()) == one.opensGames);
        for (const std::string& slug : one.consoles) CHECK(!rb::played_with(slug).empty());
    }
    CHECK(ids.size() > 40);
    // Every console that needs an emulator has one, which opens the files that are placed for it.
    for (const std::string slug : {"nes", "famicom", "fds", "snes", "sfam", "gb", "gbc", "gba", "nds", "virtualboy", "pokemon-mini", "genesis", "sms", "gamegear",
                                   "sg1000", "segacd", "turbografx-cd", "tg16", "supergrafx", "atari2600", "atari5200", "atari7800", "lynx", "jaguar", "atari-st",
                                   "neogeoaes", "neogeomvs", "arcade", "neo-geo-pocket", "neo-geo-pocket-color", "wonderswan", "wonderswan-color", "vectrex",
                                   "odyssey-2", "intellivision", "amiga", "acpc", "zxs"}) {
        CHECK(rb::needs_program(slug));
        CHECK(std::ranges::any_of(rb::own_emulators(), [&](const Emulator& one) { return std::ranges::contains(one.consoles, slug); }));
    }
    CHECK(!rb::needs_program("ps3") && !rb::needs_program("psx") && !rb::needs_program("switch"));
    CHECK(rb::read_emulators("", &problems).empty() && problems == 0);
}

TEST(what_is_installed) {
    MemoryFiles files;
    CHECK(installed(files, "gb").empty());
    put(files, games + "PGBA00001/USRDIR/EBOOT.BIN");
    put(files, retro + "/cores/gambatte_libretro_psl1ght.SELF");
    put(files, retro + "/cores/mgba_libretro_psl1ght.SELF");
    put(files, retro + "/cores/snes9x2010_libretro_psl1ght.SELF");
    put(files, old + "/cores/snes9x_libretro_ps3.SELF");
    put(files, old + "/cores/gambatte_libretro_ps3.SELF");
    CHECK((installed(files, "gb") == Names{"ps3gba", "RetroArch: Gambatte", "RetroArch: mGBA"}));
    CHECK((installed(files, "snes") == Names{"RetroArch: Snes9x 2010", "RetroArch: Snes9x"}));
    const auto gb = rb::installed_for(files, rb::own_emulators(), "gb");
    CHECK(gb.at(0).file == games + "PGBA00001/USRDIR/EBOOT.BIN" && !gb.at(0).opensGames && gb.at(0).system.empty());
    CHECK(gb.at(1).file == retro + "/cores/gambatte_libretro_psl1ght.SELF" && gb.at(1).opensGames && gb.at(1).system == retro + "/system");
    // SalsaDS has two packages, and the number in its id can change.
    CHECK(installed(files, "nds").empty());
    put(files, games + "SLDS00009/USRDIR/EBOOT.BIN");
    CHECK(installed(files, "nds") == Names{"SalsaDS"});
    CHECK(installed(files, "ps3").empty());
}

TEST(the_players_own_list) {
    MemoryFiles files;
    const std::string path = std::string(rb::data_folder()) + "/emulators.txt";
    CHECK(rb::load_emulators(files).all.size() == rb::own_emulators().size() && rb::load_emulators(files).problem.empty());
    put(files, path, "# mine\r\n[My GB]\r\nid = mygb\r\nfolders = MYGB00001\r\nconsoles = gb\r\nendings = GB\r\nopens games = yes\r\nbios folder = /dev_hdd0/mygb\r\nneeds = boot rom.bin\r\n"
                     "[Better Gambatte]\ncore = gambatte\nconsoles = gb\nendings = gb");
    const rb::Emulators found = rb::load_emulators(files);
    CHECK(found.problem.empty() && found.all.size() == rb::own_emulators().size() + 1);
    CHECK(found.all.at(0).name == "My GB" && found.all.at(0).endings == Names{"gb"} && found.all.at(0).opensGames);
    CHECK(rb::program_name(found.all, "core gambatte") == "Better Gambatte" && rb::program_name(found.all, "nothing").empty());
    put(files, games + "MYGB00001/USRDIR/EBOOT.BIN");
    const auto mine = rb::installed_for(files, found.all, "gb");
    const auto bios = rb::bios_for(files, mine);
    CHECK(mine.size() == 1 && bios.size() == 1 && bios.at(0).path == "/dev_hdd0/mygb/boot rom.bin" && bios.at(0).needed && !bios.at(0).here);
    // Nothing leads out of the folders it is about.
    for (const std::string bad : {"folders = ../x", "folders = a/b", "folders = *", "core = ../../x", "bios = ../x.bin", "bios = a//b", "bios = /x",
                                  "bios folder = /dev_flash/x", "bios folder = /dev_hdd0/../x", "id = ", "consoles =", "endings ="}) {
        put(files, path, "[Bad]\nid = bad\nfolders = BADX00001\nconsoles = gb\nendings = gb\n" + bad + "\n");
        CHECK(has(rb::load_emulators(files).problem, "an emulator that can't be used") && rb::load_emulators(files).all.size() == rb::own_emulators().size());
    }
    put(files, path, std::string(70000, 'x'));
    CHECK(has(rb::load_emulators(files).problem, "couldn't be read") && rb::load_emulators(files).all.size() == rb::own_emulators().size());
}

TEST(bios_files) {
    MemoryFiles files;
    put(files, retro + "/cores/gambatte_libretro_psl1ght.SELF");
    put(files, retro + "/cores/mgba_libretro_psl1ght.SELF");
    put(files, retro + "/cores/o2em_libretro_psl1ght.SELF");
    put(files, retro + "/system/gb_bios.bin");
    const auto gb = rb::bios_for(files, rb::installed_for(files, rb::own_emulators(), "gb"));
    CHECK(gb.size() == 3);  // each once
    CHECK(gb.at(0).name == "gb_bios.bin" && gb.at(0).here && !gb.at(0).needed && gb.at(1).path == retro + "/system/gbc_bios.bin" && !gb.at(1).here);
    const auto odyssey = rb::bios_for(files, rb::installed_for(files, rb::own_emulators(), "odyssey-2"));
    CHECK(odyssey.size() == 4 && odyssey.at(0).name == "o2rom.bin" && odyssey.at(0).needed && !odyssey.at(1).needed);

    const std::vector<rb::Firmware> server = {{.id = 1, .platform = 9, .name = "GBC_BIOS.bin", .size = 5}, {.id = 2, .platform = 4, .name = "gbc_bios.bin", .size = 6},
                                              {.id = 3, .platform = 4, .name = "gba_bios.bin", .size = 7, .missing = true}};
    const auto shown = rb::bios_files(gb, server, 4);
    CHECK(shown.size() == 2 && !shown.at(0).can_come() && shown.at(1).can_come() && shown.at(1).server->id == 2);
    CHECK(rb::bios_files(gb, server, 9).at(1).server->id == 1);
    CHECK(rb::bios_files(odyssey, {}, 1).size() == 1);  // only the one that is needed

    CHECK(rb::save_bios(files, retro + "/system/gbc_bios.bin", "content") && files.files.at(retro + "/system/gbc_bios.bin").data == "content");
    CHECK(!rb::save_bios(files, retro + "/system/gb_bios.bin", "content") && files.files.at(retro + "/system/gb_bios.bin").data == "x");
    for (const auto& [path, file] : files.files) CHECK(!path.ends_with(".rommbridge"));
    // Whatever call fails, there is the whole file or none, and no part is left when it can be deleted.
    for (int call = 1; call < 12; ++call) {
        MemoryFiles failing;
        failing.failAt = call;
        const bool saved = rb::save_bios(failing, "/dev_hdd0/a/b.bin", "content");
        CHECK(failing.files.contains("/dev_hdd0/a/b.bin") == saved && (!saved || failing.files.at("/dev_hdd0/a/b.bin").data == "content"));
    }
}

TEST_MAIN

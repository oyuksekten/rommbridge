// Where a PSP's games go.
#include "check.hpp"
#include "rb/console.hpp"
#include "rb/places.hpp"
#include "roms.hpp"

#include <algorithm>
#include <map>
#include <string>
#include <tuple>
#include <vector>

using rb::Check;
using rb::Placement;
using rb::RomFile;
using Names = std::vector<std::string>;

namespace {

const rb::Folders usual{{}, "ms0:", "ms0:/ISO/CAT_PSP", "ms0:/PSP/GAME/CAT_PSX", "ms0:/PSP/GAME"};
const std::string stick = "Start it from Game > Memory Stick.", internal = "Start it from Game > System Storage.";
const std::string retroArch = "Open it in RetroArch.";
const std::string slow = "SNES games can run slowly on a PSP.";
const std::string badType = "This file type can't be downloaded";
const std::string extra = "Only the game itself can be downloaded, not extras";
const std::string unsupported = "Not supported on the PSP yet";
const std::string chd = "PS1 games need to be EBOOT.PBP on a PSP. Converting comes later.";
const std::string tooLarge = "The memory stick can't hold files of 4 GB or more.";

struct Unproven {
    Unproven() { rb::unprovenForTest = true; }
    ~Unproven() { rb::unprovenForTest = false; }
};

Placement placed(const std::string& slug, std::vector<RomFile> files, const rb::Folders& folders = usual) {
    return rb::place({1, "A game", slug, "", std::move(files)}, folders);
}
// The one place a single file gets, or an empty one when it is refused.
rb::Place only(const std::string& slug, RomFile one, const rb::Folders& folders = usual) {
    const Placement result = placed(slug, {std::move(one)}, folders);
    if (result.files.size() != 1 || !result.refused.empty()) return {"", "", Check::SizeOnly};
    return result.files[0].second;
}
std::string refusal(const std::string& slug, RomFile one) {
    const Placement result = placed(slug, {std::move(one)});
    return result.files.empty() && result.refused.size() == 1 ? result.refused[0].second : "";
}
Names paths(const Placement& result) {
    Names all;
    for (const auto& [from, to] : result.files) all.push_back(to.folder + "/" + to.name);
    return all;
}
// The file with this id, in this folder of the game.
RomFile in(int id, std::string name, std::string folder = "") {
    RomFile result = file(std::move(name), std::move(folder));
    result.id = id;
    return result;
}
// What becomes of each file, in the order of their ids: where it goes, or why it is refused.
Names outcome(const Placement& result) {
    std::map<int, std::string> all;
    for (const auto& [from, to] : result.files) all[from.id] = to.folder + "/" + to.name;
    for (const auto& [from, why] : result.refused) all[from.id] = why;
    Names values;
    for (const auto& [id, value] : all) values.push_back(value);
    return values;
}
// The same for every order of the files; empty when the order changes it.
Names in_any_order(const std::string& slug, std::vector<RomFile> files) {
    const auto by_id = [](const RomFile& a, const RomFile& b) { return a.id < b.id; };
    std::ranges::sort(files, by_id);
    const Names first = outcome(placed(slug, files));
    while (std::next_permutation(files.begin(), files.end(), by_id))
        if (outcome(placed(slug, files)) != first) return {};
    return first;
}
RomFile disc_id(RomFile result, std::string id) {
    result.discId = std::move(id);
    return result;
}

}  // namespace

TEST(discs) {
    for (const char* name : {"Game.ISO", "Game.cso", "Game.zso", "Game.jso", "Game.dax"}) {
        const Placement result = placed("psp", {file(name)});
        CHECK(paths(result) == Names{std::string("ms0:/ISO/CAT_PSP/") + name});
        CHECK(result.whenReady == stick && result.files.at(0).second.check == Check::RomHash);
    }
    RomFile unhashed = file("Game.iso");
    unhashed.sha1 = unhashed.md5 = "";
    CHECK(only("psp", unhashed).check == Check::SizeOnly);
    CHECK(refusal("psp", file("Game.zip")) == badType);
    CHECK(refusal("psp", file("Game.pkg")) == badType);
    CHECK(refusal("psp", file("Game.iso", "dlc", "dlc")) == extra);
}

TEST(the_ready_text_says_which_drive) {
    CHECK(placed("psp", {file("Game.iso")}, rb::Folders{{}, "ef0:"}).whenReady == internal);
    CHECK(paths(placed("psp", {file("Game.iso")}, rb::Folders{{}, "ef0:"})) == Names{"ef0:/ISO/Game.iso"});
}

TEST(folders_left_empty_are_the_usual_ones_of_the_drive) {
    CHECK(paths(placed("psp", {file("Game.iso")}, {})) == Names{"ms0:/ISO/Game.iso"});
    CHECK(paths(placed("psp", {file("Game.pbp")}, {})) == Names{"ms0:/PSP/GAME/A game/EBOOT.PBP"});
    CHECK(paths(placed("psx", {file("Game.pbp")}, {})) == Names{"ms0:/PSP/GAME/A game/EBOOT.PBP"});
    CHECK(paths(placed("gb", {file("Game.gb")}, {})) == Names{"ms0:/ROMs/gb/Game.gb"});
}

TEST(eboots) {
    const Placement result = placed("psx", {disc_id(file("Game.pbp"), "WXYZ12344")});
    CHECK(paths(result) == Names{"ms0:/PSP/GAME/CAT_PSX/WXYZ12344/EBOOT.PBP"});
    CHECK(result.whenReady == stick && result.files.at(0).second.check == Check::RomHash);
    CHECK(paths(placed("psp", {file("Game.PBP")})) == Names{"ms0:/PSP/GAME/A game/EBOOT.PBP"});
    for (const char* id : {"", "WXYZ1234", "WXYZ-12344", "../../x", "wxyz12344"})
        CHECK(paths(placed("psx", {disc_id(file("Game.pbp"), id)})) == Names{"ms0:/PSP/GAME/CAT_PSX/A game/EBOOT.PBP"});
}

TEST(a_game_name_becomes_a_folder_that_fat32_takes) {
    const auto folder = [](const char* name) {
        return paths(rb::place({1, name, "psx", "", {file("Disc.pbp")}}, usual)).at(0);
    };
    CHECK(folder("Alpha: Beta? . ") == "ms0:/PSP/GAME/CAT_PSX/Alpha_ Beta_/EBOOT.PBP");
    CHECK(folder("..") == "ms0:/PSP/GAME/CAT_PSX/Disc/EBOOT.PBP");
    CHECK(folder("a/../b") == "ms0:/PSP/GAME/CAT_PSX/a_.._b/EBOOT.PBP");
    const std::string cut = folder((std::string(199, 'a') + " b").c_str());
    CHECK(cut == "ms0:/PSP/GAME/CAT_PSX/" + std::string(199, 'a') + "/EBOOT.PBP");
}

TEST(files_beside_an_eboot) {
    const Placement result = placed(
        "psx", {disc_id(file("Game.pbp"), "WXYZ12344"), file("KEYS.BIN"), file("document.dat"), file("README.txt")});
    const std::string folder = "ms0:/PSP/GAME/CAT_PSX/WXYZ12344/";
    CHECK(paths(result) == Names{folder + "EBOOT.PBP", folder + "KEYS.BIN", folder + "DOCUMENT.DAT"});
    CHECK(result.refused.size() == 1 && result.refused[0].first.name == "README.txt" && result.refused[0].second == badType);
    // Without an EBOOT they are nothing.
    CHECK(refusal("psx", file("DOCUMENT.DAT")) == badType);
    CHECK(refusal("psx", file("KEYS.BIN")) == badType);
    CHECK(placed("psx", {file("Game.pbp"), file("DOCUMENT.DAT", "manual", "manual")}).refused.at(0).second == extra);
    // Two of one name: neither is the right one.
    CHECK(placed("psx", {file("Game.pbp"), file("KEYS.BIN"), file("keys.bin")}).refused.size() == 2);
}

TEST(each_eboot_has_a_folder_of_its_own) {
    const Placement ids = placed(
        "psx", {disc_id(file("one.pbp", "1"), "WXYZ12344"), disc_id(file("two.pbp", "2"), "WXYZ12345"),
                file("KEYS.BIN", "2"), file("KEYS.BIN", "1")});
    const std::string base = "ms0:/PSP/GAME/CAT_PSX/";
    CHECK(paths(ids) == Names{base + "WXYZ12344/EBOOT.PBP", base + "WXYZ12345/EBOOT.PBP", base + "WXYZ12345/KEYS.BIN",
                              base + "WXYZ12344/KEYS.BIN"});
    CHECK(paths(placed("psx", {file("one.pbp"), file("two.pbp")})) ==
          Names{base + "A game/EBOOT.PBP", base + "A game (2)/EBOOT.PBP"});
    // With several EBOOTs and none beside it, nobody knows whose it is.
    CHECK(placed("psx", {file("one.pbp", "1"), file("two.pbp", "2"), file("DOCUMENT.DAT")}).refused.size() == 1);
}

TEST(a_file_beside_an_eboot_stays_with_its_own_disc) {
    const std::string base = "ms0:/PSP/GAME/CAT_PSX/";
    RomFile gone = in(2, "two.pbp", "2");
    gone.missing = true;
    CHECK(in_any_order("psx", {in(1, "one.pbp", "1"), gone, in(3, "KEYS.BIN", "2"), in(4, "KEYS.BIN", "1")}) ==
          Names{base + "A game/EBOOT.PBP", "Missing on the server", badType, base + "A game/KEYS.BIN"});
    CHECK(in_any_order("psx", {in(1, "KEYS.BIN", "backup"), in(2, "one.pbp"), in(3, "KEYS.BIN")}) ==
          Names{badType, base + "A game/EBOOT.PBP", base + "A game/KEYS.BIN"});
}

TEST(a_file_beside_needs_exactly_one_eboot_in_its_folder) {
    const std::string base = "ms0:/PSP/GAME/CAT_PSX/";
    CHECK(in_any_order("psx", {in(1, "one.pbp"), in(2, "two.pbp"), in(3, "DOCUMENT.DAT")}) ==
          Names{base + "A game/EBOOT.PBP", base + "A game (2)/EBOOT.PBP", badType});
    RomFile gone = in(2, "two.pbp");
    gone.missing = true;
    CHECK(in_any_order("psx", {in(1, "one.pbp"), gone, in(3, "KEYS.BIN")}).back() == badType);
    RomFile left = in(1, "one.pbp", "1");
    left.leftOut = true;
    const Placement result = placed("psx", {left, in(2, "two.pbp", "2"), in(3, "KEYS.BIN", "1")});
    CHECK(paths(result) == Names{base + "A game (2)/EBOOT.PBP"});
    CHECK(result.refused.size() == 1 && result.refused[0].first.id == 3);
}

TEST(a_game_name_never_takes_the_folder_of_a_program) {
    const auto folder = [](const std::string& name, const char* id = "") {
        return paths(rb::place({1, name, "psx", "", {disc_id(file("Disc.pbp"), id)}}, usual)).at(0);
    };
    const std::string base = "ms0:/PSP/GAME/CAT_PSX/";
    for (const char* name : {"Cat_Games", "CAT_APPS", "update", "RetroArch"})
        CHECK(folder(name) == base + name + " (2)/EBOOT.PBP");
    // The scan would leave these out with a number too, so the word itself is changed.
    const std::map<std::string, std::string> changed = {
        {"ROMMBRIDGE", "R_OMMBRIDGE"},   {"rommbridgeprobe", "r_ommbridgeprobe"}, {"My SaveBridge 3", "My S_aveBridge 3"},
        {"ARK", "A_RK"},                 {"ARK_01234", "A_RK_01234"},             {"ARK-4", "A_RK-4"},
        {"Alpha ARK", "Alpha A_RK"},     {"Alpha ARK (2)", "Alpha A_RK (2)"},     {"FasterARK", "F_asterARK"},
        {"Ark of the Ark", "A_rk of the A_rk"}};
    for (const auto& [name, safe] : changed) CHECK(folder(name) == base + safe + " (2)/EBOOT.PBP");
    for (const char* name : {"Arkade", "Parkour", "Dark Alpha", "Updated", "Catalog", "RetroArch 2"})
        CHECK(folder(name) == base + name + "/EBOOT.PBP");
    CHECK(folder("ARK", "WXYZ12344") == base + "WXYZ12344/EBOOT.PBP");
    // A second disc of such a game counts on.
    CHECK(paths(rb::place({1, "ARK", "psx", "", {in(1, "a.pbp"), in(2, "b.pbp")}}, usual)) ==
          Names{base + "A_RK (2)/EBOOT.PBP", base + "A_RK (3)/EBOOT.PBP"});
}

TEST(other_ps1_formats_wait) {
    for (const char* name : {"Game.chd", "Game.bin", "Game.cue", "Game.iso"}) CHECK(refusal("psx", file(name)) == chd);
    CHECK(refusal("psx", file("Game.zip")) == badType);
}

TEST(retro_games) {
    const std::vector<std::pair<const char*, const char*>> all = {
        {"gb", "gb"},          {"gbc", "gbc gb"},       {"gba", "gba"},       {"nes", "nes unf unif"},
        {"famicom", "nes"},    {"fds", "fds"},          {"snes", "sfc smc fig"}, {"sfam", "sfc"},
        {"genesis", "md gen smd bin"}, {"sms", "sms"},  {"gamegear", "gg"},   {"sg1000", "sg"},
        {"wonderswan", "ws wsc"},      {"wonderswan-color", "wsc"},           {"lynx", "lnx"},
        {"atari7800", "a78"},  {"tg16", "pce"},         {"neo-geo-pocket", "ngp ngc"}, {"neo-geo-pocket-color", "ngc"},
    };
    for (const auto& [slug, endings] : all) {
        std::string rest = std::string(endings) + " zip";
        while (!rest.empty()) {
            const std::string ending = rest.substr(0, rest.find(' '));
            rest.erase(0, ending.size() + 1);
            const rb::Place to = only(slug, file("Game." + ending));
            CHECK(to.folder == std::string("ms0:/ROMs/") + slug && to.name == "Game." + ending);
            CHECK(to.gameFolder == (ending == "zip" ? to.folder : ""));
            CHECK(to.check == (ending == "zip" ? Check::SizeOnly : Check::RomHash));
        }
        std::string why;
        CHECK(rb::supported(slug, why) && why.empty());
    }
    for (const char* slug : {"gb", "gbc", "gba"}) CHECK(placed(slug, {file(std::string("Game.") + slug)}).whenReady == "Open it in GBAdhoc.");
    CHECK(placed("nes", {file("Game.nes")}).whenReady == retroArch);
    CHECK(placed("snes", {file("Game.sfc")}).whenReady == retroArch + " " + slow);
    CHECK(placed("sfam", {file("Game.zip")}).whenReady == retroArch + " " + slow);
    CHECK(rb::is_unpacked(only("gba", file("Game.zip"))));
    CHECK(refusal("gba", file("Game.7z")) == "A .7z file has to be unpacked on a PC first");
    CHECK(refusal("gba", file("Game.nes")) == badType);
}

TEST(a_zip_of_a_psp_is_unpacked_with_its_table) {
    const rb::Place zip = only("gbc", file("The Game.zip"));
    CHECK(rb::game_paths("gbc", zip) == Names{"ms0:/ROMs/gbc/The Game.gbc", "ms0:/ROMs/gbc/The Game.gb"});
    std::vector<rb::Unpacked> games;
    CHECK(rb::choose_games("gbc", zip, {"readme.txt", "rom.GB"}, games).empty());
    CHECK(games.size() == 1 && games[0].name == "The Game.gb");
    CHECK(rb::game_paths("psp", zip).empty() && rb::game_paths("arcade", zip).empty());
}

TEST(the_folder_has_the_name_of_the_console_in_the_library) {
    const auto folder = [](std::string name) {
        rb::Rom rom{1, "A game", "genesis", "", {file("Game.md")}};
        rom.consoleFolder = std::move(name);
        return paths(rb::place(rom, usual)).at(0);
    };
    CHECK(folder("genesis-slash-megadrive") == "ms0:/ROMs/genesis-slash-megadrive/Game.md");
    CHECK(folder("a/b") == "ms0:/ROMs/a_b/Game.md");
    for (const char* bad : {"", ".", "..", " . "}) CHECK(folder(bad) == "ms0:/ROMs/genesis/Game.md");
    CHECK(folder("../..") == "ms0:/ROMs/.._/Game.md");
}

TEST(names_that_differ_only_in_case_are_one) {
    const Placement result = placed("gba", {file("Game.gba"), file("game.GBA")});
    CHECK(paths(result) == Names{"ms0:/ROMs/gba/Game.gba", "ms0:/ROMs/gba/game (2).GBA"});
    const auto same = [](const char* a, const char* b) {
        return rb::same_file({"ms0:/ROMs/gba", a, Check::RomHash}, {"ms0:/roms/GBA", b, Check::RomHash});
    };
    CHECK(same("Game.gba", "game.GBA") && !same("Game.gba", "Game.gb"));
}

TEST(files_too_large_for_the_stick) {
    for (const char* name : {"Game.iso", "Game.pbp"}) {
        RomFile large = file(name);
        large.size = 4ull << 30;
        CHECK(refusal("psp", large) == tooLarge);
        large.size = rb::largestFile;
        CHECK(!only("psp", large).name.empty());
    }
    RomFile zip = file("Game.zip");
    zip.size = 4ull << 30;
    CHECK(refusal("gba", zip) == tooLarge);
    CHECK(placed("gba", {zip}, rb::Folders{{}, "ef0:"}).refused.at(0).second == "The System Storage can't hold files of 4 GB or more.");
}

TEST(consoles_that_a_psp_has_nothing_for) {
    for (const char* slug : {"arcade", "nds", "virtualboy", "ps2", "ps3", "atari2600", "n64", "atari5200", "colecovision",
                             "c64", "segacd"}) {
        std::string why;
        CHECK(!rb::supported(slug, why) && why == unsupported);
        CHECK(refusal(slug, file("Game.zip")) == unsupported);
    }
}

TEST(consoles_that_wait_for_proof) {
    const Unproven unproven;
    const std::vector<std::tuple<const char*, const char*, std::string>> all = {
        {"atari2600", "bin", "Open it in PSP2600."}, {"n64", "z64", "Open it in DaedalusX64."},
        {"n64", "n64", "Open it in DaedalusX64."},   {"n64", "v64", "Open it in DaedalusX64."},
        {"atari2600", "a26", "Open it in PSP2600."}, {"atari5200", "a52", retroArch},
        {"atari5200", "bin", retroArch},             {"colecovision", "col", retroArch},
        {"c64", "d64", "Open it in VICE."},          {"c64", "t64", "Open it in VICE."},
        {"c64", "crt", "Open it in VICE."},          {"segacd", "chd", retroArch},
    };
    for (const auto& [slug, ending, ready] : all) {
        const Placement result = placed(slug, {file(std::string("Game.") + ending)});
        CHECK(paths(result) == Names{std::string("ms0:/ROMs/") + slug + "/Game." + ending});
        CHECK(result.whenReady == ready);
        CHECK(only(slug, file("Game.zip")).gameFolder == std::string("ms0:/ROMs/") + slug);
    }
    CHECK(only("segacd", file("Game.chd")).check == Check::SizeOnly);
    CHECK(refusal("segacd", file("Game.cue")) == badType);
    const rb::Folders chosen{{{"n64", "ms0:/PSP/GAME/Daedalus/Roms/"}}, "ms0:"};
    CHECK(only("n64", file("Game.zip"), chosen).gameFolder == "ms0:/PSP/GAME/Daedalus/Roms");
}

TEST(chosen_folders) {
    const auto retro = [](std::string folder) {
        return only("gba", file("Game.gba"), rb::Folders{{{"gba", std::move(folder)}}, "ms0:"}).folder;
    };
    CHECK(retro("ms0:/PSP/GAME/RetroArch/roms") == "ms0:/PSP/GAME/RetroArch/roms");
    CHECK(retro("ef0:/my games/") == "ef0:/my games");
    for (const char* bad : {"/dev_hdd0/ROMS", "ms0:", "ms0:/", "ms1:/games", "games", "ms0:/a/../b", "ms0:/..", "ef0:/a/."})
        CHECK(retro(bad) == "ms0:/ROMs/gba");
    for (const char* bad : {"/dev_hdd0/PSPISO", "ms0:/ISO/.."}) {
        const rb::Folders folders{{}, "ms0:", bad, bad, bad};
        CHECK(paths(placed("psp", {file("Game.iso")}, folders)) == Names{"ms0:/ISO/Game.iso"});
        CHECK(paths(placed("psp", {file("Game.pbp")}, folders)) == Names{"ms0:/PSP/GAME/A game/EBOOT.PBP"});
        CHECK(paths(placed("psx", {file("Game.pbp")}, folders)) == Names{"ms0:/PSP/GAME/A game/EBOOT.PBP"});
    }
    CHECK(paths(placed("psp", {file("Game.iso")}, rb::Folders{{}, "/dev_hdd0"})) == Names{"ms0:/ISO/Game.iso"});
}

TEST_MAIN

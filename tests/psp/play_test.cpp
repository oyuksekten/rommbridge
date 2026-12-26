// Which program starts a game, and with exactly which arguments.
#include "check.hpp"
#include "memory_files.hpp"
#include "games.hpp"
#include "../../core/source/play.hpp"

using namespace std::string_literals;
using rb::GameFile;
using rb::GameStart;
using rb::StartKind;

namespace {

struct Psp {
    MemoryFiles files;
    void put(const std::string& path, const std::string& data = "data") { files.files[path] = {data, data.size(), true}; }
    rb::Rom rom(const std::string& slug, std::vector<std::string> names) {
        rb::Rom rom{};
        rom.id = 7;
        rom.platformSlug = slug;
        rom.name = "Alpha";
        rom.fsName = names.size() == 1 ? names[0] : "Alpha";
        for (const std::string& name : names) {
            rb::RomFile file{};
            file.id = 70 + static_cast<int>(rom.files.size());
            file.name = name;
            file.size = 4;
            rom.files.push_back(file);
        }
        return rom;
    }
    std::expected<GameStart, std::string> start(const std::string& slug, const std::string& path) {
        uint64_t bytes = 0;
        files.size(path, bytes);
        return rb::how_to_start(files, rom(slug, {"Alpha.bin"}), {path, bytes, "Alpha"});
    }
    rb::GameFiles find(const rb::Rom& rom, const rb::Installed* found = nullptr, const rb::Folders& folders = {}) {
        return rb::find_game_files(files, rom, rb::place(rom, folders), found);
    }
    void retroarch(const std::string& folder, std::initializer_list<const char*> cores) {
        put(folder + "/EBOOT.PBP");
        for (const char* core : cores) put(folder + "/cores/" + core);
    }
};

std::vector<std::string> paths(const rb::GameFiles& found) {
    std::vector<std::string> all;
    for (const GameFile& file : found.files) all.push_back(file.path);
    return all;
}
bool is(const std::expected<GameStart, std::string>& start, StartKind kind, int apitype, const std::string& file, const std::string& key,
        const std::string& arguments, int driver, const std::string& disc, int discType) {
    return start && start->kind == kind && start->apitype == apitype && start->file == file && start->key == key &&
           start->arguments == arguments && start->driver == driver && start->disc == disc && start->discType == discType;
}
const std::string bootFile = "disc0:/PSP_GAME/SYSDIR/EBOOT.BIN";
const std::string fromMenu = "Start it from the PSP's menu.";

}  // namespace

TEST(a_disc) {
    Psp psp;
    for (const std::string ending : {"iso", "cso"})
        for (const auto& [drive, apitype] : {std::pair("ms0:"s, 0x123), std::pair("ef0:"s, 0x125)}) {
            const std::string path = drive + "/ISO/Alpha." + ending;
            psp.put(path);
            const auto start = psp.start("psp", path);
            CHECK(is(start, StartKind::Disc, apitype, path, "umdemu", bootFile, 3, path, 0x10));
            CHECK(start->game == "Alpha" && start->from.path == path && start->from.bytes == 4);
        }
}

// The drive of the disc decides, wherever its update is.
TEST(a_disc_with_an_update) {
    for (const std::string update : {"ms0:/PSP/GAME/ABCD12345/PBOOT.PBP", "ef0:/PSP/GAME/ABCD12345/PBOOT.PBP"}) {
        Psp psp;
        psp.put("ms0:/ISO/A.iso", an_iso("ABCD-12345"));
        psp.put("ef0:/ISO/A.iso", an_iso("ABCD-12345"));
        psp.put("ms0:/ISO/B.iso", an_iso("ABCD-12346"));
        psp.put("ms0:/ISO/C.iso", an_iso("../../BAD0"));
        psp.put(update);
        CHECK(is(psp.start("psp", "ms0:/ISO/A.iso"), StartKind::DiscUpdate, 0x124, "ms0:/ISO/A.iso", "umdemu", update, 3, "ms0:/ISO/A.iso", 0x10));
        CHECK(is(psp.start("psp", "ef0:/ISO/A.iso"), StartKind::DiscUpdate, 0x126, "ef0:/ISO/A.iso", "umdemu", update, 3, "ef0:/ISO/A.iso", 0x10));
        for (const std::string other : {"ms0:/ISO/B.iso", "ms0:/ISO/C.iso"})
            CHECK(is(psp.start("psp", other), StartKind::Disc, 0x123, other, "umdemu", bootFile, 3, other, 0x10));
    }
}

TEST(eboots) {
    for (const auto& [drive, go] : {std::pair("ms0:"s, false), std::pair("ef0:"s, true)}) {
        Psp psp;
        const std::string folder = drive + "/PSP/GAME/ABCD12345", path = folder + "/EBOOT.PBP";
        psp.put(path, an_eboot("ME"));
        CHECK(is(psp.start("psx", path), StartKind::PsOne, go ? 0x155 : 0x144, path, "pops", path, 0, "", 0));
        psp.put(path, an_eboot("MG"));
        CHECK(is(psp.start("psp", path), StartKind::Homebrew, go ? 0x152 : 0x141, path, "game", path, 0, "", 0));
        psp.put(path, an_eboot("EG"));
        CHECK(is(psp.start("psp", path), StartKind::StoreGame, go ? 0x125 : 0x123, path, "umdemu", bootFile, 0, "", 0));
        psp.put(folder + "/PBOOT.PBP");
        CHECK(is(psp.start("psp", path), StartKind::StoreUpdate, go ? 0x126 : 0x124, path, "umdemu", folder + "/PBOOT.PBP", 0, "", 0));
        for (const std::string& other : {an_eboot("XX"), an_eboot(""), "no eboot"s}) {
            psp.put(path, other);
            CHECK(!psp.start("psp", path) && psp.start("psp", path).error().ends_with(fromMenu));
        }
    }
}

// The PSP's updater and other programs are never started, whatever the server calls a game.
TEST(no_program_is_a_game) {
    Psp psp;
    for (const std::string folder : {"UPDATE", "update", "ARK_Loader", "SAVEBRIDGE", "ROMMBRIDGE"}) {
        const std::string path = "ms0:/PSP/GAME/" + folder + "/EBOOT.PBP";
        psp.put(path, an_eboot("MG"));
        CHECK(!psp.start("psp", path));
    }
}

TEST(game_boy_games) {
    for (const auto& [drive, apitype] : {std::pair("ms0:"s, 0x141), std::pair("ef0:"s, 0x152)})
        for (const std::string folder : {"GBAdhoc", "CAT_Emulators/gbadhoc 5"})
            for (const std::string slug : {"gb", "gbc", "gba"}) {
                Psp psp;
                const std::string program = drive + "/PSP/GAME/" + folder + "/EBOOT.PBP", rom = drive + "/ROMs/" + slug + "/Alpha One." + slug;
                psp.put(program);
                psp.put(rom);
                CHECK(is(psp.start(slug, rom), StartKind::GbAdhoc, apitype, program, "game", program + "\0launch\0"s + rom, 0, "", 0));
            }
}

TEST(retroarch_games) {
    const struct {
        std::string slug, ending, core;
    } consoles[] = {{"snes", "sfc", "snes9x2005"}, {"sfam", "smc", "snes9x2005"}, {"nes", "nes", "fceumm"}, {"famicom", "nes", "fceumm"},
                    {"genesis", "md", "picodrive"}};
    for (const auto& console : consoles)
        for (const auto& [drive, apitype] : {std::pair("ms0:"s, 0x141), std::pair("ef0:"s, 0x152)})
            for (const std::string tail : {"_libretro.PBP", "_libretro_psp.PBP", "_libretro_psp1.pbp"})
                for (const std::string folder : {"RETROARCH", "CAT_Emu/RetroArch"}) {
                    Psp psp;
                    const std::string own = drive + "/PSP/GAME/" + folder, core = own + "/cores/" + console.core + tail;
                    const std::string rom = drive + "/ROMs/" + console.slug + "/Alpha." + console.ending;
                    psp.put(own + "/EBOOT.PBP");
                    psp.put(core);
                    psp.put(rom);
                    CHECK(is(psp.start(console.slug, rom), StartKind::RetroArch, apitype, core, "game", own + "/EBOOT.PBP\0"s + rom, 0, "", 0));
                }
}

// The apitype is that of the program's drive, and a program beside the game goes first.
TEST(a_program_on_the_other_drive) {
    Psp psp;
    psp.put("ef0:/ROMs/gb/Alpha.gb");
    psp.put("ms0:/PSP/GAME/GBAdhoc/EBOOT.PBP");
    CHECK(psp.start("gb", "ef0:/ROMs/gb/Alpha.gb")->apitype == 0x141);
    psp.put("ef0:/PSP/GAME/GBAdhoc/EBOOT.PBP");
    CHECK(psp.start("gb", "ef0:/ROMs/gb/Alpha.gb")->apitype == 0x152);
}

// These turn a PSP off: their C++ objects are never set up there.
TEST(cores_that_are_never_started) {
    Psp psp;
    psp.retroarch("ms0:/PSP/GAME/RETROARCH",
                  {"gambatte_libretro.PBP", "tgbdual_libretro.PBP", "gearboy_libretro.PBP", "mgba_libretro.PBP", "quicknes_libretro.PBP",
                   "nestopia_libretro.PBP", "gambatte_libretro_psp.PBP", "quicknes_libretro_psp1.PBP", "snes9x2005_plus_libretro.PBP"});
    for (const std::string slug : {"gb", "gbc", "gba", "nes", "famicom", "snes", "genesis"}) {
        const std::string path = "ms0:/ROMs/x/Alpha." + (slug == "genesis" ? "md" : slug == "snes" ? "sfc" : slug == "famicom" ? "nes" : slug);
        psp.put(path);
        CHECK(!psp.start(slug, path));
    }
}

TEST(a_missing_program) {
    Psp psp;
    psp.put("ms0:/ROMs/snes/Alpha.sfc");
    psp.put("ef0:/ROMs/snes/Alpha.sfc");
    psp.put("ms0:/ROMs/gb/Alpha.gb");
    psp.put("ms0:/PSP/GAME/OTHER/EBOOT.PBP");
    CHECK(psp.start("snes", "ms0:/ROMs/snes/Alpha.sfc").error() == "RetroArch isn't on this memory stick. This game needs it in PSP/GAME.");
    CHECK(psp.start("snes", "ef0:/ROMs/snes/Alpha.sfc").error() == "RetroArch isn't in System Storage. This game needs it in PSP/GAME.");
    CHECK(psp.start("gb", "ms0:/ROMs/gb/Alpha.gb").error() == "GBAdhoc isn't on this memory stick. This game needs it in PSP/GAME.");
    psp.retroarch("ms0:/PSP/GAME/RETROARCH", {"fceumm_libretro.PBP"});
    CHECK(psp.start("snes", "ms0:/ROMs/snes/Alpha.sfc").error() ==
          "RetroArch is there, but not what it needs for this game: snes9x2005_libretro.PBP in its folder cores.");
}

// What a copy that was cut off leaves.
TEST(an_empty_program_is_not_there) {
    Psp psp;
    psp.put("ms0:/ROMs/snes/Alpha.sfc");
    psp.put("ms0:/ROMs/gb/Alpha.gb");
    psp.put("ms0:/PSP/GAME/GBAdhoc/EBOOT.PBP", "");
    CHECK(psp.start("gb", "ms0:/ROMs/gb/Alpha.gb").error() == "GBAdhoc isn't on this memory stick. This game needs it in PSP/GAME.");
    const std::string cores = "ms0:/PSP/GAME/RETROARCH/cores/";
    psp.put(cores + "snes9x2005_libretro.PBP", "");
    CHECK(psp.start("snes", "ms0:/ROMs/snes/Alpha.sfc").error() ==
          "RetroArch is there, but not what it needs for this game: snes9x2005_libretro.PBP in its folder cores.");
    // Another copy of it works.
    psp.put(cores + "snes9x2005_libretro_psp.PBP");
    const auto start = psp.start("snes", "ms0:/ROMs/snes/Alpha.sfc");
    CHECK(start && start->file == cores + "snes9x2005_libretro_psp.PBP");
}

// Only PSP/GAME and its CAT_ folders are looked at.
TEST(programs_are_not_looked_for_everywhere) {
    Psp psp;
    psp.put("ms0:/ROMs/gb/Alpha.gb");
    psp.put("ms0:/PSP/GAME/Other/GBAdhoc/EBOOT.PBP");
    psp.put("ms0:/Backup/PSP/GAME/GBAdhoc/EBOOT.PBP");
    std::vector<std::string> listed;
    psp.files.before = [&](std::string_view name, const std::string& path) {
        if (name == "list") listed.push_back(path);
    };
    CHECK(!psp.start("gb", "ms0:/ROMs/gb/Alpha.gb"));
    for (const std::string& path : listed) CHECK(path == "ms0:/PSP/GAME" || path == "ef0:/PSP/GAME");
}

TEST(names_that_the_psp_refuses) {
    Psp psp;
    const std::string percent = "ms0:/ISO/100% Alpha.iso", rom = "ms0:/ROMs/gb/100%.gb";
    psp.put(percent);
    psp.put(rom);
    psp.put("ms0:/PSP/GAME/GBAdhoc/EBOOT.PBP");
    CHECK(psp.start("psp", percent).error() == "The PSP can't start a file with % in its path from here. Start it from the PSP's menu.");
    CHECK(psp.start("gb", rom).error() == "The PSP can't start a file with % in its path from here. Open it in GBAdhoc.");
    const std::string fits = "ms0:/ISO/" + std::string(255 - 13, 'a') + ".iso", tooLong = "ms0:/ISO/" + std::string(256 - 13, 'a') + ".iso";
    CHECK(fits.size() == 255);
    psp.put(fits);
    psp.put(tooLong);
    CHECK(psp.start("psp", fits).has_value());
    CHECK(psp.start("psp", tooLong).error() == "The path of this game is too long to start it from here. Start it from the PSP's menu.");
}

TEST(which_consoles) {
    for (const char* slug : {"psp", "psx", "gb", "gbc", "gba", "snes", "sfam", "nes", "famicom", "genesis"}) CHECK(rb::can_start(slug));
    for (const char* slug : {"sms", "gamegear", "n64", "fds", "tg16", "atari2600", "ps3", ""}) CHECK(!rb::can_start(slug));
    CHECK(rb::play_text("gba") == "Play opens it in GBAdhoc." && rb::play_text("nes") == "Play opens it in RetroArch." && rb::play_text("psp").empty());
}

TEST(the_files_of_a_disc_game) {
    Psp psp;
    psp.put("ms0:/ISO/Alpha (Disc 1).iso");
    psp.put("ms0:/ISO/Alpha (Disc 2).iso", "longer");
    const rb::Rom two = psp.rom("psp", {"Alpha (Disc 1).iso", "Alpha (Disc 2).iso", "Alpha (Disc 3).iso"});
    const rb::GameFiles found = psp.find(two);
    CHECK((paths(found) == std::vector<std::string>{"ms0:/ISO/Alpha (Disc 1).iso", "ms0:/ISO/Alpha (Disc 2).iso"}));
    CHECK(found.files[0].name == "Alpha (Disc 1).iso" && found.files[1].bytes == 6 && found.problem.empty());
    // The scan has seen it in a folder of its own, where its other disc is too.
    psp.files.files.clear();
    psp.put("ms0:/ISO/CAT_x/Alpha (Disc 1).iso");
    psp.put("ms0:/ISO/CAT_x/Alpha (Disc 2).iso");
    const rb::Installed at{rb::OnStick::Disc, "ms0:/ISO/CAT_x/Alpha (Disc 1).iso", 4, {}, ""};
    CHECK(psp.find(two, &at).files.size() == 2);
    // Or under another name.
    psp.put("ms0:/ISO/renamed.cso");
    const rb::Installed other{rb::OnStick::Disc, "ms0:/ISO/renamed.cso", 4, {}, ""};
    CHECK((paths(psp.find(psp.rom("psp", {"Alpha.iso"}), &other)) == std::vector<std::string>{"ms0:/ISO/renamed.cso"}));
    psp.files.files.clear();
    CHECK(psp.find(two).files.empty() && psp.find(two).problem == "This game isn't on the memory stick any more.");
}

TEST(the_files_of_an_eboot_game) {
    Psp psp;
    const rb::Rom rom = psp.rom("psx", {"EBOOT.PBP", "KEYS.BIN"});
    psp.put("ms0:/PSP/GAME/Alpha/EBOOT.PBP", an_eboot("ME"));
    psp.put("ms0:/PSP/GAME/Alpha/KEYS.BIN");
    CHECK((paths(psp.find(rom)) == std::vector<std::string>{"ms0:/PSP/GAME/Alpha/EBOOT.PBP"}) && psp.find(rom).files[0].name == "Alpha");
    const rb::Installed at{rb::OnStick::Eboot, "ms0:/PSP/GAME/Alpha", 9, {}, "Alpha"};
    CHECK(psp.find(rom, &at).files.size() == 1);
}

TEST(the_files_of_a_retro_game) {
    Psp psp;
    rb::Rom rom = psp.rom("snes", {"Alpha.zip"});
    psp.put("ms0:/ROMs/snes/Alpha.srm");
    psp.put("ms0:/ROMs/snes/Alpha 2.sfc");
    psp.put("ms0:/ROMs/snes/Alpha.zip");
    CHECK((paths(psp.find(rom)) == std::vector<std::string>{"ms0:/ROMs/snes/Alpha.zip"}));
    // The unpacked game needs no work before it starts.
    psp.put("ms0:/ROMs/snes/Alpha.SFC");
    CHECK((paths(psp.find(rom)) == std::vector<std::string>{"ms0:/ROMs/snes/Alpha.SFC"}));
    psp.put("ms0:/ROMs/snes/alpha.smc");
    CHECK(psp.find(rom).files.size() == 2);
    psp.files.files.clear();
    psp.put("ms0:/ROMs/snes/Alpha.7z");
    CHECK(psp.find(rom).files.empty() && !psp.find(rom).problem.empty());
    psp.put("ms0:/ROMs/snes/Alpha.sfc/inside");  // a folder
    psp.put("ms0:/ROMs/snes/Alpha.smc", "");
    CHECK(psp.find(rom).files.empty());
}

// RetroArch finds the game in a zip by itself, GBAdhoc doesn't.
TEST(zipped_games) {
    Psp psp;
    psp.retroarch("ms0:/PSP/GAME/RETROARCH", {"snes9x2005_libretro.PBP", "fceumm_libretro.PBP", "picodrive_libretro.PBP"});
    psp.put("ms0:/PSP/GAME/GBAdhoc/EBOOT.PBP");
    const std::pair<std::string, std::string> cores[] = {{"snes", "snes9x2005"}, {"sfam", "snes9x2005"}, {"nes", "fceumm"}, {"famicom", "fceumm"},
                                                         {"genesis", "picodrive"}};
    for (const auto& [slug, core] : cores) {
        CHECK(rb::starts_zips(slug));
        const rb::Rom rom = psp.rom(slug, {"Alpha #1.zip"});
        const rb::Placement placed = rb::place(rom, {});
        const std::string zip = placed.files.at(0).second.folder + "/Alpha #1.ZIP";
        psp.put(zip);
        const rb::GameFiles found = psp.find(rom);
        CHECK((paths(found) == std::vector<std::string>{zip}));
        const std::string folder = "ms0:/PSP/GAME/RETROARCH";
        CHECK(is(psp.start(slug, zip), StartKind::RetroArch, 0x141, folder + "/cores/" + core + "_libretro.PBP", "game",
                 folder + "/EBOOT.PBP\0"s + zip, 0, "", 0));
    }
    for (const std::string slug : {"gb", "gbc", "gba"}) {
        CHECK(!rb::starts_zips(slug));
        const rb::Rom rom = psp.rom(slug, {"Alpha.zip"});
        psp.put(rb::place(rom, {}).files.at(0).second.folder + "/Alpha.zip");
        CHECK(psp.find(rom).files.empty() && psp.find(rom).problem == "Unpack it first.");
    }
    CHECK(!rb::starts_zips("psp") && !rb::starts_zips("psx") && !rb::starts_zips("n64"));
    psp.put("ms0:/ROMs/snes/100%.zip");
    CHECK(psp.start("snes", "ms0:/ROMs/snes/100%.zip").error().contains("%"));
    const std::string start = "ms0:/ROMs/snes/", end = ".zip";
    for (const size_t length : {255, 256}) {
        const std::string path = start + std::string(length - start.size() - end.size(), 'a') + end;
        psp.put(path);
        CHECK(psp.start("snes", path).has_value() == (length == 255));
    }
}

TEST(the_file_right_before) {
    Psp psp;
    psp.put("ms0:/ISO/A.iso");
    CHECK(rb::changed_text(psp.files, {"ms0:/ISO/A.iso", 4}).empty());
    CHECK(rb::changed_text(psp.files, {"ms0:/ISO/A.iso", 5}) == "This game's file has changed on the memory stick. Try again.");
    CHECK(rb::changed_text(psp.files, {"ms0:/ISO/B.iso", 4}) == "This game isn't on the memory stick any more.");
    CHECK(rb::changed_text(psp.files, {"ef0:/ISO/B.iso", 4}) == "This game isn't in System Storage any more.");
}

TEST_MAIN

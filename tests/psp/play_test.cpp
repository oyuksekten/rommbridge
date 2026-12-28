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
    rb::CoreInfos infos;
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
    GameFile file(const std::string& path) {
        uint64_t bytes = 0;
        files.size(path, bytes);
        return {path, bytes, "Alpha"};
    }
    rb::Programs programs(const std::string& slug, const std::string& path, const std::string& onServer = "Alpha.zip") {
        return rb::find_programs(files, infos, rom(slug, {onServer}), file(path));
    }
    // With the program that is first in the list.
    std::expected<GameStart, std::string> start(const std::string& slug, const std::string& path) {
        const rb::Rom game = rom(slug, {"Alpha.zip"});
        if (!rb::needs_program(slug)) return rb::how_to_start(files, game, file(path), nullptr);
        const rb::Programs found = programs(slug, path);
        CHECK(found.programs.empty() == !found.problem.empty());
        if (found.programs.empty()) return std::unexpected(found.problem);
        return rb::how_to_start(files, game, file(path), &found.programs[0]);
    }
    rb::GameFiles find(const rb::Rom& rom, const rb::Installed* found = nullptr, const rb::Folders& folders = {}) {
        return rb::find_game_files(files, rom, rb::place(rom, folders), found);
    }
    void retroarch(const std::string& folder, std::initializer_list<const char*> cores) {
        put(folder + "/EBOOT.PBP");
        for (const char* core : cores) put(folder + "/cores/" + core);
    }
    // A core with its info file, both as they are on a real stick.
    void core(const std::string& core, const std::string& name, const std::string& endings, const std::string& database = "",
              const std::string& folder = "ms0:/PSP/GAME/CAT_EMULATORS/retroarch") {
        put(folder + "/cores/" + core + "_libretro.PBP");
        put(folder + "/info/" + core + "_libretro.info",
            "# Software Information\ndisplay_name = \"System (" + name + ")\"\nauthors = \"Somebody\"\nsupported_extensions = \"" + endings +
                "\"\ncorename = \"" + name + "\"\nsystemid = \"some_system\"\n\n# Libretro Features\ndatabase = \"" + database + "\"\n");
    }
};

std::vector<std::string> paths(const rb::GameFiles& found) {
    std::vector<std::string> all;
    for (const GameFile& file : found.files) all.push_back(file.path);
    return all;
}
std::vector<std::string> names(const std::vector<rb::Program>& programs) {
    std::vector<std::string> all;
    for (const rb::Program& program : programs) all.push_back(program.name);
    return all;
}
bool has_info(const std::string& path) { return path.ends_with(".info"); }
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

// What the player has put there can be started, but not this app or an update of the PSP.
TEST(a_program_that_is_not_romms) {
    Psp psp;
    rb::Rom own = psp.rom("psp", {});
    own.id = -2;
    for (const std::string folder : {"Tool", "SAVEBRIDGE", "CAT_APPS/Tool", "ARK_01234", "ROMMBRIDGE", "RomMBridge-Spare", "RomMBridge 2", "UPDATE", "100%"}) {
        if (folder == "RomMBridge-Spare") psp.put("ms0:/PSP/GAME/ROMMBRIDGE/data/old-version.txt", "made up");
        const std::string path = "ms0:/PSP/GAME/" + folder + "/EBOOT.PBP";
        psp.put(path, an_eboot("MG"));
        const rb::GameFiles files = rb::find_own_file(psp.files, path);
        CHECK(files.files.size() == 1 && files.files[0].path == path && files.files[0].bytes > 0);
        const auto start = rb::how_to_start(psp.files, own, files.files[0], nullptr);
        const bool refused = folder == "UPDATE" || folder == "100%" || folder.starts_with("R");
        CHECK(refused ? !start && start.error().ends_with(fromMenu) : is(start, StartKind::Homebrew, 0x141, path, "game", path, 0, "", 0));
    }
    // Without the note that folder is the player's.
    psp.files.files.erase("ms0:/PSP/GAME/ROMMBRIDGE/data/old-version.txt");
    CHECK(rb::how_to_start(psp.files, own, {"ms0:/PSP/GAME/RomMBridge-Spare/EBOOT.PBP", 1}, nullptr).has_value());
    const rb::GameFiles gone = rb::find_own_file(psp.files, "ms0:/ISO/x.iso");
    CHECK(gone.files.empty() && gone.problem == "This game isn't on the memory stick any more.");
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

// The player decides. The page has a note for them.
TEST(cores_that_can_turn_the_psp_off) {
    Psp psp;
    psp.put("ms0:/ROMs/gb/Alpha.gb");
    psp.put("ms0:/ROMs/nes/Alpha.nes");
    for (const char* core : {"DoubleCherryGB", "gambatte", "gearboy", "mgba", "tgbdual", "gpsp"}) psp.core(core, core, "gb|gbc|gba");
    for (const char* core : {"fceumm", "nestopia", "quicknes"}) psp.core(core, core, "nes");
    std::vector<std::string> safe;
    for (const auto& programs : {psp.programs("gb", "ms0:/ROMs/gb/Alpha.gb").programs, psp.programs("nes", "ms0:/ROMs/nes/Alpha.nes").programs})
        for (const rb::Program& program : programs)
            if (!program.risky) safe.push_back(program.id);
    CHECK((safe == std::vector<std::string>{"core gpsp", "core fceumm"}));
    const rb::Programs found = psp.programs("gb", "ms0:/ROMs/gb/Alpha.gb");
    CHECK(found.programs.size() == 6 && found.programs[0].id == "core doublecherrygb");
    const auto start = rb::how_to_start(psp.files, psp.rom("gb", {"Alpha.gb"}), psp.file("ms0:/ROMs/gb/Alpha.gb"), &found.programs[0]);
    CHECK(start && start->file == "ms0:/PSP/GAME/CAT_EMULATORS/retroarch/cores/DoubleCherryGB_libretro.PBP");
}

// As on the PSP that this was made for.
TEST(the_programs_for_each_console) {
    Psp psp;
    psp.put("ms0:/PSP/GAME/GBAdhoc/EBOOT.PBP");
    psp.put("ms0:/PSP/GAME/CAT_EMULATORS/PicoDrive/EBOOT.PBP");
    psp.core("gambatte", "Gambatte", "gb|gbc|dmg", "Nintendo - Game Boy|Nintendo - Game Boy Color");
    psp.core("gpsp", "gpSP", "gba|bin", "Nintendo - Game Boy Advance");
    psp.core("mgba", "mGBA", "gb|gbc|gba");
    psp.core("snes9x2005_plus", "Snes9x 2005 Plus", "smc|fig|sfc|gd3|gd7|dx2|bsx|swc");
    psp.core("snes9x2005", "Snes9x 2005", "smc|fig|sfc|gd3|gd7|dx2|bsx|swc");
    psp.core("nestopia", "Nestopia", "nes|fds|unf|unif");
    psp.core("fceumm", "FCEUmm", "fds|nes|unif|unf");
    psp.core("picodrive", "PicoDrive", "bin|gen|smd|md|32x|cue|iso|chd|sms|gg|m3u", "Sega - Game Gear|Sega - Mega Drive - Genesis");
    psp.core("gearsystem", "Gearsystem", "sms|gg|sg|bin|rom", "Sega - Master System - Mark III|Sega - Game Gear");
    psp.core("prosystem", "ProSystem", "a78|bin|cdf", "Atari - 7800");
    psp.core("mednafen_pce_fast", "Beetle PCE Fast", "pce|cue|ccd|chd|toc|m3u");
    const auto of = [&](const std::string& slug, const std::string& ending) {
        const std::string path = "ms0:/ROMs/x/Alpha." + ending;
        psp.put(path);
        return names(psp.programs(slug, path).programs);
    };
    using Names = std::vector<std::string>;
    CHECK((of("gb", "gb") == Names{"GBAdhoc", "RetroArch: Gambatte", "RetroArch: mGBA"}));
    CHECK((of("gbc", "GBC") == Names{"GBAdhoc", "RetroArch: Gambatte", "RetroArch: mGBA"}));
    CHECK((of("gba", "gba") == Names{"GBAdhoc", "RetroArch: gpSP", "RetroArch: mGBA"}));
    CHECK((of("snes", "sfc") == Names{"RetroArch: Snes9x 2005", "RetroArch: Snes9x 2005 Plus"}));
    CHECK((of("nes", "nes") == Names{"RetroArch: FCEUmm", "RetroArch: Nestopia"}));
    CHECK((of("fds", "fds") == Names{"RetroArch: FCEUmm", "RetroArch: Nestopia"}));
    CHECK((of("genesis", "md") == Names{"RetroArch: PicoDrive", "PicoDrive"}));
    CHECK((of("gamegear", "gg") == Names{"RetroArch: PicoDrive", "RetroArch: Gearsystem"}));
    CHECK((of("atari7800", "a78") == Names{"RetroArch: ProSystem"}));
    CHECK((of("tg16", "pce") == Names{"RetroArch: Beetle PCE Fast"}));
    CHECK(of("lynx", "lnx").empty());
    // Many systems have this ending: the core has to be for the console too.
    CHECK((of("genesis", "bin") == Names{"RetroArch: PicoDrive", "PicoDrive"}));
    // A zip can have any game of the console in it, unless RomM says which.
    CHECK((of("genesis", "zip") == Names{"RetroArch: PicoDrive", "PicoDrive"}));
    CHECK((of("gba", "zip") == Names{"RetroArch: gpSP", "RetroArch: mGBA"}));
    psp.core("other", "Other", "gb");
    CHECK(names(psp.programs("gbc", "ms0:/ROMs/x/Alpha.zip").programs).back() == "RetroArch: Other");
    CHECK(names(psp.programs("gbc", "ms0:/ROMs/x/Alpha.zip", "Alpha.gbc").programs).back() == "RetroArch: mGBA");

    const auto all = rb::programs_of(psp.files, psp.infos, {"gba", "genesis", "lynx"});
    CHECK((names(all.at("gba")) == Names{"GBAdhoc", "RetroArch: gpSP", "RetroArch: mGBA"}));
    CHECK((names(all.at("genesis")) == Names{"RetroArch: PicoDrive", "PicoDrive"}) && !all.contains("lynx"));
}

// A Commodore 64's archives have the ending of a Lynx game. These are the lines of the real info files.
TEST(a_lynx_game) {
    Psp psp;
    psp.core("frodo", "Frodo", "d64|t64|x64|p00|lnx|lyx|zip", "Commodore - 64");
    const std::string game = "ms0:/ROMs/lynx/Alpha.lnx", zip = "ms0:/ROMs/lynx/Alpha.zip";
    psp.put(game);
    psp.put(zip);
    for (const std::string& path : {game, zip})
        CHECK(psp.start("lynx", path).error() == "RetroArch is there, but none of its cores takes this game.");
    CHECK(rb::programs_of(psp.files, psp.infos, {"lynx"}).empty());
    psp.core("handy", "Handy", "lnx|lyx|o", "Atari - Lynx");
    psp.core("mednafen_lynx", "Beetle Lynx", "lnx|lyx|bll|o", "Atari - Lynx");
    const std::vector<std::string> both = {"RetroArch: Beetle Lynx", "RetroArch: Handy"};
    for (const std::string& path : {game, zip}) CHECK(names(psp.programs("lynx", path).programs) == both);
    CHECK(names(rb::programs_of(psp.files, psp.infos, {"lynx"}).at("lynx")) == both);
}

TEST(picodrive_itself) {
    for (const auto& [drive, apitype] : {std::pair("ms0:"s, 0x141), std::pair("ef0:"s, 0x152)}) {
        Psp psp;
        const std::string program = drive + "/PSP/GAME/PicoDrive/EBOOT.PBP", rom = drive + "/ROMs/genesis/Alpha.md";
        psp.put(program);
        psp.put(rom);
        CHECK(is(psp.start("genesis", rom), StartKind::PicoDrive, apitype, program, "game", program + '\0' + rom, 0, "", 0));
        CHECK(!psp.start("gamegear", drive + "/ROMs/gamegear/Alpha.gg"));
    }
}

// Without its info file a core is only known when it is one of our own three.
TEST(cores_without_an_info_file) {
    Psp psp;
    psp.retroarch("ms0:/PSP/GAME/RETROARCH", {"gambatte_libretro.PBP", "picodrive_libretro.PBP", "snes9x2005_plus_libretro.PBP", "readme.txt"});
    for (const char* path : {"ms0:/ROMs/x/Alpha.gb", "ms0:/ROMs/x/Alpha.sfc", "ms0:/ROMs/x/Alpha.bin"}) psp.put(path);
    CHECK(psp.start("gb", "ms0:/ROMs/x/Alpha.gb").error() == "RetroArch is there, but none of its cores takes this game, and GBAdhoc isn't there.");
    CHECK(!psp.start("snes", "ms0:/ROMs/x/Alpha.sfc"));
    CHECK((names(psp.programs("genesis", "ms0:/ROMs/x/Alpha.bin").programs) == std::vector<std::string>{"RetroArch: PicoDrive"}));
}

// What a copy that was cut off leaves. Then it is as if there were none, or as if the lines that are missing were ours.
TEST(cores_with_a_broken_info_file) {
    const std::string folder = "ms0:/PSP/GAME/CAT_EMULATORS/retroarch/info/";
    for (const std::string text : {"", "# Software Information\n", "supported_extensions = \"sm", "supported_extensions = \"smc|fig|sfc\"\ncorename = \"Snes9x 2"}) {
        Psp psp;
        psp.put("ms0:/ROMs/snes/Alpha.sfc");
        psp.core("snes9x2005", "Snes9x 2005", "smc|fig|sfc");
        psp.put(folder + "snes9x2005_libretro.info", text);
        CHECK((names(psp.programs("snes", "ms0:/ROMs/snes/Alpha.sfc").programs) == std::vector<std::string>{"RetroArch: Snes9x 2005"}));
    }
    Psp psp;
    psp.put("ms0:/ROMs/genesis/Alpha.bin");
    psp.core("picodrive", "PicoDrive", "");
    psp.put(folder + "picodrive_libretro.info", "supported_extensions = \"bin|md\"\ncorename = \"PicoDrive\"\n");
    CHECK(psp.programs("genesis", "ms0:/ROMs/genesis/Alpha.bin").programs.size() == 1);
    // Another core is only known by its file. That is looked at again.
    psp.put("ms0:/ROMs/gamegear/Alpha.gg");
    psp.core("gearsystem", "Gearsystem", "sms|gg");
    const std::string whole = psp.files.files[folder + "gearsystem_libretro.info"].data;
    psp.put(folder + "gearsystem_libretro.info", "");
    CHECK(psp.programs("gamegear", "ms0:/ROMs/gamegear/Alpha.gg").programs.empty());
    psp.put(folder + "gearsystem_libretro.info", whole);
    CHECK(psp.programs("gamegear", "ms0:/ROMs/gamegear/Alpha.gg").programs.size() == 1);
}

// The same core on both drives is one row: the one beside the game.
TEST(a_core_on_both_drives) {
    Psp psp;
    psp.put("ef0:/ROMs/gba/Alpha.gba");
    psp.core("gpsp", "gpSP", "gba", "", "ms0:/PSP/GAME/RETROARCH");
    psp.core("gpsp", "gpSP", "gba", "", "ef0:/PSP/GAME/RETROARCH");
    psp.core("mgba", "mGBA", "gba", "", "ms0:/PSP/GAME/RETROARCH");
    const auto found = psp.programs("gba", "ef0:/ROMs/gba/Alpha.gba").programs;
    CHECK(found.size() == 2 && found[0].file.starts_with("ef0:") && found[1].file.starts_with("ms0:"));
}

TEST(the_name_of_a_program_that_is_gone) {
    Psp psp;
    psp.put("ms0:/ROMs/gba/Alpha.gba");
    psp.core("mgba", "mGBA", "gba");
    psp.core("gpsp", "gpSP", "gba");
    const auto gone = [&](const std::string& set) {
        return rb::find_programs(psp.files, psp.infos, psp.rom("gba", {"Alpha.gba"}), psp.file("ms0:/ROMs/gba/Alpha.gba"), set).gone;
    };
    CHECK(gone("").empty() && gone("core gpsp").empty() && gone("gbadhoc") == "GBAdhoc");
    psp.files.files.erase("ms0:/PSP/GAME/CAT_EMULATORS/retroarch/cores/gpsp_libretro.PBP");
    CHECK(gone("core gpsp") == "RetroArch: gpSP");
    // Without its info file only what we know, or the name of its file.
    CHECK(gone("core snes9x2005") == "RetroArch: Snes9x 2005" && gone("core other") == "RetroArch: other");
}

TEST(each_info_file_is_read_once) {
    Psp psp;
    psp.put("ms0:/ROMs/gba/Alpha.gba");
    psp.core("gpsp", "gpSP", "gba");
    psp.core("fceumm", "FCEUmm", "nes");
    psp.put("ms0:/PSP/GAME/CAT_EMULATORS/retroarch/info/vlc_libretro.info");  // of a core that isn't installed
    std::map<std::string, int> read;
    psp.files.before = [&](std::string_view name, const std::string& path) {
        if (name == "read") ++read[path];
    };
    for (int i = 0; i < 3; ++i) CHECK(psp.programs("gba", "ms0:/ROMs/gba/Alpha.gba").programs.size() == 1);
    CHECK(read.size() == 2 && std::ranges::all_of(read, [](const auto& one) { return one.second == 1 && has_info(one.first); }));
}

TEST(a_program_that_went_meanwhile) {
    Psp psp;
    psp.put("ms0:/ROMs/gba/Alpha.gba");
    psp.core("gpsp", "gpSP", "gba");
    const rb::Program program = psp.programs("gba", "ms0:/ROMs/gba/Alpha.gba").programs.at(0);
    psp.files.files.erase(program.file);
    const auto start = rb::how_to_start(psp.files, psp.rom("gba", {"Alpha.gba"}), psp.file("ms0:/ROMs/gba/Alpha.gba"), &program);
    CHECK(!start && start.error() == "RetroArch: gpSP isn't there any more.");
}

TEST(a_missing_program) {
    Psp psp;
    psp.put("ms0:/ROMs/snes/Alpha.sfc");
    psp.put("ef0:/ROMs/snes/Alpha.sfc");
    psp.put("ms0:/ROMs/gb/Alpha.gb");
    psp.put("ms0:/PSP/GAME/OTHER/EBOOT.PBP");
    CHECK(psp.start("snes", "ms0:/ROMs/snes/Alpha.sfc").error() == "RetroArch isn't on this memory stick. This game needs it in PSP/GAME.");
    CHECK(psp.start("snes", "ef0:/ROMs/snes/Alpha.sfc").error() == "RetroArch isn't in System Storage. This game needs it in PSP/GAME.");
    CHECK(psp.start("gb", "ms0:/ROMs/gb/Alpha.gb").error() ==
          "Neither GBAdhoc nor RetroArch is on this memory stick. This game needs one of them in PSP/GAME.");
    psp.retroarch("ms0:/PSP/GAME/RETROARCH", {"fceumm_libretro.PBP"});
    CHECK(psp.start("snes", "ms0:/ROMs/snes/Alpha.sfc").error() == "RetroArch is there, but none of its cores takes this game.");
}

// What a copy that was cut off leaves.
TEST(an_empty_program_is_not_there) {
    Psp psp;
    psp.put("ms0:/ROMs/snes/Alpha.sfc");
    psp.put("ms0:/ROMs/gb/Alpha.gb");
    psp.put("ms0:/PSP/GAME/GBAdhoc/EBOOT.PBP", "");
    CHECK(psp.start("gb", "ms0:/ROMs/gb/Alpha.gb").error() ==
          "Neither GBAdhoc nor RetroArch is on this memory stick. This game needs one of them in PSP/GAME.");
    const std::string cores = "ms0:/PSP/GAME/RETROARCH/cores/";
    psp.put(cores + "snes9x2005_libretro.PBP", "");
    CHECK(psp.start("snes", "ms0:/ROMs/snes/Alpha.sfc").error() == "RetroArch is there, but none of its cores takes this game.");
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
    CHECK(psp.start("gb", rom).error() == "The PSP can't start a file with % in its path from here. Open it in GBAdhoc or RetroArch.");
    const std::string fits = "ms0:/ISO/" + std::string(255 - 13, 'a') + ".iso", tooLong = "ms0:/ISO/" + std::string(256 - 13, 'a') + ".iso";
    CHECK(fits.size() == 255);
    psp.put(fits);
    psp.put(tooLong);
    CHECK(psp.start("psp", fits).has_value());
    CHECK(psp.start("psp", tooLong).error() == "The path of this game is too long to start it from here. Start it from the PSP's menu.");
}

TEST(which_consoles) {
    for (const char* slug : {"psp", "psx", "gb", "gbc", "gba", "snes", "sfam", "nes", "famicom", "genesis", "sms", "gamegear", "fds", "tg16", "lynx"})
        CHECK(rb::can_start(slug) && rb::needs_program(slug) == !std::string_view(slug).starts_with("ps"));
    for (const char* slug : {"gb", "gbc", "gba", "nes", "famicom", "fds", "snes", "sfam", "genesis", "sms", "gamegear", "sg1000", "wonderswan",
                             "wonderswan-color", "lynx", "atari7800", "tg16", "neo-geo-pocket", "neo-geo-pocket-color"})
        CHECK(rb::needs_program(slug) && !rb::console_name(slug).empty());
    for (const char* slug : {"n64", "atari2600", "ps3", ""}) CHECK(!rb::can_start(slug) && !rb::needs_program(slug));
    CHECK(rb::play_text("gba", false) == "Play opens it in GBAdhoc or RetroArch." && rb::play_text("gba", true) == "Play opens it in RetroArch.");
    CHECK(rb::play_text("genesis", true) == "Play opens it in PicoDrive or RetroArch." && rb::play_text("nes", false) == "Play opens it in RetroArch.");
    CHECK(rb::play_text("psp", false).empty());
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
        const rb::Rom rom = psp.rom(slug, {"Alpha.zip"});
        const std::string zip = rb::place(rom, {}).files.at(0).second.folder + "/Alpha.zip";
        psp.put(zip);
        CHECK(psp.find(rom).files.size() == 1);
        const rb::Programs found = psp.programs(slug, zip);
        CHECK(found.programs.empty() && found.others.size() == 1 && found.problem == "GBAdhoc can't open a zip. Unpack it first.");
    }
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

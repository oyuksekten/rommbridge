#include "check.hpp"
#include "rb/places.hpp"
#include "roms.hpp"

#include <string>
#include <vector>

using rb::Check;
using rb::Placement;
using rb::RomFile;
using Names = std::vector<std::string>;

namespace {

RomFile missing(std::string name) {
    RomFile result = file(std::move(name));
    result.missing = true;
    return result;
}
Placement placed(const std::string& slug, std::vector<RomFile> files, const rb::Folders& folders = {}) {
    return rb::place({1, "A game", slug, "", std::move(files)}, folders);
}
// The one place a single file gets, or an empty one when it is refused.
rb::Place only(const std::string& slug, RomFile one, const rb::Folders& folders = {}) {
    const Placement result = placed(slug, {std::move(one)}, folders);
    if (result.files.size() != 1 || !result.refused.empty()) return {"", "", Check::SizeOnly};
    return result.files[0].second;
}
std::string refusal(const std::string& slug, RomFile one) {
    const Placement result = placed(slug, {std::move(one)});
    return result.files.empty() && result.refused.size() == 1 ? result.refused[0].second : "";
}
Names saved(const Placement& result) {
    Names names;
    for (const auto& [from, to] : result.files) names.push_back(to.name);
    return names;
}
bool all_refused(const Placement& result, size_t count, const std::string& reason) {
    if (!result.files.empty() || result.refused.size() != count || !result.whenReady.empty()) return false;
    for (const auto& [from, why] : result.refused)
        if (why != reason) return false;
    return true;
}
std::string repeated(std::string_view text, int times) {
    std::string result;
    while (times--) result += text;
    return result;
}

const std::string badType = "This file type can't be downloaded";
const std::string extra = "Only the game itself can be downloaded, not extras";
const std::string folderGame = "PS3 folder games aren't supported yet";
const std::string gone = "Missing on the server";
const std::string discMissing = "Part of this disc is missing on the server";
const std::string discNames = "This game's disc file names can't be kept on the PS3";
const std::string discTracks = "This app can't save all of this disc's tracks";
const std::string noTrack = "This disc has no track file to download";
const std::string unpackFirst = "Unpack it on a PC first, then open it from your emulator.";
const std::string unsupported = "Not supported on this PS3 yet";

}  // namespace

TEST(playstation_rows) {
    const auto pkg = placed("ps3", {file("Game.PKG")});
    CHECK(pkg.files.size() == 1 && pkg.files[0].second.folder == "/dev_hdd0/packages");
    CHECK(saved(pkg) == Names{"Game.PKG"} && pkg.files[0].second.check == Check::Package);
    CHECK(pkg.whenReady == "Install it from Package Manager on the home screen.");

    const auto iso = placed("ps3", {file("Game.iso")});
    CHECK(iso.files.size() == 1 && iso.files[0].second.folder == "/dev_hdd0/PS3ISO");
    CHECK(iso.files.size() == 1 && iso.files[0].second.check == Check::SizeOnly);
    CHECK(iso.whenReady == "Refresh webMAN's games, then start it from there.");

    for (const char* name : {"Game.bin", "Game.iso"}) {
        CHECK(only("psx", file(name)).folder == "/dev_hdd0/PSXISO");
        CHECK(only("psx", file(name)).check == Check::RomHash);
    }
    CHECK(only("psp", file("Game.ISO")).folder == "/dev_hdd0/PSPISO");
    CHECK(only("psp", file("Game.ISO")).check == Check::RomHash);
    for (const char* slug : {"psx", "psp"})
        CHECK(placed(slug, {file("a.iso")}).whenReady == "Refresh webMAN's games, then start it from there.");

    for (const char* name : {"a.zip", "a.7z", "a.chd", "a.edat", "pkg", "a"}) CHECK(refusal("ps3", file(name)) == badType);
    CHECK(refusal("psx", file("a.zip")) == badType);
    CHECK(refusal("psp", file("a.cso")) == badType);
}

TEST(a_ps1_chd_says_why) {
    const std::string why = "The PS3 can't play CHD files. This game needs to be .bin and .cue.";
    CHECK(refusal("psx", file("a.chd")) == why);
    CHECK(refusal("psx", file("Game.CHD")) == why);
    CHECK(refusal("psx", file("a.chd", "", "hack")) == badType);  // an extra is not the game
    CHECK(refusal("psp", file("a.chd")) == badType);
    for (const char* slug : {"segacd", "turbografx-cd"}) CHECK(placed(slug, {file("a.chd")}).files.size() == 1);
}

TEST(a_ps3_game_with_both_kinds_says_both) {
    const auto both = placed("ps3", {file("a.iso"), file("b.pkg")});
    CHECK(both.files.size() == 2);
    CHECK(both.whenReady ==
          "Install it from Package Manager on the home screen. Refresh webMAN's games, then start it from there.");
}

TEST(ps2_is_unsupported) {
    std::string why;
    CHECK(!rb::supported("ps2", why) && why == "PS2 discs don't start on PS3s with HEN");
    CHECK(all_refused(placed("ps2", {file("a.iso"), file("b.bin")}), 2, why));
}

TEST(retro_slugs_and_endings) {
    const std::vector<std::pair<Names, Names>> table{
        {{"nes", "famicom"}, {"nes", "unf", "unif"}},
        {{"fds"}, {"fds"}},
        {{"snes", "sfam"}, {"sfc", "smc"}},
        {{"gb"}, {"gb"}},
        {{"gbc"}, {"gbc", "gb"}},
        {{"gba"}, {"gba"}},
        {{"virtualboy"}, {"vb"}},
        {{"pokemon-mini"}, {"min"}},
        {{"genesis"}, {"md", "gen", "smd", "bin"}},
        {{"sms"}, {"sms"}},
        {{"gamegear"}, {"gg"}},
        {{"sg1000"}, {"sg"}},
        {{"segacd", "turbografx-cd"}, {"cue", "bin", "iso", "chd"}},
        {{"tg16", "supergrafx"}, {"pce", "sgx"}},
        {{"atari2600"}, {"a26", "bin"}},
        {{"atari5200"}, {"a52", "bin"}},
        {{"atari7800"}, {"a78"}},
        {{"lynx"}, {"lnx"}},
        {{"jaguar"}, {"j64", "jag"}},
        {{"atari-st"}, {"st", "msa", "stx"}},
        {{"neogeoaes", "neogeomvs", "arcade"}, {}},
        {{"neo-geo-pocket", "neo-geo-pocket-color"}, {"ngp", "ngc"}},
        {{"wonderswan", "wonderswan-color"}, {"ws", "wsc"}},
        {{"vectrex"}, {"vec"}},
        {{"odyssey-2"}, {"bin"}},
        {{"intellivision"}, {"int", "bin"}},
        {{"amiga"}, {"adf", "ipf", "lha"}},
        {{"acpc"}, {"dsk", "sna"}},
        {{"zxs"}, {"tap", "tzx", "z80", "sna"}},
    };
    for (const auto& [slugs, endings] : table) {
        for (const std::string& slug : slugs) {
            std::string why = "old";
            CHECK(rb::supported(slug, why) && why.empty());
            Names accepted = endings;
            accepted.insert(accepted.end(), {"zip", "7z"});
            for (const std::string& ending : accepted) {
                // A .cue is only saved with a track; it is listed last.
                std::vector<RomFile> files{file("Game." + ending)};
                if (ending == "cue") files.push_back(file("Game.bin"));
                const Placement result = placed(slug, files);
                const rb::Place to = result.files.size() == files.size() ? result.files.back().second : rb::Place{};
                // ps3gba reads only unpacked games in its own folder.
                const std::string own = "/dev_hdd0/ROMS/" + slug, games = slug.starts_with("gb") ? "/dev_hdd0/ps3gba/roms" : own;
                const std::string folder = ending == "zip" || ending == "7z" ? own : games;
                if (to.folder != folder || to.name != "Game." + ending) std::printf("  %s .%s\n", slug.c_str(), ending.c_str());
                CHECK(to.folder == folder && to.name == "Game." + ending);
                CHECK(to.gameFolder == (ending == "zip" && !endings.empty() ? games : ""));
                const bool archive = ending == "zip" || ending == "7z" || ending == "chd";
                CHECK(to.check == (archive ? Check::SizeOnly : Check::RomHash));
            }
            CHECK(refusal(slug, file("Game.txt")) == badType);
            CHECK(refusal(slug, file("Game.pkg")) == badType);
            CHECK(placed(slug, {file("a.zip")}).whenReady == "Open it from your emulator.");
            CHECK(placed(slug, {file("a.7z")}).whenReady == (endings.empty() ? "Open it from your emulator." : unpackFirst));
        }
    }
    CHECK(refusal("arcade", file("a.bin")) == badType);
    CHECK(refusal("genesis", file("a.smd bin")) == badType);
}

TEST(nds_goes_to_salsads) {
    std::string why = "old";
    CHECK(rb::supported("nds", why) && why.empty());
    const Placement result = placed("nds", {file("Game.nds")});
    CHECK(result.files.size() == 1 && result.whenReady == "Open it from your emulator.");
    const rb::Place to = only("nds", file("Game.NDS"));
    CHECK(to.folder == "/dev_hdd0/salsads" && to.name == "Game.NDS" && to.check == Check::RomHash);
    RomFile unhashed = file("Game.nds");
    unhashed.sha1 = unhashed.md5 = "";
    CHECK(only("nds", unhashed).check == Check::SizeOnly);
    for (const char* other : {"Game.bin", "Game.gba"}) CHECK(refusal("nds", file(other)) == badType);
    CHECK(refusal("nds", file("Game.7z")) == "A .7z file has to be unpacked on a PC first");
    CHECK(refusal("nds", file("Game.7z", "", "manual")) == badType);
    const rb::Place zip = only("nds", file("Game.zip"));
    CHECK(zip.folder == "/dev_hdd0/ROMS/nds" && zip.gameFolder == "/dev_hdd0/salsads" && zip.check == Check::SizeOnly);
}

TEST(a_chosen_folder_wins) {
    for (const char* slug : {"gb", "gbc", "gba", "nds", "snes"}) {
        const rb::Folders folders{{{slug, "/dev_hdd0/my games/"}}};
        const std::string ending = std::string(slug) == "snes" ? "sfc" : slug;
        CHECK(only(slug, file("Game." + ending), folders).folder == "/dev_hdd0/my games");
        const rb::Place zip = only(slug, file("Game.zip"), folders);
        CHECK(zip.folder == "/dev_hdd0/my games" && zip.gameFolder == zip.folder);
    }
    CHECK(only("arcade", file("Game.zip"), {{{"arcade", "/dev_hdd0/my games"}}}).gameFolder.empty());
}

TEST(zipped_and_plain_files_of_one_game) {
    // The game in a zip can have the name of any other file of the console, so the zip moves out of the way.
    CHECK(saved(placed("snes", {file("G.zip"), file("G.sfc")})) == Names{"G (2).zip", "G.sfc"});
    CHECK(saved(placed("snes", {file("G.zip"), file("G.zip", "b"), file("G (2).smc")})) == Names{"G.zip", "G (3).zip", "G (2).smc"});
    CHECK(saved(placed("snes", {file("G.7z"), file("G.sfc")})) == Names{"G.7z", "G.sfc"});
    CHECK(saved(placed("arcade", {file("G.zip"), file("G.7z")})) == Names{"G.zip", "G.7z"});
    const auto disc = placed("segacd", {file("G.zip"), file("G.cue"), file("G.bin")});
    CHECK(saved(disc) == Names{"G (2).zip", "G.bin", "G.cue"} && disc.refused.empty());
    const auto both = placed("snes", {file("a.7z"), file("b.sfc")});
    CHECK(both.whenReady == "Open it from your emulator. " + unpackFirst);
}

TEST(files_that_can_become_the_same) {
    const rb::Place gb{"/roms/gb", "G.zip", Check::SizeOnly, "/games"}, gbc{"/roms/gbc", "G.zip", Check::SizeOnly, "/games"};
    const auto plain = [](const char* folder, const char* name) { return rb::Place{folder, name, Check::RomHash}; };
    const auto same = [](const rb::Place& a, const rb::Place& b) {
        CHECK(rb::same_file(a, b) == rb::same_file(b, a));
        return rb::same_file(a, b);
    };
    CHECK(same(gb, gb) && same(gb, gbc) && same(gb, plain("/games", "G.gb")) && same(gb, plain("/roms/gb", "G.zip")));
    CHECK(!same(gb, plain("/roms/gb", "G.gb")) && !same(gb, plain("/games", "H.gb")) && !same(gb, plain("/games", "G (2).gb")));
    CHECK(!same(plain("/games", "G.gb"), plain("/games", "G.gbc")) && !same(plain("/a", "G.gb"), plain("/b", "G.gb")));
    CHECK(rb::game_paths("gbc", gb) == Names{"/games/G.gbc", "/games/G.gb"});
    CHECK(rb::game_paths("arcade", gb).empty() && rb::game_paths("ps3", gb).empty());
}

TEST(what_in_a_zip_is_the_game) {
    const std::string several = "This zip has several games. Unpack it on a PC.", none = "This zip has no game for this console.";
    const auto choose = [](const char* slug, const Names& names) {
        std::vector<rb::Unpacked> games = {{7, "old"}};
        std::string text = rb::choose_games(slug, {"/roms", "The Game.v1.zip", Check::SizeOnly, "/games"}, names, games);
        CHECK(text.empty() || slug == std::string("segacd") || games.size() != 1);
        for (const auto& [entry, name] : games)
            if (text.empty() || text.ends_with(';')) text += std::to_string(entry) + " " + name + ";";
        return text;
    };
    CHECK(choose("gb", {"a.txt", "x/y.GB"}) == "1 The Game.v1.gb;");
    CHECK(choose("gbc", {"a.gb"}) == "0 The Game.v1.gb;" && choose("gb", {"a.gbc"}) == none && choose("gb", {}) == none);
    CHECK(choose("gb", {"a.gb", "b.gb"}) == several && choose("gb", {"..", "/", "gb", ".gb"}) == "3 The Game.v1.gb;");
    CHECK(choose("gb", {"__MACOSX/._a.gb", "a.gb", "._c.gb", "d/._e.gb"}) == "1 The Game.v1.gb;");
    CHECK(choose("gb", {"__MACOSX/a.gb"}) == none);
    CHECK(choose("segacd", {"d/a.CUE", "d/T 1.bin", "T 2.iso"}) == "1 T 1.bin;2 T 2.iso;0 The Game.v1.cue;");
    CHECK(choose("segacd", {"a.chd"}) == "0 The Game.v1.chd;" && choose("segacd", {"a.cue"}) == "0 The Game.v1.cue;");
    CHECK(choose("arcade", {"a.bin"}) == none);
    Names disc = {"a.cue"};
    for (int i = 1; i <= 99; ++i) disc.push_back("T" + std::to_string(i) + ".bin");
    CHECK(choose("segacd", disc).ends_with(";99 T99.bin;0 The Game.v1.cue;"));
    disc.push_back("T100.bin");
    CHECK(choose("segacd", disc) == "This zip has more than 99 tracks. Unpack it on a PC.");
}

TEST(unsupported_platforms) {
    for (const char* slug : {"n64", "3ds", "c64", "colecovision", "sega32", "switch", "", "NES", "ne", "nes fds"}) {
        std::string why;
        CHECK(!rb::supported(slug, why) && why == unsupported);
        CHECK(all_refused(placed(slug, {file("a.zip")}), 1, unsupported));
    }
}

TEST(hashes_decide_the_check) {
    RomFile one = file("a.sfc");
    one.sha1 = "";
    CHECK(only("snes", one).check == Check::RomHash);
    one.md5 = "";
    CHECK(only("snes", one).check == Check::SizeOnly);
    one.sha1 = sha1;
    CHECK(only("snes", one).check == Check::RomHash);
}

TEST(missing_files_are_refused) {
    CHECK(refusal("snes", missing("a.sfc")) == gone);
    CHECK(refusal("ps3", missing("a.pkg")) == gone);
    const auto some = placed("ps3", {missing("a.pkg"), file("b.pkg")});
    CHECK(saved(some) == Names{"b.pkg"} && some.refused.size() == 1);
}

TEST(extras_are_refused_except_ps3_packages) {
    for (const char* category : {"dlc", "update", "manual", "hack", "demo", "something-new"}) {
        CHECK(refusal("snes", file("a.sfc", category, category)) == extra);
        CHECK(refusal("ps3", file("a.iso", category, category)) == extra);
        CHECK(only("ps3", file("a.pkg", category, category)).check == Check::Package);
    }
    CHECK(only("snes", file("a.sfc", "", "game")).name == "a.sfc");
    CHECK(only("psx", file("a.bin", "game", "game")).name == "a.bin");
}

TEST(ps3_folder_games_are_refused_whole) {
    for (const char* folder : {"PS3_GAME", "ps3_game/USRDIR", "Ps3_Game", "roms/ps3/A/PS3_GAME/USRDIR"})
        CHECK(all_refused(placed("ps3", {file("a.pkg"), file("EBOOT.BIN", folder), file("b.iso")}), 3, folderGame));
    CHECK(placed("ps3", {file("a.pkg", "MY_PS3_GAME"), file("b.pkg", "PS3_GAMES/x")}).files.size() == 2);
    CHECK(only("snes", file("a.sfc", "PS3_GAME")).name == "a.sfc");
}

TEST(server_folders_are_not_used) {
    for (const char* folder : {"sub", "../..", "?", "roms/ps3/game"})
        CHECK(only("ps3", file("a.pkg", folder)).folder == "/dev_hdd0/packages");
    CHECK(only("ps3", file("../../x.pkg")).name == ".._.._x.pkg");
    CHECK(only("ps3", file("../../x.pkg")).folder == "/dev_hdd0/packages");
}

TEST(names_are_cleaned) {
    CHECK(only("ps3", file("a/b\\c:d*e?f\"g<h>i|j.pkg")).name == "a_b_c_d_e_f_g_h_i_j.pkg");
    using namespace std::string_literals;
    CHECK(only("ps3", file("a\0b\x01" "c\nd\x1f" "e\x7f" "f\xc2\x85.pkg"s)).name == "a_b_c_d_e_f_.pkg");
    const std::string kept = "\xc5\x9f \xc2\xa0 ゲーム (USA) [!] & 'x'.pkg";
    CHECK(only("ps3", file(kept)).name == kept);
}

TEST(spaces_and_dots_around_names) {
    CHECK(only("ps3", file("  a b .pkg  ")).name == "a b .pkg");
    CHECK(only("ps3", file("a.pkg. . ")).name == "a.pkg");
    CHECK(only("ps3", file(".hidden.pkg")).name == ".hidden.pkg");
    CHECK(only("ps3", file(".pkg")).name == "game.pkg");
    CHECK(only("ps3", file("  .PKG ")).name == "game.PKG");
    for (const char* name : {"", ".", "..", "   ", " .. "}) CHECK(refusal("ps3", file(name)) == badType);
}

TEST(long_names_are_cut) {
    CHECK(only("ps3", file(std::string(196, 'a') + ".pkg")).name == std::string(196, 'a') + ".pkg");
    CHECK(only("ps3", file(std::string(300, 'a') + ".PKG")).name == std::string(196, 'a') + ".PKG");
    // 3 bytes each: 65 fit in the 196 before the ending.
    CHECK(only("ps3", file(repeated("ゲ", 100) + ".pkg")).name == repeated("ゲ", 65) + ".pkg");
    CHECK(only("ps3", file("a" + repeated("ş", 100) + ".pkg")).name == "a" + repeated("ş", 97) + ".pkg");
    CHECK(only("ps3", file(repeated("😀", 60) + ".pkg")).name == repeated("😀", 49) + ".pkg");
}

TEST(same_names_are_numbered) {
    const auto three = placed("ps3", {file("Game.iso"), file("Game.iso", "a"), file("Game.iso", "b")});
    CHECK(saved(three) == Names{"Game.iso", "Game (2).iso", "Game (3).iso"});
    CHECK(saved(placed("ps3", {file("a:b.pkg"), file("a?b.pkg")})) == Names{"a_b.pkg", "a_b (2).pkg"});
    // A number never takes another file's name, wherever that file is in the list.
    CHECK(saved(placed("ps3", {file("a.pkg"), file("a.pkg"), file("a (2).pkg")})) ==
          Names{"a.pkg", "a (3).pkg", "a (2).pkg"});
    CHECK(saved(placed("ps3", {file("a.pkg"), file("a.PKG")})) == Names{"a.pkg", "a.PKG"});
    CHECK(saved(placed("ps3", {missing("a.pkg"), file("a.pkg")})) == Names{"a.pkg"});
    CHECK(saved(placed("ps3", {file(".pkg"), file("game.pkg")})) == Names{"game.pkg", "game (2).pkg"});

    const std::string longName = repeated("ゲ", 100) + ".pkg";
    CHECK(saved(placed("ps3", {file(longName), file(longName)})) ==
          Names{repeated("ゲ", 65) + ".pkg", repeated("ゲ", 64) + " (2).pkg"});
}

TEST(a_cue_set_keeps_its_names) {
    for (const char* slug : {"psx", "segacd", "turbografx-cd"}) {
        const auto whole = placed(slug, {file("G.CUE"), file("G (1).bin"), file("G (2).BIN")});
        CHECK(saved(whole) == Names{"G (1).bin", "G (2).BIN", "G.CUE"});
        CHECK(whole.refused.empty());
    }
    CHECK(all_refused(placed("psx", {file("G.cue"), file("a:b.bin"), file("c.bin")}), 3, discNames));
    CHECK(all_refused(placed("psx", {file("G?.cue"), file("c.bin")}), 2, discNames));
    CHECK(all_refused(placed("psx", {file("G.cue"), file(std::string(300, 'a') + ".bin")}), 2, discNames));
    CHECK(all_refused(placed("psx", {file("G.cue"), file(" c.bin")}), 2, discNames));
    CHECK(all_refused(placed("psx", {file("G.cue"), file("track.bin", "disc1"), file("track.bin", "disc2")}), 3,
                      discNames));

    const auto holes = placed("psx", {file("G.cue"), missing("a.bin"), file("b.bin")});
    CHECK(holes.files.empty() && holes.refused.size() == 3);
    for (const auto& [from, why] : holes.refused) CHECK(why == (from.missing ? gone : discMissing));
    const auto noCue = placed("psx", {missing("G.cue"), file("b.bin")});
    CHECK(noCue.files.empty() && noCue.refused.size() == 2);
}

TEST(iso_files_are_in_the_set) {
    for (const char* slug : {"psx", "segacd"}) {
        const auto whole = placed(slug, {file("G.cue"), file("G.iso")});
        CHECK(saved(whole) == Names{"G.iso", "G.cue"} && whole.refused.empty());
        CHECK(all_refused(placed(slug, {file("G.cue"), file("a:b.iso")}), 2, discNames));
        CHECK(all_refused(placed(slug, {file("G.cue"), file("a:b.bin"), file("c.iso")}), 3, discNames));
        CHECK(all_refused(placed(slug, {file("G.cue"), file("c.iso", "a"), file("c.iso", "b")}), 3, discNames));
        const auto holes = placed(slug, {file("G.cue"), missing("a.iso"), file("b.bin")});
        CHECK(holes.files.empty() && holes.refused.size() == 3);
        for (const auto& [from, why] : holes.refused) CHECK(why == (from.missing ? gone : discMissing));
        // Without a .cue each .iso is its own disc.
        CHECK(saved(placed(slug, {file("a:b.iso"), missing("c.iso")})) == Names{"a_b.iso"});
    }
}

TEST(a_cue_needs_a_track) {
    for (const char* slug : {"psx", "segacd"}) {
        CHECK(refusal(slug, file("G.cue")) == noTrack);
        CHECK(all_refused(placed(slug, {file("G.cue"), file("H.cue")}), 2, noTrack));
        const auto hack = placed(slug, {file("G.cue"), file("G.bin", "hack", "hack")});
        CHECK(hack.files.empty() && hack.refused.size() == 2);
        CHECK(hack.refused.size() == 2 && hack.refused[0].second == extra && hack.refused[1].second == noTrack);
        const auto text = placed(slug, {file("G.cue"), file("notes.txt")});
        CHECK(text.files.empty() && text.refused.size() == 2);
        CHECK(text.refused.size() == 2 && text.refused[1].second == noTrack);
    }
}

TEST(a_disc_with_tracks_we_dont_save_is_refused) {
    for (const char* slug : {"psx", "segacd"}) {
        for (const char* track : {"t.wav", "t.img", "t.mp3", "t.OGG", "t.Flac", "t.ape", "t.AIFF", "G2.bin?", "G2.ISO*",
                                  "G2.bin ?", "t.wav\x01"}) {
            for (const std::string& category : {std::string(), std::string("game")}) {
                const auto result = placed(slug, {file("G.cue"), file("G.bin"), file(track, "", category)});
                CHECK(result.files.empty() && result.refused.size() == 3);
                for (const auto& [from, why] : result.refused) CHECK(why == (from.name == track ? badType : discTracks));
            }
            const auto hack = placed(slug, {file("G.cue"), file("G.bin"), file(track, "hack", "hack")});
            CHECK(saved(hack) == Names{"G.bin", "G.cue"});
        }
        const auto onlyUnsaved = placed(slug, {file("G.cue"), file("G.img")});
        CHECK(onlyUnsaved.files.empty() && onlyUnsaved.refused.size() == 2);
        CHECK(onlyUnsaved.refused.size() == 2 && onlyUnsaved.refused[1].second == discTracks);
        // Without a .cue nothing is a set.
        CHECK(saved(placed(slug, {file("G.bin"), file("t.wav")})) == Names{"G.bin"});
    }
}

TEST(a_cue_with_a_spoiled_ending_is_a_changed_name) {
    for (const char* slug : {"psx", "segacd"}) {
        for (const char* cue : {"D2.cue?", "D2.CUE*", "D2.cue ?", "D2.cue\x01"}) {
            for (const bool other : {false, true}) {
                std::vector<RomFile> files = {file(cue), file("D2.bin")};
                if (other) files.push_back(file("D1.cue"));
                const auto result = placed(slug, files);
                CHECK(result.files.empty() && result.refused.size() == files.size());
                for (const auto& [from, why] : result.refused) CHECK(why == (from.name == cue ? badType : discNames));
            }
            CHECK(saved(placed(slug, {file("G.cue"), file("G.bin"), file(cue, "hack", "hack")})) ==
                  Names{"G.bin", "G.cue"});
        }
        const auto lost = placed(slug, {missing("D2.cue?"), file("D2.bin")});
        CHECK(lost.files.empty() && lost.refused.size() == 2 && lost.refused[1].second == discMissing);
    }
    // This platform has no discs.
    CHECK(saved(placed("genesis", {file("a.cue?"), file("a.cue"), file("a.bin")})) == Names{"a.bin"});
}

TEST(harmless_extras_leave_the_set_alone) {
    for (const char* slug : {"psx", "segacd"}) {
        const auto result = placed(slug, {file("G.cue"), file("G.bin"), file("a.txt"), file("a.jpg"), file("a.m3u"),
                                          file("a.sbi"), file("a?.txt"), file("a:b.bin", "hack", "hack")});
        CHECK(saved(result) == Names{"G.bin", "G.cue"} && result.refused.size() == 6);
    }
    const auto other = placed("segacd", {file("G.cue"), file("G.bin"), file("a:b.chd"), file("x.zip")});
    CHECK(saved(other) == Names{"G.bin", "a_b.chd", "x.zip", "G.cue"});
    // Without a .cue, names may change.
    CHECK(saved(placed("psx", {file("a:b.bin"), file("a:b.bin")})) == Names{"a_b.bin", "a_b (2).bin"});
}

TEST(a_replaced_byte_counts_as_a_changed_name) {
    // What the RomM client makes of a byte that is not valid UTF-8.
    const std::string name = "G\xEF\xBF\xBD.bin";
    for (const char* slug : {"psx", "segacd"}) {
        CHECK(all_refused(placed(slug, {file("G.cue"), file(name)}), 2, discNames));
        CHECK(all_refused(placed(slug, {file("G\xEF\xBF\xBD.cue"), file("G.bin")}), 2, discNames));
        CHECK(only(slug, file(name)).name == name);
    }
}

TEST(thousands_of_equal_names_are_numbered) {
    std::vector<RomFile> files(4000, file("a.pkg"));
    files.push_back(file("a (3).pkg"));
    const Names names = saved(placed("ps3", files));
    CHECK(names.size() == 4001 && names[0] == "a.pkg" && names[1] == "a (2).pkg" && names[2] == "a (4).pkg");
    CHECK(names.size() == 4001 && names[3999] == "a (4001).pkg" && names[4000] == "a (3).pkg");
}

TEST(retro_folders_from_settings) {
    const auto chosen = [](const std::string& folder) {
        return only("snes", file("a.sfc"), {{{"snes", folder}}}).folder;
    };
    CHECK(chosen("/dev_hdd0/SNES") == "/dev_hdd0/SNES");
    CHECK(chosen("/dev_hdd0/my roms/...x/") == "/dev_hdd0/my roms/...x");
    CHECK(chosen("/dev_hdd0/x//") == "/dev_hdd0/x");
    for (const char* bad : {"", "/", "//", "roms", "dev_hdd0/x", "/dev_usb000/SNES", "/dev_hdd0", "/dev_hdd0/",
                            "/dev_hdd0//", "/dev_hdd0x/a", "/DEV_HDD0/a", "/a/b", "/dev_hdd0/a/../b",
                            "/dev_hdd0/..", "/dev_hdd0/./a", "/dev_hdd0/a/."})
        CHECK(chosen(bad) == "/dev_hdd0/ROMS/snes");
    CHECK(only("nes", file("a.nes"), {{{"snes", "/x"}}}).folder == "/dev_hdd0/ROMS/nes");
    CHECK(only("ps3", file("a.pkg"), {{{"ps3", "/x"}}}).folder == "/dev_hdd0/packages");
}

// ---- Licences

namespace {
const std::string licenceName = "A licence file's name has to be the game's content ID";
const std::string licenceAlone = "This game has a licence file but no package";
const std::string install = "Install it from Package Manager on the home screen.";
}  // namespace

TEST(a_licence_comes_with_its_package) {
    for (const char* ending : {".rap", ".RAP", ".Rap"}) {
        const auto both = placed("ps3", {file("Game.pkg"), rap(contentId + ending)});
        CHECK(saved(both) == (Names{contentId + ".rap", "Game.pkg"}) && both.refused.empty());
        CHECK(both.files.size() == 2 && both.files[0].second.folder == "/dev_hdd0/exdata");
        CHECK(both.files.size() == 2 && both.files[0].second.check == Check::RomHash);
        CHECK(rb::is_licence(both.files.at(0).second) && !rb::is_licence(both.files.at(1).second));
        CHECK(both.whenReady == install && !rb::only_licences(both));
    }
    RomFile noHash = rap(contentId + ".rap");
    noHash.sha1 = noHash.md5 = "";
    CHECK(placed("ps3", {file("a.pkg"), noHash}).files.at(0).second.check == Check::SizeOnly);
    // RomM's words for the folders it knows.
    RomFile dlc = rap(otherId + ".rap");
    dlc.category = "dlc";
    CHECK(placed("ps3", {file("a.pkg"), rap(contentId + ".rap"), dlc}).files.size() == 3);
}

TEST(a_licence_needs_a_content_id) {
    Names bad = {"game", "", "UP001-ABCD12345_00-ABCDEFGHIJKLMNOP", contentId + "Q", contentId + " ", " " + contentId,
                 contentId.substr(0, 35), contentId + ".x", "x" + contentId};
    for (size_t i = 0; i < contentId.size(); ++i)
        for (const char wrong : {'!', 'a', '_', '-', '\xff'})
            if (contentId[i] != wrong) bad.push_back(std::string(contentId).replace(i, 1, 1, wrong));
    for (const size_t digit : {2, 5, 11, 15, 17, 18}) bad.push_back(std::string(contentId).replace(digit, 1, "A"));
    for (const size_t letter : {0, 1, 7, 10}) bad.push_back(std::string(contentId).replace(letter, 1, "0"));
    // Cleaning makes a _ of the ?, which must not help.
    bad.push_back(std::string(contentId).replace(16, 1, "?"));
    for (const std::string& name : bad) {
        const auto result = placed("ps3", {file("a.pkg"), rap(name + ".rap")});
        if (saved(result) != Names{"a.pkg"} || result.refused.size() != 1 || result.refused[0].second != licenceName)
            std::printf("  %s\n", name.c_str());
        CHECK(saved(result) == Names{"a.pkg"} && result.refused.size() == 1);
        CHECK(result.refused.size() == 1 && result.refused[0].second == licenceName);
    }
}

TEST(licences_that_are_refused) {
    for (const uint64_t size : {0, 15, 17, 1000}) {
        RomFile odd = rap(contentId + ".rap");
        odd.size = size;
        const auto result = placed("ps3", {file("a.pkg"), odd});
        CHECK(saved(result) == Names{"a.pkg"} && result.refused.size() == 1);
        CHECK(result.refused.at(0).second == "A licence file has to be exactly 16 bytes");
    }
    CHECK(refusal("ps3", rap(contentId + ".rap")) == licenceAlone);
    const auto iso = placed("ps3", {file("a.iso"), rap(contentId + ".rap")});
    CHECK(saved(iso) == Names{"a.iso"} && iso.refused.at(0).second == licenceAlone);
    CHECK(placed("ps3", {missing("a.pkg"), rap(contentId + ".rap")}).files.empty());

    const auto twice = placed("ps3", {file("a.pkg"), rap(contentId + ".rap"), rap(contentId + ".RAP"), rap(otherId + ".rap")});
    CHECK(saved(twice) == (Names{contentId + ".rap", otherId + ".rap", "a.pkg"}));
    CHECK(twice.refused.size() == 1 && twice.refused.at(0).second == "This game has the same licence file twice");
    for (const char* slug : {"psp", "psx", "snes"}) CHECK(refusal(slug, rap(contentId + ".rap")) == badType);
}

TEST(files_the_player_left_out) {
    RomFile package = file("a.pkg"), licence = rap(contentId + ".rap");
    licence.leftOut = true;
    const auto without = placed("ps3", {package, licence});
    CHECK(saved(without) == Names{"a.pkg"} && without.refused.empty() && without.whenReady == install);
    // The second copy doesn't take its place.
    CHECK(saved(placed("ps3", {package, licence, rap(contentId + ".rap")})) == Names{"a.pkg"});
    licence.leftOut = false;
    package.leftOut = true;
    const auto only = placed("ps3", {package, licence});
    CHECK(saved(only) == Names{contentId + ".rap"} && only.refused.empty() && rb::only_licences(only));
    CHECK(only.whenReady == "Once its package is installed, start the game from the home screen.");
    CHECK(!rb::only_licences({}));
}

TEST(names_of_covers_for_ps3gba) {
    CHECK(rb::ps3gba_covers("Tetra.gb") == (Names{"Tetra.gb.png", "Tetra.png"}));
    CHECK(rb::ps3gba_covers("Tetra.v1.GBC") == (Names{"Tetra.v1.GBC.png", "Tetra.v1.png"}));
    CHECK(rb::ps3gba_covers("Tetra.v1.gba") == Names{"Tetra.v1.png"} && rb::ps3gba_covers("Tetra.GBA") == Names{"Tetra.png"});
    for (const char* other : {"Tetra.zip", "Tetra.7z", "Tetra", "gb", ""}) CHECK(rb::ps3gba_covers(other).empty());
}

TEST(programs_that_play_the_games) {
    CHECK(rb::played_with("ps3").empty() && rb::played_with("psx").empty() && rb::played_with("psp").empty() && rb::played_with("switch").empty());
    CHECK(rb::played_with("snes") == "RetroArch" && rb::played_with("arcade") == "RetroArch");
    CHECK(rb::played_with("gb") == "ps3gba" && rb::played_with("gba") == "ps3gba" && rb::played_with("nds") == "SalsaDS");
}

TEST_MAIN

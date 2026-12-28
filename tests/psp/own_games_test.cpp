// The games and programs on the memory stick that aren't RomM's: how they are found and kept. All names are made up.
#include "../check.hpp"
#include "../memory_files.hpp"
#include "../../core/source/own_finder.hpp"
#include "../../core/source/own_games.hpp"
#include "games.hpp"
#include "rb/console.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <map>

using rb::Game;
using rb::MyFilter;
using rb::MyGames;
using rb::MySort;
using rb::OwnGame;
using rb::OwnGames;
using Strings = std::vector<std::string>;

namespace {

const std::string home = "0123456789abcdef";

Game romm_game(int id, const std::string& file, const std::string& slug = "psp", const std::string& discId = "") {
    Game game;
    game.rom = {.id = id, .name = "RomM's " + file, .platformSlug = slug, .cover = "", .files = {{.id = id * 10, .name = file, .folder = "", .category = "game", .size = 9, .updatedAt = "", .sha1 = "", .md5 = "", .missing = false}}};
    game.rom.files[0].discId = discId;
    game.rom.fsName = file;
    game.rom.consoleFolder = slug;
    game.onThisPs3 = true;
    return game;
}

struct Card {
    MemoryFiles files;
    std::atomic<bool> stop = false;
    OwnGames own;
    MyGames romms;
    rb::Folders folders;
    int reads = 0, fresh = 0;
    bool whole = true;
    std::function<void(int step)> between = [](int) {};  // after each step
    std::vector<OwnGames::Console> consoles = {{"snes", "Super Nintendo", "ms0:/ROMs/snes"}, {"gba", "Game Boy Advance", "ms0:/ROMs/gba"}};
    Card() {
        own.begin(home);
        own.take("");
        romms.begin(home);
        romms.take("");
        files.before = [this](std::string_view call, const std::string& path) { reads += call == "read" && !path.ends_with("discs.tsv"); };
    }
    Card& put(const std::string& path, const std::string& content = "content") {
        files.files["ms0:/" + path].data = content;
        return *this;
    }
    Card& romm(const Game& game) {
        romms.put(game, "PSP");
        return *this;
    }
    // A scan, and all steps after it.
    Card& look() {
        rb::Stick stick(files);
        whole = stick.scan({}, stop);
        for (const OwnGames::Console& console : consoles) own.set_console(console);
        own.set_console({"psp", "PSP", ""});
        own.set_console({"psx", "PlayStation", ""});
        rb::OwnFinder finder(files);
        finder.begin(stick, whole, consoles);
        int steps = 0;
        for (; finder.running() && steps < 10000; ++steps) {
            const auto change = finder.step(own, romms, folders);
            fresh += static_cast<int>(change.fresh.size());
            own.drop(change.gone);
            for (const auto& [game, rom] : change.fresh) own.put(game, rom);
            between(steps);
        }
        CHECK(steps < 10000);
        own.settle(romms);
        return *this;
    }
    // "console: name", in the order of the page.
    Strings names(MySort sort = MySort::Name, const MyFilter& filter = {}, std::string_view search = "") {
        Strings all;
        for (const int id : romms.order(sort, filter, search, [](int) { return 0u; }, &own).ids) {
            const Game game = id < 0 ? *own.game(id) : *romms.game(id);
            all.push_back(game.rom.console + ": " + game.rom.name);
        }
        return all;
    }
    int rom_of(const std::string& path) const {
        int found = 0;
        own.each_of_romm([&](std::string_view one, int rom) { found = one == path ? rom : found; });
        return found;
    }
    std::optional<Game> game(const std::string& name) {
        std::optional<Game> found;
        for (size_t place = 0; place < own.size(); ++place)
            if (const auto one = own.entry(place); one->title == name)
                for (int id = -2; id > -6000 && !found; --id)
                    if (const auto here = own.game(id); here && here->herePath == one->path) found = here;
        return found;
    }
};

}  // namespace

TEST(all_kinds_with_their_names) {
    Card card;
    card.put("ISO/one.iso", a_named_disc("Alpha")).put("ISO/CAT_RPG/two.cso", a_cso(a_named_disc("Beta")));
    card.put("PSP/GAME/three/EBOOT.PBP", an_eboot("ME", "ABCD12345", "Gamma")).put("PSP/GAME/CAT_X/four/EBOOT.PBP", an_eboot("EG", "", "Delta"));
    card.put("PSP/GAME/five/EBOOT.PBP", an_eboot("MG", "", "A tool")).put("PSP/GAME/five/data.bin");
    card.put("ROMs/snes/Kid (USA) [!].sfc").put("ROMs/gba/Epsilon (E) (Rev 1).zip");
    card.look();
    CHECK(card.names() == Strings({"Programs: A tool", "PSP: Alpha", "PSP: Beta", "PSP: Delta", "Game Boy Advance: Epsilon", "PlayStation: Gamma",
                                   "Super Nintendo: Kid"}));
    // The programs are after all consoles.
    CHECK(card.names(MySort::Console) == Strings({"Game Boy Advance: Epsilon", "PlayStation: Gamma", "PSP: Alpha", "PSP: Beta", "PSP: Delta",
                                                  "Super Nintendo: Kid", "Programs: A tool"}));
    CHECK(card.romms.consoles(&card.own) == Strings({"Game Boy Advance", "PlayStation", "PSP", "Super Nintendo", "Programs"}));
    CHECK(card.names(MySort::Name, {.console = "Programs"}) == Strings({"Programs: A tool"}) && card.names(MySort::Name, {}, "EPS").size() == 1);
    const Game alpha = *card.game("Alpha"), tool = *card.game("A tool"), kid = *card.game("Kid");
    CHECK(alpha.herePath == "ms0:/ISO/one.iso" && alpha.ownFile == alpha.herePath && alpha.is_here() && alpha.hereBytes > 40'000 && !alpha.notInRomm);
    CHECK(tool.herePath == "ms0:/PSP/GAME/five" && tool.ownFile == "ms0:/PSP/GAME/five/EBOOT.PBP" && tool.rom.platformSlug == "psp");
    CHECK(rb::is_own(alpha.rom) && rb::is_own(tool.rom) && alpha.rom.id < -1 && kid.rom.cover.empty() && rb::is_own_cover(tool.rom.cover));
    CHECK(rb::file_of_cover(tool.rom.cover) == tool.ownFile && rb::file_of_cover(alpha.rom.cover) == alpha.ownFile);
}

TEST(what_is_left_out) {
    Card card;
    card.put("PSP/GAME/ROMMBRIDGE/EBOOT.PBP", an_eboot("MG")).put("PSP/GAME/ROMMBRIDGE-SPARE/EBOOT.PBP", an_eboot("MG")).put("PSP/GAME/ROMMBRIDGE/data/old-version.txt");
    card.put("PSP/GAME/CAT_APPS/RomMBridge 2/EBOOT.PBP", an_eboot("MG")).put("PSP/GAME/UPDATE/EBOOT.PBP", an_eboot("MG"));
    card.put("PSP/GAME/ULES00001/PBOOT.PBP", an_eboot("EG")).put("PSP/GAME/ULES00002/PARAM.PBP").put("PSP/GAME/ULES00003/EBOOT.PBP", an_eboot("PG"));
    card.put("PSP/GAME/__SCE__five/EBOOT.PBP", an_eboot("MG")).put("PSP/GAME/%__SCE__five/EBOOT.PBP", an_eboot("MG")).put("PSP/GAME/.six/EBOOT.PBP", an_eboot("ME"));
    card.put("PSP/GAME/broken/EBOOT.PBP", "no game").put("ISO/VIDEO/film.iso", a_named_disc("Film")).put("ISO/._a.iso").put("ISO/note.txt");
    card.put("ROMs/snes/readme.txt").put("ROMs/snes/Kid.srm").put("ROMs/snes/.Kid.sfc").put("ROMs/snes/deeper/Kid.sfc").put("ROMs/snes/empty.sfc", "");
    card.put("ROMs/gba/Kid.sfc").put("ROMs/other/Kid.gba").put("ISO/half.iso.part", a_named_disc("Half"));
    card.look();
    CHECK(card.names().empty() && card.own.shown() == 0);
}

// They can be seen, and nothing else: see stick_test for what may be deleted.
TEST(other_programs_are_there) {
    Card card;
    card.put("PSP/GAME/SaveBridge/EBOOT.PBP", an_eboot("MG", "", "SaveBridge")).put("PSP/GAME/CAT_EMULATORS/gba/EBOOT.PBP", an_eboot("MG", "", "An emulator"));
    card.put("PSP/GAME/ARK_01234/EBOOT.PBP", an_eboot("MG", "", "A menu")).put("ISO/Ark games/a.iso", a_named_disc("Alpha"));
    card.look();
    CHECK(card.names() == Strings({"Programs: A menu", "PSP: Alpha", "Programs: An emulator", "Programs: SaveBridge"}));
    rb::Stick stick(card.files);
    CHECK(stick.scan({}, card.stop) && stick.games().empty());
}

TEST(names_from_files) {
    for (const auto& [stem, name] : std::map<std::string, std::string>{{"Kid", "Kid"}, {"Kid (USA) [!]", "Kid"}, {"Kid_(E)_[b1]", "Kid"}, {"(Kid)", "(Kid)"},
                                                                       {"Kid (1) Two", "Kid (1) Two"}, {"[a] (b)", "[a] (b)"}, {"Kid)", "Kid)"},
                                                                       {"\u0130\u011fne (T)", "\u0130\u011fne"}, {"\u30b2\u30fc\u30e0 (Japan)", "\u30b2\u30fc\u30e0"}}) {
        CHECK(rb::bare_name(stem) == name);
        if (rb::bare_name(stem) != name) std::printf("  %s\n", rb::bare_name(stem).c_str());
    }
    Card card;
    card.put("ISO/Damaged one (E).iso", "damaged").put("ISO/No title.iso", a_disc({.sfo = an_sfo({{"CATEGORY", "UG"}})}));
    card.put("ISO/Packed.zso", "ZISO").put("PSP/GAME/No title here/EBOOT.PBP", an_eboot("MG", "", "")).put("ISO/bad\xff.iso", "damaged");
    card.look();
    const Strings names = card.names();
    CHECK(names.size() == 5 && std::ranges::contains(names, "PSP: Damaged one") && std::ranges::contains(names, "PSP: No title") &&
          std::ranges::contains(names, "PSP: Packed") && std::ranges::contains(names, "Programs: No title here"));
}

// The app's font has no Japanese letters.
TEST(a_title_that_would_be_empty_boxes) {
    const std::string umi = "\u6d77\u306e\u7269\u8a9e";
    Card card;
    card.put("ISO/Umi (J).iso", a_named_disc(umi)).put("ISO/" + umi + " 2.iso", a_named_disc(umi)).put("ISO/yol.iso", a_named_disc("K\u0131\u015f \u2122"));
    card.put("PSP/GAME/Umi 3/EBOOT.PBP", an_eboot("ME", "", umi));
    CHECK(card.look().names() == Strings({"PSP: K\u0131\u015f \u2122", "PSP: Umi", "PlayStation: Umi 3", "PSP: " + umi}));
}

TEST(nothing_is_read_twice) {
    Card card;
    card.put("ISO/one.iso", a_named_disc("Alpha")).put("PSP/GAME/five/EBOOT.PBP", an_eboot("MG", "", "Tool")).put("PSP/GAME/bad/EBOOT.PBP", an_eboot("PG"));
    card.look();
    const std::string before = card.own.to_write();
    card.own.written(true);
    card.reads = 0;
    card.look();
    // The scan itself looks into the folders that could be a game's.
    const int again = card.reads;
    CHECK(again <= 2 && !card.own.changed() && card.own.to_write() == before);

    // Another file with the same name, and one that has gone.
    card.put("ISO/one.iso", a_named_disc("Another", "", std::string(3000, 'p')));
    card.files.files.erase("ms0:/PSP/GAME/five/EBOOT.PBP");
    CHECK(card.look().names() == Strings({"PSP: Another"}));
}

TEST(a_look_that_was_not_whole_takes_nothing_away) {
    Card card;
    card.put("ISO/one.iso", a_named_disc("Alpha")).put("ISO/two.iso", a_named_disc("Beta")).put("ROMs/snes/Kid.sfc").look();
    card.files.files.erase("ms0:/ISO/one.iso");
    card.files.files.erase("ms0:/ROMs/snes/Kid.sfc");
    card.put("ISO/three.iso", a_named_disc("Gamma"));
    card.stop = true;
    CHECK(card.look().names().size() == 3);
    card.stop = false;
    CHECK(card.look().names() == Strings({"PSP: Beta", "PSP: Gamma"}));
}

// At each call of the drive. In the end nothing is missing and nothing is wrong.
TEST(a_call_that_fails) {
    const auto fill = [](Card& card) {
        card.put("ISO/one.iso", a_named_disc("Alpha")).put("ISO/x/two.cso", a_cso(a_named_disc("Beta"))).put("PSP/GAME/five/EBOOT.PBP", an_eboot("MG", "", "Tool"));
        card.put("ROMs/snes/Kid.sfc");
    };
    Card good;
    fill(good);
    const Strings names = good.look().names();
    CHECK(names.size() == 4);
    for (int fail = 1; fail <= good.files.calls; ++fail) {
        Card card;
        fill(card);
        card.files.failAt = fail;
        card.look();
        for (const std::string& name : card.names()) CHECK(std::ranges::contains(names, name) || name == "PSP: one" || name == "PSP: two");
        CHECK(card.look().names() == names);
        Card known;
        fill(known);
        known.look();
        known.files.failAt = known.files.calls + fail;
        CHECK(known.look().names() == names && known.look().names() == names);
    }
}

TEST(a_file_of_a_romm_game_is_one_entry) {
    Card card;
    card.put("ISO/Alpha.iso", a_named_disc("Alpha's own name")).put("ISO/RPG/Other name.iso", a_named_disc("Beta", "ABCD-12345"));
    card.put("PSP/GAME/ABCD00001/EBOOT.PBP", an_eboot("ME", "ABCD00001", "Gamma")).put("ROMs/snes/Kid.smc").put("ROMs/snes/Mine.sfc");
    card.put("ISO/Free.iso", a_named_disc("Free"));
    card.romm(romm_game(1, "Alpha.iso")).romm(romm_game(2, "Beta.iso", "psp", "ABCD12345")).romm(romm_game(3, "Gamma.pbp", "psx", "ABCD00001"));
    card.romm(romm_game(4, "Kid.sfc", "snes"));
    card.look();
    CHECK(card.own.size() == 6 && card.own.shown() == 2);
    CHECK(card.names() == Strings({"PSP: Free", "Super Nintendo: Mine", "PSP: RomM's Alpha.iso", "PSP: RomM's Beta.iso", "PSP: RomM's Gamma.pbp", "PSP: RomM's Kid.sfc"}));
    CHECK(card.rom_of("ms0:/ISO/Alpha.iso") == 1 && card.rom_of("ms0:/ISO/Free.iso") == 0);

    // One that turns out to be RomM's later.
    rb::RommFiles romms;
    romms.add(romm_game(5, "Free.iso"), card.folders);
    card.own.claim(card.own.files_of(romms));
    card.own.settle(card.romms);
    CHECK(card.own.shown() == 2);  // as long as the other list doesn't have it, it is here
    card.romm(romm_game(5, "Free.iso"));
    card.own.settle(card.romms);
    CHECK(card.own.shown() == 1);
    CHECK(card.own.drop_rom(5) && !card.own.drop_rom(5) && card.own.size() == 5);
}

// The scan knows only the id of an .iso.
TEST(a_cso_with_another_name_is_known_by_its_id) {
    Card card;
    card.put("ISO/Renamed.cso", a_cso(a_disc({.sfo = an_sfo({{"CATEGORY", "UG"}, {"TITLE", "Beta"}, {"DISC_ID", "ABCD12345"}})})));
    card.romm(romm_game(2, "Beta.iso", "psp", "ABCD12345")).look();
    CHECK(card.rom_of("ms0:/ISO/Renamed.cso") == 2 && card.own.shown() == 0);
    card.fresh = 0;
    CHECK(card.look().fresh == 0);  // and it isn't read again
}

// A look at one of RomM's games finds that it has gone, between any two steps.
TEST(a_game_that_goes_while_they_are_compared) {
    for (int at = 0; at < 12; ++at) {
        Card card;
        for (int id = 1; id <= 120; ++id) card.romm(romm_game(id, "Game " + std::to_string(id) + ".iso"));
        for (const int id : {51, 101}) card.put("ISO/Game " + std::to_string(id) + ".iso", a_named_disc("Mine"));
        card.between = [&](int step) {
            if (step == at) card.romms.drop(1);
        };
        card.look();
        CHECK(card.rom_of("ms0:/ISO/Game 51.iso") == 51 && card.rom_of("ms0:/ISO/Game 101.iso") == 101);
    }
}

// What doesn't fit isn't read again and again.
TEST(more_than_there_is_room_for) {
    Card card;
    for (size_t i = 0; i < OwnGames::most + 10; ++i) card.put("ROMs/snes/Rom " + std::to_string(10'000 + i) + ".sfc", "x");
    card.look();
    CHECK(card.own.size() == OwnGames::most && !card.own.has_room_for({}));
    card.own.written(true);
    card.fresh = 0;
    CHECK(card.look().fresh == 0 && !card.own.changed());
    // One goes, so there is room for the next one.
    card.files.files.erase("ms0:/ROMs/snes/Rom 10000.sfc");
    CHECK(card.look().fresh == 1 && card.own.size() == OwnGames::most);
    // Very many: only the first ones are looked at, and nothing goes by mistake.
    for (size_t i = 0; i < 2 * OwnGames::most; ++i) card.put("ROMs/gba/Rom " + std::to_string(10'000 + i) + ".gba", "x");
    CHECK(card.look().own.size() == OwnGames::most);
}

TEST(not_in_romm_is_only_said_when_it_is_known) {
    Card card;
    card.put("ISO/one.iso", a_named_disc("Alpha")).put("ISO/two.iso", a_named_disc("Beta")).put("ROMs/snes/Kid.sfc").look();
    CHECK(!card.game("Alpha")->notInRomm && card.names(MySort::Name, {.notInRomm = true}).empty());
    card.own.set_listed("psp", true);
    CHECK(card.game("Alpha")->notInRomm && !card.game("Kid")->notInRomm);
    // The server has it, but not as a whole game here.
    rb::RommFiles romms;
    romms.add(romm_game(5, "two.iso"), card.folders);
    card.own.claim(card.own.files_of(romms));
    card.own.settle(card.romms);
    CHECK(!card.game("Beta")->notInRomm && card.names(MySort::Name, {.notInRomm = true}) == Strings({"PSP: Alpha"}));
    CHECK(card.names(MySort::Name, {.console = "Super Nintendo", .notInRomm = true}).empty());
    card.own.set_listed("psp", false);
    CHECK(!card.game("Alpha")->notInRomm);
}

TEST(it_is_there_after_a_restart) {
    Card card;
    card.put("ISO/one.iso", a_named_disc("\u015eeker")).put("ISO/two.iso", a_named_disc("Beta")).put("PSP/GAME/five/EBOOT.PBP", an_eboot("MG", "", "Tool"));
    card.put("PSP/GAME/bad/EBOOT.PBP", an_eboot("PG")).put("ROMs/snes/Kid.sfc").romm(romm_game(7, "two.iso")).look();
    card.own.set_listed("psp", true);
    CHECK(card.own.changed() && rb::write_own_games(card.files, card.own.to_write()));

    const auto read = [&](const std::string& server) {
        OwnGames own;
        own.begin(server);
        CHECK(!own.known());
        own.take(rb::read_own_games(card.files).value_or(""));
        own.settle(card.romms);
        CHECK(own.known() && !own.changed());
        return own;
    };
    OwnGames same = read(home);
    CHECK(same.size() == 5 && same.shown() == 3 && same.to_write() == card.own.to_write() && same.consoles() == card.own.consoles() && same.listed("psp") == true);
    for (size_t place = 0; place < same.size(); ++place) {
        const OwnGame a = *same.entry(place), b = *card.own.entry(place);
        CHECK(a.path == b.path && a.title == b.title && a.id == b.id && a.slug == b.slug && a.bytes == b.bytes && a.kind == b.kind && a.program == b.program && a.other == b.other);
    }
    // What was compared with another server says nothing about this one's games.
    const OwnGames other = read("fedcba9876543210");
    CHECK(other.size() == 5 && other.shown() == 4 && !other.listed("psp"));

    std::string& file = card.files.files.at(rb::data_folder() + std::string("/own-games.dat")).data;
    const std::string good = file;
    for (size_t at = 0; at < good.size(); ++at) {
        file = good;
        file[at] ^= 0x55;
        CHECK(read(home).size() == 0);
        file = good.substr(0, at);
        CHECK(read(home).size() == 0);
    }
    // One with the right sum, but nonsense in it.
    const std::string content = card.own.to_write();
    for (size_t at = 0; at < content.size(); ++at)
        for (const char value : {'\0', '\x7f', '\xff'}) {
            std::string bad = content;
            bad[at] = value;
            OwnGames own;
            own.begin(home);
            own.take(bad);
            own.settle(card.romms);
            for (int id = -2; id > -10; --id) own.game(id);
            card.romms.order(MySort::Console, {}, "", [](int) { return 0u; }, &own);
        }
    card.files.failAt = card.files.calls + 1;
    CHECK(!rb::read_own_games(card.files));
}

// The page of one can still be open.
TEST(an_id_is_never_used_again) {
    Card card;
    card.put("ISO/one.iso", a_named_disc("Alpha")).look();
    const int first = card.game("Alpha")->rom.id;
    card.files.files.erase("ms0:/ISO/one.iso");
    card.put("ISO/two.iso", a_named_disc("Beta")).look();
    CHECK(card.game("Beta")->rom.id != first && !card.own.game(first));
    const std::string content = card.own.to_write();
    card.own.begin(home);
    card.own.take(content);
    CHECK(card.own.size() == 1 && !card.own.game(first) && card.game("Beta")->rom.id < first);
}

TEST(very_many) {
    Card card;
    for (int i = 0; i < 600; ++i) {
        const std::string number = std::to_string(i);
        card.put("ISO/Folder " + number + "/game.iso", a_named_disc("Disc " + number));
        card.put("PSP/GAME/Folder " + number + "/EBOOT.PBP", an_eboot("ME", "", "Eboot " + number));
        card.put("ROMs/snes/Rom " + number + ".sfc");
    }
    const auto start = std::chrono::steady_clock::now();
    card.look();
    const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    CHECK(card.own.shown() == 1800);
    std::printf("  1800 games: %zu KB in memory, %zu KB in the file, %lld ms here\n", card.own.bytes() >> 10, card.own.to_write().size() >> 10, static_cast<long long>(took));
    // No more than there is room for.
    OwnGames full;
    full.begin(home);
    full.take("");
    const std::string longPath(5000, 'x');
    for (int i = 0; i < 5000; ++i) full.put({.path = longPath + std::to_string(i), .bytes = 1, .slug = "psp", .title = "x"}, 0);
    full.settle(card.romms);
    CHECK(full.size() > 100 && full.to_write().size() < (2u << 20));
    OwnGames again;
    again.begin(home);
    again.take(full.to_write());
    CHECK(again.size() == full.size());
}

TEST_MAIN
